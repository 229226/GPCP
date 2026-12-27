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
 */
#include <stdint.h>
#include "gpcp_cgra.h"
#include "soc_io.h"

#define PROTO_CPU_ONLY 1
#define LTE_TURBO_CGRA_SISO 1
#define LTE_FFT_CGRA 1
#include "lte_stages.inc"

extern uint32_t cgracc_stub_err;
#define EXIT_MAGIC 0x600Du

static uint32_t rdcycles(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

int main(void)
{
    uint32_t t0 = rdcycles(), t1;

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

    RESULT_BASE[0] = lte_crc_ok;
    RESULT_BASE[1] = lte_tb_ok;
    RESULT_BASE[2] = t1 - t0;
    RESULT_BASE[3] = cgracc_stub_err;
    RESULT_BASE[4] = EXIT_MAGIC;
    /* 诊断：rx_info[0..103] 与 tb_bits[0..79] 按 bit 打包（与 golden.json 对拍） */
    for (int i = 5; i <= 11; i++) RESULT_BASE[i] = 0;
    for (int i = 0; i < K_INFO; i++)
        RESULT_BASE[5 + (i >> 5)] |= (uint32_t)(rx_info[i] & 1u) << (i & 31u);
    for (int i = 0; i < A_TB; i++)
        RESULT_BASE[9 + (i >> 5)] |= (uint32_t)(tb_bits[i] & 1u) << (i & 31u);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
