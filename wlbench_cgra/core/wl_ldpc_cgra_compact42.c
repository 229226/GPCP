/* wl_ldpc_cgra_compact42 —— 42 层紧凑单层 ABI 内核（多列并行版，C-LAYER42-KERNEL@2）
 *
 * 由 tmp/gen_compact42.py 生成：在 layer_22 紧凑形态（C-LAYER42-KERNEL@1）基础上，
 * 把硬件循环的 80 列分成 K 组并行处理，trip = 80/K：
 *   for (rr = 0; rr < 80/K; rr++)
 *     同时计算列 r = c*(80/K) + rr, c = 0..K-1（硬件 loop_idx=rr 对地址 +rr）。
 * 分层 min-sum 的列 r 之间没有数据依赖，所以列分组/重排逐位等价（42 层逐位对账、
 * layer0 RTL 80 轮、EVM=0 均不变）。
 *
 * 每列算法与 @1 相同：
 *   PASS1 raw x = post - msg，a_k=|x| 夹 32000，累积符号掩码 sm；
 *   PASS2 用排除自身的链式 min 求其余边归一化幅值 mm=floor(3*out/4)，回写
 *   post=x+e、msg=e。
 * 数据布局与 @1 完全一致（stride=96、MSG_OFF=DEG*96、data_words=DEG*192），
 * 主机 ABI 不变。K 按度数选择（见 K_BY_DEG）：大 DEG 单列节点多，K 太大会被
 * 16 私有寄存器/路由中转区限住。
 */
#include "wl_ldpc_cgra_compact42.h"

#define WL_ZC 80
#define WL_STRIDE 96


/* layer 0: DEG=8, K=4, trip=20 */

void wl_ldpc_layer_0_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 20; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a0_5;
    int32_t a0_6;
    int32_t a0_7;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a1_5;
    int32_t a1_6;
    int32_t a1_7;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a2_5;
    int32_t a2_6;
    int32_t a2_7;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a3_5;
    int32_t a3_6;
    int32_t a3_7;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    { int32_t x = *(p + 0) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 960); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 1056); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 1152); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 480) - *(p + 1248); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_5 = a; sm0 ^= n; }
    { int32_t x = *(p + 576) - *(p + 1344); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_6 = a; sm0 ^= n; }
    { int32_t x = *(p + 672) - *(p + 1440); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_7 = a; sm0 ^= n; }
    { int32_t x = *(p + 20) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 116) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 212) - *(p + 980); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 308) - *(p + 1076); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 404) - *(p + 1172); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 500) - *(p + 1268); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_5 = a; sm1 ^= n; }
    { int32_t x = *(p + 596) - *(p + 1364); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_6 = a; sm1 ^= n; }
    { int32_t x = *(p + 692) - *(p + 1460); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_7 = a; sm1 ^= n; }
    { int32_t x = *(p + 40) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 136) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 232) - *(p + 1000); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 328) - *(p + 1096); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 424) - *(p + 1192); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 520) - *(p + 1288); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_5 = a; sm2 ^= n; }
    { int32_t x = *(p + 616) - *(p + 1384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_6 = a; sm2 ^= n; }
    { int32_t x = *(p + 712) - *(p + 1480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_7 = a; sm2 ^= n; }
    { int32_t x = *(p + 60) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 156) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 252) - *(p + 1020); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 348) - *(p + 1116); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 444) - *(p + 1212); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 540) - *(p + 1308); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_5 = a; sm3 ^= n; }
    { int32_t x = *(p + 636) - *(p + 1404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_6 = a; sm3 ^= n; }
    { int32_t x = *(p + 732) - *(p + 1500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_7 = a; sm3 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 960); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 960) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 1056); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 1056) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 1152); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 1152) = e;
    }
    {
      int32_t x = *(p + 480) - *(p + 1248); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 480) = x + e; *(p + 1248) = e;
    }
    {
      int32_t x = *(p + 576) - *(p + 1344); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 576) = x + e; *(p + 1344) = e;
    }
    {
      int32_t x = *(p + 672) - *(p + 1440); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 672) = x + e; *(p + 1440) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 980); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 980) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 1076); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 1076) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 1172); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 1172) = e;
    }
    {
      int32_t x = *(p + 500) - *(p + 1268); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 500) = x + e; *(p + 1268) = e;
    }
    {
      int32_t x = *(p + 596) - *(p + 1364); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 596) = x + e; *(p + 1364) = e;
    }
    {
      int32_t x = *(p + 692) - *(p + 1460); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 692) = x + e; *(p + 1460) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 1000); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 1000) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 1096); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 1096) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 1192); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 1192) = e;
    }
    {
      int32_t x = *(p + 520) - *(p + 1288); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 520) = x + e; *(p + 1288) = e;
    }
    {
      int32_t x = *(p + 616) - *(p + 1384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 616) = x + e; *(p + 1384) = e;
    }
    {
      int32_t x = *(p + 712) - *(p + 1480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 712) = x + e; *(p + 1480) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 1020); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 1020) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 1116); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 1116) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 1212); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 1212) = e;
    }
    {
      int32_t x = *(p + 540) - *(p + 1308); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 540) = x + e; *(p + 1308) = e;
    }
    {
      int32_t x = *(p + 636) - *(p + 1404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 636) = x + e; *(p + 1404) = e;
    }
    {
      int32_t x = *(p + 732) - *(p + 1500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 732) = x + e; *(p + 1500) = e;
    }
  }
}


/* layer 1: DEG=10, K=1, trip=80 */

void wl_ldpc_layer_1_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 80; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a0_5;
    int32_t a0_6;
    int32_t a0_7;
    int32_t a0_8;
    int32_t a0_9;
    int32_t sm0 = 0;
    { int32_t x = *(p + 0) - *(p + 960); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 1056); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 1152); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 1248); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 1344); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 480) - *(p + 1440); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_5 = a; sm0 ^= n; }
    { int32_t x = *(p + 576) - *(p + 1536); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_6 = a; sm0 ^= n; }
    { int32_t x = *(p + 672) - *(p + 1632); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_7 = a; sm0 ^= n; }
    { int32_t x = *(p + 768) - *(p + 1728); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_8 = a; sm0 ^= n; }
    { int32_t x = *(p + 864) - *(p + 1824); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_9 = a; sm0 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 960); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 960) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 1056); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 1056) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 1152); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 1152) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 1248); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 1248) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 1344); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 1344) = e;
    }
    {
      int32_t x = *(p + 480) - *(p + 1440); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 480) = x + e; *(p + 1440) = e;
    }
    {
      int32_t x = *(p + 576) - *(p + 1536); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 576) = x + e; *(p + 1536) = e;
    }
    {
      int32_t x = *(p + 672) - *(p + 1632); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 672) = x + e; *(p + 1632) = e;
    }
    {
      int32_t x = *(p + 768) - *(p + 1728); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 768) = x + e; *(p + 1728) = e;
    }
    {
      int32_t x = *(p + 864) - *(p + 1824); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 864) = x + e; *(p + 1824) = e;
    }
  }
}


/* layer 2: DEG=8, K=4, trip=20 */

void wl_ldpc_layer_2_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 20; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a0_5;
    int32_t a0_6;
    int32_t a0_7;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a1_5;
    int32_t a1_6;
    int32_t a1_7;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a2_5;
    int32_t a2_6;
    int32_t a2_7;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a3_5;
    int32_t a3_6;
    int32_t a3_7;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    { int32_t x = *(p + 0) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 960); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 1056); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 1152); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 480) - *(p + 1248); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_5 = a; sm0 ^= n; }
    { int32_t x = *(p + 576) - *(p + 1344); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_6 = a; sm0 ^= n; }
    { int32_t x = *(p + 672) - *(p + 1440); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_7 = a; sm0 ^= n; }
    { int32_t x = *(p + 20) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 116) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 212) - *(p + 980); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 308) - *(p + 1076); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 404) - *(p + 1172); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 500) - *(p + 1268); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_5 = a; sm1 ^= n; }
    { int32_t x = *(p + 596) - *(p + 1364); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_6 = a; sm1 ^= n; }
    { int32_t x = *(p + 692) - *(p + 1460); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_7 = a; sm1 ^= n; }
    { int32_t x = *(p + 40) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 136) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 232) - *(p + 1000); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 328) - *(p + 1096); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 424) - *(p + 1192); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 520) - *(p + 1288); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_5 = a; sm2 ^= n; }
    { int32_t x = *(p + 616) - *(p + 1384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_6 = a; sm2 ^= n; }
    { int32_t x = *(p + 712) - *(p + 1480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_7 = a; sm2 ^= n; }
    { int32_t x = *(p + 60) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 156) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 252) - *(p + 1020); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 348) - *(p + 1116); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 444) - *(p + 1212); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 540) - *(p + 1308); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_5 = a; sm3 ^= n; }
    { int32_t x = *(p + 636) - *(p + 1404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_6 = a; sm3 ^= n; }
    { int32_t x = *(p + 732) - *(p + 1500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_7 = a; sm3 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 960); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 960) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 1056); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 1056) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 1152); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 1152) = e;
    }
    {
      int32_t x = *(p + 480) - *(p + 1248); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 480) = x + e; *(p + 1248) = e;
    }
    {
      int32_t x = *(p + 576) - *(p + 1344); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_7 < out ? a0_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 576) = x + e; *(p + 1344) = e;
    }
    {
      int32_t x = *(p + 672) - *(p + 1440); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 672) = x + e; *(p + 1440) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 980); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 980) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 1076); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 1076) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 1172); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 1172) = e;
    }
    {
      int32_t x = *(p + 500) - *(p + 1268); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_6 < out ? a1_6 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 500) = x + e; *(p + 1268) = e;
    }
    {
      int32_t x = *(p + 596) - *(p + 1364); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_7 < out ? a1_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 596) = x + e; *(p + 1364) = e;
    }
    {
      int32_t x = *(p + 692) - *(p + 1460); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      out = a1_6 < out ? a1_6 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 692) = x + e; *(p + 1460) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 1000); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 1000) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 1096); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 1096) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 1192); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 1192) = e;
    }
    {
      int32_t x = *(p + 520) - *(p + 1288); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_6 < out ? a2_6 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 520) = x + e; *(p + 1288) = e;
    }
    {
      int32_t x = *(p + 616) - *(p + 1384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_7 < out ? a2_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 616) = x + e; *(p + 1384) = e;
    }
    {
      int32_t x = *(p + 712) - *(p + 1480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      out = a2_6 < out ? a2_6 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 712) = x + e; *(p + 1480) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 1020); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 1020) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 1116); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 1116) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 1212); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 1212) = e;
    }
    {
      int32_t x = *(p + 540) - *(p + 1308); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_6 < out ? a3_6 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 540) = x + e; *(p + 1308) = e;
    }
    {
      int32_t x = *(p + 636) - *(p + 1404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_7 < out ? a3_7 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 636) = x + e; *(p + 1404) = e;
    }
    {
      int32_t x = *(p + 732) - *(p + 1500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      out = a3_6 < out ? a3_6 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 732) = x + e; *(p + 1500) = e;
    }
  }
}


/* layer 3: DEG=10, K=1, trip=80 */

void wl_ldpc_layer_3_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 80; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a0_5;
    int32_t a0_6;
    int32_t a0_7;
    int32_t a0_8;
    int32_t a0_9;
    int32_t sm0 = 0;
    { int32_t x = *(p + 0) - *(p + 960); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 1056); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 1152); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 1248); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 1344); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 480) - *(p + 1440); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_5 = a; sm0 ^= n; }
    { int32_t x = *(p + 576) - *(p + 1536); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_6 = a; sm0 ^= n; }
    { int32_t x = *(p + 672) - *(p + 1632); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_7 = a; sm0 ^= n; }
    { int32_t x = *(p + 768) - *(p + 1728); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_8 = a; sm0 ^= n; }
    { int32_t x = *(p + 864) - *(p + 1824); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_9 = a; sm0 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 960); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 960) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 1056); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 1056) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 1152); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 1152) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 1248); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 1248) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 1344); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 1344) = e;
    }
    {
      int32_t x = *(p + 480) - *(p + 1440); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 480) = x + e; *(p + 1440) = e;
    }
    {
      int32_t x = *(p + 576) - *(p + 1536); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 576) = x + e; *(p + 1536) = e;
    }
    {
      int32_t x = *(p + 672) - *(p + 1632); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_8 < out ? a0_8 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 672) = x + e; *(p + 1632) = e;
    }
    {
      int32_t x = *(p + 768) - *(p + 1728); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_9 < out ? a0_9 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 768) = x + e; *(p + 1728) = e;
    }
    {
      int32_t x = *(p + 864) - *(p + 1824); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      out = a0_6 < out ? a0_6 : out;
      out = a0_7 < out ? a0_7 : out;
      out = a0_8 < out ? a0_8 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 864) = x + e; *(p + 1824) = e;
    }
  }
}


/* layer 4: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_4_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 5: DEG=6, K=4, trip=20 */

void wl_ldpc_layer_5_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 20; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a0_5;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a1_5;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a2_5;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a3_5;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    { int32_t x = *(p + 0) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 960); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 480) - *(p + 1056); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_5 = a; sm0 ^= n; }
    { int32_t x = *(p + 20) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 116) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 212) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 308) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 404) - *(p + 980); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 500) - *(p + 1076); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_5 = a; sm1 ^= n; }
    { int32_t x = *(p + 40) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 136) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 232) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 328) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 424) - *(p + 1000); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 520) - *(p + 1096); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_5 = a; sm2 ^= n; }
    { int32_t x = *(p + 60) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 156) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 252) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 348) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 444) - *(p + 1020); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 540) - *(p + 1116); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_5 = a; sm3 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 960); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 960) = e;
    }
    {
      int32_t x = *(p + 480) - *(p + 1056); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 480) = x + e; *(p + 1056) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 980); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 980) = e;
    }
    {
      int32_t x = *(p + 500) - *(p + 1076); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 500) = x + e; *(p + 1076) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 1000); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 1000) = e;
    }
    {
      int32_t x = *(p + 520) - *(p + 1096); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 520) = x + e; *(p + 1096) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 1020); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 1020) = e;
    }
    {
      int32_t x = *(p + 540) - *(p + 1116); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 540) = x + e; *(p + 1116) = e;
    }
  }
}


/* layer 6: DEG=6, K=4, trip=20 */

void wl_ldpc_layer_6_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 20; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a0_5;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a1_5;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a2_5;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a3_5;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    { int32_t x = *(p + 0) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 960); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 480) - *(p + 1056); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_5 = a; sm0 ^= n; }
    { int32_t x = *(p + 20) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 116) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 212) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 308) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 404) - *(p + 980); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 500) - *(p + 1076); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_5 = a; sm1 ^= n; }
    { int32_t x = *(p + 40) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 136) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 232) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 328) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 424) - *(p + 1000); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 520) - *(p + 1096); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_5 = a; sm2 ^= n; }
    { int32_t x = *(p + 60) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 156) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 252) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 348) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 444) - *(p + 1020); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 540) - *(p + 1116); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_5 = a; sm3 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 960); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 960) = e;
    }
    {
      int32_t x = *(p + 480) - *(p + 1056); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 480) = x + e; *(p + 1056) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 980); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 980) = e;
    }
    {
      int32_t x = *(p + 500) - *(p + 1076); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 500) = x + e; *(p + 1076) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 1000); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 1000) = e;
    }
    {
      int32_t x = *(p + 520) - *(p + 1096); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 520) = x + e; *(p + 1096) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 1020); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 1020) = e;
    }
    {
      int32_t x = *(p + 540) - *(p + 1116); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 540) = x + e; *(p + 1116) = e;
    }
  }
}


/* layer 7: DEG=6, K=4, trip=20 */

void wl_ldpc_layer_7_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 20; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a0_5;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a1_5;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a2_5;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a3_5;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    { int32_t x = *(p + 0) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 960); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 480) - *(p + 1056); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_5 = a; sm0 ^= n; }
    { int32_t x = *(p + 20) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 116) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 212) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 308) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 404) - *(p + 980); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 500) - *(p + 1076); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_5 = a; sm1 ^= n; }
    { int32_t x = *(p + 40) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 136) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 232) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 328) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 424) - *(p + 1000); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 520) - *(p + 1096); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_5 = a; sm2 ^= n; }
    { int32_t x = *(p + 60) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 156) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 252) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 348) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 444) - *(p + 1020); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 540) - *(p + 1116); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_5 = a; sm3 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 960); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_5 < out ? a0_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 960) = e;
    }
    {
      int32_t x = *(p + 480) - *(p + 1056); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 480) = x + e; *(p + 1056) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 980); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_5 < out ? a1_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 980) = e;
    }
    {
      int32_t x = *(p + 500) - *(p + 1076); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 500) = x + e; *(p + 1076) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 1000); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_5 < out ? a2_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 1000) = e;
    }
    {
      int32_t x = *(p + 520) - *(p + 1096); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 520) = x + e; *(p + 1096) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 1020); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_5 < out ? a3_5 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 1020) = e;
    }
    {
      int32_t x = *(p + 540) - *(p + 1116); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 540) = x + e; *(p + 1116) = e;
    }
  }
}


/* layer 8: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_8_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 9: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_9_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 10: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_10_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 11: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_11_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 12: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_12_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 13: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_13_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 14: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_14_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 15: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_15_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 16: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_16_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 17: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_17_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 18: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_18_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 19: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_19_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 20: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_20_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 21: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_21_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 22: DEG=3, K=8, trip=10 */

void wl_ldpc_layer_22_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 288) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 298) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 308) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 318) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 328) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 338) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 348) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 358) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 550) = e;
    }
  }
}


/* layer 23: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_23_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 24: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_24_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 25: DEG=3, K=8, trip=10 */

void wl_ldpc_layer_25_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 288) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 298) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 308) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 318) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 328) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 338) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 348) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 358) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 550) = e;
    }
  }
}


/* layer 26: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_26_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 27: DEG=3, K=8, trip=10 */

void wl_ldpc_layer_27_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 288) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 298) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 308) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 318) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 328) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 338) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 348) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 358) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 550) = e;
    }
  }
}


/* layer 28: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_28_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 29: DEG=3, K=8, trip=10 */

void wl_ldpc_layer_29_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 288) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 298) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 308) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 318) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 328) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 338) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 348) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 358) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 550) = e;
    }
  }
}


/* layer 30: DEG=5, K=8, trip=10 */

void wl_ldpc_layer_30_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a0_4;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a1_4;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a2_4;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a3_4;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a4_4;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a5_4;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a6_4;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t a7_4;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_4 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_4 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_4 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_4 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_4 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_4 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_4 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    { int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_4 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 768); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_4 < out ? a0_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 768) = e;
    }
    {
      int32_t x = *(p + 384) - *(p + 864); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 384) = x + e; *(p + 864) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 778); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_4 < out ? a1_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 778) = e;
    }
    {
      int32_t x = *(p + 394) - *(p + 874); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 394) = x + e; *(p + 874) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 788); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_4 < out ? a2_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 788) = e;
    }
    {
      int32_t x = *(p + 404) - *(p + 884); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 404) = x + e; *(p + 884) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 798); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_4 < out ? a3_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 798) = e;
    }
    {
      int32_t x = *(p + 414) - *(p + 894); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 414) = x + e; *(p + 894) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 808); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_4 < out ? a4_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 808) = e;
    }
    {
      int32_t x = *(p + 424) - *(p + 904); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 424) = x + e; *(p + 904) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 818); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_4 < out ? a5_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 818) = e;
    }
    {
      int32_t x = *(p + 434) - *(p + 914); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 434) = x + e; *(p + 914) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 828); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_4 < out ? a6_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 828) = e;
    }
    {
      int32_t x = *(p + 444) - *(p + 924); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 444) = x + e; *(p + 924) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 742) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 838); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_4 < out ? a7_4 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 838) = e;
    }
    {
      int32_t x = *(p + 454) - *(p + 934); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 454) = x + e; *(p + 934) = e;
    }
  }
}


/* layer 31: DEG=3, K=8, trip=10 */

void wl_ldpc_layer_31_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 288) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 298) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 308) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 318) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 328) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 338) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 348) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 358) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 550) = e;
    }
  }
}


/* layer 32: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_32_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 33: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_33_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 34: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_34_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 35: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_35_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 36: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_36_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 37: DEG=3, K=8, trip=10 */

void wl_ldpc_layer_37_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 288); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 288) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 298); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 298) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 308); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 308) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 318); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 318) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 328); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 328) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 338); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 338) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 348); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 348) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 358); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 358) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 550) = e;
    }
  }
}


/* layer 38: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_38_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 39: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_39_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 40: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_40_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}


/* layer 41: DEG=4, K=8, trip=10 */

void wl_ldpc_layer_41_compact(int32_t *data)
{
  _Pragma("clang loop unroll(disable)")
  for (int rr = 0; rr < 10; rr++) {
    int32_t *p = data + rr;
    int32_t a0_0;
    int32_t a0_1;
    int32_t a0_2;
    int32_t a0_3;
    int32_t a1_0;
    int32_t a1_1;
    int32_t a1_2;
    int32_t a1_3;
    int32_t a2_0;
    int32_t a2_1;
    int32_t a2_2;
    int32_t a2_3;
    int32_t a3_0;
    int32_t a3_1;
    int32_t a3_2;
    int32_t a3_3;
    int32_t a4_0;
    int32_t a4_1;
    int32_t a4_2;
    int32_t a4_3;
    int32_t a5_0;
    int32_t a5_1;
    int32_t a5_2;
    int32_t a5_3;
    int32_t a6_0;
    int32_t a6_1;
    int32_t a6_2;
    int32_t a6_3;
    int32_t a7_0;
    int32_t a7_1;
    int32_t a7_2;
    int32_t a7_3;
    int32_t sm0 = 0;
    int32_t sm1 = 0;
    int32_t sm2 = 0;
    int32_t sm3 = 0;
    int32_t sm4 = 0;
    int32_t sm5 = 0;
    int32_t sm6 = 0;
    int32_t sm7 = 0;
    { int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_0 = a; sm0 ^= n; }
    { int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_1 = a; sm0 ^= n; }
    { int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_2 = a; sm0 ^= n; }
    { int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a0_3 = a; sm0 ^= n; }
    { int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_0 = a; sm1 ^= n; }
    { int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_1 = a; sm1 ^= n; }
    { int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_2 = a; sm1 ^= n; }
    { int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a1_3 = a; sm1 ^= n; }
    { int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_0 = a; sm2 ^= n; }
    { int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_1 = a; sm2 ^= n; }
    { int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_2 = a; sm2 ^= n; }
    { int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a2_3 = a; sm2 ^= n; }
    { int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_0 = a; sm3 ^= n; }
    { int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_1 = a; sm3 ^= n; }
    { int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_2 = a; sm3 ^= n; }
    { int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a3_3 = a; sm3 ^= n; }
    { int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_0 = a; sm4 ^= n; }
    { int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_1 = a; sm4 ^= n; }
    { int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_2 = a; sm4 ^= n; }
    { int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a4_3 = a; sm4 ^= n; }
    { int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_0 = a; sm5 ^= n; }
    { int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_1 = a; sm5 ^= n; }
    { int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_2 = a; sm5 ^= n; }
    { int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a5_3 = a; sm5 ^= n; }
    { int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_0 = a; sm6 ^= n; }
    { int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_1 = a; sm6 ^= n; }
    { int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_2 = a; sm6 ^= n; }
    { int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a6_3 = a; sm6 ^= n; }
    { int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_0 = a; sm7 ^= n; }
    { int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_1 = a; sm7 ^= n; }
    { int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_2 = a; sm7 ^= n; }
    { int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31; int32_t a = (x + n) ^ n; a = a > 32000 ? 32000 : a; a7_3 = a; sm7 ^= n; }
    {
      int32_t x = *(p + 0) - *(p + 384); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 0) = x + e; *(p + 384) = e;
    }
    {
      int32_t x = *(p + 96) - *(p + 480); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_2 < out ? a0_2 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 96) = x + e; *(p + 480) = e;
    }
    {
      int32_t x = *(p + 192) - *(p + 576); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_3 < out ? a0_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 192) = x + e; *(p + 576) = e;
    }
    {
      int32_t x = *(p + 288) - *(p + 672); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a0_0 < out ? a0_0 : out;
      out = a0_1 < out ? a0_1 : out;
      out = a0_2 < out ? a0_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm0 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 288) = x + e; *(p + 672) = e;
    }
    {
      int32_t x = *(p + 10) - *(p + 394); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 10) = x + e; *(p + 394) = e;
    }
    {
      int32_t x = *(p + 106) - *(p + 490); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_2 < out ? a1_2 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 106) = x + e; *(p + 490) = e;
    }
    {
      int32_t x = *(p + 202) - *(p + 586); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_3 < out ? a1_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 202) = x + e; *(p + 586) = e;
    }
    {
      int32_t x = *(p + 298) - *(p + 682); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a1_0 < out ? a1_0 : out;
      out = a1_1 < out ? a1_1 : out;
      out = a1_2 < out ? a1_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm1 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 298) = x + e; *(p + 682) = e;
    }
    {
      int32_t x = *(p + 20) - *(p + 404); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 20) = x + e; *(p + 404) = e;
    }
    {
      int32_t x = *(p + 116) - *(p + 500); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_2 < out ? a2_2 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 116) = x + e; *(p + 500) = e;
    }
    {
      int32_t x = *(p + 212) - *(p + 596); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_3 < out ? a2_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 212) = x + e; *(p + 596) = e;
    }
    {
      int32_t x = *(p + 308) - *(p + 692); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a2_0 < out ? a2_0 : out;
      out = a2_1 < out ? a2_1 : out;
      out = a2_2 < out ? a2_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm2 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 308) = x + e; *(p + 692) = e;
    }
    {
      int32_t x = *(p + 30) - *(p + 414); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 30) = x + e; *(p + 414) = e;
    }
    {
      int32_t x = *(p + 126) - *(p + 510); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_2 < out ? a3_2 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 126) = x + e; *(p + 510) = e;
    }
    {
      int32_t x = *(p + 222) - *(p + 606); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_3 < out ? a3_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 222) = x + e; *(p + 606) = e;
    }
    {
      int32_t x = *(p + 318) - *(p + 702); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a3_0 < out ? a3_0 : out;
      out = a3_1 < out ? a3_1 : out;
      out = a3_2 < out ? a3_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm3 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 318) = x + e; *(p + 702) = e;
    }
    {
      int32_t x = *(p + 40) - *(p + 424); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 40) = x + e; *(p + 424) = e;
    }
    {
      int32_t x = *(p + 136) - *(p + 520); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_2 < out ? a4_2 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 136) = x + e; *(p + 520) = e;
    }
    {
      int32_t x = *(p + 232) - *(p + 616); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_3 < out ? a4_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 232) = x + e; *(p + 616) = e;
    }
    {
      int32_t x = *(p + 328) - *(p + 712); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a4_0 < out ? a4_0 : out;
      out = a4_1 < out ? a4_1 : out;
      out = a4_2 < out ? a4_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm4 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 328) = x + e; *(p + 712) = e;
    }
    {
      int32_t x = *(p + 50) - *(p + 434); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 50) = x + e; *(p + 434) = e;
    }
    {
      int32_t x = *(p + 146) - *(p + 530); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_2 < out ? a5_2 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 146) = x + e; *(p + 530) = e;
    }
    {
      int32_t x = *(p + 242) - *(p + 626); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_3 < out ? a5_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 242) = x + e; *(p + 626) = e;
    }
    {
      int32_t x = *(p + 338) - *(p + 722); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a5_0 < out ? a5_0 : out;
      out = a5_1 < out ? a5_1 : out;
      out = a5_2 < out ? a5_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm5 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 338) = x + e; *(p + 722) = e;
    }
    {
      int32_t x = *(p + 60) - *(p + 444); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 60) = x + e; *(p + 444) = e;
    }
    {
      int32_t x = *(p + 156) - *(p + 540); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_2 < out ? a6_2 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 156) = x + e; *(p + 540) = e;
    }
    {
      int32_t x = *(p + 252) - *(p + 636); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_3 < out ? a6_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 252) = x + e; *(p + 636) = e;
    }
    {
      int32_t x = *(p + 348) - *(p + 732); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a6_0 < out ? a6_0 : out;
      out = a6_1 < out ? a6_1 : out;
      out = a6_2 < out ? a6_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm6 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 348) = x + e; *(p + 732) = e;
    }
    {
      int32_t x = *(p + 70) - *(p + 454); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 70) = x + e; *(p + 454) = e;
    }
    {
      int32_t x = *(p + 166) - *(p + 550); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_2 < out ? a7_2 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 166) = x + e; *(p + 550) = e;
    }
    {
      int32_t x = *(p + 262) - *(p + 646); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_3 < out ? a7_3 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 262) = x + e; *(p + 646) = e;
    }
    {
      int32_t x = *(p + 358) - *(p + 742); int32_t n = x >> 31;
      int32_t out = 0x7fffffff;
      out = a7_0 < out ? a7_0 : out;
      out = a7_1 < out ? a7_1 : out;
      out = a7_2 < out ? a7_2 : out;
      int32_t mag = out - ((out + 3) >> 2); int32_t mask = sm7 ^ n; int32_t e = (mag ^ mask) - mask;
      *(p + 358) = x + e; *(p + 742) = e;
    }
  }
}

