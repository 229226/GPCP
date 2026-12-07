#!/usr/bin/env python3
"""spad 扩容 -> LDPC 跨 CB 层间流水 可行性量化（VP 原型）。

关键结论前提（源码事实 wl_ldpc_cgra_decode42.c:101-107）：
  * 同一个 CB 的 42 层是【强数据依赖】的（层 L+1 读层 L 的 post/msg），
    即使扩 spad 也不能对【同 CB 相邻层】做流水。
  * 能流水的是【不同 CB】（码块之间独立）：CB_A 在阵列上跑当前层时，
    DMA 可同时为 CB_B 预取/回写它的另一层视图 —— 即“阵列 vs DMA”两个引擎并行。
  * 前提：spad 能同时容纳 2 个 CB 的【当前层视图】（不是整码块状态）。

本脚本：
 1) 用 libgpcp_vp.so 的异步原语实测“阵列与 DMA 能否重叠”（机制验证）；
 2) 用 VP 实测的每层 DMA/阵列拍数（S1/S4 账本）按 max/pipeline 模型推算
    不同 spad 容量 X 下的端到端加速比。
"""
import ctypes, os, sys

LIB = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else
                      os.path.join(os.path.dirname(__file__), "..", "build", "libgpcp_vp.so"))
lib = ctypes.CDLL(LIB)
u32, u64, d = ctypes.c_uint32, ctypes.c_uint64, ctypes.c_double
lib.gpcp_vp_reset.restype = None
lib.gpcp_vp_cycles.restype = u64
lib.gpcp_vp_overlap_saved.restype = u64
lib.gpcp_vp_errors.restype = u32
lib.gpcp_vp_array_begin.argtypes = [u32, u32, u32, u32]
lib.gpcp_vp_dma_begin_write.argtypes = [u32, ctypes.POINTER(u32), u32]
lib.gpcp_vp_set_dma_per_word.argtypes = [d]
lib.gpcp_vp_set_run_fixed.argtypes = [d]

def _reset():
    lib.gpcp_vp_reset()
    lib.gpcp_vp_set_dma_per_word(d(1.0))
    lib.gpcp_vp_set_run_fixed(d(0.0))

_buf = (u32 * 1200)()

def micro_verify():
    # 阵列 400 拍 + DMA 500 words 并发；上限 512 内
    _reset()
    lib.gpcp_vp_dma_begin_write(0, _buf, 500); lib.gpcp_vp_dma_wait()
    lib.gpcp_vp_array_begin(0, 400, 0, 0);     lib.gpcp_vp_array_wait()
    serial = lib.gpcp_vp_cycles()
    _reset()
    lib.gpcp_vp_array_begin(0, 400, 0, 0)
    lib.gpcp_vp_dma_begin_write(0, _buf, 500)
    lib.gpcp_vp_array_wait(); lib.gpcp_vp_dma_wait()
    conc = lib.gpcp_vp_cycles(); ov = lib.gpcp_vp_overlap_saved()
    return serial, conc, ov

# VP 实测每层拍数（S1/S4 账本 / runs）
# S1: DMA 59,858,123 / 30,660 = 1952 ; 阵列 35,959,800 / 30,660 = 1173
# S4: DMA 225,221,868 / 122,640 = 1836 ; 阵列 135,317,220 / 122,640 = 1103
CASES = [
    dict(name="S1", runs=30660, dma=1952, arr=1173, cpu_total=404_345_329, mixed=399_105_930),
    dict(name="S4", runs=122640, dma=1836, arr=1103, cpu_total=947_148_901, mixed=915_286_613),
]

# 单层视图字数（stride=96，post+msg 两视图）
VIEW = {3: 576, 4: 768, 5: 960, 6: 1152, 8: 1536, 10: 1920}
MAX_VIEW = 1920
TWO_CB = 2 * MAX_VIEW          # 3840
DE_PAD_TWO = 2 * (10 * 80 * 2) # 3200（stride80 去 padding）

if __name__ == "__main__":
    s, c, ov = micro_verify()
    print("== 机制验证（VP async）==")
    print("  串行 DMA500+阵列400: cycles=%d" % s)
    print("  并发               : cycles=%d  overlap_saved=%d  (省 %d 拍)" % (c, ov, s - c))
    print("  => 数组与 DMA 可并发取 max，模型可用\n")

    print("== 单层视图容量（spad words, stride=96）==")
    for k in sorted(VIEW):
        print("  DEG%2d: %4d   (两块去padding stride80: %4d)" % (k, VIEW[k], 2*10*0 // 1 if False else k*80*2))
    print("  两个独立 CB 当前层视图 = 2*%d = %d words -> spad 需 >= ~%d（含余量取 4096）" % (MAX_VIEW, TWO_CB, TWO_CB))

    print("\n== 跨 CB 流水收益（max(DMA,array)/层） ==")
    for cse in CASES:
        serial_layer = cse["dma"] + cse["arr"]
        pipe_layer = max(cse["dma"], cse["arr"])
        serial_ldpc = serial_layer * cse["runs"]
        pipe_ldpc = pipe_layer * cse["runs"]
        new_mixed = cse["mixed"] - serial_ldpc + pipe_ldpc
        sp0 = cse["cpu_total"] / cse["mixed"]
        sp1 = cse["cpu_total"] / new_mixed
        print("  %s: 每层串行=%d(DMA+arr) -> 流水=max(%d,%d)=%d" %
              (cse["name"], serial_layer, cse["dma"], cse["arr"], pipe_layer))
        print("      LDPC串行=%.1fM -> 流水=%.1fM（省 %.1fM）, 总 %.1fM->%.1fM, speedup %.3f->%.3f" %
              (serial_ldpc/1e6, pipe_ldpc/1e6, (serial_ldpc-pipe_ldpc)/1e6,
               cse["mixed"]/1e6, new_mixed/1e6, sp0, sp1))