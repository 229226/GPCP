# P4 阶段总结报告（多制式与可编程性覆盖）

> **P4.26 更新（2026-12-28）**：FFT4096 lvl1/2 W 常驻复用后 LTE **1,762,951 拍 = 12.08×**、FFT4096 探针 **180,548 拍 = 24.58×**；WiFi 沿用 **181,232 拍 = 5.58×**；见 `docs/reports/P4.26-FFT-W-REUSE.md`。
>
> **P4.25 更新（2026-12-28）**：WiFi tiled LDPC 驱动/调度对象 `-O3 -funroll-loops` 后 **WiFi 181,232 拍 = 5.58×**（tiled LDPC 44,762 = 8.14×）；LTE 沿用 **1,843,618 拍 = 11.55×**；见 `docs/reports/P4.25-WIFI-LDPC-O3.md`。
>
> **P4.24 更新（2026-12-28）**：热点固件 `-O3 -funroll-loops` 后 LTE **1,843,618 拍 = 11.55×**、WiFi **190,360 拍**（对 -O3 CPU 1,010,731=5.31×）、Turbo 766,279、FFT4096 200,630（22.12×）；见 `docs/reports/P4.24-COMPILER-OPT.md`。
>
> **P4.23 更新（2026-12-28）**：LTE demap bin 收集后 **1,843,618 拍 = 11.55×**；WiFi 沿用 **190,360 拍 = 5.31×**；见 `docs/reports/P4.23-DEMAP-COLLECT.md`。
>
> **P4.22 更新（2026-12-28）**：WiFi 跳过未消费训练符号后 **190,360 拍 = 5.31×**（CPU 同基线 1,010,731）；LTE 沿用 **1,843,618 拍 = 11.55×**；见 `docs/reports/P4.22-SKIP-TRAINING.md`。
>
> **P4.21 更新（2026-12-28）**：tiled LDPC rg 调度器 packed msg 后 WiFi **190,360 拍 = 5.31×**；LTE 沿用 **1,843,618 拍 = 11.55×**；见 `docs/reports/P4.21-RG-PACKED.md`。
>
> **P4.20 更新（2026-12-28）**：LTE 加扰 Gold 常量表后，LTE **1,843,618 拍 = 11.55×**；WiFi 沿用 P4.19 **190,360 拍 = 5.31×**；见 `docs/reports/P4.20-SCRAM-TABLE.md`。
>
> **P4.19 更新（2026-12-28）**：WiFi LTF / LTE CRS 改常量表后，WiFi **190,360 拍 = 5.31×**、LTE **1,843,618 拍 = 11.55×**；见 `docs/reports/P4.19-CONST-TABLES.md`。
>
> **P4.18 更新（2026-12-28）**：Turbo fwd / Viterbi ACS 内核直启后，Turbo 块级 **766,279**、LTE **1,843,618 拍 = 11.55×**、WiFi **190,360 拍 = 5.31×**；见 `docs/reports/P4.18-TURBO-VITERBI-FAST.md`。
>
> **P4.17 更新（2026-12-28）**：Viterbi flags 常驻 + FFT 内核直启后，LTE **1,843,618 拍 = 11.55×**、WiFi **190,360 拍 = 5.31×**；见 `docs/reports/P4.17-KERNEL-FASTPATH.md`。
>
> **P4.16 更新（2026-12-28）**：ofdm rev8 化简 + estimate 符号化 + WiFi 64B 对齐后，LTE **1,843,618 拍 = 11.55×**、WiFi **190,360 拍 = 5.31×**；见 `docs/reports/P4.16-CPU-MICRO.md`。
>
> **P4.15 更新（2026-12-28）**：WiFi/LTE 驱动收紧（FFT256 stage2 W 常驻 / Viterbi packed start / AGU ready）后，LTE 整链 **1,843,618 拍 = 11.55×**、WiFi **190,360 拍 = 5.31×**（CPU 重测 1,010,731）、FFT4096 探针 **205,947 拍 = 21.55×**；见 `docs/reports/P4.15-DRIVER-TIGHTEN.md`。
>
> **P4.14 更新（2026-12-28）**：AGU 单字 scatter 早发 AW（3→2 拍/元素）后，LTE 整链 **1,953,441 拍 = 10.90×**、WiFi **254,003 拍 = 4.92×**、FFT4096 探针 **211,776 拍 = 20.95×**、Turbo 块级 766,279、tiled-smoke 841,706；PPA 240,454 cells / 362,378 µm² / 524.91 MHz（WNS +0.0949 ns）；见 `docs/reports/P4.14-AGU-EARLY-AW.md`。

> 日期：2026-12-28
> 范围：P4.0 入口清理、P4.1 NR BG1、P4.2 LTE Turbo、P4.3 WiFi 11be、P4.4 覆盖矩阵、
> P4.5 LTE FFT4096 下沉、P4.6 WiFi FFT256 + Viterbi 下沉（2026-12-27 夜自主插入并完成）。
> 入口：`bash tools/p4_accept.sh`（**11/11 PASS**，离线证据 + 校验器）或 `--full`
> （追加重跑 soc-suite / BG1 tiled / LTE / WiFi 门；终树日志 `docs/reports/logs/P4-accept-full.log`）。
> 说明：本报告所有数字以 TRUTH.md 为最高真相源；终树复测见 `docs/reports/logs/P4.6-gates.log`。

## 1. 出口达成

| 出口项（development-plan-2027 §6 P4） | 目标 | 实际 | 判定 |
|---|---|---|---|
| 三制式矩阵 | NR / LTE / WiFi | 三制式均有 E2/E3 门禁；NR（P1 + P4.1）、LTE（P4.2/P4.5）、WiFi（P4.3/P4.6） | ✅ |
| held-out 编译成功率 | ≥70% | **35/48 = 72.9%**（G4 基线；P4 未改 cgracc） | ✅ |
| 覆盖矩阵 | ≥20 ✅ 格 | **26 ✅ / 31 格**（1🟡 / 1🟠 / 3❌） | ✅ |
| E4 套件 | `run-soc-suite` 绿 | **PASS（5 gates + 14 cases）**（`E4-soc-suite-2026-12-26.log`） | ✅ |
| coverage_matrix.py | 每格标注 | `--strict` PASS；ledger P0.1 PASS | ✅ |
| 整链级（附加成果） | — | LTE PDSCH **12.08×**（1,762,951，P4.26 后）、WiFi 11be **5.58×**（181,232，P4.25 后）、smoke **3.71×** | ✅ |

## 2. 子项总览

| 项 | 状态 | 核心结果 | 证据 |
|---|---|---|---|
| **P4.0 入口清理** | ✅ | `run-soc-suite` PASS（5g+14c，102s）；`coverage_matrix.py` + `coverage_matrix.yaml` 31 格；`run-new-kernels` 574→63 errors（WiFi-VN 技术债） | `E4-soc-suite-2026-12-26.log`、`P4-INTERIM-REPORT.md` |
| **P4.1 NR BG1** | ✅ | CPU 参考 4 Zc bit-exact；**tiled Zc=80 46/46 行全阵列**（32 small + 10 big + 4 deg19 两相位链 + 双 bank 批处理），6 配置 5,440 bit 0 diff，**416,363 拍/2iter** vs CPU 6,241,806 = **15.0×**（cap8 early-stop 13.2×）；Zc≠80 仍仅 CPU 参考 | `P4.1-BG1-REF.md`、`P4.1b-DEG19-ARRAY.md`、`P4.1b-BG1-TILED.md` |
| **P4.2 LTE Turbo** | ✅ | Q256 定点 8 状态 max-log-MAP + tiled 核 `wl_tslice_turbo_fwd/bwd`（S=8，397/393 拍）；3 组 TD 108 bit 0 diff；**850,458 拍/8iter**（终树；原 854,055）vs CPU double 3,202,226 = **3.74×**（首版 1.12×）；LTE PDSCH 14 阶段整链 PASS（crc_ok=1 tb_ok=1） | `P4.2-TURBO-TILED.md`、`P4.2b-turbo-cgra.log` |
| **P4.3 WiFi 11be** | ✅ | `run-wlbench-wifi-11be` PASS；P4.25 后 **181,232 拍（5.58×）**；旧 931,698/1.38× 为 `wifi_y` 双重 /256 缩放导致 LLR 全 0 的退化口径（stale，见 §5） | `P4.8-FUSED-FFT.md`、`P4.8-wifi.log` |
| **P4.4 覆盖矩阵** | ✅（尾项未清） | 31 格：**26 ✅** / 1🟡 / 1🟠 / 3❌；数值门 ≥20 已过 | `COVERAGE-MATRIX-P4.md`、`coverage_matrix.yaml` |
| **P4.5 LTE FFT4096 下沉** | ✅ | 8⁴ radix-8 DIF tiled 引擎（16 tile，`wl_tslice_fft8`+`cmul16x8`，AGU 原地，twiddle stride-2 表 18,688 words）：单次 **274,391 拍**（终树；原 274,415）vs CPU 4,483,607 = **16.2×**，max_abs 2 LSB；**LTE PDSCH 整链 19,357,558 → 2,656,646 → P4.7 2,383,632 → P4.26 后 1,762,951 拍**（−90.9%，**12.08×** vs CPU double 21,289,521） | `P4.5-FFT4096-TILED.md`、`P4.5-lte-fft.log`、`P4.5-fft4096-probe.log` |
| **P4.6 WiFi FFT256+Viterbi** | ✅ | 4×8×8 DIF tiled 引擎（新核 `wl_tslice_fft4x2` 80 拍，CPU 预缩 `(x+16)>>5`，twiddle 表 2,304 字）+ Viterbi 接 `wl_tslice_viterbi_acs`（rev6 重标号/11+9 lane）：**WiFi 整链 349,590 拍 = 3.67×** → P4.6b **284,614 拍 = 4.43×** → P4.25 后 **181,232 拍 = 5.58×**（同源码 CPU 基线 1,010,731），Viterbi 70,693（3.98×）、tiled LDPC 59,362；修复 LLR 全 0 退化并加 `h_nz=234/llr_max=2048` 健全性门 | `P4.6-WIFI-TILED.md`、`P4.6-wifi-tiled.log`、`P4.6-wifi-cpu-baseline.log`、`P4.6-wifi-prof-2026-12-28.txt` |

## 3. 整链级基准（最终）

| 整链（等级） | 当前拍数 | CPU 基线 | 加速比 | 关键下沉 |
|---|---:|---:|---:|---|
| **LTE PDSCH 整链**（E2，crc_ok=1 tb_ok=1） | **1,762,951** | 21,289,521（CPU double SISO） | **12.08×** | FFT4096×4（P4.5）+ Turbo 8iter（P4.2） |
| **WiFi 11be 整链**（E3） | **181,232** | 1,010,731（同源码重测，全 CPU LDPC 口径） | **5.58×** | FFT256×7 + Viterbi K=7（P4.6）+ LDPC（P4.3/P4.25） |
| **tiled-smoke 296 字**（E3 通用） | **841,706**（终树；原 841,989） | 3,126,268 | **3.71×** | 数据面多算子链（P3） |

**下沉后最大可优化点（详见 `CHAIN-LEVEL-BASELINE.md` §5）**：
- LTE（2.66M）：FFT 引擎 ~1.37M（51.6%，AGU/调度开销）+ Turbo 0.85M（32.0%，其中 CPU LLR ~0.29M）
  + 其余 CPU ~0.44M。
- WiFi（349.6k）：FFT256 引擎 120,386（34.4%：预缩 29.8k / stage1 28.7k / stage2 41.1k / stage3 20.1k）
  + Viterbi 70,693（20.2%）+ tiled LDPC 59,362（17.0%）+ CPU 侧 dmrs 42.4k / equalise+demap 35.6k / estimate 17.4k。
- 结论：两条大整链“未下沉大块”均已拿下（LTE FFT 93.3%、WiFi 81.2%）；下一步杠杆是
  已下沉引擎自身的搬运/调度开销与少量 CPU 中小阶段。

## 4. 编译器 / 下沉能力（最终）

- held-out 编译成功率 **35/48 = 72.9%**（G4；P4 未改 cgracc 编译器）。
- tiled emit **55 核**（P4.5 时 54 核；P4.6 新增 `wl_tslice_fft4x2` → 55 核）。
- 核归属：
  - 🔧 编译器自动下沉：`wl_tslice_fft8`、`wl_tslice_cmul16x8`、`wl_tslice_viterbi_acs`、
    `wl_tslice_ldpc*` 等既有 tslice 核；
  - ✋ 手动算子/生成器：`gen_turbo_tslice.py`→`wl_tslice_turbo.inc`、`gen_fft4096_tw.py`+
    `wl_tiled_fft4096.c`、`gen_fft256_tw.py`+`wl_tiled_fft256.c`、`wl_tiled_viterbi.c`、
    `wl_tslice_fft4x2`、`gen_ldpc_bg1.py`/`wl_ldpc_bg1*`；
  - 🏗 RTL：P4.5/P4.6 未改 RTL；最新 PPA 240,454 cells / 362,378 µm² / 524.91 MHz（WNS +0.0949 ns，P4.14）
  - 🧪 验证：FFT4096 探针、WiFi 健全性门、BG1 6 配置矩阵、Turbo 3 组 TD、LTE PDSCH 整链。

## 5. 验证与门禁（终树）

- `run-wlbench-tiled-ops` PASS、`run-wlbench-tiled-phy-ops` PASS、`run-wlbench-ldpc-layers`
  42/42 0 diff、`run-wlbench-wifi-ldpc` PASS、`run-wlbench-cgra-tiled-smoke` 296 字 PASS
  （841,706 拍）、`run-demap64` 1536/1536 PASS、`run-wlbench-lte-turbo` 3,202,226 PASS、
  `run-wlbench-fft4096-probe` 274,391（max_abs 2）PASS、`run-wlbench-lte-turbo-cgra`
  766,279（108 bit 0 diff）PASS、`run-wlbench-lte-pdsch-cgra` 1,762,951（crc_ok=1 tb_ok=1，P4.26 后）
  PASS、`run-wlbench-wifi-11be` 181,232（h_nz=234/llr_max=2016，P4.25 后）PASS —— 见
  `docs/reports/logs/P4.6-gates.log` 与 `P4.6-wifi-tiled.log`。
- cgracc pytest：**11 failed + 222 passed + 98 subtests**（与既有基线一致，无新增失败；
  需在 `cgracc/` 目录下运行）。
- `bash tools/p4_accept.sh` **11/11 PASS**；`bash tools/p4_accept.sh --full` **15/15 PASS**
  （含重跑 `run-soc-suite`、`run-wlbench-ldpc-bg1-tiled`、`run-wlbench-lte-turbo`、`run-wlbench-wifi-11be`；
  终树日志 `docs/reports/logs/P4-accept-full.log`）；`check_truth.py` 0 冲突；`check_bench_ladder.py` PASS。
- 重要修正：`wifi_y = dft >> 8` 双重 /256 缩放使 WiFi 链长期处于 LLR 全 0 退化解码
  （P4.3 及旧链级剖分 931,698/1,285,287 均为 stale）；P4.6 修复并加 `h_nz/llr_max`
  健全性门禁，`TRUTH.md` P-43 标 stale，新增 P-49/P-50/P-51。

## 6. 剩余 gap 与技术债

| 项 | 说明 | 建议 |
|---|---|---|
| P4.1 Zc≠80 tiled（矩阵 ❌） | BG2 Zc 20/64/128 只有 CPU 参考；tiled 描述符表固定 Zc=80/mod80 | 需泛化描述符表与层核（下一阶段） |
| 多 PRB（24/51/106/273）（❌） | 仅 1/4/10 PRB 抽样 | 协议链扩展 |
| Polar / PRACH（❌） | Polar 有负结果记录；PRACH 仅 CPU | P5 候选项 |
| LDPC encode / rate matching（🟠） | 编码有 RTL 证据，rate matching 仍 CPU | 可下沉位域链 |
| MMSE / demap / CE（🟡） | 64QAM demap 已接链；EQ/CE 仍 host | 与 WiFi/LTE 均衡阶段合并考虑 |
| P4.6 剩余优化空间 | WiFi：FFT256 120k（预缩 30k/stage2 41k）、Viterbi 71k、tiled LDPC 59k、dmrs/eq 78k；LTE：FFT 1.37M、Turbo LLR 0.29M | 先做 stage2 8-tile 利用率/融合 W gather、N648 专用 LDPC 调度 |
| 技术债 | Turbo bwd-first `hard[2]` 1 bit 错根因未定位（已回退 fwd-first）；WiFi-VN 63/400 errors；`wl_tslice_cmul16x8_w64hi` 变体未验证；`run-new-kernels` WiFi-VN | 记录在 TRUTH/TECH-DEBT，勿在无回归下改动 |
| 测试口径注意 | tiled 微码按 outline-bound 以 16 位存值（>±32767 回绕）；cgracc 不建模同址 WAR；`wlbench_cgra/include/*.h` 任何改动触发全量 re-emit | 已写入 P4.6 报告与 MEMORY |

## 7. 提交索引（P4 期）

- `1266918` P4.1b deg19 tiled 两相位链（46/46 全阵列）；`c329b37` 双 bank 批处理（416,363/2iter）
- `17899b7` P4.2 Turbo 定点 + tiled 首版 + LTE PDSCH 整链；`04e24b2` Turbo 加速 3.74×
- `a10d94c` 整链级基准 + 阶段分解 + 瓶颈图
- `7c3c58f` P4.5 计划；`131dc5c` FFT4096 下沉；`866c2ce` FFT4096 探针证据
- `6b63596` P4.6 计划；`2902bd4` WiFi FFT256 + Viterbi 下沉（整链 3.67×）+ LLR 退化修复
- `docs/reports/P4-FINAL-REPORT.md`（本报告）、`docs/history/P4-STATUS.md`、`TRUTH.md`、`CHAIN-LEVEL-BASELINE.md`

## 8. 复现入口

```bash
bash tools/p4_accept.sh                 # 11 checks 离线证据
bash tools/p4_accept.sh --full          # 追加重跑 soc-suite / BG1 tiled / LTE / WiFi
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra   # 1,843,618 (11.55x)
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be        # 181,232 (5.58x)
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke # 841,706 (3.71x)
```
