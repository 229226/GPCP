/* offload_leaf_stub —— offload-aware 标定叶核桩（T11 / T25 修正）
 *
 * 只有**真正被 CGRA 下沉**的 LDPC 译码叶核需要空桩：默认混合构建
 * （selected_kernels.json）只下沉 42 个 wl_ldpc_layer_*_compact 层核，
 * 故编译期跳过 wl_ldpc_cgra.c 等实现文件后，由本文件提供
 * wl_ldpc_decode_cgra 的空实现，使标定的动态指令里不含这部分（执行计数为 0）。
 *
 * T25：FFT / MMSE / demap / map / CRC 的块核在默认配置下**并未下沉**，仍由 CPU
 * 真实执行；此前本文件把它们也桩成空实现（配合文件级排除），导致这些 CPU 工作量
 * 被静默漏计 —— 与当年"FFT 运行没进性能计数器"同型。现只保留 LDPC 桩，
 * 其余块核一律使用核心仓的真实实现并计入 CPU。
 *
 * FFT_SINK>=1（opt-in 下沉）时，末段叶核的实际实现仍在 wl_fft_blk.c 内按宏切换，
 * 无需空桩（此时叶核不再被调用，执行计数自然为 0）。
 *
 * 桩仅用于标定，不参与功能产物；默认 host 宏路径不受影响。
 */
#include <stdint.h>

/* ---- LDPC decode 叶核（wl_ldpc_cgra.c / compact42，编译期跳过）---- */
int wl_ldpc_decode_cgra(const int32_t *llr, int max_iter, uint8_t *cw)
{
    (void)llr; (void)cw;
    return max_iter;
}