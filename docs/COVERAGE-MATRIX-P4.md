# P4 覆盖矩阵（基线 2026-12-26）

> 由 `tools/coverage_matrix.py` 从 `docs/coverage_matrix.yaml` + `docs/bench_ladder.yaml` + `docs/coverage_ledger.json` 生成；状态：✅ 有 RTL 门禁 / 🟡 有块核未接链 / 🟠 仅 CPU/VP / ❌ 无。

| # | 制式 | 配置 | 状态 | 级别 | 覆盖 | 证据（RTL 目标） | 备注 |
|---:|---|---|:---:|:---:|---:|---|---|
| 1 | NR | LDPC BG2 / Zc=80 / 42 层 / 1 PRB | ✅ | E3 | 91.6% | `run-wlbench-ldpc-layers`<br>`run-wlbench-cgra-tiled-smoke` | 42/42 层 + 1/2/1 iter 0 diff；整链 296/296 |
| 2 | NR | LDPC BG2 / 其它 Zc（20/64/128） | ❌ | E1 | — | — | P4.1：tiled 描述符表仅 Zc=80；编码器已有 BG2/Zc20/64 证据 |
| 3 | NR | LDPC BG1 / 46 层 / maxd=20 | ✅ | E1 | — | `run-ldpc-enc`<br>`run-wlbench-ldpc-bg1`<br>`run-wlbench-ldpc-bg1-tiled` | Zc80 全 46 行两相位 tiled（5,440 bit 0 diff，513k 拍/2iter）；Zc 20/64/128 CPU 参考 bit-exact |
| 4 | NR | 多 PRB（24/51/106/273） | ❌ | E1 | — | — | P4.1：先做 1/4/10 PRB 抽样 |
| 5 | NR | PDSCH 全链（QPSK/16QAM/64QAM/HARQ） | ✅ | E3 | — | `run-pdsch-full`<br>`run-pdsch-16qam`<br>`run-pdsch-64qam`<br>`run-pdsch-harq` | P1 已有 E3 门禁 |
| 6 | WiFi | LDPC N648 / N1296 / N1944 | ✅ | E1 | — | `run-wlbench-wifi-ldpc`<br>`run-wlbench-wifi-ldpc-1296`<br>`run-wlbench-wifi-ldpc-1944` | 三码长全 PASS |
| 7 | WiFi | 11be 整链 / 7 sym / 256 FFT | ✅ | E3 | — | `run-wlbench-wifi-11be` | 1.37×，1.28M→0.93M |
| 8 | LTE | Turbo 单步 ACS | ✅ | E1 | — | `run-wlbench-lte-turbo-cgra` | tiled 切片核 wl_tslice_turbo_fwd/bwd（157/153 拍，8 状态 3 步/调用） |
| 9 | LTE | Turbo 全链（fwd/bwd/交织/硬判） | ✅ | E2 | — | `run-wlbench-lte-turbo-cgra`<br>`run-wlbench-lte-pdsch-cgra` | Q256 定点 tiled CGRA 递推（S=8 流水）3 组 108 bit 0 diff（850k/8iter，CPU double 3.74×）；LTE FFT4096 下沉（单次 274k=16.2×）；LTE PDSCH 整链 crc_ok=1 tb_ok=1（2.66M 拍，8.0× vs CPU double）；WiFi 11be 整链 tiled FFT256+Viterbi 349,590 拍（3.67× vs 1,283,989，h_nz=234/llr_max=2048） |
| 10 | NR | Polar / PRACH | ❌ | E1 | — | — | P4 候选（Polar 已有负结果记录） |
| 11 | 通用 | QAM map（QPSK/16/64） | ✅ | E1 | — | `run-wlbench-tiled-ops`<br>`run-new-kernels` | C1 生成器 4 核；run-new-kernels 7 核逐值 |
| 12 | 通用 | FFT8（64 点） | ✅ | E1 | — | `run-fft-chain`<br>`run-wlbench-tiled-ops` | 链核心 1333 拍/2 符号（G_BFP 关闭） |
| 13 | 通用 | FIR8 / Viterbi ACS | ✅ | E1 | — | `run-fir8-var`<br>`run-wlbench-tiled-ops` | FIR8 运行期增益 190 拍；Viterbi ACS 24×64 |
| 14 | 通用 | LDPC encode / rate matching | 🟠 | E1 | — | `run-ldpc-enc`<br>`run-ldpc-enc-cgra` | 编码有 RTL 证据；rate matching 仍 CPU |
| 15 | 通用 | MMSE / demap / CE | 🟡 | E2 | — | `run-demap64`<br>`run-demap64-spad` | 64QAM demap 已接链；EQ/CE 仍 host |
| 16 | NR | PDSCH QPSK 全链 | ✅ | E3 | — | `run-pdsch-full` | P1 E3 门禁 |
| 17 | NR | PDSCH 16QAM 全链 | ✅ | E3 | — | `run-pdsch-16qam` | P1 E3 门禁 |
| 18 | NR | PDSCH 64QAM 全链 | ✅ | E3 | — | `run-pdsch-64qam` | P1 E3 门禁 |
| 19 | NR | PDSCH HARQ 重传 | ✅ | E3 | — | `run-pdsch-harq` | P1 E3 门禁 |
| 20 | NR | PDCCH | ✅ | E3 | — | `run-pdcch`<br>`run-proto-nr_pdcch` | P1 E3 门禁 |
| 21 | NR | PUSCH / PUSCH-TP | ✅ | E3 | — | `run-pusch`<br>`run-pusch-tp` | P1 E3 门禁 |
| 22 | NR | PUCCH | ✅ | E3 | — | `run-pucch` | P1 E3 门禁 |
| 23 | NR | CSI | ✅ | E3 | — | `run-csi` | P1 E3 门禁 |
| 24 | NR | MIMO / MIMO-CE | ✅ | E3 | — | `run-mimo`<br>`run-mimo-ce` | P1 E3 门禁 |
| 25 | NR | PRACH | ✅ | E3 | — | `run-prach`<br>`run-prach-cgra` | P1 E3 门禁 |
| 26 | NR | SSB / PBCH | ✅ | E2 | — | `run-ssb`<br>`run-pbch-pack` | P1 E2 门禁 |
| 27 | 通用 | 位域链（加扰/CRC/LLR mask） | ✅ | E2 | — | `run-wlbench-bitdomain` | P1.3 E2 1.85× |
| 28 | LTE | PDSCH 协议链 | ✅ | E3 | — | `run-proto-lte_pdsch` | proto 场景门禁 |
| 29 | LTE | PUSCH 协议链 | ✅ | E3 | — | `run-proto-lte_pusch` | proto 场景门禁 |
| 30 | LTE | PRACH 协议链 | ✅ | E3 | — | `run-proto-lte_prach` | proto 场景门禁 |
| 31 | LTE | 小区搜索 | ✅ | E3 | — | `run-proto-lte_cell_search` | proto 场景门禁 |

## 汇总

| 状态 | 数量 |
|---|---:|
| ✅ | 26 |
| 🟡 | 1 |
| 🟠 | 1 |
| ❌ | 3 |
| **合计** | **31** |

- ✅ 格数：**26**（P4 出口目标 ≥20）

