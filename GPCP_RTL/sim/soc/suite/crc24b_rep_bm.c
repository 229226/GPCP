/* crc24b_rep bench：链式三次调用（第 k+1 次的输入 = 第 k 次的输出）。
 *
 * 首调用输入 0x00000002，与 errata-cgra-run-boundary.md §2 的最小复现同输入；
 * 三次调用走同一条产品桩路径，第 2/3 次命中 imem_owner 缓存（不重装 IMEM）。
 * 三个结果字全部上报，check_suite.py 用独立 Python LFSR 实现逐字对拍。
 *
 * 哨兵写（类覆盖的关键）：每次调用前往 spad[59]/[60] 写 2。这两个字内核
 * 完全不用（IN=[0]，常量=[1..58]，scratch=[64..180]，均不触及），但它们的
 * MMIO 地址在缺陷版本里会同时命中 IMEM 主机写窗口：
 *   0xA000 + w*4 的 IMEM 落点 = 行 (0x8000 + w*4)>>7 = 256 + (w>>5)、
 *   lane ((0x8000 + w*4)>>3) & 0xF = (w/2)&0xF
 *   → w=59: 行 257 / lane 13；w=60: 行 257 / lane 14
 * 即第 2/3 次调用（不重装 IMEM）时 pe13/pe14 在 cycle 257 的 ST/LD 被输入
 * 数据 {2,2} 覆盖 → 计算错。修复后这两条写只落 spad，无任何副作用。
 * 桩自己的输入上传（spad[0]，lane 0）同样在污染 IMEM，但本 schedule 的
 * row 256 / lane 0 恰好不关键——单靠它抓不到，必须用哨兵写补上确定性触发。
 */
#include "suite_common.h"

extern void crc24b_rep(const unsigned int *in, unsigned int *out);

#define CRC_REP_CGRA_BASE   0x50000000u
#define CRC_REP_SPAD_WIN    0x0000A000u   /* spad 主机窗口（字地址 = word*4） */
#define CRC_REP_SENT0       59u           /* → IMEM row 257 / lane 13 (pe13 ST) */
#define CRC_REP_SENT1       60u           /* → IMEM row 257 / lane 14 (pe14 LD) */
#define CRC_REP_SENT_VALUE  2u

static inline void crc_rep_write_sentinels(void)
{
    volatile uint32_t *w59 = (volatile uint32_t *)
        (CRC_REP_CGRA_BASE + CRC_REP_SPAD_WIN + CRC_REP_SENT0 * 4u);
    volatile uint32_t *w60 = (volatile uint32_t *)
        (CRC_REP_CGRA_BASE + CRC_REP_SPAD_WIN + CRC_REP_SENT1 * 4u);
    *w59 = CRC_REP_SENT_VALUE;
    *w60 = CRC_REP_SENT_VALUE;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
}

int main(void)
{
    /* 期望值与 check_suite.py 的独立实现一致（禁抄 DUT 同款实现）：
     *   o1 = crc24b_lfsr(0, 0x00000002) = 0x00840121
     *   o2 = crc24b_lfsr(0, o1)         = 0x00804833
     *   o3 = crc24b_lfsr(0, o2)         = 0x00a88038
     */
    static const int expected[3] = {0x00840121, 0x00804833, 0x00a88038};
    int actual[3] = {-1, -1, -1};
    unsigned int x = 0x00000002u;
    unsigned int o = 0u;
    int k;

    for (k = 0; k < 3; k++) {
        crc_rep_write_sentinels();
        crc24b_rep(&x, &o);
        actual[k] = (int)o;
        x = o;                  /* 链式：下一次的输入 = 这一次的输出 */
    }

    suite_report(3, actual, expected);
    return 0;
}
