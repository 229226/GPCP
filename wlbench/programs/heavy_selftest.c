/* wl_heavy 自检入口：把 wl_heavy_selftest 的位掩码翻译成可读结果。 */
#include "wl_emitf.h"

#include "wl_heavy.h"

int main(void)
{
    int err;

    wl_emitf("wl_heavy selftest\n");
    err = wl_heavy_selftest();
    wl_emitf("[%s] 宽 FFT 对拍（radix-2/3/5）\n", (err & 1) ? "FAIL" : " OK ");
    wl_emitf("[%s] 3GPP BG2 LDPC 编解码对拍\n", (err & 2) ? "FAIL" : " OK ");
    wl_emitf("[%s] MMSE MIMO 无噪/高 SNR 恢复\n", (err & 4) ? "FAIL" : " OK ");
    wl_emitf("[%s] 非法配置错误码\n", (err & 8) ? "FAIL" : " OK ");
    wl_emitf("%s\n", err ? "SELFTEST FAIL" : "SELFTEST PASS");
    return err ? 1 : 0;
}
