#!/usr/bin/env python3
# gen_viterbi_kernel.py —— 生成 wl_viterbi_blk.c（2x32 状态、in/out 分离、表烤成 ±l0/±l1）
# 用法: python3 gen_viterbi_kernel.py [out_file]
import os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
_a = sys.argv[1:]
out_path = _a[0] if _a else os.path.join(ROOT, "wlbench_cgra", "core", "wl_viterbi_blk.c")
def parity(v):
    return bin(v).count('1') & 1

# 表：O0[st][b]/O1[st][b]，reg=(b<<6)|st，p0=reg&0x5B，p1=reg&0x79
O0 = [[0]*2 for _ in range(64)]
O1 = [[0]*2 for _ in range(64)]
for st in range(64):
    for b in range(2):
        reg = (b << 6) | st
        O0[st][b] = parity(reg & 0x5B)
        O1[st][b] = parity(reg & 0x79)

def sgn(bit):
    return '-' if bit else '+'

def blk(s):
    p0 = ((s & 31) << 1); p1 = p0 | 1
    b = (s >> 5) & 1
    m0 = f"in[{p0}] {sgn(O0[p0][b])} l0 {sgn(O1[p0][b])} l1"
    m1 = f"in[{p1}] {sgn(O0[p1][b])} l0 {sgn(O1[p1][b])} l1"
    sh = s if s < 32 else s - 32
    return (
        f'    {{ const int32_t m0 = {m0};\n'
        f'      const int32_t m1 = {m1};\n'
        f'      const int32_t dd = m1 - m0; const uint32_t u = (uint32_t)dd;\n'
        f'      const int32_t neg = (int32_t)(u >> 31);\n'
        f'      const int32_t nz  = (int32_t)((u | (0u - u)) >> 31);\n'
        f'      const int32_t bit = nz & (neg ^ 1);\n'
        f'      out[{s}] = m0 + (dd & (-bit));\n'
        f'      acc |= (uint32_t)(bit & 1) << {sh}; }}\n'
    )

hdr = r'''/* wl_viterbi_blk.c —— Viterbi 单步 ACS 下沉形态（2×32 状态，in/out 分离）
 * 由 tmp/gen_vblk_io.py 生成，勿手改。
 *
 * trellis 表是固定常量，已烤成 ±l0/±l1，内核无表加载。
 * in : [0..63]pm [64]l0 [65]l1
 * out: [0..63]npm [64]declo [65]dechi
 */
#include <stdint.h>

void viterbi_acs0_blk(const int32_t *in, int32_t *out);
void viterbi_acs1_blk(const int32_t *in, int32_t *out);

'''

out = [hdr]
for k in range(2):
    lo = k * 32; hi = lo + 32
    dec = 64 if k == 0 else 65
    out.append(f'void viterbi_acs{k}_blk(const int32_t *in, int32_t *out)\n{{\n')
    out.append('    const int32_t l0 = in[64];\n    const int32_t l1 = in[65];\n')
    out.append('    uint32_t acc = 0;\n')
    for s in range(lo, hi):
        out.append(blk(s))
    out.append(f'    out[{dec}] = (int32_t)acc;\n}}\n\n')

out.append(r'''uint64_t wl_viterbi_step_host(int32_t *pm, int32_t l0, int32_t l1,
                              int32_t *inbuf, int32_t *outbuf)
{
    int i;
    for (i = 0; i < 64; i++) inbuf[i] = pm[i];
    inbuf[64] = l0;
    inbuf[65] = l1;
    for (i = 0; i < 66; i++) outbuf[i] = 0;

    viterbi_acs0_blk(inbuf, outbuf);
    viterbi_acs1_blk(inbuf, outbuf);

    for (i = 0; i < 64; i++) pm[i] = outbuf[i];
    return ((uint64_t)(uint32_t)outbuf[65] << 32) | (uint32_t)outbuf[64];
}
''')
open(out_path, "w", newline="\n").write("".join(out))
print("generated in/out separated, baked tables")
