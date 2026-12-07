#!/usr/bin/env python3
"""T12：L1 层内子块双缓冲的 overlap 天花板原型（只测时间，不改默认路径）。

两套模型：
  A. VP 实测（libgpcp_vp.so 既有异步原语）—— 现有 HAL 能表达的调度：
     launch = 逐块 up + 非阻塞 run；join = array_wait + dma_wait + 逐块 down。
     VP 只有单 array_done_ 队尾，因此 join 必然收全层 -> 层内细分只增固定开销。
  B. 理想块级双缓冲（离散事件，每块独立完成信号）—— 真实 L1 拆分若做到
     每块尽快 join 的 makespan 上限；仍保留每段 dma_fixed=32 与每次 DMA
     发起 36 拍 CPU 配置的代价（与 VP 默认时间参数一致）。

时间参数（vp/include/gpcp_vp.h 默认，任务口径 CONFIG_MK=imem32768 只改容量）：
  axilite_write=4.0 -> 每次 dma_begin 前 36 拍 CPU 配置
  dma_fixed=32.0、dma_per_word=0.70、run_fixed=32.0、array_per_slot=1.0

实测口径（当前 S4 三开关账本，见 task 背景）：
  array_busy 135,267,960 / 115,374 runs = 1172.9 拍/层
  DMA busy   140,477,486 / 115,374 runs = 1217.6 拍/层
  现状 overlap 37,274,204 / 115,374 = 323.1 拍/层
  端到端基线 947,148,901 拍；S4 cycles 783,085,839（1.21x）

用法：在 WSL 内
  python3 vp/tests/l1_subblock_overlap_bench.py [libgpcp_vp.so]
"""
import ctypes
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_LIB = os.path.join(HERE, "..", "build", "l1-proto", "libgpcp_vp.so")
LIB = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else DEFAULT_LIB)

lib = ctypes.CDLL(LIB)
u32, u64 = ctypes.c_uint32, ctypes.c_uint64

lib.gpcp_vp_reset.restype = None
lib.gpcp_vp_cycles.restype = u64
lib.gpcp_vp_overlap_saved.restype = u64
lib.gpcp_vp_errors.restype = u32
lib.gpcp_vp_perf.argtypes = [u32]
lib.gpcp_vp_perf.restype = u32
lib.gpcp_vp_dma_begin_write.argtypes = [u32, ctypes.POINTER(u32), u32]
lib.gpcp_vp_dma_begin_write.restype = None
lib.gpcp_vp_dma_begin_read.argtypes = [u32, ctypes.POINTER(u32), u32]
lib.gpcp_vp_dma_begin_read.restype = None
lib.gpcp_vp_dma_wait.restype = None
lib.gpcp_vp_array_begin.argtypes = [u32, u32, u32, u32]
lib.gpcp_vp_array_begin.restype = None
lib.gpcp_vp_array_wait.restype = None

P_ARRAY_BUSY, P_DMA_BUSY = 1, 14
BUF = (u32 * 4096)()

# ---- 当前 S4 三开关实测账本（外推用） ----
RUNS = 115374
ARRAY_BUSY_TOT = 135267960
DMA_BUSY_TOT = 140477486
OVERLAP_TOT = 37274204
S4_CYCLES = 783085839
E2E_BASE = 947148901
ARRAY_AVG = ARRAY_BUSY_TOT / RUNS        # 1172.9
DMA_AVG = DMA_BUSY_TOT / RUNS            # 1217.6
OVERLAP_AVG = OVERLAP_TOT / RUNS         # 323.1

# 平均层：deg=5 -> 动态 up/down 各 160*deg=800 words；const=10 只并入 up 块0。
AVG = dict(deg=5, array=ARRAY_AVG, const=10)
# 重层敏感性：deg8/deg10 的 array 物理拍按 deg 近似放大（假设，见报告）。
HEAVY = [("layer0(deg8)", 8, 1400.0, 10), ("layer1(deg10)", 10, 1700.0, 10)]
CASES = [("avg(deg5)", 5, ARRAY_AVG, 10)] + HEAVY


def split_int(total, n):
    q, r = divmod(int(total), n)
    return [q + (1 if i < r else 0) for i in range(n)]


def layer_words(deg, const_words, n):
    """返回 (每块 up words, 每块 down words)。const 只并入 up 块 0。"""
    up = split_int(160 * deg, n)
    up[0] += const_words
    return up, split_int(160 * deg, n)


# ---------------------------------------------------------------------------
# 模型 A：VP 实测（现有原语可表达的调度）
# ---------------------------------------------------------------------------
def _reset():
    lib.gpcp_vp_reset()


def _up(words, spad=0):
    lib.gpcp_vp_dma_begin_write(spad, BUF, max(1, int(words)))


def _down(words, spad=0):
    lib.gpcp_vp_dma_begin_read(spad, BUF, max(1, int(words)))


def _run(cycles, page):
    lib.gpcp_vp_array_begin(0, max(1, int(cycles)), 0, page & 1)


def _launch(up, comp, page):
    for uw, c in zip(up, comp):
        _up(uw)
        _run(c, page)


def _join(down):
    lib.gpcp_vp_array_wait()
    lib.gpcp_vp_dma_wait()
    for dw in down:
        _down(dw)


def vp_s4_style(deg, array_cycles, const_words, n, pairs):
    """A/B 双页、同构于当前 mixed_pair 的 A launch/B launch/A join/B join。"""
    _reset()
    up, down = layer_words(deg, const_words, n)
    comp = split_int(array_cycles, n)
    for _ in range(pairs):
        _launch(up, comp, 0)
        _launch(up, comp, 1)
        _join(down)
        _join(down)
    lib.gpcp_vp_dma_wait()
    return dict(cycles=lib.gpcp_vp_cycles(),
                overlap=lib.gpcp_vp_overlap_saved(),
                array_busy=lib.gpcp_vp_perf(P_ARRAY_BUSY),
                dma_busy=lib.gpcp_vp_perf(P_DMA_BUSY),
                errors=lib.gpcp_vp_errors())


# ---------------------------------------------------------------------------
# 模型 B：理想块级双缓冲（每块独立完成；双缓冲 k-2 复用；fixed/CPU 代价照付）
# ---------------------------------------------------------------------------
def ideal_pair_makespan(deg, array_cycles, const_words, n):
    """一个层对（A 层 + B 层）的 makespan（拍）。两路共享 DMA/阵列/CPU 单通道。
    依赖：compute(k) 需 up(k)；down(k) 需 compute(k)；up(k) 需 down(k-2)（双缓冲）。
    每块 = post/msg 两个 2D 视图，各发一次 DMA（两次 fixed+CPU 配置）。"""
    vw = split_int(80 * deg, n)              # 每块每视图 words
    comp = split_int(array_cycles, n)
    busy_c = [32.0 + c for c in comp]
    busy_vu = [32.0 + 0.7 * w for w in vw]   # 每视图 up
    busy_vd = [32.0 + 0.7 * w for w in vw]   # 每视图 down

    dma = arr = cpu = 0.0

    def issue_dma(dep, busy):
        nonlocal dma, cpu
        start = max(dma, cpu, dep)
        cpu = start + 36.0          # 每次 DMA 描述符配置（9*axilite_write）
        dma = start + busy
        return dma

    def layer_up(ln, k, dep):
        """整块上传：两个视图各一次 DMA；const 并入视图0 的块0。"""
        dep0 = dep
        if k == 0:
            dep0 = max(dep0, 0.0)
        d = issue_dma(dep0, busy_vu[k])
        extra = const_words * 0.7 if k == 0 else 0.0
        d = issue_dma(dep, busy_vu[k] + extra)
        return d

    def layer_dn(ln, k, dep):
        d = issue_dma(dep, busy_vd[k])
        d = issue_dma(dep, busy_vd[k])
        return d

    lanes = 2
    up_end = [[0.0] * n for _ in range(lanes)]
    co_end = [[0.0] * n for _ in range(lanes)]
    dn_end = [[0.0] * n for _ in range(lanes)]

    for ln in range(lanes):
        up_end[ln][0] = layer_up(ln, 0, 0.0)
    for ln in range(lanes):
        s = max(arr, up_end[ln][0])
        arr = s + busy_c[0]
        co_end[ln][0] = arr

    for k in range(1, n):
        for ln in range(lanes):
            dep = dn_end[ln][k - 2] if k >= 2 else 0.0
            up_end[ln][k] = layer_up(ln, k, dep)
        for ln in range(lanes):
            s = max(arr, up_end[ln][k])
            arr = s + busy_c[k]
            co_end[ln][k] = arr
        for ln in range(lanes):
            dn_end[ln][k - 1] = layer_dn(ln, k - 1, co_end[ln][k - 1])

    for ln in range(lanes):
        dn_end[ln][n - 1] = layer_dn(ln, n - 1, co_end[ln][n - 1])

    return max(dma, arr, cpu)


def ideal_table(deg, array_cycles, const_words, ns):
    base = None
    rows = []
    for n in ns:
        ms = ideal_pair_makespan(deg, array_cycles, const_words, n)
        per = ms / 2.0
        if base is None:
            base = per
        # 每层相对 N=1 的节省；外推全量（runs 层）
        saving_per_layer = base - per
        saving_tot = saving_per_layer * RUNS
        rows.append(dict(n=n, per=per, delta=saving_per_layer,
                         delta_tot=saving_tot,
                         new_cycles=S4_CYCLES - saving_tot,
                         speedup=E2E_BASE / max(1.0, S4_CYCLES - saving_tot)))
    return rows


if __name__ == "__main__":
    print("lib:", LIB)
    pairs = 2000
    print("\n== A. VP 实测：N=1 复现 S4 同构调度（overlap/层对照实测 %.1f）==" % OVERLAP_AVG)
    for name, deg, acyc, cw in CASES:
        r = vp_s4_style(deg, acyc, cw, 1, pairs)
        print("  %-14s cycles/层=%8.1f overlap/层=%7.1f array/层=%7.1f dma/层=%7.1f err=%d"
              % (name, r["cycles"] / (2 * pairs), r["overlap"] / (2 * pairs),
                 r["array_busy"] / (2 * pairs), r["dma_busy"] / (2 * pairs),
                 r["errors"]))

    print("\n== A. VP 实测：层内 N 段（现有原语：join 收全层）==")
    ns = (1, 2, 4, 8, 16, 32)
    for name, deg, acyc, cw in CASES:
        print("-- %s array=%.0f --" % (name, acyc))
        base = None
        for n in ns:
            r = vp_s4_style(deg, acyc, cw, n, pairs)
            per = r["cycles"] / (2 * pairs)
            if base is None:
                base = per
            print("   N=%-2d cycles/层=%8.1f (%+8.1f)  overlap/层=%7.1f dma/层=%7.1f"
                  % (n, per, per - base, r["overlap"] / (2 * pairs),
                     r["dma_busy"] / (2 * pairs)))

    print("\n== B. 理想块级双缓冲（每块独立完成；含 fixed+CPU 配置代价）==")
    for name, deg, acyc, cw in CASES:
        print("-- %s --" % name)
        for row in ideal_table(deg, acyc, cw, (1, 2, 3, 4, 6, 8, 12, 16)):
            print("   N=%-2d makespan/层=%8.1f  省/层=%7.1f  外推省=%.1fM  "
                  "新cycles=%.1fM  端到端≈%.3fx"
                  % (row["n"], row["per"], row["delta"], row["delta_tot"] / 1e6,
                     row["new_cycles"] / 1e6, row["speedup"]))

    geo = min(ARRAY_BUSY_TOT - OVERLAP_TOT, DMA_BUSY_TOT - OVERLAP_TOT)
    print("\n== 几何上限（把剩余暴露 DMA 全部藏进阵列空闲）==")
    print("  剩余可藏上限 = min(array剩余空闲 %.1fM, DMA暴露 %.1fM) = %.1fM"
          % ((ARRAY_BUSY_TOT - OVERLAP_TOT) / 1e6,
             (DMA_BUSY_TOT - OVERLAP_TOT) / 1e6, geo / 1e6))
    print("  对应 S4 cycles %.1fM -> %.1fM，端到端 %.3fx（相对现 1.21x）"
          % (S4_CYCLES / 1e6, (S4_CYCLES - geo) / 1e6,
             E2E_BASE / (S4_CYCLES - geo)))