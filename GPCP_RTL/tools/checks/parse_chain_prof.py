#!/usr/bin/env python3
"""解析 tiled 整链 profile dump（wlbench_cgra_bm -DWL_PROFILE=1）。

dump 为 64-bit word 序列（--nwords 256）。bench 在 32-bit 偏移 384 起写：
  pr[0] wl_state_init（含 12MB .bss 清零）
  pr[1] wl_run_to_end（MAC 调度 + PHY 全链）
  pr[2] wl_result_pack
  pr[3..14] g_wl_prof[0..11]（wl_phy.c PROF_MARK 分段，单位 cycle）
  pr[15..22] g_wl_prof_tx[0..7]  pr[23..26] g_wl_prof_enc[0..3]
  pr[27..34] g_wl_prof_fx[0..7]（64 点定点 FFT 子阶段）
  pr[44..51] g_wl_prof_rx5[0..7]（P3.0/P3.1 [5] 均衡+解调细分）
  pr[52..59] g_wl_prof_rx6[0..7]（P3.2 [6] 解扰/解速率匹配/CB 细分）
  pr[60..63] g_wl_prof_p1[0..3]（P3.3 [1] 信道构建 + h_fft 细分）
  pr[64..67] g_wl_prof_p2[0..3]（P3.5 [2]/[9] FFT8 串链细分）
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump  # noqa: E402

LABELS = {
    0: "TX 载荷/CRC/LDPC编码/速率匹配/加扰",
    1: "信道构建 + h_fft",
    2: "每符号 TX IFFT+CP+信道卷积",
    3: "每符号 RX 噪声 + 写 grid",
    4: "DMRS LS/CE/平滑/噪声估计",
    5: "均衡 + 解调(LLR)",
    6: "解扰/解速率匹配片段",
    7: "LDPC 译码 + 逐CB CRC",
    8: "每符号 QAM 映射/资源置换",
    9: "每符号 RX FFT",
    10: "CRC 校验 + 统计收尾",
    11: "FFT 段间 D$ 全失效（[2]/[9] 的子集）",
}


def main() -> int:
    ap = argparse.ArgumentParser(description="tiled 整链分段 profile 解析")
    ap.add_argument("dump")
    ap.add_argument("--json", default="")
    args = ap.parse_args()

    st = parse_dump(args.dump)
    words = st.get("words", [])
    if len(words) < 236:
        print("[FAIL] dump 64-bit words=%d 不够（需要 >=236）" % len(words))
        return 2
    base = 384 // 2
    init, run, pack = words[base], words[base + 1], words[base + 2]
    prof = [words[base + 3 + i] for i in range(12)]
    tx = [words[base + 15 + i] for i in range(8)]
    enc = [words[base + 23 + i] for i in range(4)]
    fx = [words[base + 27 + i] for i in range(8)]
    mac = [words[base + 35 + i] for i in range(9)]
    rx5 = [words[base + 44 + i] for i in range(8)] if len(words) >= base + 52 else [0] * 8
    rx6 = [words[base + 52 + i] for i in range(8)] if len(words) >= base + 60 else [0] * 8
    p1 = [words[base + 60 + i] for i in range(4)] if len(words) >= base + 64 else [0] * 4
    p2 = [words[base + 64 + i] for i in range(4)] if len(words) >= base + 68 else [0] * 4
    total = init + run + pack
    phy_sum = sum(prof[:11])

    print("tiled 整链 profile（1 PRB/slot, simplified, slots=1）")
    print(f"  cycles(total sim) = {st.get('cycles', '?')}")
    print(f"  三段: init={init}  run_to_end={run}  pack={pack}  total={total}")
    print(f"  占整链: init={init / total * 100:.2f}%  "
          f"run={run / total * 100:.2f}%  pack={pack / total * 100:.2f}%")
    print("  wl_phy 分段（PROF_MARK 11 段，sum=%d，占 run %.2f%%）:"
          % (phy_sum, phy_sum / run * 100 if run else 0.0))
    for i in range(11):
        pct_run = prof[i] / run * 100 if run else 0.0
        pct_tot = prof[i] / total * 100 if total else 0.0
        print(f"    [{i:2d}] {LABELS[i]:<28} {prof[i]:>9d}  "
              f"run {pct_run:5.2f}%  total {pct_tot:5.2f}%")
    untracked = run - phy_sum if run >= phy_sum else 0
    print(f"    未入 11 段（MARK 之外 / 段间）       {untracked:>9d}  "
          f"run {untracked / run * 100 if run else 0:5.2f}%")
    print(f"    其中 FFT D$ 全失效（[2]+[9] 内）     {prof[11]:>9d}  "
          f"run {prof[11] / run * 100 if run else 0:5.2f}%  "
          f"calls={tx[7]}")
    tx_labels = ["info 生成+CRC24A", "CB 循环总计", "TX 加扰(Gold)",
                 "CB info+CRC24B", "LDPC 编码", "速率匹配 select", "p->enc 拷贝"]
    print("  bucket0 细分（TX 载荷/编码/匹配/加扰）:")
    for i, lab in enumerate(tx_labels):
        pct_run = tx[i] / run * 100 if run else 0.0
        print(f"    t[{i}] {lab:<18} {tx[i]:>9d}  run {pct_run:5.2f}%")
    mac_labels = ["信道推进（仿真）", "到达/业务生成（仿真）", "wants+wifi_tick",
                  "broadcast", "schedule_dl（含 PHY TX/RX）", "schedule_ul",
                  "prach", "lte_tick"]
    print("  MAC/控制层分账（slot_step，单位 cycle）:")
    for i, lab in enumerate(mac_labels):
        print(f"    m[{i}] {lab:<22} {mac[i]:>9d}  run {mac[i] / run * 100 if run else 0:5.2f}%")
    print(f"    m[8] （未归）{'':<16} {mac[8]:>9d}")
    print(f"  ldpc_encode 内部：calls={enc[0]} pack={enc[1]} core+rows={enc[2]} unpack={enc[3]}")
    fx_labels = ["maxabs+输入转置", "stage1 run 总计", "中间旋转+BFP",
                 "stage2 run 总计", "输出缩放", "  └ gather burst",
                 "  └ 阵列 kernel", "  └ scatter burst+sync"]
    p1_labels = ["ph_ch_build（信道冲激响应）", "h_fft 补零填充",
                 "64 点 double FFT", "h_true 拷贝 + hpow/nstd"]
    print("  [1] 信道构建 + h_fft 细分（p1[0..3]）:")
    for i, lab in enumerate(p1_labels):
        print(f"    c[{i}] {lab:<24} {p1[i]:>9d}  run {p1[i] / run * 100 if run else 0:5.2f}%")
    p2_labels = ["FFT8 链 gather(2×8 lane)", "FFT8 链 descriptor/array", "FFT8 链 scatter+sync"]
    print("  [2]/[9] FFT8 硬件串链细分（p2[0..2]）:")
    for i, lab in enumerate(p2_labels):
        print(f"    h[{i}] {lab:<26} {p2[i]:>9d}  run {p2[i] / run * 100 if run else 0:5.2f}%")
    print("  64 点定点 FFT 子阶段（core2，TX+RX 合计）:")
    for i, lab in enumerate(fx_labels):
        print(f"    f[{i}] {lab:<20} {fx[i]:>9d}  run {fx[i] / run * 100 if run else 0:5.2f}%")
    rx5_labels = ["EQ(ZF)+打包+EVM", "demap（CGRA/CPU）", "硬判+EVM（CPU 路径）", "sigma2+invp 预计算",
                  "  └ 解包+硬判（CGRA 合并）", "  └ AGU 建立+同步",
                  "    └ EVM（e0 内）", "    └ 打包 s_dm_in（e0 内）"]
    print("  [5] 均衡+解调细分（P3.1，累计=分段内计时，不含循环零头）:")
    for i, lab in enumerate(rx5_labels):
        if i >= len(rx5):
            break
        print(f"    e[{i}] {lab:<20} {rx5[i]:>9d}  run {rx5[i] / run * 100 if run else 0:5.2f}%")
    rx6_labels = ["LLR 解扰(位打包)", "（清零已并入 s[2]）",
                  "RM 合并+清零（单遍）", "LDPC 译码", "CRC24B 校验",
                  "  └ ph_cb_rx 总", "  └ AGU/flags 清除", "info 回写（8-bit 打包）"]
    print("  [6] 解扰+解速率匹配+CB 细分（P3.2，累计=分段内计时）:")
    for i, lab in enumerate(rx6_labels):
        if i >= len(rx6):
            break
        print(f"    s[{i}] {lab:<28} {rx6[i]:>9d}  run {rx6[i] / run * 100 if run else 0:5.2f}%")
    if args.json:
        Path(args.json).write_text(json.dumps({
            "cycles": st.get("cycles"),
            "init": init, "run": run, "pack": pack, "total": total,
            "phy_prof": prof, "tx_prof": tx, "rx5_prof": rx5, "rx6_prof": rx6, "p1_prof": p1, "p2_prof": p2,
        }, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
