// -----------------------------------------------------------------------------
// GPCP CGRA (chip B) - fp32 PE unit test bench (verilator)
//
// Drives a single cgra_pe through its host register window, issues one fp32
// opcode at a time and compares the 32-bit result against the C `float`
// reference (add/sub/mul/div/mac/max/min).
//
// Usage:
//   ./Vcgra_pe              run the default vector set (prints PASS/FAIL + ulp)
//   ./Vcgra_pe --vectors N  override the number of random vector pairs
//   ./Vcgra_pe --verbose    dump every result, not only the failures
// -----------------------------------------------------------------------------
#include <verilated.h>
#include <Vcgra_pe.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static Vcgra_pe* dut = nullptr;

// opcodes must match rtl/cgra_f32/cgra_pkg.sv
enum : uint8_t {
    OP_NOP  = 0,  OP_MOV  = 1,  OP_ADD  = 2,  OP_SUB  = 3,
    OP_MUL  = 4,  OP_MAC  = 5,  OP_LACC = 6,  OP_SHR  = 7,
    OP_SHL  = 8,  OP_AND  = 9,  OP_XOR  = 10, OP_MAX  = 11,
    OP_MIN  = 12, OP_MACL = 13, OP_LD   = 14, OP_ST   = 15,
    OP_DIV  = 16
};

// operand selectors must match rtl/cgra_f32/cgra_pkg.sv
enum : uint8_t { SRC_R0 = 0, SRC_R1 = 1, SRC_ACC = 22 };

static uint32_t f2b(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
static float    b2f(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }

static bool is_nan(uint32_t u) {
    return ((u >> 23) & 0xFF) == 0xFF && (u & 0x7FFFFF) != 0;
}
static bool is_inf(uint32_t u) {
    return ((u >> 23) & 0xFF) == 0xFF && (u & 0x7FFFFF) == 0;
}

// total ordering of float bit patterns so ulp distance works across signs
static int64_t order_key(uint32_t u) {
    int64_t i = (int64_t)(int32_t)u;
    return i >= 0 ? i : -(i & 0x7FFFFFFF);
}
static int64_t ulp_diff(uint32_t x, uint32_t y) {
    int64_t d = order_key(x) - order_key(y);
    return d < 0 ? -d : d;
}

// ---------------------------------------------------------------------------
// clocking / host access
// ---------------------------------------------------------------------------
static void tick() {
    dut->clk = 0;
    dut->eval();
    dut->clk = 1;
    dut->eval();
}

static void reset_dut() {
    dut->rst_n = 0;
    dut->clk   = 0;
    dut->en    = 0;
    dut->host_we = 0;
    dut->spad_rdata = 0;
    for (int i = 0; i < 4; i++) {
        dut->clk = 1; dut->eval();
        dut->clk = 0; dut->eval();
    }
    dut->rst_n = 1;
    dut->clk = 0;
    dut->eval();
}

static void host_write(uint8_t addr, uint32_t v) {
    dut->host_we    = 1;
    dut->host_waddr = addr;
    dut->host_wdata = v;
    tick();
    dut->host_we = 0;
}

static void exec(uint8_t op, uint8_t src_a, uint8_t src_b, uint8_t dst) {
    dut->op    = op;
    dut->src_a = src_a;
    dut->src_b = src_b;
    dut->dst   = dst;
    dut->imm   = 0;
    dut->en    = 1;
    tick();
    dut->en = 0;
}

static uint32_t read_reg(uint8_t addr) {
    dut->host_raddr = addr;
    dut->eval();
    return dut->host_rdata;
}

// ---------------------------------------------------------------------------
// vector set
// ---------------------------------------------------------------------------
struct Vec { uint32_t a, b, acc; };

static uint32_t lcg_state = 0x12345678u;
static uint32_t lcg() {
    lcg_state = lcg_state * 1103515245u + 12345u;
    return lcg_state;
}

static std::vector<Vec> build_vectors(int nrand) {
    std::vector<Vec> v;
    const float edges[] = {
        0.0f, -0.0f, 1.0f, -1.0f, 2.0f, -2.0f, 0.5f, -0.5f, 3.0f, -3.0f,
        1.0f / 3.0f, 1e-30f, -1e-30f, 3.4e38f, -3.4e38f, 1e-38f, 2.5f, -7.25f
    };
    const int nedges = (int)(sizeof(edges) / sizeof(edges[0]));

    for (int i = 0; i < nedges; i++)
        for (int j = 0; j < nedges; j++)
            v.push_back({f2b(edges[i]), f2b(edges[j]), f2b(edges[(i + j) % nedges])});

    // explicit bit-pattern edges: min/max normal, subnormals, infinities
    const uint32_t bits[] = {
        0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007FFFFFu,
        0x00800000u, 0x80800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u,
        0xFF800000u, 0x3F800000u, 0xBF800000u, 0x4B189680u, 0x2EDBE6FFu
    };
    const int nbits = (int)(sizeof(bits) / sizeof(bits[0]));
    for (int i = 0; i < nbits; i++)
        for (int j = 0; j < nbits; j++)
            v.push_back({bits[i], bits[j], bits[(i * 3 + j) % nbits]});

    for (int k = 0; k < nrand; k++) {
        uint32_t r  = lcg();
        uint32_t ra = lcg();
        uint32_t rb = lcg();
        auto rnd = [](uint32_t x) -> uint32_t {
            uint32_t sign = x & 0x80000000u;
            uint32_t exp  = 0x20u + ((x >> 3) & 0xBFu);   // 0x20 .. 0xDF, finite normal
            uint32_t man  = (x >> 11) & 0x7FFFFFu;
            return sign | (exp << 23) | man;
        };
        v.push_back({rnd(r), rnd(ra), rnd(rb)});
    }
    return v;
}

// ---------------------------------------------------------------------------
// reference / comparison
// ---------------------------------------------------------------------------
struct Result { uint32_t got, exp; int64_t ulp; bool pass; };

static int64_t ulp_tol(uint8_t op) {
    switch (op) {
        case OP_DIV: return 4;
        case OP_MAC: return 4;
        case OP_MACL: return 4;
        case OP_MAX: return 0;
        case OP_MIN: return 0;
        default:     return 1;   // add / sub / mul
    }
}

static Result check(uint8_t op, uint32_t got, uint32_t exp) {
    Result r{got, exp, 0, false};
    if (is_nan(exp)) {
        r.pass = is_nan(got);
        return r;
    }
    if (is_nan(got)) { r.pass = false; return r; }
    if (is_inf(exp)) { r.pass = (got == exp); return r; }
    r.ulp  = ulp_diff(got, exp);
    r.pass = r.ulp <= ulp_tol(op);
    return r;
}

static uint32_t ref_op(uint8_t op, uint32_t a, uint32_t b, uint32_t acc) {
    float fa = b2f(a), fb = b2f(b), fc = b2f(acc);
    switch (op) {
        case OP_ADD: return f2b(fa + fb);
        case OP_SUB: return f2b(fa - fb);
        case OP_MUL: return f2b(fa * fb);
        case OP_DIV: return f2b(fa / fb);
        case OP_MAC: {
            float p = fa * fb;
            return f2b(fc + p);
        }
        case OP_MAX: return f2b(fa > fb ? fa : fb);
        case OP_MIN: return f2b(fa < fb ? fa : fb);
        default:     return 0;
    }
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);

    int  nrand   = 200;
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--vectors" && i + 1 < argc) nrand = std::atoi(argv[++i]);
        else if (a == "--verbose")            verbose = true;
    }

    dut = new Vcgra_pe;
    reset_dut();

    std::vector<Vec> vecs = build_vectors(nrand);
    const uint8_t ops[] = {OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MAC, OP_MAX, OP_MIN};
    const char*   opn[] = {"ADD", "SUB", "MUL", "DIV", "MAC", "MAX", "MIN"};

    int  tests = 0, fails = 0, shown = 0;
    int64_t worst_ulp = 0;

    for (const Vec& v : vecs) {
        for (int oi = 0; oi < 7; oi++) {
            uint8_t op = ops[oi];

            // skip divisions by zero in the mass comparison (covered below)
            if (op == OP_DIV && (v.b & 0x7FFFFFFFu) == 0) continue;

            host_write(0x0, v.a);       // r0 = a
            host_write(0x1, v.b);       // r1 = b
            host_write(0x10, v.acc);    // acc = acc
            exec(op, SRC_R0, SRC_R1, 2);

            uint32_t got = (op == OP_MAC) ? read_reg(0x10) : read_reg(0x2);
            uint32_t exp = ref_op(op, v.a, v.b, v.acc);

            Result r = check(op, got, exp);
            tests++;
            if (r.ulp > worst_ulp) worst_ulp = r.ulp;
            if (!r.pass) {
                fails++;
                if (shown < 24) {
                    std::printf("FAIL %-3s a=%08x b=%08x acc=%08x got=%08x exp=%08x ulp=%lld\n",
                                opn[oi], v.a, v.b, v.acc, got, exp, (long long)r.ulp);
                    shown++;
                }
            } else if (verbose) {
                std::printf("ok   %-3s a=%08x b=%08x acc=%08x got=%08x exp=%08x ulp=%lld\n",
                            opn[oi], v.a, v.b, v.acc, got, exp, (long long)r.ulp);
            }
        }
    }

    // ---- special values: NaN / Inf / division by zero ----
    struct Special { uint8_t op; uint32_t a, b; uint32_t exp; const char* what; };
    const uint32_t qnan = 0x7FC00000u, pinf = 0x7F800000u, ninf = 0xFF800000u;
    std::vector<Special> sp = {
        {OP_ADD, pinf, ninf, qnan, "inf + -inf = NaN"},
        {OP_SUB, pinf, pinf, qnan, "inf - inf = NaN"},
        {OP_MUL, 0x00000000u, pinf, qnan, "0 * inf = NaN"},
        {OP_DIV, 0x00000000u, 0x00000000u, qnan, "0 / 0 = NaN"},
        {OP_DIV, pinf, pinf, qnan, "inf / inf = NaN"},
        {OP_DIV, 0x3F800000u, 0x00000000u, pinf, "1 / 0 = +inf"},
        {OP_DIV, 0x00000000u, pinf, 0x00000000u, "0 / inf = +0"},
        {OP_MUL, pinf, 0x3F800000u, pinf, "inf * 1 = inf"},
        {OP_ADD, 0x00000000u, 0x80000000u, 0x00000000u, "+0 + -0 = +0"},
        {OP_MAX, 0x3F800000u, qnan, 0x3F800000u, "max(1, NaN) = 1"},
    };
    for (const Special& s : sp) {
        host_write(0x0, s.a);
        host_write(0x1, s.b);
        host_write(0x10, 0);
        exec(s.op, SRC_R0, SRC_R1, 2);
        uint32_t got = read_reg(0x2);
        bool pass;
        if (is_nan(s.exp)) pass = is_nan(got);
        else               pass = (got == s.exp);
        tests++;
        if (!pass) {
            fails++;
            std::printf("FAIL special [%s] got=%08x exp=%08x\n", s.what, got, s.exp);
        } else if (verbose) {
            std::printf("ok   special [%s]\n", s.what);
        }
    }

    std::printf("%s: %d tests, %d failures, worst ulp=%lld\n",
                fails ? "FAIL" : "PASS", tests, fails, (long long)worst_ulp);

    delete dut;
    return fails ? 1 : 0;
}