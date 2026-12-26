# P4 覆盖矩阵（基线 2026-12-26）

> 由 `tools/coverage_matrix.py` 从 `docs/coverage_matrix.yaml` + `docs/bench_ladder.yaml` + `docs/coverage_ledger.json` 生成；状态：✅ 有 RTL 门禁 / 🟡 有块核未接链 / 🟠 仅 CPU/VP / ❌ 无。

| # | 制式 | 配置 | 状态 | 级别 | 覆盖 | 证据（RTL 目标） | 备注 |
|---:|---|---|:---:|:---:|---:|---|---|
| 1 | NR | LDPC BG2 / Zc=80 / 42 层 / 1 PRB | ✅ | E3 | 91.6% | `run-wlbench-ldpc-layers`<br>`run-wlbench-cgra-tiled-smoke` | 42/42 层 + 1/2/1 iter 0 diff；整链 296/296 |
| 2 | NR | LDPC BG2 / 其它 Zc（20/64/128） | ❌ | E1 | — | — | P4.1：tiled 描述符表仅 Zc=80；编码器已有 BG2/Zc20/64 证据 |
| 3 | NR | LDPC BG1 / 46 层 / maxd=20 | 🟡 | E1 | — | `run-ldpc-enc`<br>`run-wlbench-ldpc-bg1` | CPU 参考 4 Zc bit-exact（run-wlbench-ldpc-bg1）；tiled 46 层未接 |
| 4 | NR | 多 PRB（24/51/106/273） | ❌ | E1 | — | — | P4.1：先做 1/4/10 PRB 抽样 |
| 5 | NR | PDSCH 全链（QPSK/16QAM/64QAM/HARQ） | ✅ | E3 | — | `run-pdsch-full`<br>`run-pdsch-16qam`<br>`run-pdsch-64qam`<br>`run-pdsch-harq` | P1 已有 E3 门禁 |
| 6 | WiFi | LDPC N648 / N1296 / N1944 | ✅ | E1 | — | `run-wlbench-wifi-ldpc`<br>`run-wlbench-wifi-ldpc-1296`<br>`run-wlbench-wifi-ldpc-1944` | 三码长全 PASS |
| 7 | WiFi | 11be 整链 / 7 sym / 256 FFT | ✅ | E3 | — | `run-wlbench-wifi-11be` | 1.37×，1.28M→0.93M |
| 8 | LTE | Turbo 单步 ACS | 🟡 | E1 | — | `run-new-kernels` | P4.0b 重新生成后逐值对账 |
| 9 | LTE | Turbo 全链（fwd/bwd/交织/硬判） | ❌ | E2 | — | — | P4.2 待做 |
| 10 | NR | Polar / PRACH | ❌ | E1 | — | — | P4 候选（Polar 已有负结果记录） |
| 11 | 通用 | QAM map（QPSK/16/64） | ✅ | E1 | — | `run-wlbench-tiled-ops`<br>`run-new-kernels` | C1 生成器 4 核；run-new-kernels 7 核逐值 |
| 12 | 通用 | FFT8（64 点） | ✅ | E1 | — | `run-fft-chain`<br>`run-wlbench-tiled-ops` | 链核心 1333 拍/2 符号（G_BFP 关闭） |
| 13 | 通用 | FIR8 / Viterbi ACS | ✅ | E1 | — | `run-fir8-var`<br>`run-wlbench-tiled-ops` | FIR8 运行期增益 190 拍；Viterbi ACS 24×64 |
| 14 | 通用 | LDPC encode / rate matching | 🟠 | E1 | — | `run-ldpc-enc`<br>`run-ldpc-enc-cgra` | 编码有 RTL 证据；rate matching 仍 CPU |
| 15 | 通用 | MMSE / demap / CE | 🟡 | E2 | — | `run-demap64`<br>`run-demap64-spad` | 64QAM demap 已接链；EQ/CE 仍 host |

## 汇总

| 状态 | 数量 |
|---|---:|
| ✅ | 7 |
| 🟡 | 3 |
| 🟠 | 1 |
| ❌ | 4 |
| **合计** | **15** |

- ✅ 格数：**7**（P4 出口目标 ≥20）

