#!/usr/bin/env python3
"""整链硬件利用率：perf.h 的 64 个 CGRA 计数器 -> 进度面板第 3 段口径。

被 check_wlbench_lte_pdsch_cgra.py / check_wifi_11be.py 调用（结果字 [64..127]）。
口径与 tools/cgra_utilization.py 一致：
  U_time   = array_busy / perf_cycles
  U_slot   = (inst_issued - inst_nop) / inst_issued
  U_pe_run = sum(pe_active[0..15]) / (16 * array_busy)
  U_pe_all = sum(pe_active[0..15]) / (16 * perf_cycles)
  MAC 利用率 = sum(pe_mac[0..15]) / (16 * array_busy)
互斥账本：array_busy + state_dma + state_cpu ≈ perf_cycles。
总线带宽：cgra_top_tiled 的 AXI 数据位宽 64-bit（m_axi_wdata[63:0]）→
  单向峰值 8 B/拍；dma_beats 在每次 rvalid&rready 或 wvalid&wready 加 1
  （每 beat 8 B），实测带宽 = dma_beats * 8 / perf_cycles，
  带宽使用率 = 实测 / 峰值 = dma_beats / perf_cycles。
AGU：P4.28 起 tiled 提供 agu_busy（索引 64，读 0x0200）= AGU 引擎忙拍数
总线事务（P4.72）：索引 65（读 0x0204）= AXI 主口在途事务拍数（地址相位+
  等待+响应全程；读 AR→末拍 R、写 AW→B），与 dma_beats 的纯数据拍互补。
  （g_busy = G_GATH/G_SCAT/G_BURST/G_SHUF/G_BFP 非空闲）；另 agu_ar（索引 62）
  为 AGU 发起 AR 握手次数、索引 21 为 SPAD shuffle 占用拍（shuffle ⊂ busy）。
  AGU 引擎与 DMA 拷贝引擎互斥；与 array_busy 可能重叠（不计入互斥账本）。
  旧 dump（只有 64 个计数器）读不到 64 时 agu_busy 记 None 并显式标「未采集」。
"""
N_PE = 16
AXI_BYTES = 8  # 64-bit AXI data beat


def compute(perf, chain_cycles=None):
    """perf: 长度 >=64 的 32-bit 计数器列表（perf.h 索引 0..63）。

    chain_cycles: 实测整链拍数（rdcycle）；给出时额外算「整链归一化」：
      阵列/ DMA 占比与带宽以整链拍数为分母，CPU 取余量（三态仍互斥）。
      计数器观测窗可能比整链多出快照读取与阶段间胶水（CPU 标量，不计入
      整链 t_hw），归一到整链拍数后才是「占整链的利用率」。
    """
    if len(perf) < 64:
        raise ValueError("perf counters need 64 entries, got %d" % len(perf))
    p = [int(x) & 0xFFFFFFFF for x in perf]
    cyc = p[0]
    busy = p[1]
    runs = p[2]
    issued = p[3]
    nop = p[4]
    pe_active = sum(p[22:38])
    pe_mac = sum(p[38:54])
    dma_busy = p[14]
    dma_beats = p[15]
    ar_wait, aw_wait, b_wait, data_wait = p[16], p[17], p[18], p[19]
    dma_starts = p[20]
    state_dma = p[54]
    state_dma_wait = p[55]
    state_cpu = p[56]
    imem_writes = p[57]
    mmio_wr = p[58]
    mmio_rd = p[59]
    dma_words = p[60]
    dma_bursts = p[61]
    agu_ar = p[62]
    pe_div = p[63]
    shuf = p[21]                       # tiled: AGU SPAD shuffle 占用拍（R1d）
    agu_busy = p[64] if len(p) > 64 else None
    bus_busy = p[65] if len(p) > 65 else None
    bank_conf = p[12]
    word_conf = p[13]
    d = {
        "cycles": cyc,
        "array_busy": busy,
        "array_runs": runs,
        "per_run": (busy / runs) if runs else 0.0,
        "u_time": (busy / cyc) if cyc else 0.0,
        "u_slot": ((issued - nop) / issued) if issued else 0.0,
        "u_pe_run": (pe_active / (N_PE * busy)) if busy else 0.0,
        "u_pe_all": (pe_active / (N_PE * cyc)) if cyc else 0.0,
        "mac_pct": (pe_mac / (N_PE * busy)) if busy else 0.0,
        "bank_pct": (bank_conf / busy) if busy else 0.0,
        "word_conf": word_conf,
        "pe_div": pe_div,
        "state_dma": state_dma,
        "state_dma_wait": state_dma_wait,
        "state_cpu": state_cpu,
        "sh_array": (busy / cyc) if cyc else 0.0,
        "sh_dma": (state_dma / cyc) if cyc else 0.0,
        "sh_cpu": (state_cpu / cyc) if cyc else 0.0,
        "ledger": ((busy + state_dma + state_cpu) / cyc) if cyc else 0.0,
        "dma_busy": dma_busy,
        "dma_busy_pct": (dma_busy / cyc) if cyc else 0.0,
        "dma_beats": dma_beats,
        "dma_words": dma_words,
        "dma_bursts": dma_bursts,
        "dma_starts": dma_starts,
        "avg_burst": (dma_beats / dma_bursts) if dma_bursts else 0.0,
        "agu_ar": agu_ar,
        "shuf": shuf,
        "agu_busy": agu_busy,
        "agu_busy_pct": (agu_busy / cyc) if (agu_busy is not None and cyc) else None,
        "bus_busy": bus_busy,
        "bus_busy_pct": (bus_busy / cyc) if (bus_busy is not None and cyc) else None,
        "bw_b_per_cyc": (dma_beats * AXI_BYTES / cyc) if cyc else 0.0,
        "bw_pct": (dma_beats / cyc) if cyc else 0.0,
        "wait_sum": ar_wait + aw_wait + b_wait + data_wait,
        "waits": (ar_wait, aw_wait, b_wait, data_wait),
        "wait_pct_dma": ((ar_wait + aw_wait + b_wait + data_wait) / dma_busy)
        if dma_busy else 0.0,
        "imem_writes": imem_writes,
        "mmio_wr": mmio_wr,
        "mmio_rd": mmio_rd,
    }
    den = chain_cycles if chain_cycles else cyc
    if den:
        d["chain"] = den
        d["u_time_chain"] = busy / den
        d["u_pe_all_chain"] = pe_active / (N_PE * den)
        d["sh_array_chain"] = busy / den
        d["sh_dma_chain"] = state_dma / den
        d["sh_cpu_chain"] = max(0.0, 1.0 - (busy + state_dma) / den)
        d["dma_busy_chain"] = dma_busy / den
        d["bw_b_chain"] = dma_beats * AXI_BYTES / den
        d["bw_pct_chain"] = dma_beats / den
        d["agu_busy_chain"] = (agu_busy / den) if agu_busy is not None else None
        d["bus_busy_chain"] = (bus_busy / den) if bus_busy is not None else None
    return d


def format_report(u, chain_cycles=None, indent="  "):
    """生成检查日志里的利用率摘要行（面板第 3 段口径）。"""
    lines = []
    head = "[硬件利用率] perf_cycles=%d" % u["cycles"]
    if chain_cycles:
        head += "（整链 %d 拍，观测窗/整链 %.1f%%）" % (
            chain_cycles, 100.0 * u["cycles"] / chain_cycles)
    lines.append(indent + head)
    lines.append(
        indent + "  互斥账本: 阵列 %.1f%% (%d 拍) / DMA %.1f%% (%d 拍) / CPU %.1f%% (%d 拍)，合计 %.1f%%"
        % (100.0 * u["sh_array"], u["array_busy"],
           100.0 * u["sh_dma"], u["state_dma"],
           100.0 * u["sh_cpu"], u["state_cpu"], 100.0 * u["ledger"]))
    lines.append(
        indent + "  CGRA 阵列: U_time %.1f%%、U_slot %.1f%%、U_pe_run %.1f%%、U_pe_all %.1f%%、"
        "MAC %.1f%%、启动 %d 次/均次 %.1f 拍、SPAD bank 冲突 %.2f%%、word 冲突 %d"
        % (100.0 * u["u_time"], 100.0 * u["u_slot"], 100.0 * u["u_pe_run"],
           100.0 * u["u_pe_all"], 100.0 * u["mac_pct"], u["array_runs"],
           u["per_run"], 100.0 * u["bank_pct"], u["word_conf"]))
    lines.append(
        indent + "  AGU/DMA: dma_busy %.1f%%，dma_starts %d、dma_words %d、dma_beats %d、"
        "dma_bursts %d（均 burst %.1f beat）；等待 ar/aw/b/data=%d/%d/%d/%d 拍"
        "（占 DMA 忙 %.1f%%）"
        % (100.0 * u["dma_busy_pct"], u["dma_starts"], u["dma_words"],
           u["dma_beats"], u["dma_bursts"], u["avg_burst"],
           u["waits"][0], u["waits"][1], u["waits"][2], u["waits"][3],
           100.0 * u["wait_pct_dma"]))
    if u.get("agu_busy") is None:
        agu_txt = ("AGU: 忙占比未采集（dump 缺 idx64）；agu_ar %d" % u["agu_ar"])
    else:
        agu_txt = ("AGU: 引擎忙 %.1f%%（%d 拍，g_busy；其中 SPAD shuffle %d 拍）、"
                   "agu_ar %d；与 DMA 拷贝引擎互斥、与阵列可重叠（不入互斥账本）"
                   % (100.0 * u["agu_busy_pct"], u["agu_busy"], u["shuf"],
                      u["agu_ar"]))
        if u.get("agu_busy_chain") is not None:
            agu_txt += "；整链归一化 %.1f%%" % (100.0 * u["agu_busy_chain"])
    lines.append(indent + "  " + agu_txt)
    lines.append(
        indent + "  总线带宽: 实测 %.2f B/拍 ÷ 峰值 8.00 B/拍（64-bit AXI 单向）= %.2f%%；"
        "imem_writes %d、mmio_spad_wr %d、mmio_spad_rd %d"
        % (u["bw_b_per_cyc"], 100.0 * u["bw_pct"], u["imem_writes"],
           u["mmio_wr"], u["mmio_rd"]))
    if u.get("bus_busy") is None:
        lines.append(indent + "  总线事务: 未采集（dump 缺 idx65）")
    else:
        bt = ("  总线事务: AXI 在途（地址相位+等待+响应）占用率 %.2f%%（bus_busy %d 拍；"
              "纯数据拍仅 %.2f%%）"
              % (100.0 * u["bus_busy_pct"], u["bus_busy"], 100.0 * u["bw_pct"]))
        if u.get("bus_busy_chain") is not None:
            bt += "；整链归一化 %.2f%%" % (100.0 * u["bus_busy_chain"])
        lines.append(indent + bt)
    if "chain" in u:
        lines.append(
            indent + "  整链归一化（分母=整链 %d 拍）: 阵列 %.1f%% (%d 拍) / DMA %.1f%% (%d 拍) / "
            "CPU %.1f%% (余量)；U_time %.1f%%、U_pe_all %.1f%%；dma_busy %.1f%%、"
            "总线 %.2f B/拍 = %.2f%% 峰值%s"
            % (u["chain"], 100.0 * u["sh_array_chain"], u["array_busy"],
               100.0 * u["sh_dma_chain"], u["state_dma"],
               100.0 * u["sh_cpu_chain"], 100.0 * u["u_time_chain"],
               100.0 * u["u_pe_all_chain"], 100.0 * u["dma_busy_chain"],
               u["bw_b_chain"], 100.0 * u["bw_pct_chain"],
               ("、AGU 忙 %.1f%%" % (100.0 * u["agu_busy_chain"]))
               if u.get("agu_busy_chain") is not None else "")
               + (("、总线事务 %.2f%%" % (100.0 * u["bus_busy_chain"]))
                  if u.get("bus_busy_chain") is not None else ""))
    return lines
