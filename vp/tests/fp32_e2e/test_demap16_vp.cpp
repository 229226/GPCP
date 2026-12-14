// B：手写 fp32 微码实现真实 QAM16 max-log demap，在 VP fp32 阵列上跑，
// 与 C double 参考对拍（绕开 cgracc 前端映射限制，直接验证 fp32 CGRA 能做 demap）。
//
// 单 PE 串行微码：r0=yr,r1=yi,r2=inv_s2,r13=3.0,r14=1.0；
// 中间 d0..d3 用 r4,r6,r8,r10；min→r11/r12；差→r3；乘 inv→r15；ST 输出 spad[8..11]。
#include "gpcp_vp.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace gpcp;

static uint32_t f2b(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
static float b2f(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }

// 与 cgra_pkg.sv pack_inst 一致：op5/src5/src5/dst4/imm16。
static uint64_t pack(uint32_t op, uint32_t sa, uint32_t sb, uint32_t dst,
                     uint32_t imm) {
    return ((uint64_t)(op & 0x1Fu) << 30) | ((uint64_t)(sa & 0x1Fu) << 25) |
           ((uint64_t)(sb & 0x1Fu) << 20) | ((uint64_t)(dst & 0xFu) << 16) |
           (uint64_t)(imm & 0xFFFFu);
}

struct Prog {
    std::vector<uint64_t> w;
    int cyc = 0;
    void emit(uint32_t op, uint32_t sa, uint32_t sb, uint32_t dst, uint32_t imm) {
        if (w.size() < (size_t)(cyc + 1) * 16) w.resize((size_t)(cyc + 1) * 16, 0);
        w[cyc * 16 + 0] = pack(op, sa, sb, dst, imm);  // PE0
        cyc++;
    }
};

static const uint32_t ADD = 2, SUB = 3, MUL = 4, MIN = 12, LD = 14, ST = 15;

// 生成 demap16 微码（I 轴写 spad8/9，Q 轴写 spad10/11）。
static Prog build_prog() {
    Prog p;
    p.emit(LD, 0, 0, 0, 0);    // r0 = spad0 (yr)
    p.emit(LD, 0, 0, 1, 1);    // r1 = spad1 (yi)
    p.emit(LD, 0, 0, 2, 2);    // r2 = spad2 (inv_s2)
    p.emit(LD, 0, 0, 13, 3);   // r13 = 3.0
    p.emit(LD, 0, 0, 14, 4);   // r14 = 1.0
    for (int axis = 0; axis < 2; axis++) {
        uint32_t y = axis ? 1 : 0;          // r0 / r1
        uint32_t base = axis ? 10 : 8;      // 输出 spad 基址
        p.emit(ADD, y, 13, 3, 0);           // r3 = y + 3
        p.emit(MUL, 3, 3, 4, 0);            // r4 = d0
        p.emit(ADD, y, 14, 5, 0);           // r5 = y + 1
        p.emit(MUL, 5, 5, 6, 0);            // r6 = d1
        p.emit(SUB, y, 14, 7, 0);           // r7 = y - 1
        p.emit(MUL, 7, 7, 8, 0);            // r8 = d2
        p.emit(SUB, y, 13, 9, 0);           // r9 = y - 3
        p.emit(MUL, 9, 9, 10, 0);           // r10 = d3
        p.emit(MIN, 4, 10, 11, 0);          // r11 = msb0 = min(d0,d3)
        p.emit(MIN, 6, 8, 12, 0);           // r12 = msb1 = min(d1,d2)
        p.emit(SUB, 12, 11, 3, 0);          // r3 = msb1 - msb0
        p.emit(MUL, 3, 2, 15, 0);           // r15 = out_msb
        p.emit(ST, 15, 0, 0, base + 0);     // st out_msb
        p.emit(MIN, 4, 6, 11, 0);           // r11 = lsb0 = min(d0,d1)
        p.emit(MIN, 8, 10, 12, 0);          // r12 = lsb1 = min(d2,d3)
        p.emit(SUB, 12, 11, 3, 0);          // r3 = lsb1 - lsb0
        p.emit(MUL, 3, 2, 15, 0);           // r15 = out_lsb
        p.emit(ST, 15, 0, 0, base + 1);     // st out_lsb
    }
    return p;
}

// 参考：同一算法用 double 计算。
static void ref_demap16(double yr, double yi, double inv, double *o) {
    auto sq = [](double e) { return e * e; };
    double d0 = sq(yr + 3), d1 = sq(yr + 1), d2 = sq(yr - 1), d3 = sq(yr - 3);
    o[0] = (std::min(d1, d2) - std::min(d0, d3)) * inv;
    o[1] = (std::min(d2, d3) - std::min(d0, d1)) * inv;
    double e0 = sq(yi + 3), e1 = sq(yi + 1), e2 = sq(yi - 1), e3 = sq(yi - 3);
    o[2] = (std::min(e1, e2) - std::min(e0, e3)) * inv;
    o[3] = (std::min(e2, e3) - std::min(e0, e1)) * inv;
}

int main() {
    const double cases[][3] = {
        {0.5, -1.5, 2.0},  {2.9, 1.0, 0.5},  {-3.2, 3.1, 4.0},
        {0.0, 0.0, 1.0},   {1.0, 2.0, 0.25}, {-1.0, -2.5, 8.0},
        {3.0, -3.0, 0.125}, {0.7, 2.2, 16.0},
    };

    Prog prog = build_prog();
    int tests = 0, fails = 0;

    for (auto &c : cases) {
        double yr = c[0], yi = c[1], sigma2 = c[2];
        float invf = (float)(1.0 / sigma2);

        Vp &P = vp();
        P.reset();
        P.forget_prog();
        uint32_t in[5] = {f2b((float)yr), f2b((float)yi), f2b(invf),
                          f2b(3.0f), f2b(1.0f)};
        P.upload(0u, in, 5u);
        P.imem_load(prog.w.data(), (uint32_t)prog.w.size(), 0u, 0u);
        P.run_from_host(prog.w.data(), (uint32_t)prog.w.size(), (uint32_t)prog.cyc);
        uint32_t out[4] = {0, 0, 0, 0};
        P.download(8u, out, 4u);

        double exp[4];
        ref_demap16(yr, yi, (double)invf, exp);
        for (int i = 0; i < 4; i++) {
            tests++;
            float got = b2f(out[i]);
            double tol = 1e-4 * (std::fabs(exp[i]) + 1.0);
            if (std::fabs((double)got - exp[i]) > tol) {
                fails++;
                if (fails <= 20)
                    std::printf("FAIL case(%g,%g,%g) i%d got=%.6g exp=%.6g\n",
                                yr, yi, sigma2, i, (double)got, exp[i]);
            }
        }
    }
    std::printf("%s: %d tests, %d failures\n", fails ? "FAIL" : "PASS", tests,
                fails);
    return fails ? 1 : 0;
}