/* GPCP SoC — LTE PDSCH 整链 + tiled CGRA Turbo 译码（P4.2c）。
 *
 * 复用 stages/lte_stages.inc 的定点 LTE PDSCH 全阶段（PROTO_CPU_ONLY：
 * FFT4096/CRS LS/均衡/QPSK LLR/解扰/解速率匹配/Turbo/CRC24A），
 * 通过 LTE_TURBO_CGRA_SISO 将 Turbo 的 8 状态前向/后向递推注入
 * tiled CGRA（wl_tslice_turbo_fwd/bwd）。
 *
 * 激励：proto/compile.py --scenario lte_pdsch 生成的 stimulus.bin
 *       加载在 0x80400000 与 0x80600000。
 * 结果区（0x80070000，32-bit words）：
 *   [0] crc_ok  [1] tb_ok  [2] cycles  [3] cgracc_stub_err  [4] 0x600D
 *   [5..7] rx_info[0..103] 打包  [9..11] tb_bits[0..79] 打包
 *   [16..31] WL_LTE_STAGE_PROF 阶段拍数（仅 prof 构建）
 *   [64..129] 66 个 CGRA 性能计数器（perf.h 索引 0..64；64=agu_busy；tb --nwords 65）
 */
#include <stdint.h>
#include "gpcp_cgra.h"
#include "soc_io.h"
#include "perf.h"

#define PROTO_CPU_ONLY 1
#define LTE_TURBO_CGRA_SISO 1
#define LTE_FFT_CGRA 1
#include "lte_stages.inc"

extern uint32_t cgracc_stub_err;
#define EXIT_MAGIC 0x600Du

/* P4.33：prof 构建（WL_LTE_STAGE_PROF）下窗口 65-counter 差分选择：
 *   0=decode（默认）1=ofdm_modulate 2=ofdm_demodulate → RESULT_BASE[64..129] */
#ifndef WL_LTE_WIN_PROF
#define WL_LTE_WIN_PROF 0
#endif

static uint32_t rdcycles(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x) : : "memory");
    return x;
}

#ifdef WL_LTE_STAGE_PROF
static uint32_t lte_prof[16];
#endif

int main(void)
{
    uint32_t t0, t1;

    /* 清 CGRA 性能计数器：统计只覆盖本次整链（放在 t0 之前，不进入 cycles） */
    perf_clear();
    t0 = rdcycles();

#ifdef WL_LTE_STAGE_PROF
    {
        uint32_t a;
        uint32_t pre[CGRA_PERF_N_TILED];
#define LTS(i, call) do { a = rdcycles(); call; lte_prof[(i)] = rdcycles() - a; } while (0)
#define LWPRE() do { for (int wi = 0; wi < CGRA_PERF_N_TILED; wi++) pre[wi] = perf_read((uint32_t)wi); } while (0)
#define LWDIF() do { for (int wi = 0; wi < CGRA_PERF_N_TILED; wi++) RESULT_BASE[64 + wi] = perf_read((uint32_t)wi) - pre[wi]; } while (0)
        LTS(0, lte_setup((const uint32_t *)PARAM_BASE));
        LTS(1, lte_received());
        LTS(2, lte_transport_block());
        LTS(3, lte_encode());
        LTS(4, lte_modulate());
        LTS(5, lte_dmrs());
        LTS(6, lte_map_to_grid());
#if WL_LTE_WIN_PROF == 1
        LWPRE();
#endif
        LTS(7, lte_ofdm_modulate());
#if WL_LTE_WIN_PROF == 1
        LWDIF();
#endif
        LTS(8, lte_channel());
#if WL_LTE_WIN_PROF == 2
        LWPRE();
#endif
        LTS(9, lte_ofdm_demodulate());
#if WL_LTE_WIN_PROF == 2
        LWDIF();
#endif
        LTS(10, lte_estimate());
        LTS(11, lte_equalise());
        LTS(12, lte_demap());
#if WL_LTE_WIN_PROF == 0
        LWPRE();
#endif
        LTS(13, lte_decode());
#if WL_LTE_WIN_PROF == 0
        LWDIF();
#endif
#undef LTS
#undef LWPRE
#undef LWDIF
    }
    t1 = rdcycles();
#else
    lte_setup((const uint32_t *)PARAM_BASE);
    lte_received();
    lte_transport_block();
    lte_encode();
    lte_modulate();
    lte_dmrs();
    lte_map_to_grid();
    lte_ofdm_modulate();
    lte_channel();
    lte_ofdm_demodulate();
    lte_estimate();
    lte_equalise();
    lte_demap();
    lte_decode();
    t1 = rdcycles();
#endif

    /* P4.10 防回归：0x80070000 结果区在 .bss 内（静态数组布局随编译变化，
     * 本轮 normal 构建中 tb_bits 恰好落在 0x80070000；写 RESULT_BASE[0..11]
     * 会反过来覆盖 tb_bits）。先把 rx_info/tb_bits 复制到栈上再写结果区。 */
    uint8_t rx_copy[K_INFO], tb_copy[A_TB];
    for (int i = 0; i < K_INFO; i++)
        rx_copy[i] = rx_info[i];
    for (int i = 0; i < A_TB; i++)
        tb_copy[i] = tb_bits[i];
    RESULT_BASE[0] = lte_crc_ok;
    RESULT_BASE[1] = lte_tb_ok;
    RESULT_BASE[2] = t1 - t0;
    RESULT_BASE[3] = cgracc_stub_err;
    RESULT_BASE[4] = EXIT_MAGIC;
    /* 诊断：rx_info[0..103] 与 tb_bits[0..79] 按 bit 打包（与 golden.json 对拍） */
    for (int i = 5; i <= 11; i++) RESULT_BASE[i] = 0;
    for (int i = 0; i < K_INFO; i++)
        RESULT_BASE[5 + (i >> 5)] |= (uint32_t)(rx_copy[i] & 1u) << (i & 31u);
    for (int i = 0; i < A_TB; i++)
        RESULT_BASE[9 + (i >> 5)] |= (uint32_t)(tb_copy[i] & 1u) << (i & 31u);
#ifdef WL_LTE_STAGE_PROF
    /* 结果区 [16..31] 与 .bss(yim) 重叠：阶段计时先存 lte_prof，最后再搬出。 */
    for (int i = 0; i < 16; i++) RESULT_BASE[16 + i] = lte_prof[i];
#endif
#ifdef WL_TURBO_PROF
    {   /* 临时探针（C12c）：Turbo 细分 g_tprof[0..15] → RESULT_BASE[16..31] */
        extern uint32_t g_tprof[16];
        for (int i = 0; i < 16; i++) RESULT_BASE[16 + i] = g_tprof[i];
    }
#endif
#ifndef WL_LTE_STAGE_PROF
    /* 66 个 CGRA 性能计数器（perf.h 索引 0..64，64=agu_busy）→ 结果区 [64..129] */
    for (int i = 0; i < CGRA_PERF_N_TILED; i++)
        RESULT_BASE[64 + i] = perf_read((uint32_t)i);
    RESULT_BASE[64 + 0] = perf_read(PERF_CYCLES);  /* 分母最后采样 */
#else
    /* prof 构建：RESULT_BASE[64..129] = 选定窗口 65-counter 差分（见 LTS 块） */
#endif
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
