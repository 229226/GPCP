/* wl_fft_desc_bm —— FFT 描述符 0x0700 寄存器/FSM 骨架测试（P2.R1b）
 *
 * 只测寄存器读写与 FSM 最小路径（END），不依赖任何 CGRA 内核：
 *   1) SRC/DST/NSYM/OUT/UOP 读写回环；
 *   2) uop=END 的 start -> done；
 *   3) uop=FFT8（R1c 才实现）-> error=1, err_code=3。
 *
 * 结果区 12 字（32-bit）@0x81E00000：
 *   [0] MAGIC 0x46464431 ("FFD1")  [1] schema=1
 *   [2] src_ok  [3] dst_ok  [4] nsym_ok  [5] out_ok  [6] uop_ok
 *   [7] end_done  [8] cycle_cnt  [9] end_error
 *   [10] op1_error | (err_code << 16)   [11] 0x600D
 */
#include <stdint.h>

#define CGRA_BASE   0x50000000u
#define REG32(a)    (*(volatile uint32_t *)(CGRA_BASE + (a)))
#define REG64(a)    (*(volatile uint64_t *)(CGRA_BASE + (a)))

#define FFT_CTRL    0x0700u
#define FFT_STATUS  0x0704u
#define FFT_SRC     0x0708u
#define FFT_DST     0x070Cu
#define FFT_NSYM    0x0710u
#define FFT_OUT     0x0714u
#define FFT_ERR     0x0718u
#define FFT_CYCLE   0x071Cu
#define FFT_UOP0    0x0800u

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u

static uint32_t ffd_wait(void)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < 100000; i++) {
        v = REG32(FFT_STATUS);
        if (v & 2u) break;   /* done */
    }
    return v;
}

int main(void)
{
    uint32_t *out = (uint32_t *)RESULT_BASE;
    uint32_t st;
    int i;

    for (i = 0; i < 12; i++) out[i] = 0;
    out[0] = 0x46464431u;  /* "FFD1" */
    out[1] = 1u;

    /* 1. 寄存器读写 */
    REG32(FFT_SRC) = 0x12345678u;
    out[2] = (REG32(FFT_SRC) == 0x12345678u) ? 1u : 0u;
    REG32(FFT_DST) = 0x9ABCDEF0u;
    out[3] = (REG32(FFT_DST) == 0x9ABCDEF0u) ? 1u : 0u;
    REG64(FFT_NSYM) = ((uint64_t)0x0040u << 32) | 8u;
    out[4] = (REG32(FFT_NSYM) == ((0x0040u << 16) | 8u)) ? 1u : 0u;
    REG32(FFT_OUT) = (1u << 16) | 0x40u;   /* uop_cnt=1, out_stride=0x40 */
    out[5] = ((REG32(FFT_OUT) & 0x00FF0000u) == (1u << 16)) ? 1u : 0u;
    REG64(FFT_UOP0) = 0ull;                /* END */
    out[6] = (REG32(FFT_UOP0) == 0u) ? 1u : 0u;

    /* 2. END 序列 */
    REG64(FFT_CTRL) = 1ull;                /* start（64-bit 写避免折叠） */
    st = ffd_wait();
    out[7] = (st & 2u) ? 1u : 0u;
    out[8] = REG32(FFT_CYCLE);
    out[9] = (st & 4u) ? 1u : 0u;

    /* 3. 未实现的 op -> error/errcode */
    REG64(FFT_UOP0) = 1ull;                /* FFT8（R1c 才实现） */
    REG64(FFT_CTRL) = 1ull;
    st = ffd_wait();
    out[10] = ((st & 4u) ? 1u : 0u) | ((REG32(FFT_ERR) & 0xFFFFu) << 16);
    out[11] = 0x600Du;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = 0x600Du;
    return 0;
}
