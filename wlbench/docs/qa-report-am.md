# wlbench AM 分层重构 —— 独立验证报告（QA）

> 验证人：严过关（Yan，QA Engineer）
> 验证对象：**wlbench AM 分层重构**（`core/` + `programs/` + `am/`），HEAD `a5d6a82`，7 次新提交（`30ecaf8` → `a5d6a82`）
> 验证性质：**独立复验 + 负例注入**。不采信施工方自报结论：全部门禁由 QA 亲手从 `rm -rf build` 重跑，
> 并另写 6 组负例证明"门禁真的会红"，避免橡皮图章式重跑。
> 轮次：**第 1 轮（终轮）**。未发现源码功能缺陷；3 项 P3 级（非阻塞）问题记录在 §14。
> 设计依据：`docs/architecture-am.md`、`docs/prd-am.md`、`docs/am.md`。

---

## 1. 验证环境

| 项 | 值 |
|---|---|
| 仓库 | `<repo>/wlbench`（WSL 路径 `/mnt/d/Data/GPCP/wlbench`），独立 git |
| HEAD | `a5d6a82` fix(T05): VP 子 make 必须显式传 BUILD，wl_emitf 支持大写 %X |
| 验证前/后工作树 | **clean**（`git status --porcelain` 0 行；唯一新增文件为本报告） |
| 外部平台仓库 | `<repo>/vp`（VP 模型 + `tests/test_vp.py`） |
| 执行环境 | WSL Ubuntu-22.04；`cc`/`g++` 12.3.0；GNU Make 4.3；Python 3.10.12；kernel 6.18.58.1-microsoft-standard-WSL2 |
| 调用方式 | Windows Git Bash 无 gcc/make，全部经 `wsl -d Ubuntu-22.04 -- bash -lc '...'` |
| 环境噪音 | `Clock skew detected` / `File 'build' has modification time ... in the future`（`/mnt/d` 跨平台时间戳差异），非代码缺陷；不影响任何退出码 |
| QA 脚本/日志 | `build/qa/*.sh`（gitignored）+ 一份副本 `/root/wlqa/logs/`（33 个日志文件） |

**编译驱动器实测说明**：`Makefile:17` 写 `CC ?= gcc`，但 GNU Make 预定义 `CC=cc`，`?=` 不覆盖，
因此实际编译驱动器是 **`cc`**（Ubuntu 上 `cc` → `gcc 12.3.0`，行为等价）。见 §14 问题 **I4**。

---

## 2. 验收目标逐条结论

| # | 验收目标 | 结论 | 关键证据 |
|---|---|---|---|
| 1 | 核心零 main / 零 I/O | **PASS** | 源码级 + 符号级双重复核；`nm` 443 个定义符号中无 `main`/I-O 族 |
| 2 | 平台可插拔 | **PASS** | 两个 `am` 实现导出符号集合**完全相同**（各 7 个：4 原语 + init + cleanup + main） |
| 3 | 程序跨平台不变（host vs VP 244 字） | **PASS** | `make am-cross`：33 用例 / 0 不一致；另用自写程序独立复现逐字一致 |
| 4 | 输出逐字一致（30ecaf8 基线 vs 现在） | **PASS** | `make am-ab`：33 用例 / 0 不一致；3 个用例手工 `cmp` 全相同 |
| 5 | C++17 兼容 / C11 零警告 | **PASS** | `include/` 全部 **10** 个头 × (g++ C++17, gcc c11) 双向 0 警告（超出"8 个"要求） |
| 6 | 无动态内存 | **PASS** | `core/`+`programs/`+`am/` 全仓 0 处 malloc 族（源码级 + 审计脚本双重） |
| 7 | 全门禁 11 个目标 exit 0 | **PASS** | 见 §3 退出码表（`make`/`phy`/`heavy`/`test`/`gate`/`contract-check`/`names`/`am-check`/`am-audit`/`fmt-selftest`/`am-ab`） |
| 8 | 契约零漂移（244 字 / schema 4 / `testbench/`+`eval/` 零 diff） | **PASS** | `contract-check: PASS (244 result words, 27 heavy fields)`；`git diff --stat 30ecaf8..HEAD -- testbench/ eval/` **为空** |

**总体结论：PASS**（附 3 项 P3 非阻塞记录，见 §14）。**路由判定：NoOne**（无需 Engineer 返工；P3 项由主理人决定是否排期）。

---

## 3. 干净重建 + 全门禁（第 1 项）

`rm -rf build` 后 `make` 全量重编（**18 条编译/链接命令**），随后逐目标执行，真实退出码如下：

| 目标 | 退出码 | 关键证据行（原始输出摘录） |
|---|---|---|
| `make` | **0** | `cc -O2 -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off -Iinclude -Icore -Iprograms -Iam/common -c core/wl_phy.c -o build/core/wl_phy.o` … 共 18 条，**零警告零错误** |
| `make phy` | **0** | `SELFTEST PASS`；`[ OK ] FFT 4096 点 vs 朴素 DFT  max\|d\| = 6.177e-12 (阈值 1e-09)`；`[ OK ] 满带宽单链路 fft_ops = 688128（运行期累加）` |
| `make heavy` | **0** | `SELFTEST PASS`；`[ OK ] 宽 FFT 对拍（radix-2/3/5）` / `[ OK ] 3GPP BG2 LDPC 编解码对拍` / `[ OK ] MMSE MIMO 无噪/高 SNR 恢复` / `[ OK ] 非法配置错误码` |
| `make test` | **0** | `contract-check: PASS (244 result words, 27 heavy fields)`；`selftest: PASS`（11 变异全捕获）；`heavy golden: PASS`（`base fft golden=8694f1ba got=8694f1ba` 等 12 行）；`ref_model: 0 failures, 0 warnings (strict=False)` |
| `make gate` | **0** | `GATE default PASS` / `GATE overload PASS` / `gate: PASS`；`GATE nr-full PASS`（`det=OK`）/ `gate: PASS` |
| `make contract-check` | **0** | `contract-check: PASS (244 result words, 27 heavy fields)` |
| `make names` | **0** | `0 magic` … `243 phy_ldpc_iters`，恰 **244** 项，无重号无断号 |
| `make am-check` | **0** | `AM-SMOKE PASS`；`OK putch 逐字符顺序` / `OK putstr 与 putch 等价` / `OK halt(0) 退出码` / `OK halt(7) 退出码` → `AM-CHECK PASS` |
| `make am-audit` | **0** | 6 组判据全 OK → `AM-AUDIT PASS`（详见 §7） |
| `make fmt-selftest` | **0** | `fmt-selftest: 321179 例, 0 处不一致` → `FMT SELFTEST PASS` |
| `make am-ab` | **0** | `am-ab: 33 个用例, 0 处不一致` → `AM-AB PASS` |

**旁注**：`make am-cross` 在"干净树、尚未 `make vp`"时按设计以 **exit 2** 报
`缺少 VP 可执行: build/vp/gpcp-vp（先 VP_ROOT=<path> make vp，或用 VP_BIN=<path> 指定）`；
执行 `make vp` 后 `make am-cross` **exit 0**（`33 个用例, 0 处不一致`）。此为**已文档化的前置条件**
（`Makefile:271-277` 注释、`docs/architecture-am.md`）。但由此暴露一个可用性问题 → §14 问题 **I1**。

---

## 4. 负例 A（最关键）：核心隔离 —— 只用 `core/*.o` + 平台层 + 自写程序

**目的**：证明"换程序 / 换平台不需要改核心"，即核心（和平台层）**不含对 `programs/` 的任何依赖**。

**做法**：QA 自写最小第三方程序 `build/qa/my_prog.c`（`build/` 为 gitignored，**不污染仓库**）：
只 `#include "wlbench.h"` + `#include "wl_am.h"`，实现
`wl_program_main` = `wl_config_default → wl_config_validate → wl_state_init → wl_run_to_end → wl_result_pack → 打印 244 字 → return 0`，
整数输出用自写 `emit_u32`（只经 `wl_am_putch/putstr`，**不链接 `wl_emit`/`wl_fmt`/`wl_report`**）。

链接命令（**显式列出，无任何 `programs/` 目标文件**）：

```bash
cc -O2 -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off \
   -Iinclude -Icore -Iprograms -Iam/common \
   -o build/qa/my_prog_host \
   build/qa/my_prog.c \
   am/common/am_sink.c am/host/am_host.c \
   build/core/*.o
```

| 检查 | 结果 |
|---|---|
| 链接 | **`LINK_EXIT=0`，零警告**（引用 `am_sink` 是因为它属于平台层 `am/common`，模型/落点路由都在平台侧；`programs/` 全程未参与） |
| 目标文件中 `programs/` 来源符号数 | **0** |
| 运行 | `RUN_EXIT=0`，输出 **245 行**（1 头 + 244 字） |
| 与官方二进制 `wlbench_host --quiet --result` 比对 | **逐字一致**（`CORE-ISOLATION PASS`） |
| 落点标签协议旁证 | 同一 `my_prog` 不打 `# am-block` 标签时，`--result` 落点文件为 **0 字节**，全部走默认 sink(stdout) —— 与 `wl_am.h:57-69` 的"标签可选协议"描述一致 |

**判读**：核心与平台层对 `programs/` **零链接依赖**；第三方程序只靠"核心公开 API + 4 原语"就能产出与官方
**逐字相同**的 244 字结果。核心隔离成立。

---

## 5. 负例 B：平台互换 —— 同一个 `my_prog.c` 换 `am/vp`

**做法**：`my_prog.c`、`am/common/am_sink.c`、`am/vp/am_vp.c` 各自用 `cc` 编译成 `.o`，
再以 `g++ -std=c++17` 与**同一批 `build/core/*.o`** + VP 模型静态库 `libgpcp_vp.a` 链接。
**程序与核心一行未改**，只把 `am/host` 目录换成 `am/vp`。

| 检查 | 结果 |
|---|---|
| VP 模型库构建 | `cd ../vp && make lib` → exit 0（`ar rcs build/libgpcp_vp.a build/gpcp_vp.o`） |
| 3 个 C 翻译单元编译 | 全部通过，**零警告** |
| 链接（g++ 担任驱动程序，因模型是 C++） | **`LINK_EXIT=0`** |
| 运行 | `VP_RUN_EXIT=0`，245 行 |
| host 版 vs vp 版输出 | **逐字一致**（`PLATFORM-SWAP PASS`） |

**判读**："平台可插拔"在**源码层**可验证：同一份程序 + 同一份核心，换 `am/` 目录即换平台，
244 字逐字不变。VP 侧环境**具备并已实测**（非"未能验证"）。

---

## 6. 负例 C：`am-ab` 真实性（手工抽查 + 单字符篡改）

### 6.1 手工抽查 3 个用例（不信 `make am-ab` 的 PASS）

基线二进制 `build/baseline/wlbench_host_base` 由 `Makefile:157-169` 用
`git worktree add --detach 30ecaf8` 现场重建（**不是历史产物**），QA 逐字节 `cmp`：

| 用例 | 参数 | exit(base/new) | stdout | `--result` | `--json` | `--heavy-result` |
|---|---|---|---|---|---|---|
| nr-full 5 槽 | `--preset nr-full --seed 1 --slots 5` | 0/0 | 相同 | 相同（245 行 / 245 行） | 相同（16 行） | 相同（33 行） |
| default 200 槽 | `--preset default --seed 1 --slots 200` | 0/0 | 相同 | 相同（245 / 245） | 相同 | 相同 |
| overload + heavy | `--preset overload --seed 3 --slots 7 --heavy on` | 0/0 | 相同 | 相同（245 / 245） | 相同 | 相同 |

### 6.2 单字符篡改负例

把 `nr-full 5 槽` 的**新**二进制造出的 `.res` 里第 6 行 `5 5` 改成 `5 6`：

```
7c7
< 5 5
---
> 5 6
```

`cmp` 立刻检出差异 —— 比较路径对"单字符"敏感。

### 6.3 端到端负例：伪造会篡改落点的 binB

构造 `evil_binB.sh`（先真实运行 `wlbench_host`，再把 `--result` 落点里**第 1 个数字**翻一位），
用它当 binB 跑 `tools/am_ab_diff.sh --quiet-only`：

```
EVIL_AM_AB_EXIT=1  (期望 1)
am-ab: 32 个用例, 27 处不一致
AM-AB FAIL
```

**判读**：`am-ab` 不是空转 —— 它对落点内容的真实差异会判 FAIL（27/32 处命中）。
`make am-ab` 的 `33 用例 / 0 不一致` 结论可信。

---

## 7. 负例 D：`am-audit` 真实性（污染注入）

### 7.1 三条判据手工独立复核（比 `tools/am_audit.sh` 的更宽正则）

| 手工命令 | 结果 |
|---|---|
| `nm -A build/libwlbench.a \| grep -w main` | 空（grep exit 1） |
| `grep -rnE '\b(printf\|fprintf\|snprintf\|fopen\|clock_gettime\|exit)\(' core/` | 空（exit 1） |
| `grep -rnE '\b(malloc\|calloc\|realloc\|free\|strdup)\b' core/ include/ programs/ am/` | 空（exit 1） |

符号级复核：`libwlbench.a` 内 **443** 个定义符号，其中**无** `main`/`printf`/`fopen`/`clock_gettime`/`exit`/`malloc`。

### 7.2 污染注入负例

在 `core/wl_crc.c` 末尾临时追加 `static void qa_neg_io(void) { printf("x"); }`：

```
[2] core/ 零 main / 零 I-O / 零时间
  OK   core/ 无 main 定义
  FAIL core/ 含 I-O 调用
core/wl_crc.c:104:static void qa_neg_io(void) { printf("x"); }
...
NEG_AUDIT_EXIT=2 (期望非 0)
```

`git checkout -- core/wl_crc.c` 还原后重跑：`RESTORED_AUDIT_EXIT=0`（`AM-AUDIT PASS`），
`git status --porcelain` 0 行。

**判读**：`am-audit` 不是空转，污染能被定位到 **文件:行号**。

---

## 8. 第 5 项：C++17 / C11 契约头零警告

对 `include/` 下**全部 10 个头**（`wl_am.h`/`wl_compat.h`/`wl_heavy.h`/`wl_ldpc.h`/`wl_ldpc_bg2.h`/
`wl_ldpc_golden.h`/`wl_phy.h`/`wl_phy_fixed.h`/`wl_program.h`/`wlbench.h`）各建独立翻译单元：

```bash
g++ -std=c++17 -Iinclude -Icore -Iprograms -Iam/common -Wall -Wextra -Wpedantic -x c++ -c -o /dev/null -
gcc -std=c11   -Iinclude -Icore -Iprograms -Iam/common -Wall -Wextra -Wpedantic -x c   -c -o /dev/null -
```

**结果：10 × 2 = 20 次编译，全部 `0 警告 / 0 错误`**（`TOTAL_HEADER_FAILS=0`）。

**负例验证检测有效**：把 `_Static_assert(1, "x");` 交给 `g++ -std=c++17` 会产生
`error: expected constructor, destructor, or type conversion before '(' token` ——
说明这套命令确实能抓到 `wl_phy.h` 曾经的 `_Static_assert` C++ 不兼容问题（`docs/architecture-am.md:294` 的 B5 断点）。

文档 §5 的 4 条验收命令逐条复跑：`E1=0 E2=0 E3=0 E4=0`。

---

## 9. 第 6 项：`fmt-selftest` 有效性 + 手工陷阱值

### 9.1 确实与 glibc `snprintf` 对拍（读源码确认，非黑盒）

`programs/selftests/fmt_selftest.c`：

- 文件头明确写"拿 glibc 当裁判"，`cmp_fixed/cmp_sci/cmp_g/cmp_u64/cmp_i64/cmp_hex`
  统一走 `snprintf(exp, ...)` vs `wl_fmt_*(got, ...)` + `strcmp`（:56-98）；
- 覆盖：`%.Nf` N=0..6 + ± 号 × 33 个陷阱值；`i/10000` 全扫 0..40000（**精确 0.5 平局**加倍）；
  ±`i/1000` 带 `%+`；20 万随机量级；`%.Ne`；`%g`（slots × slot_ms 网格 + 2 万随机）；整数边界（含
  `18446744073709551615ull` / `INT64_MIN`）；2000 个随机 hex；
- 实测 `321179 例, 0 处不一致` —— 与源码覆盖面自洽（不是空循环）。

### 9.2 经典陷阱值手工对比（QA 自写 `qa_fmt_spot.c`，`snprintf` 与 `wl_fmt_*` 并排打印）

| 值 | 格式 | snprintf | wl_fmt | 判定 |
|---|---|---|---|---|
| `0.125` | `%.1f` / `%.2f` | `0.1` / `0.12` | `0.1` / `0.12` | SAME |
| `0.125` | `%g`(6) | `0.125` | `0.125` | SAME |
| `2.675` | `%.2f` / `%.3f` | `2.67` / `2.675` | 同 | SAME |
| `4096.455` | `%.2f` / `%.3f` | `4096.45` / `4096.455` | 同 | SAME |
| `-0.0` | `%.1f` / `%.0f` / `%+.2f` | `-0.0` / `-0` / `-0.00` | 同 | SAME（负号未丢） |
| `1e-5` | `%.2f` / `%.6f` / `%.2e` | `0.00` / `0.000010` / `1.00e-05` | 同 | SAME |
| `2.5` / `3.5` | `%.0f` | `2` / `4` | 同 | SAME（取偶） |
| `0.05` / `0.15` | `%.1f` | `0.1` / `0.1` | 同 | SAME |

`DIFF 行数: 0`。**格式化对拍有效，且覆盖了最容易写错的取偶平局与负零。**

---

## 10. 第 7 项：落点与输出契约

| 子项 | 结果 |
|---|---|
| `--quiet --result f` 行数 | **245**（1 行头 `# wlbench result v4: index value` + 244 行）；首列恰为 `0..243` 各一次；244 个值全在 `[0, 2^32-1]`；文件以 `243 20095\n` 结尾 |
| `--quiet` 无落点 | **stdout 0 字节 / stderr 0 字节**（exit 0） |
| `--heavy-result` 单给时仍跑 heavy | 产出 **33 行**（1 头 + 32 字）；与显式 `--quiet --heavy on --heavy-result` 的 heavy 块**逐字一致**；32 个字中 22 个非零；`base fft golden=8694f1ba got=8694f1ba` 对齐官方 golden |
| `--json` 可被 `eval/score.py` 读取 | `json.load` 成功，14 个键；`score.py --correct 1` 正常出分（`score 100.00 PASS`） |
| `--json` + `score.py --correct-json` | 可解析、exit 0；但 `"correct": null` → `bool(None)=False` → `correct=False, score 0.00 FAIL`（见 §14 问题 P2，**既有行为，`eval/` 零 diff**） |

---

## 11. 第 8 项：错误路径退出码

| 场景 | 期望 | 实测 | 首行输出 |
|---|---|---|---|
| 未知参数 `--no-such-option 1` | 1 | **1** | `未知参数: --no-such-option` |
| 缺参数值 `--slots`（无值） | 1 | **1** | `缺少参数值: --slots` |
| 非法配置 `--slots 0` | 1 | **1** | `配置非法: slots must be >= 1` |
| 非法配置 `--nr-prb 9999` | 1 | **1** | `配置非法: nr-prb out of range` |
| 落点不可写 `/proc/nonexistent/x` | 1 | **1** | `wlbench: 无法写入 /proc/nonexistent/x` |
| 落点不可写 `/tmp`（目录当文件） | 1 | **1** | `wlbench: 无法写入 /tmp` |
| `--help` | 0 | **0** | `wlbench —— 独立通用无线协议 benchmark` |
| `--am-help` | 0 | **0** | `wlbench am/host —— host 平台层帮助（4 原语：putch/putstr/halt/uptime_us）` |
| 正常跑 `--slots 2 --quiet` | 0 | **0** | （空） |

**9/9 全部符合。** 注意 `--am-help` 由**平台层**处理（走 `wl_am_init` 返回 1 的路径），
说明"平台参数被平台摘除、程序层看不到"的分层语义在运行期也成立。

---

## 12. 第 9 项：Q16 变体

| 检查 | 结果 |
|---|---|
| `make WL_PHY_Q16=1` | **exit 0**（产物落 `build/q16/`，与浮点 `build/` 隔离，符合 `Makefile:13-16` 的变体隔离设计） |
| `make WL_PHY_Q16=1 test` | **exit 0**；`SELFTEST PASS`；`ref_model: 0 failures, 1 warnings` |
| 那条 warning 的内容 | `[WARN] Q16 变体暂不支持 NR 满带宽：LDPC 口径为 0（仍走 Viterbi）` |
| 该 warning 是否本次引入 | **否**。位于 `testbench/ref_model.py:193`，最近改动提交 `c26839a`，且 `git merge-base --is-ancestor c26839a 30ecaf8` → **重构前既有**；`git diff --stat 30ecaf8..HEAD -- testbench/` **为空** |
| `gate` 未跑 Q16 是否新引入的规避 | **否**。`git show 30ecaf8:Makefile` 的 `gate:` 目标与当前 `Makefile:231-237` **逐字相同**（`diff` 无输出）；`gate` 只针对 `$(HOST)`，Q16 需另带 `WL_PHY_Q16=1` 单独跑 —— 重构前后一致 |
| 补充实测（QA 追加） | `make WL_PHY_Q16=1 gate` **exit 0**（`GATE default/overload/nr-full PASS`）。即"nr-full 不支持"不是硬失败，而是**降级通过 + 警告** |

**判读**："既有理由"成立（不是新引入的规避），但表述需精确化：Q16 的 nr-full 是
"**LDPC 口径为 0 的降级通过**"，不是"跑不起来"。因此**用 Q16 gate 的绿灯当门禁证据会高估覆盖率**
（LDPC 路径实际未被验证）→ 记录为 §14 问题 P3。

---

## 13. 第 10 项：VP 可用性

| 命令 | 退出码 | 证据 |
|---|---|---|
| `cd ../vp && make` | **0** | `g++ -std=c++17 -O2 -Wall -Wextra build/gpcp_vp.o build/am_vp.o build/am_sink.o .../libwlbench_prog.a .../libwlbench.a -o build/gpcp-vp`（零警告） |
| `cd ../vp && make check` | **0** | 见下 |
| `cd wlbench && make PLATFORM=vp` | **0** | 委托外部仓库构建并落到 `build/vp/gpcp-vp`（159104 字节） |
| `make am-cross`（host vs VP） | **0** | `am-ab: 33 个用例, 0 处不一致` → `AM-AB PASS` |

`make check` 的三行原始输出：

```
PASS ISA: 6 random programs, spad bit-exact vs imemsim
PASS counters: cycles=3395, ledger array=3 DMA=1584 wait=96 CPU=1808
PASS wlbench: 5 slots seed=1, 245 result words bit-exact
```

**判读**：VP 侧**环境具备、构建与对账全部通过**，244 字逐字一致。

> **口径澄清（QA 复核，非缺陷）**：上面第三行的 `245 result words` 实际是**结果文件的 245 行**（1 行头 + 244 字）。
> 依据 `../vp/tests/test_vp.py:130-133`：`a = base.read_text().splitlines()` → `assert a == b` →
> `print(f"... {len(b)} result words ...")`，即 `len(b)` 是**行数**而非字数。契约字数是 **实现常量 244**
> （`contract-check: PASS (244 result words, ...)`）。这是 **VP 仓库侧一句提示文案的口径不严**（`../vp/tests/test_vp.py:133`），
> 不在本次 wlbench 改造范围内，也不影响对账本身（对账比的是整文件逐行相等）。记入观察项 I6。

---

## 14. 问题清单与智能路由

**结论先行：无源码功能缺陷（无 P1/P2 阻塞项）。下表 6 行 = 3 项 P3（I1/I2/I3）+ 1 项 P4（I4）+ 2 项观察（I5/I6，其中 I6 在 wlbench 仓外），均为"可用性/文档/既有债"，路由 NoOne（不返工），交主理人决定是否排期。**

| # | 严重度 | 分类 | 文件:行号 | 复现 | 期望 | 实际 | 路由 |
|---|---|---|---|---|---|---|---|
| I1 | **P3** | **可用性（本次引入）**：`gate-am` 号称"一键门禁"，但在干净树上必然失败（`gate-am` 由本次提交 `0413040` 新增，`git show 30ecaf8:Makefile \| grep -c gate-am` → `0`） | `Makefile:274-277`（`am-cross` 无对 `vp` 的依赖）、`Makefile:288-293`（`gate-am`） | `rm -rf build/vp && make gate-am` | exit 0（一键即绿） | **exit 2**：`缺少 VP 可执行: build/vp/gpcp-vp`；前置顺序 `AM-AUDIT PASS`/`AM-CHECK PASS`/`FMT SELFTEST PASS`/`AM-AB PASS` 均已通过，只在最后一步 `am-cross` 断。`make vp` 后再跑 → exit 0 | Engineer（非阻塞建议） |
| I2 | **P3** | **既有债**：`--json` 的 `"correct": null` 经 `score.py --correct-json` 被判成 `False`（score 0 / FAIL），而非 `UNVERIFIED` | `eval/score.py:148-155`（`return bool(data.get("correct"))`） | `wlbench_host --quiet --json s.json --result s.res --slots 5` 后 `python3 eval/score.py --cycles c.txt --slots 5 --clock-mhz 500 --correct-json s.json --result s.res` | `correct=None` → `UNVERIFIED` 分支 | `correct=False ... score 0.00 FAIL` | 记录（`eval/` 属"零 diff"契约区，改动需 Architect 决策，不建议本轮动） |
| I3 | **P3** | **文档不符**：注释说 heavy 落点"32 行"，实测 33 行 | `tools/am_ab_diff.sh:15`（`--heavy-result 落点文件（32 行）`） | `build/wlbench_host --quiet --heavy-result f && wc -l f` | 注释写"33 行（1 头 + 32 字）" | 实测 **33 行**（`# wlbench heavy result v2` + 32 字） | Engineer（改注释即可） |
| I4 | **P4** | **构建脚本意图未生效** | `Makefile:17`（`CC ?= gcc`） | `make -p \| grep '^CC *='` → `CC = cc` | 若意图是"默认用 gcc" | 实际驱动器是 `cc`（GNU Make 预定义 `CC=cc` 使 `?=` 不生效）；行为等价（`cc`→`gcc 12.3.0`） | 记录（无功能影响） |
| I5 | 观察 | **文档口径**：`wlbench.h:7` 写"不使用 libc/libm"，严格讲 core 仍有 4 个编译器发射的外部符号 | `wlbench.h:7` / 任意 core TU | `nm -u build/libwlbench.a \| sort -u` | 建议表述为"不**调用**任何 libc/libm API" | 出现 `memcpy`/`memmove`/`memset`（GCC 对结构体赋值的 builtin 发射）+ `__stack_chk_fail`（Ubuntu 默认栈保护）。**无显式 libc/libm 调用**（§3 源码级 grep 全空） | 记录（等效于既有状态，非回归） |
| I6 | 观察 | **外部仓本文案**：`245 result words` 实为 245 行（1 头 + 244 字） | `../vp/tests/test_vp.py:130-133`（`len(b)` 是 `splitlines()` 长度） | `cd ../vp && make check` | 文案改为 `245 result lines` 或输出 `244 words` | 打印 `245 result words bit-exact`（对账逻辑本身正确，仅提示措辞） | 记录（**wlbench 仓外**，不在本次范围） |

**给 I1 的最小修复建议**（供 Engineer 参考，QA 未改源码）：

```make
# 让"一键门禁"真的能一键：am-cross 缺产物时先委托构建 VP
am-cross: $(HOST) $(VP_BIN)
$(VP_BIN):
	$(MAKE) vp
```

（注意 `VP_BIN` 也允许外部指定，需 `if [ ! -x $(VP_BIN) ]` 分支保留，避免外部指定路径时误触发本地构建。）

---

## 15. QA 自修项（测试代码 bug —— 按约定自己修，未计入返工）

| # | QA 侧错误 | 现象 | 修正 |
|---|---|---|---|
| Q1 | 核心隔离探针首版把 `cfg.slots` 从默认 500 改成 20 | 与官方 `--result`（默认 500）比对时 `config_hash`/`slots` 不同 → 误判 `CORE-ISOLATION FAIL` | 改用默认配置；重跑 → **逐字一致 PASS**（错在断言，不在源码） |
| Q2 | `awk` 判据把结果文件头行也计入"数字首列" | 报 `首列连续性: 实际 244, 期望 245` | 改为 `seq 0 243` 与 `awk 'NR>1{print $1}'` 比对 → `0..243 连续，共 244 行` |
| Q3 | `qa_fmt_spot.c` 的 `printf` 字面量里写裸 `%.1f`/`%.2e` | 编译器 `-Wformat` 警告 `expects a matching double argument` | 字面量里转义为 `%%` → 0 警告，`DIFF 行数: 0` |
| Q4 | 驱动脚本经 Windows Git Bash → `wsl` 传递时，内联命令里的 `$VAR` 被外层 shell 提前展开为空 | 日志误落到 `/`、`${PIPESTATUS[0]}` 取空 | 全部改为 **写成 `.sh` 文件再 `bash file`** 执行；已清理误落文件，最终日志统一在 `build/qa/logs/` 与 `/root/wlqa/logs/` |

---

## 16. 总体结论

- **第 1 轮结果**：验收目标 8/8 **全部 PASS**；11 个门禁目标 **exit 0**；6 组负例（核心隔离、平台互换、
  am-ab 篡改、am-audit 污染、C++ 不兼容、格式陷阱值）**全部按预期给出正确判读**。
  未发现源码功能缺陷，未发现门禁空转。
- **总体结论：PASS**（重构可交付）。
- **路由判定：NoOne**（无 P1/P2 阻塞项；§14 的 I1–I3 为 P3、I4 为 P4、I5/I6 为观察项，均非阻塞，交主理人排期决定）。
- **未进入第 2 轮**（无需返工，按"最多 2 轮"约定在第 1 轮收口）。
- **仓库状态**：`git status --porcelain` 仅本报告 1 个新增文件；源码零改动；
  `include/wlbench.h`、`core/wl_crc.c` 等污染注入点均已 `git checkout` 还原并复核 exit 0。

### 最有价值的三条证据（一句话版）

1. **核心隔离**：自写第三方程序 + `core/*.o` + `am/host` + `am/common`，**不链 `programs/` 一个字**，
   链接成功且 244 字与官方 `--result` **逐字一致**。
2. **平台可插拔**：同一个自写程序换 `am/vp`（C++ 模型），**源码一行未改**，244 字仍逐字一致。
3. **门禁非空转**：`am-ab` 被单字符篡改打成 `27/32 处不一致 → FAIL`；`am-audit` 被一行 `printf` 打成
   `FAIL core/wl_crc.c:104`。

---

## 附录：QA 脚本与日志（均在 gitignored 的 `build/` 下，未污染工作树）

| 脚本 | 用途 |
|---|---|
| `build/qa/final_run.sh` | 终局门禁：`rm -rf build` 干净重建 + 11 目标 + Q16 + 两组关键负例，汇总写 `logs/00_summary.txt` |
| `build/qa/run_gates.sh` / `dump_gates.sh` | 逐目标退出码采集与输出转储 |
| `build/qa/my_prog.c` / `neg_core_isolation.sh` | **负例 A**：核心隔离（只 `core/*.o` + 平台层 + 自写程序），并与官方 `--result` 逐字比对 |
| `build/qa/neg_platform_swap.sh` | **负例 B**：同一程序换 `am/vp` + `libgpcp_vp.a`，host/vp 输出比对 |
| `build/qa/neg_ab.sh` | **负例 C**：3 用例手工 `cmp` + 单字符篡改 + `evil_binB` 端到端负例 |
| `build/qa/neg_audit.sh` | **负例 D**：`core/` 注入 `printf` → 期望 FAIL → `git checkout` 还原 |
| `build/qa/cxx_compat.sh` | 10 个头 × C++17/C11 零警告 + `_Static_assert` 反例 |
| `build/qa/qa_fmt_spot.c` / `symbol_audit.sh` / `am_symbols.sh` | 格式陷阱手工对拍 / 符号级核心审计 / 两个平台符号面比对 |
| `build/qa/io_contract.sh` / `io_contract2.sh` | 落点与输出契约、错误路径退出码 |
| `build/qa/q16_probe.sh` / `gate_am_probe.sh` | Q16 门禁真实行为、`gate-am` 干净树行为、`make PLATFORM=vp` |
| `build/qa/collect.sh` | 日志归集与仓库状态复核 |
| 日志 | `build/qa/logs/`（另存一份 `/root/wlqa/logs/`），共 33 个文件 |
