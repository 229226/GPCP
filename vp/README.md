# GPCP 虚拟原型（vp/）

> **体系结构研究流程（必读）**：见工作区根 [`README.md`](../README.md)——VP 是**体系结构探索与编译产物对账的唯一平台**（R1/R3）。

架构级虚拟原型：让 wlbench 在 GPCP 的真实 ISA 语义下执行，同时给出**逐阵列 run 的
周期账本**。定位在 `sim_hal`（纯功能，秒级）与 `sim/soc`（RTL 周期精确，小时级）之间。

> **本次 AM 分层重构后的定位变化（重要）**
> VP 现在只是 wlbench 的**一个 am 平台实现**：程序层与核心库一行不改，
> 换平台只换 `wlbench/am/<platform>/`。VP 的职责是证明"同一份程序 + 不同 am
> ⇒ 同一份 244 字"，**不再承担**周期账本精度的验收责任（周期数值仍然可用，
> 但不再作为跨仓库对账的门禁项）。

## 能做什么

- 跑 wlbench 的**全量 CLI**（不再是"只认 4 个参数"的降级版本）：`--preset` /
  `--heavy` / `--repeat` / `--bench-rx` 与 host 完全一致
- 与纯 CPU golden **逐字对账**（`make -C ../wlbench am-cross` 覆盖 33 个用例）
- 按 `cgra_pe.sv` 语义逐拍执行 16 PE 微码：link 读上一拍、sx16 截断、
  ld 组合读 / st 下一拍可见
- spad 按 `transposed_hash` 物理映射，统计 bank/word 冲突；IMEM 双 bank、多段常驻
- 输出与 `GPCP_RTL/sw/include/perf.h` 兼容的 64 个计数器 + 每次 run 的起止周期
- 周期按事务记账：AXI-Lite 写/读、DMA 启动+0.70 拍/字、D$ 失效、阵列 run 固定开销

## 构建与运行

```bash
# 1. 构建 wlbench 的 host 可执行（同时产出核心库与程序库）
make -C /mnt/d/Data/GPCP/wlbench

# 2. 构建 VP（会按需调用 `make -C wlbench lib prog-lib`）
cd /mnt/d/Data/GPCP/vp && make

# 3. 一键跑 + 逐字对账 + 周期报告
/mnt/d/Data/GPCP/vp/run_vp.sh 5 1

# 4. ISA / 账本 / wlbench 三级对拍
cd /mnt/d/Data/GPCP/vp && make check

# 5. 跨平台逐字对账（33 个用例，含三个落点与非 quiet 控制台）
cd /mnt/d/Data/GPCP/wlbench && make vp && make am-cross

# 6. CPU 指令周期：一键标定（分钟级，wlbench 代码变更后重跑）+ 查表运行
make calibrate PRESET=default            # 或 PRESET=nr-full
./build/gpcp-vp --preset default --slots 50 --seed 1 --cycles out.txt
python3 tests/test_calib.py --fast       # A2/A7/未命中/fork 漂移（秒级）
```

产物在 `vp/build/`：`gpcp-vp`（运行器）、`vp_result.txt`（结果字）、
`vp_cycles.txt`（周期报告，含 CPU 折算三行）、`libgpcp_vp.a` / `libgpcp_vp.so`
（可嵌入的库）。标定表在 `vp/calib/cpu_insn_table.json`（随 git 入库）。

## 构建拓扑（重构后）

```
vp/build/gpcp-vp
├── build/gpcp_vp.o                    src/gpcp_vp.cpp        （C++ 模型）
├── build/am_vp.o                      wlbench/am/vp/am_vp.c  （平台层，纯 C）
├── build/am_sink.o                    wlbench/am/common/am_sink.c
├── wlbench/build/libwlbench_prog.a    wl_run/wl_cli/wl_report/wl_emit/wl_fmt
└── wlbench/build/libwlbench.a         core/*（纯计算，无 main）
```

**已彻底删除**（旧方案的断点）：编译 `wlbench/src/wlbench.c`、
`wlbench/src/wl_fft_cgra.c`、`host_stubs.c`、`partition.mk` 的 `CGRACC_WEAK`、
所有 `objcopy --globalize-symbol / --weaken-symbol`、`-fno-inline`、
`src/vp_main.cpp`（运行器由 `programs/wl_run.c` + `am/vp/am_vp.c` 取代）。

于是 VP 跑的是**纯 C 参考核**，与 host 用同一份源码、同一套优化选项
（`-O2 -std=c11 -ffp-contract=off`），这正是"只在 am 层分叉"的验证方式。

`grep -rn "wlbench.c\|host_stubs\|objcopy\|partition.mk" Makefile` 为空。

## 周期口径与出处

| 参数 | 默认值 | 出处 |
|---|---:|---|
| AXI-Lite 写/读 | 4 拍/字 | `GPCP_RTL/sw/include/gpcp_cgra.h:283` 注释 |
| DMA 固定开销 | 32 拍 | `GPCP_RTL/docs/performance/README.md:43`，`T(c)=32+1.0045c` 拟合 |
| DMA 传输 | 0.70 拍/字 | 同上，1024 字线性 DMA 实测 |
| 阵列 run 固定开销 | 32 拍 | 同上 |
| D$ 全片失效 | 4096 拍 | `cgracc_target.c:11-17`，32 KiB / ~4k 拍 |
| 1 次阵列 run | `cycles` 拍 | IMEM 行数 = 调度跨度 |

状态账本遵循 RTL 优先级：`array_busy + state_dma + state_cpu == cycles`，
`state_dma_wait`（计数器 55）是 `state_dma`（54）的子集，
与 `GPCP_RTL/rtl/cgra/cgra_top.sv:1280-1296` 一致。

## 对 wlbench 的路径依赖（仓库独立性声明）

vp 是**独立 git 仓库**，但对 wlbench 保持**路径依赖**（不迁移为 submodule/包依赖）：

- 构建假设 wlbench 位于 `$(ROOT)/wlbench`，默认 `ROOT ?= /mnt/d/Data/GPCP`，
  可用 `make ROOT=/path/to/GPCP` 覆盖；也可以直接 `make WB=/path/to/wlbench`。
- 链接 wlbench 侧的两个静态库：`$(WB)/build/libwlbench.a`（核心）与
  `$(WB)/build/libwlbench_prog.a`（程序层）。若两者缺失，本 Makefile 会按需调用
  `make -C $(WB) lib prog-lib` 自动构建。
- 头文件搜索：`$(WB)/include` 与 `$(WB)/am/common`（平台层 `am_sink` 所需）。
- 平台层源码 `src/am_vp_cpu.c` 是 wlbench `am/vp/am_vp.c` 的 **vp 侧 fork**
  （wlbench 仓零改动；fork 基线见该文件头部注释），文件头注明漂移对比方法。
- 标定（CPU 指令周期）直接读 wlbench 源码交叉编译，编译规则自包含在
  `tools/calibrate_cpu.sh`，同样只读不改 wlbench 任何文件。

**结论**：clone/复用本仓库目录即可构建，唯一前置条件是同机存在 wlbench 检出
（路径如上），以及 `tests/test_vp.py` 依赖的 `../cgracc`（ISA 对拍用）。

## 模型边界（明确声明）

**精确的部分**：PE 数据通路语义、spad 散列与多端口冲突检测、微码逐拍执行、
IMEM 行/段/双 bank。

**事务级估算的部分**：DMA 拍数、AXI-Lite 延迟、D$ 失效。这些用拟合参数记账，
**不是** RTL 逐信号周期精确；需要与真实硬件对齐时用 `gpcp_vp_set_*()` 调整参数，
并以 `GPCP_RTL/sim/cgra` / `sim/soc` 的实测值校准。

**CPU 侧执行时间**（两条路线）：
1. `--host-cpr C`：按 C 周期/run 记账（`0` = 不建模，默认）。只改时间账本、不改数值。
2. **CPU 指令周期折算（推荐）**：按 wlbench 源指纹查标定表取 RV64 动态指令数，
   `cpu_cycles = insn / IPC`，cleanup 时以 CPU 单行追加进账本。
   用法见 `docs/cpu-cycle.md`；标定：`make calibrate PRESET=default`。
   dump 追加 `cpu_insn / cpu_cycles / calib_status` 三行；未命中显式标记，
   `--gate`（或 `GPCP_VP_GATE=1`）下硬失败 exit 3，禁止静默 0。

**不建模时间（重要）**：VP 只有"阵列周期"一个时间源，纯 C 程序执行不推进周期，
因此 `wl_am_uptime_us()` 在 VP 上恒为 **0**（`--host-cpr` > 0 时才随阵列 run 推进）。
**`--bench-rx` 的耗时数值在 VP 上无意义**，只保证不崩、字段齐全。
该语义在 `wlbench/docs/am.md` 显式声明（PRD N7：周期精度不作为本次验收项）。

**不建模**：CVA6 指令执行、cache 层级、中断控制器、PLL/时钟域交叉。

## 目录

- `include/gpcp_vp.h` — C++ 模型 API + C HAL 接口 + 参数结构
- `src/gpcp_vp.cpp` — 核心实现（PE/spad/IMEM/DMA/IRQ/perf + HAL）
- `src/vp_probe.cpp` — Python 探针 ABI
- `src/am_vp_cpu.c` — 平台层（fork 自 wlbench am/vp/am_vp.c @2c696fa）+ CPU 查表折算
- `src/calib_table.c/.h` — CPU 指令数标定表读取器（极小 JSON 解析，纯 C）
- `calib/cpu_insn_table.json` — CPU 指令数标定表（随 git 入库，schema 见 docs）
- `tools/calibrate_cpu.sh` / `tools/gcda2insn.py` — 标定一键脚本 / 合并拟合出表
- `tests/test_vp.py` — ISA 对拍（`imemsim.py`）、账本恒等式、wlbench 逐字对账 + CPU 账本用例
- `tests/test_calib.py` — A1 标定复现 / A2 查表确定性 / A7 IPC 线性 / 未命中双策略 / fork 漂移
- `docs/cpu-cycle.md` — CPU 指令周期折算使用文档（标定/运行/账本格式/边界）
- `docs/calib-table-schema.md` — 标定表 schema v1 说明
- `tools/check_rv_vs_soc.py` — 与 SoC dump 对账（字数自适应，见下）
- `tools/cycle_report.py` — 周期报告解读
- `kernels/` — CGRA 下沉内核源码（**已移出默认构建**，见"历史记录"）
- `Makefile` / `run_vp.sh` — 构建与一键运行

## RISC-V / QEMU 路径（本次未接线）

旧 RV 路径依赖三样这次被删掉的东西：`src/vp_main.cpp`（已删）、
`wlbench/src/wlbench.c`（早已不存在）、`objcopy` 弱符号接管（已删）。
它原本要证明的性质是"同一份程序换个平台仍产出同样的 244 字"——该性质现在由
`wlbench: make am-cross`（host vs VP，逐字对账，33 用例）覆盖，且不依赖 QEMU。

`make rv-*` 现在会明确报"已废弃"并返回 2，不会静默假通过。需要恢复时：
用 `riscv64-linux-gnu-gcc` 交叉编译 `wlbench/am/vp/am_vp.c`，与 `gpcp_vp.o`
一起 `-static` 链接即可，程序层与核心库一行不改。

`tools/check_rv_vs_soc.py` 已改为**字数自适应**：从结果文件自推字数
（`max(index)+1`）并用自描述头校验，两边字数不同会明确报 FAIL 而不是越界假通过。
现有 `GPCP_RTL/sim/soc/build/wlbench_dump.txt` 仍是旧 232 字布局，需要重新 dump
才能做全量对账；只看公共前缀可用 `--allow-short`。

## 验证入口

- `make check`：6 组随机微码 spad 逐位一致；账本恒等式通过；5 slots（nr-full）
  结果字与 host **逐字一致**；CPU 账本行存在且未命中时显式标记（无静默 0）。
- `run_vp.sh 5 1`：满带宽工作点对账 + 周期报告。
- `wlbench: make am-cross`：33 用例逐字对账（**本仓跨平台主门禁**）。
- `python3 tests/test_calib.py --fast`：A2 查表确定性、A7 IPC 线性、
  未命中双策略（gate exit 3 / 交互 WARN）、fork 漂移检查；
  去掉 `--fast` 追加 A1 标定复现（重跑标定两次）。

## 历史记录（已移出默认构建）

`kernels/viterbi_cgra.c`、`kernels/fft_cgra.c` 保留为历史源码。
`ph_viterbi` 已从 wlbench 主链路删除（NR LDPC 化，`grep -n ph_viterbi
../wlbench/core/wl_phy.c` 为空），`WL_PHY_FIXED` 只保留纯 C 定点核，
因此 `rv-vit-ab` / `rv-novit` 的 A/B 已失去意义，一并废弃。
