#!/usr/bin/env python3
"""路径 B：跨 CB 双视图交错 —— 双资源时序微基准（无 staging）。

事实依据：
  * 同一 CB 42 层强依赖（层 L+1 读层 L），不可流水；
  * 不同 CB 独立，可交错：CB_A 在阵列 run 时，DMA 为 CB_B 搬视图；
  * 路径 B 用 view 偏移（+2048，bit11）让同一份微码指向 A/B 两视图区，
    view 只改地址不改时长（已在 VP 探针 spad[0]/[2048]/[3000] 独立 验证），
    因此无需双份微码、无 IMEM 翻倍、无 staging —— 时序只取决于 d/a。
  * 每层操作 U(d) -> R(a) -> N(d)，1 个 DMA 引擎（U/N）、1 个阵列（R）。
本脚本对 CB 独立链做 2 机器 list-scheduling，实跑 makespan，对照串行。
d/a 取自 VP 实测每层量：S1 d≈976,a≈1173；S4 d≈918,a≈1103。
"""
import heapq

L = 42
U, R, N = 0, 1, 2  # op type; U/N -> DMA, R -> ARR

def makespan(ncb, d, a):
    """2-machine list schedule over ncb independent chains of L*(U,R,N)."""
    ptr = [0] * ncb
    cb_done = [0] * ncb
    dma_free = arr_free = 0
    remaining = ncb * L * 3
    # 小规模用简单贪心（每次选最早可完成者）；ncb 适中即可稳态
    while remaining:
        best = None
        for cb in range(ncb):
            p = ptr[cb]
            if p >= L * 3:
                continue
            t = p % 3
            machine_arr = (t == R)
            dur = a if machine_arr else d
            free = arr_free if machine_arr else dma_free
            start = cb_done[cb] if cb_done[cb] > free else free
            finish = start + dur
            if best is None or finish < best[0]:
                best = (finish, cb, start, dur, machine_arr)
        finish, cb, start, dur, machine_arr = best
        ptr[cb] += 1
        cb_done[cb] = finish
        if machine_arr:
            arr_free = finish
        else:
            dma_free = finish
        remaining -= 1
    return max(dma_free, arr_free)

def serial(ncb, d, a):
    return ncb * L * (2 * d + a)

if __name__ == "__main__":
    NCB = 120  # 代表性窗口（稳态）
    cases = [("S1", 976, 1173, 399_105_930, 404_345_329, 30660),
             ("S4", 918, 1103, 915_286_613, 947_148_901, 122640)]
    for name, d, a, mixed, cpu, _runs in cases:
        ms = makespan(NCB, d, a)
        ser = serial(NCB, d, a)
        per_layer_pipe = ms / (NCB * L)
        per_layer_ser = 2 * d + a
        print("%s: 每层串行=%d  交错=%.1f  (理论下界 max(2d,a)=%d)  LDPC 内部加速=%.3fx" %
              (name, per_layer_ser, per_layer_pipe, max(2 * d, a), per_layer_ser / per_layer_pipe))
        # 端到端：把 LDPC 串行(DMA+array)换成交错后占比
        serial_ldpc = per_layer_ser / (per_layer_ser)  # ratio below
        # 用实测每层量对齐总账：
        tot_serial_layer = 2 * d + a
        tot_pipe_layer = per_layer_pipe
        ldpc_serial = (d + a) * 0 + (tot_serial_layer)  # placeholder
        # 直接用每层串行/交错替换 LDPC 段（S1/S4 的 DMA+array 实测和）
        ldpc_parts = {"S1": 95_817_923, "S4": 360_539_088}[name]
        shrink = ldpc_parts * (tot_pipe_layer / tot_serial_layer)
        new_mixed = mixed - ldpc_parts + shrink
        print("    LDPC(串行 DMA+array)=%.1fM -> 交错=%.1fM, 总 %.1fM->%.1fM, speedup %.3f->%.3f" %
              (ldpc_parts/1e6, shrink/1e6, mixed/1e6, new_mixed/1e6, cpu/mixed, cpu/new_mixed))