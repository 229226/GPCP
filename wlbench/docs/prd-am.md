# wlbench AM 分层重构 —— 增量 PRD

> **文档性质**：增量。基线为 `docs/prd.md` + `docs/architecture.md`（当前 HEAD `30ecaf8`），本文只描述相对基线的 **delta**，不重写基线内容。
> **项目位置**：`<repo>/wlbench/`（独立 git 仓库，根目录不变）；外部对端 `<repo>/vp/`（架构级虚拟原型）。
> **已拍板决策（不可推翻、不重议）**：
> 1. **AM 单独成目录** `am/`，不把库和 main 混在一起。
> 2. **程序输出纯文本**：程序用 `wl_am_putstr` 自己打印「索引 值」，平台只负责 `putch`/`putstr` 落到终端或文件；**不引入** `wl_am_emit_result` 这类"把数组交给平台"的接口。
> 3. 目标一生一芯 AM 效果：**同一份程序 + 每平台一个 am 实现，换平台只换 `am/<platform>/`**，程序与核心一行不改。
> 4. host 与 VP 都作为 am 实现；VP 真正编译运行并做结果对账，**不再需要弱符号与 stub**。
> 5. AM 原语固定 4 个：`wl_am_putch` / `wl_am_putstr` / `wl_am_halt` / `wl_am_uptime_us`。

---

## 1. 变更背景与必要性

### 1.1 AM 类比：为什么"分层"不是洁癖

一生一芯的 AM（Abstract Machine）把「程序 → 抽象机器 → 具体平台」三段切开：程序只调 AM 接口，平台各自实现 AM，**换机器只换 `am/<platform>/` 目录，程序与库一行不改**。wlbench 现在缺这一层，导致"能否跑起来"取决于链接技巧而不是接口契约。

### 1.2 当前痛点（附代码证据）

| # | 痛点 | 证据（HEAD `30ecaf8`） | 后果 |
|---|---|---|---|
| 1 | `main()` 与核心编在同一可执行体 | `src/host_main.c` 共 **512 行**，同一 TU 内含 `main`(L222)、CLI 解析(L242–384)、`apply_preset`(L45)、JSON 输出(L126)、人类摘要(L156)、`--bench-rx` 计时(L433)、heavy 运行(L459)、结果落盘(L497) | 任何宿主（VP / Verilator / 后端 testbench）想编进 wlbench 就撞 **`main` 符号冲突** |
| 2 | 只能靠弱符号 + stub 打补丁 | `vp/Makefile` L60–69 `--globalize-symbol/--weaken-symbol` 处理 `$(WEAK)`；L79–82 对 `ph_viterbi` 做 globalize+weaken；L74 编 `cgracc/build/wb_mixed/host_stubs.c` 供桩接管 | 构建依赖 `objcopy` 改写符号表，`-fno-inline` 成为隐性前提；GCC 版本一变（x86 GCC12 内联掉 `wl_exp`）桩就静默失效 |
| 3 | 程序与运行器不可分离 | `vp/src/vp_main.cpp` L1–5 自述："复用 `host_main.c` 的参数解析太重（它是 C 文件，且 main 冲突），这里只实现必要参数" | VP 只能跑 4 个参数（`--slots/--seed/--result/--cycles`），`make gate`/`eval/*.py` 的 preset、heavy、`--repeat` 全部跑不了 |
| 4 | 平台能力（时间）硬绑 libc | `src/host_main.c` L7–9 `_POSIX_C_SOURCE`、L446 `clock_gettime` | 裸机/仿真器无法提供该符号，计时路径无法复用 |
| 5 | 头文件不可被 C++ 消费 | `include/wl_phy.h` L56–62 **5 处 `_Static_assert`**，经 `wlbench.h` L16 传递包含 | `vp_main.cpp` 的 `extern "C" { #include "wlbench.h" }` 在 C++17 下直接**编译报错**，VP 连编译都过不去 |

### 1.3 VP 当前"完全跑不了"的具体断点

| # | 断点 | 位置 | 现状 |
|---|---|---|---|
| B1 | 依赖已删除的源文件 | `vp/Makefile` L57、L121 编 `$(WB)/src/wlbench.c` | 文件**不存在**（已确认 `ls` 报 No such file），构建第一步即失败 |
| B2 | 依赖已删除的源文件（定点支路） | `vp/Makefile` L153 编 `$(WB)/src/wl_fft_cgra.c` | 文件**不存在**，`WL_PHY_FIXED=1 WL_PHY_FFT_CGRA=1` 支路必失败 |
| B3 | 旧 API 名 | `vp_main.cpp` L31 `wl_default_config`、L58 `wl_init`、L59 `wl_run`、L60 `wl_result`、L65 `WL_SCHEMA` | 现头文件只有 `wl_config_default`/`wl_state_init`/`wl_run_to_end`/`wl_result_pack`/`WL_RESULT_VERSION`，**无任何旧名别名**，编译即失败 |
| B4 | 旧结果布局假设 | 对账链 `vp/tools/check_rv_vs_soc.py` + `GPCP_RTL/sim/soc/build/wlbench_dump.txt` | 按旧 232 字图比对；现结果字为 **244 字 / schema 4 / 16 字自描述头**，索引错位 |
| B5 | C++17 编译失败 | `include/wl_phy.h` L56–62 | `_Static_assert` 是 C11 关键字，C++ 需 `static_assert`，**5 处全部报错** |
| B6 | main 冲突 + 弱符号补丁 | `vp/Makefile` L88–91 链接 `vp_main.o` + 弱化后的 `wlbench.vp.o` | 靠符号改写维持，非接口契约 |

> 结论：VP 不是"有 bug"，而是**依赖一套已不存在的核心形态**（`wlbench.c` + 旧 API + 旧布局 + C 专用头）。打补丁的边际成本已超过重构成本，而重构方向恰好就是 AM 分层。

---

## 2. 产品目标

| # | 目标 | 判定含义 |
|---|---|---|
| G1 | **核心零 I/O、零 main** | `core/` 与 `include/` 下无 `main`、无 `printf/fprintf/fopen/clock_gettime`、无 `<stdio.h>`；核心是纯计算库 |
| G2 | **平台可插拔** | 换平台 = 换 `am/<platform>/` 目录 + 改 Makefile 一个变量；`programs/` 与 `core/` 零改动 |
| G3 | **程序与核心跨平台不变** | 同一份程序源码分别与 `am/host`、`am/vp` 链接，产出结果字逐值一致；差异只在 am 实现 |
| G4 | **VP 可用且可对账** | VP 编出可执行文件、跑出 244 字、与 host 逐值对账通过；**删除**所有 `objcopy` 符号改写与 `host_stubs.c` 依赖 |
| G5 | **契约不破** | 244 字内容、schema 4、`「索引 值」` 文本格式、退出码语义、现有 Python 工具链（`testbench/*.py`、`eval/*.py`）全部不变 |

---

## 3. 用户故事

| # | 角色 | 故事 |
|---|---|---|
| US1 | 后端/仿真器接入方 | 作为把 wlbench 编进自己 testbench 的接入方，我想 `#include "wlbench.h"` 后只链接 `core` + 自己的 `am` 实现就能跑，不必和 `main`、`printf` 打架，也不必改 wlbench 源码。 |
| US2 | 仿真器（VP/Verilator）开发者 | 作为 VP 维护者，我想有 `am/vp/` 一个目录就够：实现 4 个原语 + 一个入口，VP 就能跑完整 CLI 与 full gate 参数，而不是只认 4 个参数。 |
| US3 | 维护者 | 作为维护者，我想看到 `main` 只出现在 `programs/` 和 `am/*/`，核心库永远是被链接方，这样"谁负责 I/O"一眼可判，不用读 512 行混合文件。 |
| US4 | CI/门禁维护者 | 作为门禁维护者，我想 `make test`/`make gate` 在 host 与 VP 两种 am 下都能跑，且结果文本格式不变、脚本零改动，避免每换一个后端就改一次解析逻辑。 |
| US5 | 移植/裸机开发者 | 作为移植者，我想 am 层只有 4 个原语、无 libc 依赖，能在一张纸上看完需要我实现什么；核心仍无动态内存。 |
| US6 | C++ 宿主开发者 | 作为 C++ 侧集成者，我想 `extern "C" { #include "wlbench.h" }` 能直接编译，不用为 `_Static_assert` 打补丁。 |

---

## 4. 需求池

> 优先级：**P0 = Must have**（本次必须完成）｜**P1 = Should have**｜**P2 = Nice to have**

### P0（必须）

| ID | 需求 | 验收要点 |
|---|---|---|
| **P0-1** | **AM 层与原语** | 新增 `am/` 抽象层：`include/wl_am.h`（或 `am/include/wl_am.h`）只声明 4 个原语 `wl_am_putch` / `wl_am_putstr` / `wl_am_halt` / `wl_am_uptime_us`，注释写明语义（`halt` 不返回、`uptime_us` 单调、`putch` 单字符无缓冲语义约束）；**不新增**任何"交数组给平台"的接口；头文件本身 C11 与 C++17 双兼容（`extern "C"` 保护）；`am/host/` 给出首个实现：`putch/putstr`→`fputc/fputs(stdout)`、`halt`→`exit(code)`、`uptime_us`→`clock_gettime(CLOCK_MONOTONIC)`（POSIX 宏只在 am/host 内部定义） |
| **P0-2** | **`programs/` 拆分，`main` 移出核心** | 新增 `programs/`，把 `host_main.c` 的 512 行按职责拆开：CLI 解析 + preset + 主流程（init/run/pack/repeat 一致性检查）+ 结果字文本打印 + 人类摘要 + heavy 运行 + `--bench-rx` 计时。**程序只通过 4 个原语输出**，`--bench-rx` 计时改用 `wl_am_uptime_us`。程序入口为 `int wl_program_main(int argc, char **argv)`（名字架构师定，要求可被多个平台 `main` 复用）；1.53 MiB 的 `wl_bench_link_stim` 仍为文件级 `static`（禁止落栈） |
| **P0-3** | **核心去 I/O、目录分层** | `src/` 拆为 `core/`（`wl_config/wl_rng/wl_channel/wl_mac/wl_result/wl_bench/wl_crc/wl_ldpc/wl_phy/wl_phy_fixed/wl_heavy`）+ `programs/` + `am/`；自检程序 `phy_selftest.c`/`heavy_selftest.c` 归入 `programs/`（或 `selftests/`）。核心 TU **零 `main`、零 `printf` 族、零文件 I/O、零 `clock_gettime`**；`grep -l "printf\|fopen\|clock_gettime\|<stdio.h>" core/*.c` 结果为空 |
| **P0-4** | **Makefile 多目标与产物隔离** | 一份 Makefile 支持 `host`（core+programs+am/host）、`vp`（core+programs+am/vp）、`phy_selftest`、`heavy_selftest`、`perf_probe`、`ldpc_golden` 各自链接；核心编译成对象集/静态库供复用；**保留** `build/` 与 `build/q16/` 变体分目录（防止 mtime 误判静默复用浮点二进制）；`WL_PHY_Q16` 变体对 host 与 vp 都可用；新增 `make am-check`（或等价）验证每个 am 实现的原语冒烟 |
| **P0-5** | **C++17 头兼容** | 消除 `include/wl_phy.h` L56–62 与 `include/wl_ldpc.h`/`src/wl_ldpc.c` 中的裸 `_Static_assert`：封装 `WL_STATIC_ASSERT(cond, msg)` 宏，C11 下展开 `_Static_assert`、C++ 下展开 `static_assert`；`wlbench.h`/`wl_phy.h`/`wl_am.h` 经 `g++ -std=c++17` 单独 `#include` 编译通过（含 `-Wall -Wextra`）；保证 `wl_ldpc.c` 等 C TU 行为不变 |
| **P0-6** | **纯文本输出与现有 Python 工具链兼容** | 结果字文本块格式**逐字不变**：首行 `# wlbench result v%u: index value`，随后 244 行 `%d %u`（索引 0..243）；`--quiet` 语义不变（抑制人类摘要）；退出码语义不变（0=成功、非 0=失败，`wl_am_halt(code)` 承载）；`testbench/check.py`、`testbench/ref_model.py`、`testbench/heavy_check.py`、`eval/*.py` **一行不改**即可解析 host 与 VP 两种 am 的输出；heavy 结果文本（`# wlbench heavy result v%u` + `索引 值`）同样不变 |
| **P0-7** | **VP 移植为 am 实现** | 新增 `am/vp/`：`putch/putstr`→VP 侧输出（stdout 或按落点重定向）、`halt`→返回错误计数后退出、`uptime_us`→由 `gpcp_vp_cycles()`/VP 时钟换算（或 0 表示不建模，须显式声明）；入口保留 `gpcp_vp_reset()`/`set_host_cycles_per_run()` 等平台初始化，然后调 `wl_program_main`。**删除** `vp/Makefile` 里对 `$(WB)/src/wlbench.c`、`$(WB)/src/wl_fft_cgra.c`、`host_stubs.c` 的依赖与所有 `objcopy --globalize/--weaken` 规则；VP 改用 `wl_config_default`/`wl_state_init`/`wl_run_to_end`/`wl_result_pack`/`WL_RESULT_VERSION`；VP 编译出的可执行产出 244 字并与 host 同参数**逐值对账一致** |
| **P0-8** | **全门禁** | `make`、`make test`、`make gate`、`make phy`、`make heavy`、`make contract-check`、`make names`、`make refcheck` 全部退出码 0；`WL_PHY_Q16=1` 变体同样通过；新增 VP 门禁（编译 + 与 host 对账）；`make check --against` 跨 am 对账通过；`gc-sections`/`nm` 证据：核心库 `nm` 无 `main` |

### P1（应该）

| ID | 需求 | 验收要点 |
|---|---|---|
| P1-1 | **Verilator am 实现** | 新增 `am/verilator/`（`putch`→UART/sim 打印回调、`halt`→`$finish`/退出、`uptime_us`→周期×时钟换算），只要求"能编译 + 能跑通 1 slot + 结果可 dump"，不追求周期精度；作为 G2（平台可插拔）的第二个非 VP 证据 |
| P1-2 | **结果文本格式版本化与自描述** | 结果块首行除 `v%u` 外可选追加 `words %d` 便于自描述；解析器保持向后兼容（仍按 `#` 跳过、按 `索引 值` 解析）；如引入 `--result-format text|bin`，默认必须仍为 `text` |
| P1-3 | **多程序共享 am** | `programs/` 下同时容纳 benchmark 主程序、`heavy` 自检程序、`perf_probe`；三者共用 `am/`，证明"程序可替换、平台不变"（反向验证 G2） |
| P1-4 | **am 层文档与导航** | 新增 `docs/am.md`（4 原语语义、如何新增一个平台、目录约定、落点参数归属），更新 `docs/api.md`、`docs/architecture.md`（分层图）、`docs/cli.md`（落点参数说明）、README 导航 |
| P1-5 | **am 原语冒烟门禁** | 每个 am 实现跑一遍最小用例：`putstr` 输出可读、`putch` 逐字符顺序正确、`halt(0)/halt(7)` 退出码对应、`uptime_us` 单调不减且单位正确；纳入 `make am-check` 并进门禁 |

### P2（可选）

| ID | 需求 | 验收要点 |
|---|---|---|
| P2-1 | 裸机 am 骨架 | `am/baremetal/`（UART `putch`、`halt` 死循环、`uptime_us` 读 mtime）仅要求"可编译、不进默认门禁"，证明原语集合在无 libc 环境足够 |
| P2-2 | 结果二进制落点 | 平台侧可选把文本流落为二进制（`uint32_t[244]`）用于大批量对账；程序侧不变（仍只打印文本） |
| P2-3 | 错误流分离 | 若诊断信息需要走 stderr（如 `cb_clamp_cnt` 告警），由 am/host 侧按前缀或可选宏映射，**不新增程序可见原语** |

---

## 5. 范围与边界

### 5.1 目标形态（信息性；目录命名细节由架构师定）

| 层 | 目录 | 职责 | 是否允许 I/O |
|---|---|---|---|
| 契约 | `include/wlbench.h`, `include/wl_phy.h`, `include/wl_am.h` | 唯一权威定义 | 否（仅声明） |
| 核心库 | `core/` | 仿真模型与算法，纯计算 | **零 I/O、零 main** |
| 程序 | `programs/` | CLI 解析、主流程、文本打印（经 putstr） | 只经 4 原语 |
| 平台 | `am/host/`, `am/vp/`,（P1 `am/verilator/`） | 实现 4 原语 + 平台入口 `main` | 是，**唯一允许 I/O 的地方** |
| 门禁 | `testbench/`, `eval/`, `tools/` | Python 解析与回归 | 是（Python 侧） |

### 5.2 本次明确不做

| # | 不做 | 原因 |
|---|---|---|
| N1 | ❌ 不改 MAC/PHY 算法、不改数值路径 | 重构是**结构**变更，任何数值变化会让 244 字与 golden 失效，无法归因 |
| N2 | ❌ 不改 244 字内容、不改 schema 4、不改字段语义 | 契约稳定是本次的硬前提（见 G5）；AM 化不需要动契约 |
| N3 | ❌ 不引入动态内存 | 固定容量、裸机可移植是基线属性；am 层同样禁 `malloc` |
| N4 | ❌ 不引入新构建系统（无 CMake/Meson/Bazel） | 现有 Makefile 加目标即可；换系统会顺带打乱 `build/`、`build/q16/` 变体隔离 |
| N5 | ❌ 不新增程序可见原语（尤其 `wl_am_emit_result`） | 已拍板：程序自己打印文本 |
| N6 | ❌ 不做抢占/中断/多线程/定时器 AM 扩展 | 4 原语已足够本次目标，扩原语会让每个平台实现成本翻倍 |
| N7 | ❌ 不恢复 VP 的周期账本精度 | VP 本次只做"能编译、能跑通、244 字对账一致"；`vp_cycles.txt` 保留但**不作为本次验收项**，也不承诺与 SoC dump 逐拍一致 |
| N8 | ❌ 不改 CLI 参数语义 | 仅将 `--result`/`--heavy-result`/`--json` 三个**落点参数**的归属从程序移到平台（见 Q1），其余参数语义逐字保留 |
| N9 | ❌ 不删 `eval/`、`tools/`、`testbench/` 任何脚本 | 本次目标是让它们**不改也能跑** |
| N10 | ❌ 不做 wlbench 与 vp 的仓库合并 | 两个独立仓库，各自提交；vp 只改对 wlbench 的引用方式（改为 `-I<wb>/include` + 链接核心对象/库） |

---

## 6. 验收标准（可判定）

| # | 判定项 | 达标条件 | 证据 |
|---|---|---|---|
| **A1** | 核心无 main / 无 I/O | `nm` 核心对象集无 `main`；`grep -E "printf\|fprintf\|sprintf\|fopen\|fclose\|clock_gettime\|<stdio.h>" core/*.c` 输出为空；`include/` 下无 `main` 声明 | 静态扫描命令输出 + `nm` 结果 |
| **A2** | 换 am 即换平台 | 只改 Makefile 一个变量（或 `make host` vs `make vp`），`programs/` 与 `core/` **零 diff**（`git diff --stat` 为空）即产出两种平台可执行 | `git diff` 证据 + 两个可执行文件 |
| **A3** | 程序与核心跨平台不变 | 同参数（如 `--preset nr-full --seed 1 --slots 5`）下 host 与 VP 的 244 字**逐值相同**（`make check --against` 或 `diff` 结果文件） | 两份结果文件 + 对账脚本输出 |
| **A4** | 纯文本格式未变 | 结果文件首行 `# wlbench result v4: index value`，其后恰好 244 行 `索引 值`；`testbench/check.py`、`ref_model.py`、`heavy_check.py`、`eval/*.py` **未修改**且全部通过 | `git status` 无脚本改动 + 门禁输出 |
| **A5** | VP 真跑起来了 | `cd vp && make` 退出码 0；产出可执行；`--slots 5 --seed 1` 跑出 244 字；`nm`/`make` 日志中**无** `objcopy`/`--globalize-symbol`/`--weaken-symbol`/`host_stubs.c`/`src/wlbench.c` | VP 构建日志 + 结果文件 + Makefile diff |
| **A6** | C++17 头兼容 | `echo '#include "wlbench.h"' \| g++ -std=c++17 -Iinclude -Wall -Wextra -x c++ - -c -o /dev/null` 退出码 0（`wl_phy.h`/`wl_am.h` 同）；且 C11 侧 `-std=c11 -Wpedantic` 仍 0 warning | 两条编译命令输出 |
| **A7** | 全门禁绿 | `make`、`make test`、`make gate`、`make phy`、`make heavy`、`make contract-check`、`make names`、`make refcheck` 退出码全 0；`WL_PHY_Q16=1` 变体同；`make am-check` 通过 | QA 独立复跑记录（退出码表） |
| **A8** | 无动态内存、大对象不落栈 | `grep -rE "\b(malloc\|calloc\|realloc\|free)\b" core/ programs/ am/` 为空；`wl_bench_link_stim` 仍为文件级 `static` | 静态扫描 + 源码检查 |
| **A9** | 契约未漂移 | `make contract-check` 通过（`wlbench.h` enum 未改，`contract.gen.py`/`result-contract.md` 无 diff）；结果字仍为 **244 字 / schema 4 / 16 字头** | `git diff` 为空 + 门禁输出 |

---

## 7. 待确认问题（均给默认假设，不阻塞架构师开工）

| # | 问题 | 默认假设（不阻塞） |
|---|---|---|
| **Q1** | 只有 4 个原语，`--result`/`--heavy-result`/`--json` 三个**落点**怎么办？程序无法自己开文件。 | 视为**平台 I/O 配置**：由 `am/<platform>/` 的入口 `main` 解析并**从 argv 摘除**这三个参数，负责决定 putch 流落到终端还是文件（host 支持全部三个；vp 至少支持 `--result`）。程序自身只解析 benchmark 参数。**不新增程序可见原语**，符合"平台只负责 putch/putstr 落到终端或文件"。若架构师认为入口解析 CLI 违反"程序与核心不变"，备选：程序只打印单一流，门禁统一用 shell 重定向（`> result.txt`），但需同步改 Makefile（**不推荐**，会破坏 A4）。 |
| **Q2** | 人类摘要与结果字块共用一个 putch 流，会不会污染结果文件解析？ | 结果字块**恒定在前**并带 `#` 注释头与 `索引 值` 行；`--quiet` 时只打结果字块。门禁路径统一 `--quiet --result FILE`（现状即如此），因此文件内容与现在逐字一致。非 quiet 时摘要追加在后，`check.py` 本就按"非数字行跳过"容忍，但门禁不依赖该容忍。 |
| **Q3** | 诊断信息（`cb_clamp_cnt` 告警、`--repeat` 不一致）原走 stderr，AM 只有 putch。 | 程序统一走 `wl_am_putstr` 打在同一流并保留 `wlbench: ` 前缀；host 平台可选地把带该前缀的行再镜像到 stderr（P2-3）。`--repeat` 不一致仍必须 `wl_am_halt(1)` 保证退出码可判。 |
| **Q4** | VP 的 `uptime_us` 如何给？ | 用 VP 周期计数 × 声明时钟换算（`gpcp_vp_cycles()`）；若 VP 不建模时间则返回 0 并在 `docs/am.md` 显式声明"该平台不提供时间"。**`--bench-rx` 在 VP 上只要求不崩、不要求耗时可信**。 |
| **Q5** | `am/` 目录内是否允许依赖 libc（`stdio.h`）？ | `am/host/` 允许（它就是宿主平台）；`core/`、`programs/`、`include/` 一律禁止；新增平台按需自行决定，但**不得**把 libc 依赖泄漏到核心。 |
| **Q6** | 拆分粒度：`programs/` 是一个文件还是拆成 `cli.c`/`report.c`/`run.c`？ | 默认拆成 3–4 个 TU（CLI 解析 / 主流程 / 文本报告 / heavy 分支），单 TU 不超过 ~200 行；具体切分由架构师定，PRD 只约束"`main` 不在核心、打印只经原语"。 |
| **Q7** | `wl_program_main` 的签名与 `--help` 文本归属？ | `int wl_program_main(int argc, char **argv)`；`--help` 文本留在 `programs/`（属于程序语义），平台入口只做自己的落点参数帮助。退出码由返回值或 `wl_am_halt` 承载，二者取一由架构师定，但**必须**保证 `exit code 0 = 成功` 不变。 |
| **Q8** | VP 的 Makefile 归谁改？ | wlbench 侧只保证 `-Iinclude` 可用、核心可被单独链接、无 `main` 冲突；`vp/Makefile` 的实际修改由 VP 侧（本次同一批次）完成，wlbench PRD 只约束"VP 不再引用 `src/wlbench.c`、不再用 objcopy 弱化符号"。 |

> 以上假设供架构师直接开工；若 team-lead 有不同拍板，只需调整 `am/` 目录约定或落点参数归属，不影响分层与依赖结构。
