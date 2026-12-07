"""UE 级 CPU↔CGRA 流水 makespan 估算（阶段 A 模型，非实测）。

输入 T37 顺序账本（cpu_eff / cgra / 其他），把 CPU 拆为 front（非 LDPC 前端）
与 ldpc_host（LDPC 的 CPU 侧 pack/unpack + 回退层 + 初值/硬判/syndrome）。
同 UE 内 ldpc_host 与 CGRA 串行；跨 UE 可重叠；首尾各有 1 个 UE 的 front 气泡。

makespan = max(front_total, cgra_total) + ldpc_host + 2*front_per_ue
"""
import json
import math

# T37 default/seed1 顺序账本（cycles = cpu + cgra；cgra = 阵列 + DMA + 其他）
LEDGERS = {
    1: {"cpu": 267_343_755, "array": 35_959_800, "dma": 36_179_474,
        "cycles": 374_577_147, "n_ue": 8},
    4: {"cpu": 419_490_227, "array": 135_317_220, "dma": 136_029_042,
        "cycles": 822_891_831, "n_ue": 8 * 4},
}
CPU_TOTAL = {1: 404_345_329, 4: 947_148_901}


def makespan(cpu_eff, cgra, ldpc_host_frac, n_ue):
    ldpc_host = cpu_eff * ldpc_host_frac
    front = cpu_eff - ldpc_host
    front_per_ue = front / max(n_ue, 1)
    return max(front, cgra) + ldpc_host + 2.0 * front_per_ue


def main():
    out = {}
    for slots, L in LEDGERS.items():
        cgra = L["array"] + L["dma"] + (L["cycles"] - L["cpu"] - L["array"] - L["dma"])
        rows = []
        for frac in (0.20, 0.25, 0.30, 0.35):
            ms = makespan(L["cpu"], cgra, frac, L["n_ue"])
            rows.append((frac, ms, CPU_TOTAL[slots] / ms))
        out[slots] = {"cgra": cgra, "rows": rows}
    print("slots  cgra(M)   ldpc_host_frac  makespan(M)  speedup")
    for slots, d in out.items():
        for frac, ms, sp in d["rows"]:
            print(f"{slots:>5} {d['cgra']/1e6:8.2f} {frac:>14.2f} {ms/1e6:>12.2f} {sp:>8.3f}")


if __name__ == "__main__":
    main()