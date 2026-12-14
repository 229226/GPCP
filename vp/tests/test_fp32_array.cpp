// fp32 VP 阵列端到端对拍（M4）。
//
// 用 VP 的 fp32 阵列语义执行手写微码（PE0），把结果与 C `float` 参考逐位比较。
// 覆盖 add/sub/mul/div/mac；编译期宏 -DVP_FP32=1 打开 float 数据通路。
#include "gpcp_vp.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace gpcp;

static uint32_t f2b(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

// 与 rtl/cgra_f32/cgra_pkg.sv 的 pack_inst 一致：op 5-bit，其余 5/5/4/16。
static uint64_t pack(uint32_t op, uint32_t sa, uint32_t sb, uint32_t dst,
                     uint32_t imm) {
    return ((uint64_t)(op & 0x1Fu) << 30) | ((uint64_t)(sa & 0x1Fu) << 25) |
           ((uint64_t)(sb & 0x1Fu) << 20) | ((uint64_t)(dst & 0xFu) << 16) |
           (uint64_t)(imm & 0xFFFFu);
}

// 单条二元 ALU：r0=[0], r1=[1], r2=op(r0,r1), [2]=r2；4 拍。
static uint32_t run_alu(uint32_t op, float a, float b) {
    Vp &P = vp();
    P.reset();
    P.forget_prog();
    uint32_t in[2] = {f2b(a), f2b(b)};
    P.upload(0u, in, 2u);

    std::vector<uint64_t> prog(16u * 4u, 0ull);
    prog[0 * 16 + 0] = pack(14, 0, 0, 0, 0);  // LD r0 <- spad[0]
    prog[1 * 16 + 0] = pack(14, 0, 0, 1, 1);  // LD r1 <- spad[1]
    prog[2 * 16 + 0] = pack(op, 0, 1, 2, 0);  // r2 = op(r0, r1)
    prog[3 * 16 + 0] = pack(15, 2, 0, 0, 2);  // ST spad[2] <- r2

    P.imem_load(prog.data(), (uint32_t)prog.size(), 0u, 0u);
    P.run_from_host(prog.data(), (uint32_t)prog.size(), 4u);

    uint32_t out = 0;
    P.download(2u, &out, 1u);
    return out;
}

// LACC acc=r0; MAC acc+=r0*r1; ST [2]=acc；5 拍。
static uint32_t run_mac(float a, float b) {
    Vp &P = vp();
    P.reset();
    P.forget_prog();
    uint32_t in[2] = {f2b(a), f2b(b)};
    P.upload(0u, in, 2u);

    std::vector<uint64_t> prog(16u * 5u, 0ull);
    prog[0 * 16 + 0] = pack(14, 0, 0, 0, 0);   // LD r0 <- spad[0]
    prog[1 * 16 + 0] = pack(14, 0, 0, 1, 1);   // LD r1 <- spad[1]
    prog[2 * 16 + 0] = pack(6, 0, 0, 0, 0);    // LACC acc = r0
    prog[3 * 16 + 0] = pack(5, 0, 1, 0, 0);    // MAC acc += r0*r1
    prog[4 * 16 + 0] = pack(15, 22, 0, 0, 2);  // ST spad[2] <- acc

    P.imem_load(prog.data(), (uint32_t)prog.size(), 0u, 0u);
    P.run_from_host(prog.data(), (uint32_t)prog.size(), 5u);

    uint32_t out = 0;
    P.download(2u, &out, 1u);
    return out;
}

int main() {
    const float pairs[][2] = {
        {3.0f, 1.0f},       {3.0f, 2.0f},        {1.0f, 3.0f},
        {2.5f, -7.25f},     {-0.5f, 4.0f},       {1e-30f, 1e30f},
        {123.456f, 0.001f}, {0.0f, 1.0f},        {1e38f, 1e-10f},
        {-3.4e38f, 1e-30f},
    };

    int tests = 0, fails = 0;
    for (auto &p : pairs) {
        float a = p[0], b = p[1];
        struct OpCase { uint32_t op; float exp; const char *name; } cases[] = {
            {2, a + b, "add"}, {3, a - b, "sub"},
            {4, a * b, "mul"}, {16, a / b, "div"},
        };
        for (auto &c : cases) {
            uint32_t got = run_alu(c.op, a, b);
            uint32_t exp = f2b(c.exp);
            tests++;
            if (got != exp) {
                fails++;
                if (fails <= 24)
                    std::printf("FAIL %-3s a=%g b=%g got=%08x exp=%08x\n",
                                c.name, a, b, got, exp);
            }
        }
        uint32_t gmac = run_mac(a, b);
        uint32_t emac = f2b(a + a * b);  // acc 先=LACC r0=a，再 +=a*b
        tests++;
        if (gmac != emac) {
            fails++;
            if (fails <= 24)
                std::printf("FAIL mac a=%g b=%g got=%08x exp=%08x\n", a, b, gmac,
                            emac);
        }
    }

    std::printf("%s: %d tests, %d failures\n", fails ? "FAIL" : "PASS", tests,
                fails);
    return fails ? 1 : 0;
}