/* G3：纯 CGRA BFP（ISA v2 通用指令版），拆成 max/apply 两个 tslice 核：
 *   bfp16_max:   data[0..15] -> mb=max|v| 写 data[16]
 *   bfp16_apply: 从 data[16] 读 sh（13-bitlen(mb)）并整块移位写回 0..15
 * 只用 ABS/MAX/CLZ/SHLV/SHRV/AND/OR，不含任何专用 BFP 硬件。 */
#include <stdint.h>

void wl_tslice_bfp16_max(int32_t *data)
{
    int i;
    int32_t mb = 0;
    for (i = 0; i < 16; i++) {
        int32_t v = data[i];
        int32_t a = v < 0 ? -v : v;
        if (a > mb) mb = a;
    }
    data[16] = 32 - __builtin_clz((uint32_t)mb | 1u);
}

void wl_tslice_bfp16_apply(int32_t *data)
{
    int i;
    int32_t bl = data[16];
    int32_t sh = bl > 0 ? 13 - bl : 0;
    if (sh >= 0) {
        for (i = 0; i < 16; i++) data[i] = (int32_t)((uint32_t)data[i] << (uint32_t)sh);
    } else {
        int k = -sh;
        for (i = 0; i < 16; i++)
            data[i] = (data[i] + (1 << (k - 1))) >> k;
    }
}
