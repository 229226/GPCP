/* wl_tslice.c —— tiled 切片核（C-TSLICE@1）：16 个 tile 各跑同一份程序、
 * 各处理自己那份 128 字数据切片。
 *
 * 编译/发射约定（见 cgracc sched/list_sched.py、targets/gpcp_4x4_tiled/emitter.py、
 * hostgen.py 的 _is_tslice）：
 *   - 函数名以 wl_tslice_ 开头；
 *   - 调度器把整段程序排在 PE0（单 PE 顺序），tiled 发射器把 PE0 这一列广播
 *     到 16 个 tile 的 IMEM 列；
 *   - 主机侧按 `src + t*span` 把 16*span 字的数组切片上传到 tile t 的偏移 0，
 *     运行后同样按切片下载回来（in-place，void，单 int32_t* 参数）。
 *
 * 约束：单段程序必须 ≤512 行（每 tile IMEM 512 行），所以按 tile 元素数把
 * 工作切成小块（32 元素/片 → 512 元素/调用）。
 */
#include <stdint.h>

/* 16 元素/片的解扰（与 wl_scr_llr_mask_blk 逐位一致）：
 *   data[0..15]   = LLR（int16 符号扩展成 int32）
 *   data[16]      = 16 位掩码（bit i = 元素 i 的掩码）
 *   data[17]      = 补齐到 18 字：切片按 18 字对齐，上传/下载的源地址
 *                   （s*18 字 = 72 字节）才能 8 字节对齐走 DMA
 * 掩码置位处取反；-32768 钳到 32767（与主机 int16 语义一致：
 * -v 在 int16 值域内唯一可能溢出 32767 的只有 v=-32768）。
 * 16 元素/片 → 16 tile × 16 = 256 元素/调用；单 PE 串行约 263 行，
 * 在每 tile IMEM 512 行以内（32 元素/片会到 804 行装不下）。 */
void wl_tslice_scrllr16(int32_t *data)
{
    int i;
    for (i = 0; i < 16; i++) {
        int32_t v = data[i];
        int32_t nv = -v;
        if (nv > 32767)
            nv = 32767;
        if ((data[16] >> i) & 1)
            v = nv;
        data[i] = v;
    }
    data[17] = 0;
}
