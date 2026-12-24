/* GPCP SoC — 位域子系统 E2 基准（1 PRB / 1 slot 规模）
 *
 * 链路（TX 位域 → QAM → RX LLR 域）：
 *   [0] CRC24A（776 bit info）
 *   [1] LDPC encode（BG2 Zc=80，800→4160 bit）
 *   [2] 速率匹配（简化：取前 4000 bit，真实 select 在 P3 补）
 *   [3] 加扰（4000 bit，32-bit 打包核）
 *   [4] QAM 映射（QPSK，4000 bit → 2000 符号）
 *   [5] 解调（QPSK max-log LLR，2000 符号 → 4000 LLR）
 *   [6] LLR 解扰（4000 LLR）
 *
 * 结果区（RESULT_BASE = 0x81E00000，32-bit words）：
 *   [0..6] 各阶段 rdcycle
 *   [7]    合计
 *   [8]    cgracc_stub_err
 *   [9]    0x600D
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_phy.h"
#include "wl_bitops.h"
#include "wl_ldpc.h"
#ifndef WL_CPU_ONLY
#include "cgracc_target.h"
#include "gpcp_cgra.h"
#endif

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u
#define EXIT_MAGIC  0x600Du

#define N_INFO   776
#define N_K      800
#define N_CW     4160
#define N_TX     4000
#define N_SYM    2000

#ifndef WL_CPU_ONLY
extern uint32_t cgracc_stub_err;
#endif

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    size_t i;
    for (i = 0; i < n; i++) d[i] = (unsigned char)c;
    return d;
}

static uint32_t rdcycle_(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static uint8_t s_info[N_INFO];
static uint8_t s_info_crc[N_K];
static uint8_t s_cw[N_CW];
static uint8_t s_bits[N_TX];
static uint8_t s_mask[N_TX];
static int16_t s_llr[N_TX];
static wl_ph_c s_sym[N_SYM];

int main(void)
{
    uint32_t *res = (uint32_t *)RESULT_BASE;
    uint32_t t0, t1, crc;
    int i;

    /* 固定伪随机 info（不用 libc） */
    for (i = 0; i < N_INFO; i++)
        s_info[i] = (uint8_t)(((i * 37 + 11) >> 2) & 1u);
    for (i = 0; i < N_TX; i++)
        s_mask[i] = (uint8_t)(((i * 13 + 7) >> 1) & 1u);

    /* [0] CRC24A：776 bit → 24 bit 校验，拼成 800 bit info */
    t0 = rdcycle_();
    crc = ph_crc24(s_info, N_INFO);
    for (i = 0; i < N_INFO; i++) s_info_crc[i] = s_info[i];
    for (i = 0; i < 24; i++)
        s_info_crc[N_INFO + i] = (uint8_t)((crc >> (23 - i)) & 1u);
    t1 = rdcycle_(); res[0] = t1 - t0;

    /* [1] LDPC encode（BG2 Zc=80） */
    t0 = rdcycle_();
    wl_ldpc_encode(WL_LDPC_Z_HOST, s_info_crc, s_cw);
    t1 = rdcycle_(); res[1] = t1 - t0;

    /* [2] 速率匹配（简化：前 4000 bit） */
    t0 = rdcycle_();
    for (i = 0; i < N_TX; i++) s_bits[i] = s_cw[i];
    t1 = rdcycle_(); res[2] = t1 - t0;

    /* [3] 加扰（TX 同款：bits 异或 + 保存 mask，供 RX 解扰复用） */
    t0 = rdcycle_();
    (void)wl_scr_bits_mask_blk(s_bits, s_mask, N_TX, wl_scr_c_init(0x4601u, 0u, 1u));
    t1 = rdcycle_(); res[3] = t1 - t0;

    /* [4] QAM 映射（QPSK） */
    t0 = rdcycle_();
    wl_phy_map(s_bits, N_TX, 2, s_sym);
    t1 = rdcycle_(); res[4] = t1 - t0;

    /* [5] 解调（QPSK max-log LLR） */
    t0 = rdcycle_();
    wl_phy_demap(s_sym, N_SYM, 2, 0.1, s_llr);
    t1 = rdcycle_(); res[5] = t1 - t0;

    /* [6] LLR 解扰（RX 同款：复用 TX 保存的 mask，不再重算 Gold） */
    t0 = rdcycle_();
    (void)wl_scr_llr_mask_blk(s_llr, s_mask, N_TX);
    t1 = rdcycle_(); res[6] = t1 - t0;

    res[7] = res[0] + res[1] + res[2] + res[3] + res[4] + res[5] + res[6];
#ifndef WL_CPU_ONLY
    res[8] = cgracc_stub_err;
#else
    res[8] = 0;
#endif
    res[9] = EXIT_MAGIC;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
