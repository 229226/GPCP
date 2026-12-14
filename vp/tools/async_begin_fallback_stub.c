/* async_begin 回退桩 —— 供「基线 vs 下沉」门禁构建纯 C 基线使用。
 *
 * wlbench_cgra 的 wl_ldpc_layer_<L>_compact_host（非 REF 构建）逻辑：
 *   if (async_begin(data,0)==0) { async_end(...); }   // → CGRA sink 执行
 *   else { wl_ldpc_layer_<L>_compact(data); }          // → 同步 C 叶核执行
 * 因此把 async_begin 桩返回非 0（1），即触发回退到同步 C 叶核 = 纯 C 基线；
 * async_end 桩返回 0（纯基线下不会被真正调用，仅为满足链接）。
 * 层数 0..41（LDPC compact42）。 */
#include <stdint.h>

#define AB(L) \
    int wl_ldpc_layer_##L##_compact_async_begin(int32_t *data, int page) { \
        (void)data; (void)page; return 1;   /* 非0 → 回退同步 C 叶核 */ \
    }
#define AE(L) \
    int wl_ldpc_layer_##L##_compact_async_end(int32_t *data, int page) { \
        (void)data; (void)page; return 0; \
    }

AB(0)  AB(1)  AB(2)  AB(3)  AB(4)  AB(5)  AB(6)  AB(7)  AB(8)  AB(9)
AB(10) AB(11) AB(12) AB(13) AB(14) AB(15) AB(16) AB(17) AB(18) AB(19)
AB(20) AB(21) AB(22) AB(23) AB(24) AB(25) AB(26) AB(27) AB(28) AB(29)
AB(30) AB(31) AB(32) AB(33) AB(34) AB(35) AB(36) AB(37) AB(38) AB(39)
AB(40) AB(41)

AE(0)  AE(1)  AE(2)  AE(3)  AE(4)  AE(5)  AE(6)  AE(7)  AE(8)  AE(9)
AE(10) AE(11) AE(12) AE(13) AE(14) AE(15) AE(16) AE(17) AE(18) AE(19)
AE(20) AE(21) AE(22) AE(23) AE(24) AE(25) AE(26) AE(27) AE(28) AE(29)
AE(30) AE(31) AE(32) AE(33) AE(34) AE(35) AE(36) AE(37) AE(38) AE(39)
AE(40) AE(41)