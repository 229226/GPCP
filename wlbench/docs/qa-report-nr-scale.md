# QA 验证报告 —— wlbench 主链路 NR 规模化改造

> 验证者：QA 工程师（严过关）｜ 被验对象：`1616665`（第 1 轮）→ `45542a2`（F1–F4 修复）→ **`16c4d4b`（定稿 HEAD，终局全门禁确认）**
> 验证方式：**独立复跑 + 负例反证**，不采信施工方自报；测试工具全部放在仓库外
> （`<repo>/.wlqa/`），未修改任何源码（终局时 `git status --porcelain` 仅剩本报告一个未跟踪文件）。
> 设计/需求依据：`docs/architecture-nr-scale.md`、`docs/prd-nr-scale.md`（A1–A8）、`docs/perf-baseline.md`。

---

## 0. 结论摘要

> **第 2 轮已闭环，定稿 HEAD = `16c4d4b`**：工程师 `45542a2` 修复 F1–F4、`16c4d4b` 补上 F7 的运行期断言；
> 我在 `16c4d4b` 上从 clean 起做终局全门禁（§10.7）：`make`/`phy`/`heavy`/`test`/`gate`/`contract-check`/`names`/Q16 构建+测试
> **全部 exit 0**，gate 三段 PASS，`make names` 244 项，工作树只剩本报告未跟踪。
> 契约零改动（`testbench/contract.gen.py`、`docs/result-contract.md`、`include/` 相对 `1616665` 逐字节未变）。

| 项 | 结论 |
|---|---|
| 总体判定 | **PASS**（改造本身正确；F1 已修复并经双向回归证明；F3/F4/F7 生效） |
| 路由判定 | **NoOne**（无功能缺陷需返工；F2/F5/F6 为已决定/提示项） |
| 定稿 HEAD | 代码状态 **`16c4d4b`**（本报告由 docs-only 提交 `ea70578` 收录；工作树干净） |
| 验收 A1–A8 | 8/8 达标（逐项证据见 §4；A2 的 4096 对拍已由 F4 固化进 `make phy`） |
| 负例反证 | 契约漂移 2/2 检出；LDPC 单比特篡改 6/6 检出；CRC 判决非恒真；CB 超限拒绝且不污染 BLER；BLER 细粒度严格单调；变体切换不再互相顶替 |
| 动态内存 / 越界 | 源码零命中、`nm -u` 无符号、ASan+UBSan 满带宽零报告；`phy_run` 栈帧 **480 B**（与工程师自报一致） |

一句话：**NR 规模化改造是真的做对了**（LDPC 主链路、273 PRB、CB 分割、超限拒绝、244 字契约、确定性、无 malloc 全部独立复现成功）；
第一轮发现的唯一实质缺陷（Q16 门禁假通过）已按建议方案修复，第二轮四项判据全部由红转绿。

---

## 1. 环境

| 项 | 值 |
|---|---|
| 宿主 | Windows 11 + WSL2，kernel `6.18.58.1-microsoft-standard-WSL2` |
| WSL 发行版 | Ubuntu 22.04.3 |
| CPU | AMD Ryzen 7 5825U（16 逻辑核） |
| 编译器 | gcc (Ubuntu 12.3.0-1ubuntu1~22.04.3) 12.3.0 |
| make | GNU Make 4.3 |
| Python | 3.10.12 |
| 编译档 | `-O2 -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off`（Makefile 默认） |
| 验证脚本 | `/mnt/d/Data/GPCP/.wlqa/run1..8.sh`、`probe_ldpc.c`、`probe_fft4096.c`、`xcheck.py`（均在仓库外） |

> 说明：Windows 侧无 gcc/make，所有构建与测试经 `wsl -d Ubuntu-22.04` 执行。
> 构建日志中有 `Clock skew detected` 提示（`/mnt/d` 与 Windows 时钟粒度差异），属环境噪声，不影响产物。

---

## 2. 干净复跑：逐条命令、真实退出码与证据

`make clean` 起步，逐条执行并记录 `$?`（脚本 `run1.sh` 捕获，非人工判定）。

| # | 命令 | 退出码 | 耗时 | 证据行（原始输出摘录） |
|---|---|---:|---:|---|
| 1 | `make clean` | **0** | 0 s | `rm -rf build` |
| 2 | `make` | **0** | 4 s | 单行 gcc，**零警告**；产物 `build/wlbench_host` |
| 3 | `make phy` | **0** | 4 s | `[ OK ]`×27 / `[FAIL]`×0，`SELFTEST PASS` |
| 4 | `make heavy` | **0** | 1 s | 4 项全 OK，`SELFTEST PASS` |
| 5 | `make test` | **0** | 4 s | `[ OK ]`×101；`heavy golden: PASS`；`ref_model: 0 failures, 0 warnings` |
| 6 | `make gate` | **0** | 1 s | `GATE default PASS` / `GATE overload PASS` / `gate: PASS` |
| 7 | `make contract-check` | **0** | 1 s | `contract-check: PASS (244 result words, 27 heavy fields)` |
| 8 | `make names` | **0** | 0 s | 244 行（下标 0..243 连续） |
| 9 | `make WL_PHY_Q16=1` | **0** | 0 s | ⚠️ `make: Nothing to be done for 'all'.` ← **未重建，见 F1** |
| 10 | `make WL_PHY_Q16=1 test` | **0** | 3 s | ⚠️ 输出与第 5 步 float 运行**完全一致**（同为 101 项 OK）→ 实际测的是浮点二进制 |
| 10′ | `make clean && make WL_PHY_Q16=1 test` | **0** | 8 s | 真 Q16：`0 failures, 1 warnings`，`[WARN] Q16 变体暂不支持 NR 满带宽：LDPC 口径为 0（仍走 Viterbi）` |

> 第 9/10 行是**修复前**（`1616665`）的实测记录，暴露了 F1。修复后（`45542a2`）同一操作已真编译、真跑 Q16，
> 判据与结果见 §10.2–§10.3；项数基线也随之变化（phy 27→30、float test 101→104、Q16 test 98→101）。

`make phy` 27 项明细（全部 OK，节选关键项）：

```
[ OK ] FFT 32 点 vs 朴素 DFT          max|d| = 7.383e-15 (阈值 1e-09)
[ OK ] LDPC BG2/Zc=80 编码满足 H·c=0
[ OK ] LDPC 无噪译码逐比特还原        误比特 0 / 迭代 1
[ OK ] CB 级 LDPC + CRC24B 回环 @2dB  迭代 3 / 误码 0
[ OK ] CB 分割算式与 80 块上限        C(776)=1
[ OK ] BLER 随 SNR 非增（容差 0.08）  （11 个点 / tol 0.08）
[ OK ] CB CRC24B 统计自洽             失败 241 / 总码块 880
[ OK ] 满带宽 273 PRB / 4096 FFT 单链路 ACK   ACK 1 · PRB 累计 546
[ OK ] 满带宽产生 LDPC 迭代计数        累计迭代 103 · 码块 98
[ OK ] TB 超 80 个码块时显式拒绝       ACK 0 · clamp 1
```

---

## 3. 负例反证（本轮重点：不只跑 PASS 路径）

### 3.1 契约漂移负例 —— 检出（2/2）

| 负例 | 改动 | `make contract-check` |
|---|---|---|
| A：单位元数据漂移 | `include/wlbench.h:190` `WL_R_PHY_FFT_OPS` 的 `@unit:count` → `@unit:bits` | **非 0**：打印 unified diff（`contract.gen.py` + `result-contract.md` 各 1 处），`CONTRACT DRIFT: re-run ...`，`make: *** [Makefile:71: contract-check] Error 1` |
| B：枚举名漂移 | `include/wlbench.h:191` `WL_R_PHY_LDPC_OPS` → `WL_R_PHY_LDPC_EDGES` | **非 0**：`phy_ldpc_ops` → `phy_ldpc_edges` 被逐行 diff 抓到，`Error 1` |

恢复：`git checkout -- include/wlbench.h` → 工作树干净，`make contract-check` 回到 **0 / PASS**。
结论：`tools/gen_contract.py --check`（`tools/gen_contract.py:568-580`）是**只比对不写盘**的真门禁，不是自证式门禁。

### 3.2 LDPC 正确性负例 —— 校验不是恒真（独立探针，不依赖工程师自检）

探针 `probe_ldpc.c`（链接真实 `src/wl_ldpc.c` / `src/wl_phy.c`）：

```
[ OK ] P1 合法码字 syndrome == 0
[ OK ] P1 单比特篡改必须被 syndrome 检出    6/6 个位置全部检出   ← 位置 0/159/160/400/2000/4159
[ OK ] P2 随机比特被判定为非码字                                  ← syndrome_ok 非恒真
[ OK ] P2b 全零码字 syndrome == 0（线性码对照）
[ OK ] P3a 无噪译码 + CRC24B 通过（正例）
[ OK ] P3b 全反 LLR 译码后 CRC24B 必须失败（负例）                ← CRC 判决非恒真
```

判据解读：篡改 1 个 coded bit 后 `wl_ldpc_syndrome_ok` 必须返回 0（含打孔区、系统区、校验区各取样）；
随机比特不得被判为码字；把全部系统 LLR 反号强译 4 轮后必须靠 CRC24B 报失败。三项全部如期，
说明 `make phy` 的"编码满足 H·c=0""CB 级 CRC24B 回环"是**真校验**而不是恒真断言。

### 3.3 CB 分割与超限拒绝 —— 显式拒绝，无静默截断

| 层次 | 期望 | 实际 |
|---|---|---|
| 算式 | `cb_count(80×776)=80`、`cb_count(+1)=0` | `cb_count(62080)=80`、`cb_count(62081)=0` ✅（`src/wl_phy.c:404-413`） |
| 配置校验 | 273 PRB 无码率上限 → 拒绝 | `--preset nr-full --phy-rate-cap 0` → **exit 1**，`配置非法: tb exceeds LDPC CB cap (62056 bits); reduce phy-prb/rate or set rate cap` ✅（`src/wl_config.c:242-256`） |
| 配置校验 | 273 PRB + rate 1.0 → 拒绝 | 同上 **exit 1** ✅ |
| 配置校验 | `phy-prb 300` → 拒绝 | **exit 1**，`配置非法: phy-prb out of range` ✅ |
| 运行期 | 超 80 CB → 返回 NACK + `cb_clamp_cnt++` | `ret=0 clamp 0->1`，且 `tb_fail 0->0`（**不污染 BLER 统计**）✅（`src/wl_phy.c:659-663`） |
| 正常路径 | 合法满带宽不触发 clamp | `ret=1 clamp=0 cb_cnt=20` ✅ |

`cb_clamp_cnt` 观测途径：API 字段（`wl_phy_stats.cb_clamp_cnt`）+ `make phy` 明文输出 `clamp 1`。
**注意**：它不在 244 字结果契约里，`--result` 文件中无法看到（见 F2）。

### 3.4 BLER 单调性 —— 容差 0.08 未被滥用

`make phy` 11 点（0..20 dB，2 dB 步进，每点 40 条链路）：

| SNR | 0 | 2 | 4 | 6 | 8 | 10 | 12 | 14 | 16 | 18 | 20 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| BLER | 1.000 | 1.000 | 1.000 | 0.000 | 0.000 | 0.000 | 0.000 | 0.000 | 0.000 | 0.000 | 0.000 |

粗看"4 dB→6 dB 从 1.000 直接掉到 0.000、6–20 dB 全平"像可疑平台。**因此我补做了细粒度反证**
（每点 100 条链路、0.25 dB 步进，探针 P6）：

```
4.00  1.000   4.75  0.880   5.25  0.330   5.75  0.070   6.25  0.020
4.25  1.000   5.00  0.610   5.50  0.180   6.00  0.030   6.50  0.000
4.50  0.970
```

结论：真实瀑布在 4.25–6.25 dB 之间**平滑下降**，粗粒度 2 dB 采样把过渡区跳过才呈现阶跃；
非增性在**零容差**下逐点成立。`6–20 dB` 段全 0 是 BLER 地板（该段 raw-BER 从 3.87e-2 单调降到 0），属正常，不是"平坦假数据"。
容差 0.08（`src/phy_selftest.c:257`）**没有被用来掩盖任何抬升**。

### 3.5 确定性 —— 逐值一致 / 异 seed 有差异

| 检查 | 结果 |
|---|---|
| `--repeat 3`（nr-full 2 槽；mixed 50 槽） | 内部逐值比对通过，**exit 0**（不一致会打印索引并退出非 0） |
| 同 seed 两次运行 → 结果文件 | `cmp` 相同（差异行 0） |
| 异 seed 两次运行 → 结果文件 | `cmp` 不同（差异行 42，`config_hash` / 统计量变化） |
| 链路级 | 同 seed 同 SNR：两次 `dec_err=139/139` 一致；异 seed `dec_err=14` 不同 |

### 3.6 越界与未定义行为（ASan + UBSan，A5「大缓冲下无越界」的独立证据）

`-fsanitize=address,undefined` 重新编译 `phy_selftest` 与 `host`：

| 目标 | 结果 |
|---|---|
| `phy_selftest`（含 11 点 BLER + 273 PRB 满带宽） | **0 sanitizer 报告** |
| `host --preset nr-full --slots 3 --heavy on`（273 PRB + 8192 FFT + Zc=208） | **0 sanitizer 报告** |
| `host --preset nr-full --phy-rate-cap 1.0`（超限拒绝路径） | exit 1（预期拒绝），**0 sanitizer 报告** |

---

## 4. 关键事实逐项核对（A1–A8）

| # | 判定项 | 期望 | 实测证据 | 结论 |
|---|---|---|---|---|
| A1 | 真实 NR 规模 | 273 PRB / FFT ≥4096 / 满带宽可跑 | `include/wl_phy.h:27-48`：`MAX_PRB=273`、`MAX_SC=3276`、`MAX_FFT=4096`、`MAX_CODED=320000`、`MAX_ENC=332800`、`MAX_INFO=64000`、`MAX_CB=80`；`include/wlbench.h:24,32`：`WL_MAX_RB=WL_MAX_RBG=273`；实测 `PHY ... PRB 273.0`、`phy_prb_milli=273000` | ✅ |
| A2 | FFT 正确 | 4096 点对拍 + 蝶形计数 | 仓内自检只对拍 32 点（覆盖缺口 → F4）；我补做 **4096 点 vs 朴素 DFT**：`max|d|=1.641e-12`，IFFT 往返 `3.828e-15`；蝶形口径 `14×2×(4096/2×12)=688128/链路`，与实测 `phy_fft_ops=2064384/3` 逐值吻合 | ✅（补证） |
| A3 | LDPC 正确、无 Viterbi 主路径 | 编解码回环 + 无 `ph_viterbi` | `grep -rn "ph_conv_encode\|ph_viterbi\|ph_trellis" src include` → **无命中**（仅 `src/wl_phy_fixed.c:297` 的 `fx_viterbi`，属 Q16 变体，见 F5/§5）；主链路 `phy_viterbi_ops` 字段已消失；负例见 §3.2 | ✅ |
| A4 | BLER 单调性 | ≥9 点非增、容差明写 | 11 点严格非增；容差 0.08 常量在 `src/phy_selftest.c:257`，口径写入 `docs/correctness.md:40-45`；细粒度反证见 §3.4 | ✅ |
| A5 | 确定性 / 无越界 | `--repeat` 逐值一致、异 seed 有差异、大缓冲无越界 | §3.5 + §3.6 | ✅ |
| A6 | 门禁全绿 + 漂移可检出 | 7 条命令退出码 0 | §2 表 1–8；漂移负例 §3.1 | ✅（Q16 证据除外 → F1） |
| A7 | 实测性能与默认 slots 依据 | `docs/perf-baseline.md` + 默认值有依据 | `make perf`×3 可复现：`rx` mean **5.269 / 5.024 / 5.271 ms**（273 PRB，sd≈0.06），`link` mean 24.2–25.8 ms；`--bench-rx 20` → **4.66 / 4.72 ms**；host 每 slot：nr-full 50 槽 **2.39 s**（47.8 ms/slot，文档 48.8）、默认 preset 500 槽 **2.70 s**、**nr-full 默认 500 槽 22.49 s ≤ 48 s 预算**；`src/wl_config.c:110` `slots=500`、`Makefile:127` gate `--slots 50` 数值未变但有实测推导 | ✅ |
| A8 | 无动态内存、大对象静态化 | 全仓无 malloc；`wl_state`/`wl_stim` 在 `.bss`；栈帧小 | `grep -rnE "malloc\|calloc\|realloc\|free\("` src/include/tools/testbench/eval → **0 命中**；`nm -u build/wlbench_host` → 无这些符号；`nm -S`：`g_state 0x3c7c70 b`（≈3.78 MiB，.bss）、`g_bench_stim 0x1891c8 B`、`g_bench_link_stim 0x1891e8 b`；`-fstack-usage`：**`phy_run 480 static`**、`wl_phy_link 32 dynamic,bounded` | ✅ |

### 4.1 结果字 244 自描述 + 三处契约一致性（独立交叉核对脚本 `xcheck.py`）

```
[ OK ] make names 条目数 == 244 / 下标连续 0..243
[ OK ] 文档头部 16 / KPI 52 / PHY 16 / UE 模板 10 项
[ OK ] 头部+KPI+PHY 字段名全部存在于二进制；UE 模板 ×16 展开后全部存在
[ OK ] KPI/PHY 下标与二进制一致（KPI_OFF+off、PHY_OFF+off 逐项）
[ OK ] 结果文件数据行 == 244；magic == 0x574C4243 "WLBC"；version == 4（字与注释一致）；length == 244
[ OK ] field_count == 228（244-16）
[ OK ] 分区表自洽：kpi 16+52 / ue 68+160 / phy 228+16 = 244
[ OK ] phy_ldpc_ops == phy_ldpc_iters × 15760（iters=356 → ops=5610560，逐值成立）
[ OK ] phy_prb_milli == 273000
[ OK ] 无 phy_viterbi_ops 遗留字段名
```

补充：`tools/gen_contract.py` 的 `--check` 只做**逐字节比对不写盘**（`tools/gen_contract.py:568-580`），
因此"生成物与头文件一致"是被强制而非自动同步。README 导航含 `docs/perf-baseline.md`（`README.md:10,104-108`）。

### 4.2 heavy 重定位

```
wlbench heavy result v2  →  0: WLBC(heavy) 1464617046 / 1: 2 / 2: 32   ← 32 字、WL_HEAVY_VERSION=2
HEAVY  FFT 8192 点  checksum 8694f1ba  ops 53248
       LDPC 4 块 × 迭代 22（layered）  checksum 2541ad1f  误比特 0  未收敛 0
       MIMO 4x4 试次 32  checksum 108f1916  符号错误 8
```

与 `include/wl_heavy.h:23-31`（`WL_HEAVY_MAX_FFT=8192`、`WL_HEAVY_VERSION=2`）、
`include/wl_ldpc.h:28`（`WL_LDPC_Z_HEAVY=208`）一致；主链路 Zc=80（E=15760）与 heavy Zc=208（E=40976）**不重复**。

---

## 5. 问题清单

### F1【中危 · 构建门禁】`make WL_PHY_Q16=1` 在已构建工作区不触发重建 → Q16 门禁假通过

> **状态：已修复（`45542a2`）并回归通过** —— 采纳"变体分目录"方案，第二轮四项判据全 PASS，见 §10.2。

- 位置：`Makefile:52-56`（`$(HOST)` / `$(PHYTEST)` 目标）+ `Makefile:22-28`（`WL_PHY_Q16` 只影响 `SRC`/`CFLAGS`，**不影响目标名**）
- 复现：
  ```bash
  make            # 浮点构建
  make WL_PHY_Q16=1        # → make: Nothing to be done for 'all'.
  make WL_PHY_Q16=1 test   # → 实际跑的是浮点二进制
  ```
- 期望：切到 `WL_PHY_Q16=1` 必须重新编译并运行 Q16 变体。
- 实际：`make` 只按"先决条件是否比目标新"判断；新增先决文件 `src/wl_phy_fixed.c` 的 mtime 早于 `build/wlbench_host`，故不重建。
  证据链（三重，互相独立）：
  1. 第 9 步退出码 0 但零编译输出：`make: Nothing to be done for 'all'.`；
  2. **二进制指纹不变**：浮点 `build/wlbench_host` sha256 前 16 位 `a112eb81f9c58a65`，执行 `make WL_PHY_Q16=1` 后仍是 `a112eb81f9c58a65`（`run9.sh` 阴性对照）；
  3. **Q16 特征缺失**：同一轮 `make WL_PHY_Q16=1 test` 中 `Q16 变体暂不支持 NR 满带宽` 的 WARN 出现次数 = **0**（真 Q16 必出 1 次），输出 101 项 OK 与浮点 `make test` 逐行相同；
     而从 `make clean` 起（`run2.sh`）真 Q16 只有 98 项 OK + 1 条 WARN → 两者确非同一二进制。
- 影响：CI 若在同一工作区先跑浮点再跑 Q16，**Q16 回归会被完全掩盖**；PRD P0-6「两种构建都通过」的证据链不成立。
- 建议（任选其一，工程量都很小）：
  1. 变体分目录：`WL_PHY_Q16=1` 时 `BUILD := build/q16`、`HOST := $(BUILD)/wlbench_host`；
  2. 变量指纹 stamp：`$(BUILD)/.q16stamp` 内容写 `$(WL_PHY_Q16)`，与目标比对，不一致强制重建；
  3. 门禁脚本显式 `make clean`（治标，不改 Makefile 时至少要在文档/CI 写明）。
- 我的补充证据：**从干净状态 Q16 是真通过的**（`make clean && make WL_PHY_Q16=1 test` → exit 0，`0 failures, 1 warnings`），
  即缺陷只在"增量切换"，Q16 代码本身无问题。
- **第二轮回归判据已备好**（`/mnt/d/Data/GPCP/.wlqa/run9.sh`，对未修复版已做阴性对照）：
  1. 浮点构建 → 不 clean 直接 `make WL_PHY_Q16=1`：二进制 sha256 **必须改变**（当前 `a112eb81…`→`a112eb81…`，未变）；
  2. 全流程 `Nothing to be done` 出现次数 **必须为 0**（当前 1）；
  3. `make WL_PHY_Q16=1 test` 中 Q16 WARN 出现次数 **必须为 1**（当前 0）；
  4. 切回浮点后 sha256 **必须回到首轮浮点值**（当前因从未重建而"假一致"）；
  5. 切回后 `make test` / `make gate` 仍 exit 0。

### F2【低危 · 可观测性】`cb_clamp_cnt` 不在结果契约中

> **状态：按 team-lead 口径结案（不动契约）** —— 工程师改为 stderr 告警 + 文档声明，我已验证告警串已编入二进制
> （`grep -a -c 'TB exceeds LDPC CB cap' build/wlbench_host` = 1）、合法满带宽运行 stderr 为空。
> 我的独立结论：**运行期 clamp 从 CLI 不可达**（`wl_config_validate` 按 qm=8/rate=cap 的最坏情形估计，恒 ≥ 运行期实际需求，
> 故所有能过校验的配置都到不了 clamp），该告警只对**跳过校验直接调库**的调用方有意义 —— 与我用 API 级探针 P5 验证的语义一致。
> 保留此项为观察：若将来引入 `--phy-rate` 之类可绕过最坏情形估计的开关，需要重新评估"是否必须进结果字"。

- 位置：`include/wl_phy.h:108`（`wl_phy_stats.cb_clamp_cnt`）、`src/wl_phy.c:659-663`；244 字契约（`include/wlbench.h:90-243`）无对应字段。
- 期望（PRD Q1「`cb_clamp_cnt` 语义要能观测」）：外部消费者可通过产物观测。
- 实际：仅 API 字段与 `make phy` 明文可见；`--result` 文件、`ref_model.py`、`eval/score.py` 都看不到，
  意味着**一次真实的运行期拒绝在正式产物里不可见**（`phy_links=tb_ok+tb_fail` 不含它，MAC 侧只会当成一次 NACK）。
- 建议：或在 `phy_reserved`/KPI 保留位落一个计数，或在 `docs/result-contract.md` 明写"该计数器仅在 API/自检可见"。

### F3【低危 · 覆盖】`make gate` 不含 `nr-full` preset

> **状态：已修复（`45542a2`）并回归通过** —— gate 增第二段 `--presets nr-full --seeds 1 --slots 5 --heavy --gate --no-timing --repeat 2`；
> 我实测输出含 `det` 列且 `GATE nr-full PASS`（`nr-full | 1 | 5 | 5 | 20000 | 0.0000 | 0.0312 | OK`），gate 全流程 2 s（原 1 s）。

- 原位置：`Makefile:125-127`（`--presets default,overload`）。
- 原实际：满带宽路径的回归覆盖只来自 `make test` 内 `phy_selftest` 的 2 条链路（+超限负例），gate 网格跑的是小工作点（`PRB 2.7`）。

### F4【提示 · 覆盖】A2「4096 对拍」在仓内自检里缺失

> **状态：已修复（`45542a2`）并回归通过** —— 新增 `test_fft_4096()` 三条断言。实测：
> `FFT 4096 点 vs 朴素 DFT max|d| = 6.177e-12`（我的独立参考实现测得 1.641e-12，输入不同、同一量级）、
> `IFFT 4096 点往返 3.718e-15`、`4096 点蝶形计数 = 688128（单次 24576 × 28）`；`make phy` 项数 27→30。

- 原位置：`src/phy_selftest.c:41-79`（`test_fft` 仅 `N=32`）。
- 状态：**已修**（`45542a2` 加 4096 三条断言）+ **F7 已修并被我独立复现阴性对照**（`16c4d4b`：`test_nr_full()` 新增读 `ctx.st.fft_ops` 累加的断言；
  我把 IFFT 计数改成 `+=1` → `实测 344078 / 期望 688128`、`SELFTEST FAIL`，证明该断言有鉴别力；原常量算式那条已改标签为「蝶形口径」，不再冒充运行时覆盖）。

### F5【提示 · 命名】heavy golden 文件格式 `v3` 与结果字 `HEAVY_VERSION=2` 并存

- 位置：`testbench/heavy_golden.txt:1-3`（`golden v3` / `schema heavy-v3` / `version 2`）。
- 二者语义不同（golden **文件格式** v3 vs **结果字** v2），但 `heavy_check.py` 输出 `golden header schema = heavy-v3`
  与 `version = 2` 相邻打印，易被误读为版本不一致。建议在 `docs/heavy-kernels.md` 显式区分。

### F6【提示 · 数值】性能文档数值与本机实测的小偏差（在文档已声明的 ±10% 漂移内）

| 指标 | 文档 `docs/perf-baseline.md` | 本次实测 |
|---|---|---|
| `rx` mean @10 dB（273 PRB） | 5.366 ms | 5.024 / 5.269 / 5.271 ms（3 轮） |
| `--bench-rx` | （正文未列，任务书称 4.97） | 4.66 / 4.72 ms |
| nr-full 每 slot | 48.8 ms（50 槽 2.44 s） | 47.8 ms（50 槽 2.39 s） |
| 默认 500 槽 nr-full | 24.4 s | 22.49 s |

判定：**不构成缺陷**（文档 §2 已声明共享主机 ±10% 漂移，且结论 `slots=500 / gate=50` 不受影响），仅记录以备后续复现基线对齐。

---

## 6. Q16 显式排除合规性（P1-3 / R5）

| 要求 | 证据 | 结论 |
|---|---|---|
| Q16 必须输出 WARN，不得静默通过 | `make clean && make WL_PHY_Q16=1 test` → `[WARN] Q16 变体暂不支持 NR 满带宽：LDPC 口径为 0（仍走 Viterbi）`；`ref_model: 0 failures, 1 warnings` | ✅ |
| 不得把 LDPC 计数当通过 | `testbench/ref_model.py:184-197`：`q16` 分支走 `maybe(False, ...)` 记 WARN，浮点分支才 `need(iters>0)`；`--strict` 时 WARN 即失败（`ref_model.py:201`） | ✅ |
| 文档声明边界 | `docs/phy-variants.md:6-8` 有"**本期明确边界**：Q16 仍是 K=7 卷积码 + Viterbi，暂不支持 NR 满带宽……不进门禁、也不静默通过" | ✅ |
| flags bit1 标记 | `src/wl_result.c` 写、`ref_model.py:186` `flags & 2` 读，口径一致 | ✅ |

---

## 7. 未覆盖 / 后续建议

1. **周期计数口径（cycles/bit）未验证**：`make gate` 使用 `--no-timing`，无周期输入；`eval/score.py` 的打分链路本轮未跑（需要 `--cycles`）。
2. **裸机可移植性**只做了静态证据（无 malloc、无 libm、无第三方依赖、`.bss` 静态化、栈帧 480 B），未做真机交叉编译。
3. F1 修好后建议补一条"两个变体连续切换"的 CI 断言（浮点 → Q16 → 浮点，每次产物 sha256 必须变），把该类假通过永久钉住。
4. 无功能性缺陷需要 QA 修测试代码；本轮所有断言均按 PRD/设计口径成立（含 BLER 容差、CB 上限、契约项数）。

---

## 8. 复现指引

```bash
# 全部在 WSL 内执行（Windows 侧无 gcc/make）
wsl -d Ubuntu-22.04 -- bash -lc 'bash /mnt/d/Data/GPCP/.wlqa/run1.sh'   # 干净复跑 + 全门禁（§2）
wsl -d Ubuntu-22.04 -- bash -lc 'bash /mnt/d/Data/GPCP/.wlqa/run2.sh'   # 干净 Q16（§2 第 10′ 行、F1 反证）
wsl -d Ubuntu-22.04 -- bash -lc 'bash /mnt/d/Data/GPCP/.wlqa/run3.sh'   # 满带宽/确定性/RX 计时/超限拒绝
wsl -d Ubuntu-22.04 -- bash -lc 'bash /mnt/d/Data/GPCP/.wlqa/run4.sh'   # 负例探针 + nm/grep/栈用量（§3.2/§3.3/§4 A8）
wsl -d Ubuntu-22.04 -- bash -lc 'bash /mnt/d/Data/GPCP/.wlqa/run5.sh'   # heavy 工作点 + perf 可复现（§4 A7、§4.2）
wsl -d Ubuntu-22.04 -- bash -lc 'bash /mnt/d/Data/GPCP/.wlqa/run6.sh'   # 文件级 cmp 确定性 + 墙钟
wsl -d Ubuntu-22.04 -- bash -lc 'bash /mnt/d/Data/GPCP/.wlqa/run7.sh'   # 默认 500 槽 nr-full 墙钟（A7 预算）
wsl -d Ubuntu-22.04 -- bash -lc 'bash /mnt/d/Data/GPCP/.wlqa/run8.sh'   # ASan/UBSan（§3.6）
wsl -d Ubuntu-22.04 -- bash -lc 'cd /mnt/d/Data/GPCP/wlbench && python3 /mnt/d/Data/GPCP/.wlqa/xcheck.py'  # 244 字三方交叉核对
# 契约漂移负例：改 include/wlbench.h 的 @unit 或 enum 名 → make contract-check 必须非 0；
#               git checkout -- include/wlbench.h 恢复（本报告已执行并恢复，工作树干净）
```

原始日志：`/mnt/d/Data/GPCP/.wlqa/{run1..12}.log, exitcodes*.txt, driftA/B.log, xcheck.log}`。

---

## 9. 判定与路由（定稿）

- **总体判定：PASS**（NR 规模化改造的核心事实——LDPC 主链路、273 PRB/4096 FFT、CB 分割 + 超限拒绝、244 字 schema 4 契约、确定性、无 malloc、静态大对象、实测性能与默认 slots 依据——**全部独立复现成立**；F1 已真正修复，F3/F4/F7 生效）。
- **路由判定：NoOne**（无功能性缺陷需返工）。
- **定稿 HEAD：`16c4d4b`**（代码），本报告由 docs-only 提交 `ea70578` 收录；工作树干净。演进链：`1616665`（第 1 轮发现 F1）→ `45542a2`（修 F1–F4）→ `16c4d4b`（补 F7 运行期断言）→ `ea70578`（收录本报告）。
- F2 按 team-lead 拍板"不动契约"结案并留观察（运行期 clamp 从 CLI 不可达的前提已写入 §5 F2）；F5/F6 为命名/数值提示。
- QA 侧无需修复测试代码：两轮所有断言口径与 PRD/设计一致，未出现"测试写错导致假失败"。

---

## 10. 第 2 轮回归（`45542a2` + 工作区，验证 F1/F3）

> 执行方式：按 team-lead 清单逐条跑（脚本 `/mnt/d/Data/GPCP/.wlqa/run13.sh`、`run14.sh`，日志 `run13/14.log` + `exitcodes13/14.txt`）。
> 第一轮报告全文保留（§1–§8），本节只记第 2 轮。

### 10.1 改动审查（`git diff 1616665..45542a2 --stat`）

```
 Makefile              | 19 +++++++++++++---
 README.md             |  3 ++-
 docs/correctness.md   | 11 ++++++++++
 docs/perf-baseline.md |  6 +++--
 docs/phy-variants.md  |  5 +++++
 src/host_main.c       | 13 +++++++++++
 src/phy_selftest.c    | 61 +++++++++++++++++++++++++++++++++++++++++++++++++++
 src/wl_result.c       |  3 +++
```

**契约类文件零改动**（我单独核过）：`git diff 1616665..45542a2 -- testbench/contract.gen.py docs/result-contract.md include/ testbench/heavy_check.py testbench/heavy_golden.txt testbench/result_spec.py testbench/ref_model.py testbench/check.py` → **输出为空**。
即 schema 仍 4 / 244 字 / 27 heavy 字段，未因 F2 议题升版本（符合 team-lead 指令）。
`src/wl_result.c` 的 +3 行确认只是注释，`words[WL_R_KPI_RESERVED] = 0;` 原样保留。

### 10.2 清单逐条结果

| # | 清单项 | 退出码 | 关键证据 | 判定 |
|---|---|---:|---|:--:|
| 1a | `make clean && make && make WL_PHY_Q16=1` | 0 / 0 / 0 | 编译行 `… -ffp-contract=off -DWL_PHY_Q16=1 -Iinclude -o build/q16/wlbench_host … src/wl_phy_fixed.c`；`Nothing to be done` **0 次**；产物 `build/q16/wlbench_host` 存在 | ✅ |
| 1b | `make WL_PHY_Q16=1 test` vs `make test`（不 clean） | 0 / 0 | Q16：**102 项 OK + 1 WARN**；浮点：**105 项 OK + 0 WARN** → 项数与 WARN 数**均不同**（`WARN` 为 `Q16 变体暂不支持 NR 满带宽`，浮点专属断言 `有 PHY 链路就必然有 LDPC 迭代` 在 Q16 下不出现） | ✅ |
| 1c | `make clean && make WL_PHY_Q16=1 && make`（反向） | 0 / 0 / 0 | Q16 首建编译行含 `-DWL_PHY_Q16=1` + `wl_phy_fixed.c`；随后浮点编译行**不含**这两者（grep 计数 0/0） | ✅ |
| 1c′ | 产物自描述差分（同参数 `--slots 2 --seed 1`） | 0 | Q16：`flags=3`、`phy_ldpc_iters=0`；浮点：`flags=1`、`phy_ldpc_iters=128`（与工程师自报一致）；两者 `magic/version/length = WLBC/4/244`、数据行均 244 | ✅ |
| 2 | `make gate` | 0 | **三段全 PASS**：`GATE default PASS` / `GATE overload PASS` / `GATE nr-full PASS`，nr-full 段带 `det` 列（`nr-full \| 1 \| 5 \| 5 \| 20000 \| 0.0000 \| 0.0312 \| OK`）；全流程 **2.41 s** ≪ 10 s 预算 | ✅ |
| 3 | 浮点全门禁从 clean 起：`make`→`phy`→`heavy`→`test`→`gate`→`contract-check`→`names` | 0 0 0 0 0 0 0 | phy **31 项 OK / 0 FAIL**（工作区版）、test **105 项 OK**、gate 2.38 s、`contract-check: PASS (244 result words, 27 heavy fields)`、`make names` **244 项** | ✅ |
| 4 | `make phy` 的 4096 断言在位且通过 | 0 | `[ OK ] FFT 4096 点 vs 朴素 DFT max|d| = 6.177e-12`、`[ OK ] IFFT 4096 点往返 3.718e-15`、蝶形 **688128**（工作区版已改为读运行期累加，见 §10.6） | ✅ |
| 5 | `git status --porcelain` 只剩 `?? docs/qa-report-nr-scale.md` | — | 回归中途曾出现 ` M src/phy_selftest.c`（F7 的未提交实现，见 §10.6）；工程师提交为 `16c4d4b` 后，终局复查**只剩 `?? docs/qa-report-nr-scale.md`** → **满足** | ✅ |

### 10.3 F1 阴性对照（同一脚本对未修复版跑红，修复后转绿）

| 判据 | 未修复版（`1616665`） | 修复后（`45542a2`） |
|---|---|---|
| 切换后是否真编译 | `Nothing to be done` ×1、零编译 | 编译行含 `-DWL_PHY_Q16=1` + `wl_phy_fixed.c`，0 次跳过 |
| 变体产物是否隔离 | 同一文件 `sha256=a112eb81…` 前后不变 | 浮点 `build/wlbench_host=e15f168d…`、Q16 `build/q16/wlbench_host=781ea7ac…`；切 Q16 后浮点产物**未被触碰** |
| Q16 测试是否走 Q16 二进制 | Q16 WARN **0** 次；输出与浮点逐行相同 | Q16 WARN **1** 次；项数/断言集与浮点不同 |
| 切回浮点是否仍正确 | （从未重建，假一致） | 不 clean 直接 `make test` → 浮点项数恢复、0 WARN、产物 sha 不变 |
| `make clean` 是否清两套 | — | `build/` 与 `build/q16/` **均已删除**（`ls` 为空） |

### 10.4 项数基线（三个状态逐一实测，避免后续 QA 误判）

| 状态 | `make phy` | 浮点 `make test` | Q16 `make test` |
|---|---:|---:|---:|
| `1616665`（第 1 轮，旧基线，**已作废**） | 27 | 101 | 98 |
| `45542a2`（F1–F4，`run10.sh`） | 30 OK / 0 FAIL | 104 OK / 0 WARN | 101 OK / 1 WARN |
| **`16c4d4b`（定稿，`run15.sh`）** | **31** OK / 0 FAIL | **105** OK / 0 WARN | **102** OK / 1 WARN |

差额 1 项 = `16c4d4b` 新增的 `满带宽单链路 fft_ops = 688128（运行期累加）`。**三个状态我都实测，均 0 FAIL。**
后续 QA 请引用 `16c4d4b` 这一行。

### 10.5 独立反证复跑（防止"修门禁顺手改坏数值"）

| 检查 | 结果 |
|---|---|
| 负例探针 `probe_ldpc.c`（syndrome/CRC/CB 上限/clamp/确定性/BLER 细粒度） | 12 项 OK / 0 FAIL（与第一轮一致） |
| 独立 4096 参考实现 `probe_fft4096.c`（不复用仓内自检） | PASS（`max|d|=1.641e-12`、往返 `3.828e-15`、蝶形 688128） |
| ASan+UBSan（新 `phy_selftest` 含 4096 自检 / `host --preset nr-full --heavy on` / `--repeat 2`） | **0 sanitizer 报告** |
| 结果字自描述 | `# wlbench result v4`、`version=4`、`length=244`、数据行 244（两变体均如此） |
| F2 告警串 | `grep -a -c 'TB exceeds LDPC CB cap' build/wlbench_host` = 1；合法 nr-full 运行 stderr **0 行** |

### 10.6 F8【流程 · 已闭环】工作树曾出现 1 处未提交改动（F7 的实现）

- 现象（回归过程中发现）：`git status --porcelain` 曾为 ` M src/phy_selftest.c` + `?? docs/qa-report-nr-scale.md`，HEAD 仍是 `45542a2`。
- 内容（`git diff`）：① 把 `4096 点蝶形计数 = 688128` 的标签改为 `4096 点蝶形口径（N/2·log2N×28）`（更诚实）；
  ② 在 `test_nr_full()` 里新增 `fft0 = ctx.st.fft_ops` → 跑一条链路 → 断言 `ctx.st.fft_ops - fft0 == 688128`
  —— 正是我在 §5 F4 里提的 F7 建议（读运行期累加，能抓到计数被改坏）。
- 闭环：工程师已把它提交为 **`16c4d4b`**（`test(T05): assert runtime fft_ops accumulator on the 273 PRB full-band link`，`src/phy_selftest.c` +9/−1）。
  我核对了 `git diff 45542a2..16c4d4b` 与我回归时验过的工作区改动**逐行一致**，并在 `16c4d4b` 上重跑终局全门禁（§10.7）全绿。
- **我独立复现了这条断言的阴性对照**（不采信"我先自己证伪"的自报，脚本 `run16.sh`）：
  把 `src/wl_phy.c` 里 IFFT 的 `st.fft_ops += (n_fft/2)·log2(n_fft)` 改成 `+= 1`（该处在 14 符号循环内，执行 14 次），
  用**未改动的** `src/phy_selftest.c` 编译运行 → `[FAIL] 满带宽单链路 fft_ops = 688128（运行期累加）实测蝶形 344078 / 期望 688128`，
  `30 OK / 1 FAIL`、`SELFTEST FAIL`、exit 1。数值与工程师自报的 344078 完全一致（344064 + 14×1：FFT 侧 14×24576 未改）。
  → 这条断言**确实能抓"累加器被改坏"**，不是又一条恒真算式。改动只在仓库外 `.wlqa/wl_phy_broken.c`，仓内源码未动。
- 备注（给后续 QA）：这一条断言读的是 `phy_run` 的真实累加器，`实测蝶形 688128 / 期望 688128`，比原先的常量算式有鉴别力。

### 10.7 终局确认（定稿 HEAD `16c4d4b`，从 clean 起）

| 命令 | 退出码 | 耗时 | 关键证据 |
|---|---:|---:|---|
| `make clean` / `make` | 0 / 0 | 0.05 s / 6.4 s | 单行 gcc，零警告 |
| `make phy` | 0 | 5.7 s | **31 项 OK / 0 FAIL**；含 `FFT 4096 点 vs 朴素 DFT 6.177e-12`、`IFFT 4096 往返 3.718e-15`、`满带宽单链路 fft_ops = 688128（运行期累加）实测蝶形 688128 / 期望 688128` |
| `make heavy` | 0 | 1.9 s | 4 项 OK |
| `make test` | 0 | 4.2 s | **105 项 OK / 0 WARN** |
| `make gate` | 0 | 2.3 s | `GATE default PASS` / `GATE overload PASS` / `GATE nr-full PASS`（nr-full 段 `det=OK`），共 3 条 GATE PASS，≪10 s 预算 |
| `make contract-check` | 0 | 0.14 s | `PASS (244 result words, 27 heavy fields)` |
| `make names` | 0 | 0.35 s | **244 项** |
| `make WL_PHY_Q16=1` | 0 | 4.7 s | 真编译到 `build/q16/`（含 `-DWL_PHY_Q16=1` + `wl_phy_fixed.c`） |
| `make WL_PHY_Q16=1 test` | 0 | 6.2 s | **102 项 OK + 1 WARN**（Q16 边界 WARN） |
| `make test`（再切回，不 clean） | 0 | 2.5 s | **105 项 OK / 0 WARN** |
| `git status --porcelain` | — | — | 仅 `?? docs/qa-report-nr-scale.md`（清单第 5 条**满足**） |

**结论：F1 已真正修复（正反两个方向都验了）、F3 生效（gate 三段，含 nr-full 的 det 列）、F4/F7 生效、契约零漂移、A1–A8 全达标 → 第 2 轮 PASS，路由 NoOne。**

### 10.8 环境抖动复核（工程师报的偶发 exit 127）

工程师报告过一次偶发 `make: build/wlbench_host: No such file or directory`（exit 127，紧跟 `make clean && make`，重跑即恢复），判断是 WSL `/mnt/d`(DrvFs) 元数据可见性抖动。
我连跑 **5 轮 `make clean && make`**：全部 `rc=0`，产物每次都在（`loop1..loop5|rc=0|host=1`）——**我这边未复现**。
判定：不构成代码缺陷证据；若后续在 CI 出现，优先看 DrvFs 可见性/时钟（本仓构建日志本就有 `Clock skew detected` 提示），不要先怀疑 Makefile 逻辑。



