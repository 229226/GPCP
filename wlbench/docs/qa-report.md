# wlbench 重构独立验证报告（QA）

> 验证人：严过关（Yan，QA Engineer）
> 验证性质：**独立复验 + 负例注入**，不采信施工方自报结果，全部命令由 QA 亲手执行并保留退出码与证据行。
> 轮次：第 1 轮。发现 1 个源码（构建脚本）Bug，待工程师修复后按约定执行第 2 轮回归。
>
> **历史归档**：本报告验证的是**基线提交 `e67ce28` 时代**的口径（schema **3**、8 PRB /
> 256 点 FFT / K=7 卷积码、heavy v1、244 字）。NR 规模化改造（273 PRB / 4096 FFT /
> LDPC BG2 / schema **4** / heavy **v2**）之后的门禁结论见本仓 `docs/perf-baseline.md`
> 与各专题文档；本文件中的 `version 3` 断言只代表当轮事实，**不再作为当前契约依据**。

---

## 1. 验证环境

| 项 | 值 |
|---|---|
| 仓库 | `<repo>`（WSL 路径 `/mnt/d/Data/GPCP`） |
| HEAD | `129c5cf`（docs: clarify score command output description），共 7 个提交，`ca64054` 起始 |
| 验证前工作树 | clean（`git status --short` 空） |
| 执行环境 | WSL Ubuntu-22.04；gcc 12.3.0；GNU Make 4.3；python3 3.10.12 |
| 调用方式 | Windows Git Bash 无 gcc/make，全部命令经 `wsl -d Ubuntu-22.04 -- bash -lc '...'`；构建/测试前 `unset LD_LIBRARY_PATH` |
| 环境噪音 | 出现 `Clock skew detected` / `modification time in the future` 警告，源于 WSL 访问 `/mnt/d` 的跨平台时间戳差异，非代码缺陷 |

---

## 2. 主线构建与门禁（任务第 1 项）

干净状态逐条复跑，退出码均为 0：

| 命令 | 退出码 | 关键证据行 |
|---|---|---|
| `make clean` | 0 | `rm -rf build` |
| `make` | 0 | `cc -O2 -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off -Iinclude -o build/wlbench_host ...`（10 个 .c，零编译警告） |
| `make phy` | 0 | `SELFTEST PASS`；`FFT 32 点 vs 朴素 DFT max\|d\| = 7.383e-15 (阈值 1e-09)`；`BLER 随 SNR 单调下降（9 个点）`；`编码增益 @6dB post-FEC 8.7e-05 vs 未编码 2.3e-02` |
| `make heavy` | 0 | `SELFTEST PASS`；`宽 FFT 对拍（radix-2/3/5）`、`3GPP BG2 LDPC 编解码对拍`、`MMSE MIMO 无噪/高 SNR 恢复`、`非法配置错误码` |
| `make test` | 0 | `contract-check: PASS (244 result words, 27 heavy fields)`；`selftest: PASS`（9 变异）；`heavy golden: PASS`（`base fft golden=c39aa4f6 got=c39aa4f6` 等 12 行）；`ref_model: 0 failures, 0 warnings (strict=False)` |
| `make gate` | 0 | `GATE default PASS` / `GATE overload PASS`；`note: 未提供周期（--runner 未写 {cycles}），本轮只统计工作量` |
| `make contract-check` | 0 | `contract-check: PASS (244 result words, 27 heavy fields)` |
| `make names` | 0 | 输出索引 `0 magic` … `243 phy_reserved`，恰 244 项 |

---

## 3. 契约漂移负例（任务第 2 项）—— 有效

1. 注入：将 `include/wlbench.h:107` 的 `@unit:count` 改为 `@unit:raw`（**改后即被脚本恢复，未留痕**）。
2. `python3 tools/gen_contract.py --check` → **exit 1**，输出真实 unified diff：
   - `testbench/contract.gen.py`：`dict(name='nr_dl_tb', ..., unit='count' ...)` → `unit='raw'`，`UNIT_OF["nr_dl_tb"]` 同步变化；
   - `docs/result-contract.md`：`| KPI_OFF + 0 | nr_dl_tb | count | ...` → `| ... | raw | ...`；
   - 末行 `CONTRACT DRIFT: re-run python3 tools/gen_contract.py`。
3. `git checkout -- include/wlbench.h` 恢复后 `git diff --stat` 为空，再次 `contract-check` → **exit 0**。

**判定**：漂移检测确实重生成并逐字节比对生成物，非空转。

---

## 4. 确定性与 seed 敏感性（任务第 3 项）—— 有效

| 检查 | 命令 | 退出码 | 结论 |
|---|---|---|---|
| 同 seed 两次结果 | `./build/wlbench_host --scenario mixed --slots 50 --seed 1 --quiet --result /tmp/r1.txt`（再生成 r2） + `cmp /tmp/r1.txt /tmp/r2.txt` | 0 | 244 字逐字节一致 |
| host 内置 repeat | `./build/wlbench_host --scenario mixed --slots 50 --seed 1 --repeat 3` | 0 | 3 次运行逐值比对通过 |
| 不同 seed | `--seed 2` 生成 `/tmp/r3.txt` + `cmp /tmp/r1.txt /tmp/r3.txt` | **1** | `/tmp/r1.txt /tmp/r3.txt differ: byte 65, line 6`，结果随 seed 变化，非常量输出 |

---

## 5. 检查器空转负例（任务第 4 项）—— 有效

- `python3 testbench/check.py --host build/wlbench_host --selftest` → exit 0。逐行证据：`[ OK ] 变异 version/length/field_count/magic 被捕获`、`[ OK ] 变异 nr_dl_tb (count 数据) 被捕获`、`[ OK ] 变异 nr_dl_bits (bits 数据) 被捕获`、`[ OK ] 变异 ue1_olla_mdb (UE 数据) 被捕获`、`[ OK ] 变异 phy_tb_ok (PHY 数据) 被捕获`、`[ OK ] 变异 head_reserved (保留区) 被捕获`——**共 9 个变异**，覆盖头部、KPI、bits、UE、PHY、保留区。
- `python3 testbench/ref_model.py --result build/refcheck_result.txt --selftest` → exit 0。证据：`Σ ue_dl_bits 破坏被捕获`、`nr_dl_tb 计数关系破坏被捕获`、`头部 length 破坏被捕获`（3 个变异 + 原始通过）。
- **heavy golden 主动注入**（QA 自主构造，非 selftest 自报）：复制 `heavy_golden.txt` 到 `/tmp/heavy_golden_bad.txt`，把 3 处 `fft 0xc39aa4f6` 改为 `fft 0xdeadbeef`，以 `--golden /tmp/heavy_golden_bad.txt` 运行 `heavy_check.py` → **exit 1**，输出：
  ```
  [FAIL] base      fft  golden=deadbeef got=c39aa4f6
  [FAIL] flooding  fft  golden=deadbeef got=c39aa4f6
  [FAIL] mimo2x2   fft  golden=deadbeef got=c39aa4f6
  heavy golden: FAIL
  ```
  其余未变异的 9 行仍为 `[ OK ]`，证明按 case × 字段逐项比对。

**判定**：三套检查器均真正比对字段，不是"全 PASS 但无比对"的空转。

---

## 6. 评分器边界（任务第 5 项）—— 有效

预算：`clock-mhz 500` × `slot-ms 1.0` → `budget_cycles=500000`。

| 用例 | 命令 | 实际 verdict / score | 退出码 |
|---|---|---|---|
| 正确性未知（不给 `--correct`） | `python3 eval/score.py --cycles /tmp/cyc_ok.txt --slots 10 --clock-mhz 500` | `UNVERIFIED` / `n/a`，并打印 `warning: 未提供正确性结论，score 记为 n/a（不再默认满分）` | **1** |
| 超预算 + `--correct 1` | `... --cycles /tmp/cyc_late.txt --correct 1`（cycles=9999999） | `LATE` / `0.00` | **1** |
| 超预算 + `--correct 0` | `... --cycles /tmp/cyc_late.txt --correct 0` | `FAIL` / `0.00` | **1** |
| 按时 + `--correct 1` | `... --cycles /tmp/cyc_ok.txt --correct 1`（cycles=100） | `PASS` / `100.00` | 0 |

**判定**：正确性未知时不会靠默认 `--correct` 蒙混满分；`LATE`/`FAIL` 区分与退出码语义均正确。

---

## 7. 契约数值自描述（任务第 6 项）—— 有效

主结果字（`./build/wlbench_host --scenario mixed --slots 50 --seed 1 --quiet --result /tmp/r1.txt`）：

| 字 | 实测 | 期望 |
|---|---|---|
| 0 magic | `1464615491` = `0x574C4243` | `0x574C4243` ✓ |
| 1 version | `3` | 3 ✓ |
| 2 length | `244` | 244 ✓ |
| 文件数据行数（去 `#` 注释） | `244` | == length ✓ |

重负载结果字（`--heavy --heavy-result /tmp/hr.txt`）：

| 字 | 实测 | 期望 |
|---|---|---|
| 0 magic | `0x574C4856` | `0x574C4856`（"WLHV"）✓ |
| 1 version | `1` | 1 ✓ |
| 2 length | `32` | 32 ✓ |
| 文件数据行数 | `32` | == length ✓ |

---

## 8. CLI 与文档一致性（任务第 7 项）—— 有效

- `./build/wlbench_host --help` 输出 8 个分组：`[场景]/[规模]/[传播]/[调度]/[业务]/[PHY]/[分项]/[输出]`，与 `docs/cli.md` 的分组表逐组一致（含 `--seed`、`--preset`、`--heavy-*`、`--result/--heavy-result/--quiet/--json/--repeat/--help|-h`）。
- 废弃开关全部被拒绝并返回 1：
  ```
  未知参数: --phy-fft-cgra   EXIT=1
  未知参数: --soc-check      EXIT=1
  未知参数: --bench-split    EXIT=1
  ```
- **重要澄清**：`--heavy-result` 在新契约中**不是废弃开关**，而是合法的输出文件路径开关（`docs/cli.md:17,30`、`docs/architecture.md §5.2` 明确保留）。实测传旧地址值 `0x80320000` 会被当作普通文件名写入（`/tmp/0x80320000`），exit 0——**旧的 SoC 地址约定已移除，这是正确行为，不计为缺陷**。真正的废弃项（`--phy-fft-cgra`、`--soc-check`）已被正确拒绝。

---

## 9. 两种 PHY 变体（任务第 8 项）—— ❌ 发现源码 Bug

| 检查 | 命令 | 退出码 |
|---|---|---|
| Q16 构建 | `make clean && make WL_PHY_Q16=1` | 0 ✓（编译行含 `-DWL_PHY_Q16=1`，源文件含 `src/wl_phy_fixed.c`） |
| Q16 完整门禁 | `make WL_PHY_Q16=1 test` | **2 ✗** |
| Q16 PHY 自检 | `make WL_PHY_Q16=1 phy` | **2 ✗** |
| Q16 重负载自检 | `make WL_PHY_Q16=1 heavy` | 0 ✓ |
| Q16 host 主链路 | `./build/wlbench_host ... --result /tmp/q16_result.txt` | 0 ✓ |
| Q16 结果布局 | 同上结果文件 | magic `0x574C4243` / version `3` / length `244` / 数据行 `244` / `flags=3`（bit0 PHY + bit1 Q16）/ 字段 `0..243` 与浮点一致 ✓ |
| 浮点恢复回归 | `make clean && make && make test` | 0 ✓ |

失败证据（`make WL_PHY_Q16=1 test` 与 `make WL_PHY_Q16=1 phy` 均触发）：

```
cc -O2 -std=c11 -Wall ... -DWL_PHY_Q16=1 -Iinclude -o build/phy_selftest \
    src/wl_phy.c src/wl_config.c ... src/wl_crc.c src/phy_selftest.c
/usr/bin/ld: wl_mac.c:(.text+0x774): undefined reference to `wl_phy_init_fx'
/usr/bin/ld: wl_mac.c:(.text+0x96b): undefined reference to `wl_q16_link'
/usr/bin/ld: wl_mac.c:(.text+0x180e): undefined reference to `wl_q16_link'
collect2: error: ld returned 1 exit status
make: *** [Makefile:42: build/phy_selftest] Error 1
```

影响面诊断（QA 未改任何仓库源码，仅用 `/tmp` 临时产物验证）：

- 绕过断开的 `phy_selftest` 目标后，Q16 host 下的 `check.py --selftest`、`heavy_check.py`、`ref_model.py --selftest`、`ref_model.py` **全部 exit 0**（含 `heavy golden: PASS`、`ref_model: 0 failures, 0 warnings`）。
- 手动把 `src/wl_phy_fixed.c` 加入 `phy_selftest` 链接（`gcc ... -DWL_PHY_Q16=1 ... src/wl_phy.c $CORE src/wl_phy_fixed.c src/phy_selftest.c`）→ 链接 exit 0，自检运行 exit 0（`SELFTEST PASS`）。

**结论**：根因是构建脚本漏把 Q16 定点源加入 `phy_selftest` 的源文件集；修复范围仅限 Makefile，数值与契约本身无缺陷。

---

## 10. 静态残留与 README（任务第 9 项）—— 有效

grep 模式：`GPCP|CGRA|SoC|0x80320000|\b232\b|\b216\b|\b56\b`

| 扫描范围 | 结果 |
|---|---|
| `include/`、`src/`、`testbench/`、`tools/`、`eval/` | **0 命中** |
| `Makefile`、`README.md`、`.gitignore` | **0 命中** |
| `docs/` | 仅 `architecture.md`、`prd.md` 命中（历史沿革/迁移说明，按任务要求排除）；其余 7 篇（`api/cli/result-contract/scenarios-and-scoring/correctness/phy-variants/heavy-kernels`）**0 命中** |

- 外部历史仓 `GPCP_RTL/`、`cgracc/`、`vp/` 各有独立 `.git` 且被 `.gitignore` 排除，不属于本次交付范围，未计入。
- `README.md` = **104 行**，落在 100–130 行要求内 ✓。

---

## 11. 问题清单与智能路由

| # | 分类 | 文件:行号 | 复现命令 | 期望 | 实际 | 路由 |
|---|---|---|---|---|---|---|
| P1 | **源码 Bug（Makefile）** | `Makefile:20`（`SRC_PHY` 定义漏加 Q16 源），触发于 `Makefile:42`（`$(PHYTEST)` 链接规则） | `make clean && make WL_PHY_Q16=1 test` | exit 0，Q16 门禁全绿 | exit 2，`ld: undefined reference to wl_phy_init_fx / wl_q16_link` | **Engineer** |

**修复建议（供工程师参考；QA 遵守约定未改源码）**：在 `Makefile` 的 `SRC_PHY` 定义后追加与 `SRC` 同样的条件：

```make
SRC_PHY   := src/wl_phy.c $(CORE) src/phy_selftest.c
ifeq ($(WL_PHY_Q16),1)
SRC_PHY   += src/wl_phy_fixed.c
endif
```

其余检查项（主线门禁 8 条、契约漂移、确定性、三套检查器空转、评分器 4 个边界、自描述数值、CLI/文档一致性、静态残留、README 行数）**全部通过，无需修复**。测试代码本身未发现错误（QA 自写探针脚本均按预期工作），故无 QA 自修项。

---

## 12. 总体结论

- **第 1 轮结果**：浮点主线与全部负例验证通过；唯一失败为 Q16 变体的 `make test` / `make phy` 链接错误（P1）。
- **总体结论：FAIL（暂未通过）**
- **路由判定：Engineer**（源码/构建脚本 Bug，需工程师修复 `Makefile:20`；QA 不自行修改源码）。
- **第 2 轮回归计划**（待 P1 修复后执行）：
  1. `make clean && make WL_PHY_Q16=1 && make WL_PHY_Q16=1 test && make WL_PHY_Q16=1 phy` → 期望全 exit 0；
  2. 复核 Q16 结果字仍为 244 字、magic/version/length 不变、`flags bit1=1`；
  3. 浮点 `make clean && make && make test` 确认无回归；
  4. 若第 2 轮仍失败，按约定停止并将遗留问题列为 Known Issues，不进入第 3 轮。

---

## 附录：QA 临时脚本

`build/qa_probe.sh`、`qa_drift.sh`、`qa_score.sh`、`qa_checkmut.sh`、`qa_q16.sh`、`qa_q16_confirm.sh`。
均位于 gitignored 的 `build/` 目录，未污染工作树；`include/wlbench.h` 的漂移注入已用 `git checkout` 恢复，验证结束时 `git status --short` 为空。

---

## 13. 第 2 轮回归（P1 修复确认）

> 执行基线：HEAD `0396432`（`refactor: restore wlbench/ subdirectory and fix Q16 selftest link`）。
> 目录变化：全部交付物已从仓库根 `git mv` 回 `<repo>/wlbench/`；第 1 轮报告随入库成为 `wlbench/docs/qa-report.md`。
> 修复核对：`wlbench/Makefile:21-23` 现为 `ifeq ($(WL_PHY_Q16),1) SRC_PHY += src/wl_phy_fixed.c endif`，与第 1 轮给出的修复建议一致。
> 本轮**不做全量负例**，只做回归确认；第 1 轮全文（§1–§12 及附录）保留不动。

### 13.1 Q16 变体门禁（P1 直接回归）

| 命令 | 退出码 | 关键证据行 |
|---|---|---|
| `make clean` | 0 | `rm -rf build` |
| `make WL_PHY_Q16=1` | 0 | `cc ... -DWL_PHY_Q16=1 ... -o build/wlbench_host ... src/wl_phy_fixed.c` |
| `make WL_PHY_Q16=1 test` | **0** | 链接行 `... -o build/phy_selftest ... src/phy_selftest.c src/wl_phy_fixed.c`；`contract-check: PASS (244 result words, 27 heavy fields)`；`selftest: PASS`（9 变异）；`heavy golden: PASS`；`ref_model: 0 failures, 0 warnings` |
| `make WL_PHY_Q16=1 phy` | **0** | `SELFTEST PASS`（FFT/IFFT、星座功率、AWGN BER、BLER 瀑布全绿） |

**P1 判定：已修复。** 第 1 轮的 `undefined reference to wl_phy_init_fx / wl_q16_link` 与 `make: *** [Makefile:42: build/phy_selftest] Error 1` 不再出现；`phy_selftest` 链接行已包含 `src/wl_phy_fixed.c`。

### 13.2 Q16 结果字复核

`./build/wlbench_host --scenario mixed --slots 50 --seed 1 --quiet --result /tmp/q16r.txt` → exit 0：

| 项 | 实测 | 期望 |
|---|---|---|
| magic | `0x574C4243` | `0x574C4243` ✓ |
| version | `3` | 3 ✓ |
| length | `244` | 244 ✓ |
| flags | `3`（bit0=PHY 启用 + bit1=Q16） | bit1=1 ✓ |
| 数据行数 | `244` | == length ✓ |
| 字段名 | `0 magic` … `243 phy_reserved` | 与浮点一致 ✓ |

交叉比对：`cmp /tmp/q16_names.txt /tmp/float_names.txt` → **exit 0**（244 个字段名逐行一致）；`cmp /tmp/q16_head.txt /tmp/float_head.txt` → **exit 0**（注释行 + 0/1/2 三字一致：`0 1464615491` / `1 3` / `2 244`）。两种 PHY 变体布局/长度完全一致，仅数值精度不同。

### 13.3 浮点无回归

| 命令 | 退出码 | 关键证据行 |
|---|---|---|
| `make clean` | 0 | `rm -rf build` |
| `make` | 0 | `cc ... -o build/wlbench_host ...`（不含 `-DWL_PHY_Q16=1`，不含 `wl_phy_fixed.c`） |
| `make test` | 0 | `contract-check: PASS`；`selftest: PASS`；`heavy golden: PASS`；`ref_model: 0 failures, 0 warnings` |
| `make contract-check` | 0 | `contract-check: PASS (244 result words, 27 heavy fields)` |

### 13.4 仓库状态

- `git status --short` → 空（工作树干净）。
- `wc -l wlbench/README.md` → **104 行**（仍在 100–130 区间）。
- `git log --oneline -1` → `0396432 refactor: restore wlbench/ subdirectory and fix Q16 selftest link`。
- 环境噪音仍为 WSL 跨平台 `Clock skew detected` 警告，非代码缺陷。
- 本轮临时脚本 `wlbench/build/qa_round2.sh`，位于 gitignored 的 `build/` 目录，未污染工作树。

### 13.5 第 2 轮结论（最终）

- P1（Makefile Q16 链接缺源）**已修复并验证**；浮点主线无回归；Q16 与浮点布局一致；仓库状态与 README 行数合规。
- 未发现新问题，Known Issues：**无**。
- **最终总体结论：PASS**
- **最终路由判定：NoOne**

> 说明：§12 的 `FAIL / Engineer` 是**第 1 轮暂定结论**，已被本节第 2 轮结论取代；两轮上限已用满，验证到此结束。
