/* G3 跨算子探针：FIR8 运行期增益版（可编程输出缩放，AGC/增益档）。
 * 与 wl_tslice_fir8 相同的 8 抽头 Q12 FIR（data[0..14]=x、data[16..23]=h），
 * 区别是输出右移量 sh 由 data[24] 运行期给出（SHRV），而不是固定 12。
 * 专门用于验证 ISA v2 变量移位在 DSP/FIR 算子上的跨算子可用性。 */
#include <stdint.h>

void wl_tslice_fir8_var(int32_t *data)
{
    int i;
    int32_t sh = data[24] & 15;   /* 0..15，硬件取 b[4:0] */

    for (i = 0; i < 8; i++) {
        int32_t acc = 0;
        acc += data[i + 0] * data[16];
        acc += data[i + 1] * data[17];
        acc += data[i + 2] * data[18];
        acc += data[i + 3] * data[19];
        acc += data[i + 4] * data[20];
        acc += data[i + 5] * data[21];
        acc += data[i + 6] * data[22];
        acc += data[i + 7] * data[23];
        data[i] = acc >> sh;
    }
}
