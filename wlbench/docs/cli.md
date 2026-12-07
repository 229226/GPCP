# CLI 契约

主机运行器 `build/wlbench_host` 的参数按 8 组输出 `--help`。完整参数表见
`programs/wl_cli.c`（参数表是唯一的解析实现，逐字沿用改造前的 if-else 链）；
本文说明分组语义与覆盖规则。

> **落点参数的归属**：`--result` / `--heavy-result` / `--json` 三个参数由**平台层**
> （`am/<platform>/`）解析并从 `argv` 摘除，程序层看不到它们；文本格式仍由程序决定。
> `--heavy-result` 摘除时会就地改写为 `--heavy on`，因此"只给重负载落点也会跑重负载"
> 的旧行为不变。平台专有参数（host 无、VP 有 `--cycles` / `--host-cpr`）用
> `--am-help` 而不是 `--help` 查阅，避免两套帮助互相覆盖。见 [`docs/am.md`](am.md)。

## 参数分组

| 组 | 参数 |
|---|---|
| 场景 | `--scenario`, `--preset`, `--slots`, `--ues`, `--seed` |
| 规模 | `--nr-prb`, `--slot-ms`, `--lte-prb`, `--wifi-sta`, `--wifi-shared`, `--carrier-ghz` |
| 传播 | `--speed-kmh`, `--delay-spread`, `--coherence`, `--cqi-delay` |
| 调度 | `--coreset-rb`, `--coreset-sym`, `--rbg-size`, `--layers`, `--mimo-loss-db`, `--sinr-map`, `--olla`, `--mismatch-db`, `--ul-pc`, `--ul-loss-db`, `--ul-target` |
| 业务 | `--dl-bits`, `--ul-p`, `--ul-bits` |
| PHY | `--phy`, `--phy-prb`, `--phy-bits`, `--phy-fixed-prb`, `--phy-rate-cap`, `--phy-ce`, `--phy-scs`, `--phy-sym` |
| 分项 | `--heavy`, `--heavy-only`, `--heavy-fft`, `--heavy-ldpc`, `--heavy-iter`, `--heavy-schedule`, `--heavy-ldpc-snr`, `--heavy-mimo-snr`, `--heavy-mimo-trials`, `--heavy-mimo-nrx`, `--heavy-mimo-ntx` |
| 输出 | `--result`, `--heavy-result`, `--quiet`, `--json`, `--repeat`, `--bench-rx`, `--help/-h` |

## preset

| 名字 | 语义 |
|---|---|
| `default` | 简化工作点（PHY 上限 6 PRB / 1024 coded bits），门禁与回归基线 |
| `overload` | 16 UE + 高负载 + WiFi 共存 |
| `cell-edge` | 高速 + 大时延扩展 + 失配 |
| `high-mobility` | 120 km/h + CQI 时延 |
| `phy-heavy` | PHY 链路放大到 8 PRB / 4096 coded bits |
| **`nr-full`** | **NR FR1 满带宽工作点：273 PRB / 4096 点 FFT / LDPC BG2 Zc=80 / rate 0.19 / QPSK / 1 UE**。`--phy-fixed-prb 273` 固定带宽，`--phy-rate-cap 0.19` 把码率压进 80 个码块的合法窗口（TB ≤ 62056 bits），属工作点定义而非运行时截断 |

## 覆盖规则

- preset 在参数流中出现时立即套用，后续显式参数覆盖 preset 的值。
- `--scenario nr-only` 额外把 WiFi 站点数置零。
- `--seed` 同时驱动主链路与重负载算子。
- 未知参数立即退出并返回 1。
- `--quiet` 只写文件，不打印人类摘要。
- `--phy-bits 0` 表示「带宽由 `--phy-fixed-prb` 固定」，此时必须给 `--phy-fixed-prb`。
- `--phy-fixed-prb` / `--phy-rate-cap` 会进入配置哈希，改了就换工作点。
- `--bench-rx N`：单链路 `prepare + RX` 重复 N 次并报 ms/次（激励用文件级 static，
  1.53 MiB 不落栈），用于只计 DUT 侧耗时；详细分段计时见 `make perf`。
- `--preset nr-full` 下若 TB 仍超 80 个码块，配置校验会直接拒绝并给出
  `tb exceeds LDPC CB cap (62056 bits)`。

## 机器输出

- `--result FILE`：`uint32` 结果的「索引 值」文本，跳 `#` 注释，按 `int(x, 0) & 0xFFFFFFFF` 解析。
- `--heavy-result FILE`：重负载自描述结果字，同样是「索引 值」文本。
- `--json FILE`：汇总 JSON，供 `eval/score.py` 的 `--correct` 使用。
- `--repeat N`：连续运行 N 次并逐值比较结果字，不一致即失败。

结果字头部字段与分区偏移由 `docs/result-contract.md` 定义；重负载布局见
`include/wl_heavy.h` 与 `docs/heavy-kernels.md`。
