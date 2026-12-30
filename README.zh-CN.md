# GPCP

[![License](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
[![CI](https://github.com/229226/GPCP/actions/workflows/ci.yml/badge.svg)](https://github.com/229226/GPCP/actions/workflows/ci.yml)
[![Python](https://img.shields.io/badge/python-3.10%2B-blue.svg)](cgracc/pyproject.toml)

**GPCP**（通用通信处理器，General-purpose Communication Processor）是一套面向**CGRA 加速基带处理**的研究型
SoC 与编译器栈：RISC-V 主机核（CVA6）+ 4×4 tiled CGRA、把 C 内核映射为微码的 Python 编译器（`cgracc`）、
快速体系结构模型（VP），以及覆盖 5G NR / LTE / Wi-Fi 802.11be 物理层负载的基准、验证与 PPA 流程。

> **状态**：研究原型。接口、微码与数字可能随版本变化；对外引用的指标以
> [`docs/TRUTH.md`](docs/TRUTH.md) 与 [`docs/reports/PROGRESS-PANEL.md`](docs/reports/PROGRESS-PANEL.md) 为准。

[English](README.md) | 简体中文

---

## 架构

```
                    +--------------------------------------------+
                    |        CVA6 (RV64GC) 主机核                |
                    |   启动 . 驱动 . 标量循环 . 控制            |
                    +-------+-----------------------+------------+
                            | AXI4-Lite (MMIO)      | AXI4
              +-------------v---------+    +--------v-----------+
              |  AGU / DMA 引擎       |    |  DDR 与片外外设    |
              |  gather / scatter /   |    +--------------------+
              |  burst / SPAD shuffle |
              +-------------+---------+
                            |
        +-------------------v------------------------------+
        |            4x4 tiled CGRA（16 tile）              |
        |  每 tile：1 PE . 128 字 SPAD（2 bank x 64） .     |
        |           512x64 IMEM . 64-bit 指令槽             |
        |  静态空间调度，每 PE 每拍 1 发射                  |
        +--------------------------------------------------+
```

- **主机**：CVA6 RV64GC，裸机驱动、标量控制循环与参考 CPU 路径。
- **CGRA**：16 tile；每 PE 16 个私有寄存器；23 条指令（ISA v2，含 `ABS`/`SHLV`/`SHRV`/`CLZ`/`POPC`/`BSWAP`/`OR`）；
  全局共 2048 字 SPAD；每 tile 512×64-bit IMEM。
- **AGU / DMA**：gather / scatter / burst 模式、SPAD→SPAD shuffle（`addr_mode=2`）、微任务与 FFT 描述符链；
  8 字节 DDR 拍，峰值 8 B/拍。
- **编译器（`cgracc`）**：target 插件化的 C → 微码 + host 桩流程；并带 SoC 级规划栈（workload 全局图 IR、
  内存/搬运规划与代码生成、代价模型与 offload 划分、任务图调度、动态 shape 运行期描述符、设计空间探索 DSE）。

架构、主机/内核 ABI、benchmark 结果字与编译器契约见 [`docs/contracts/`](docs/contracts/arch.yaml)，
由 `tools/check_contracts.py` 校验。

## 仓库结构

| 路径 | 角色 |
|---|---|
| `GPCP_RTL/` | RTL（CVA6 + tiled CGRA）、固件、Verilator SoC 仿真、综合/STA、编译器 target 插件 |
| `cgracc/` | Python 编译器：C 前端、调度/映射、`cgracc` CLI、SoC 级规划器（`memplan`/`xfer`/`socsched`/`rtdesc`/`dse`/`calibrate`）、单测 |
| `vp/` | C++ 体系结构模型（功能参考与快速探索） |
| `wlbench/` | 参考 benchmark 内核（浮点算法） |
| `wlbench_cgra/` | CGRA 友好变体内核、驱动与探针 |
| `tools/` | 仓库级校验工具：契约（`check_contracts.py`）、目录布局（`check_layout.py`）、门禁（`gate_template.py`）、可复现性 |
| `docs/` | 索引、状态、真相表、契约、阶段报告与证据 |

## 代表性结果

| 指标 | 结果 | 证据 |
|---|---|---|
| RTL 同二进制 A/B（NR 1 PRB × 1 slot smoke，309 结果字逐字一致） | 1,345,111 vs 7,667,147 拍 → **5.70×** | [`docs/reports/S6-GATES.md`](docs/reports/S6-GATES.md) |
| PPA（`cgra_top_tiled`，nangate45，2 ns） | 242,048 cells、364,492 µm²、**529.66 MHz**、WNS +0.112 ns | [`docs/reports/S6-GATES.md`](docs/reports/S6-GATES.md) |
| 编译器 DSE（FFT256 RX 子链） | 预测 981,391 → **210,933** 拍（−78.5%）；实测 211,080（−0.07%） | [`docs/reports/S5-DSE.md`](docs/reports/S5-DSE.md) |
| 编译器通用性（held-out 内核） | **35/48** 可编译（72.9%） | [`docs/reports/P2.G4.md`](docs/reports/P2.G4.md) |
| RTL bit-exact 门禁 | WiFi 11be、WiFi LDPC 运行期描述符（3 码长 × 迭代）、NR tiled smoke、LTE PDSCH | [`docs/reports/S6-VERIFY-LOOP.md`](docs/reports/S6-VERIFY-LOOP.md) |

各制式整链（NR / LTE / WiFi）的加速比与利用率（含两种口径）见
[`docs/reports/PROGRESS-PANEL.md`](docs/reports/PROGRESS-PANEL.md)；可引用数字的唯一真相源为
[`docs/TRUTH.md`](docs/TRUTH.md)。

## 快速开始

依赖：Python ≥ 3.10（`PyYAML`、`pytest`）、C 编译器；C 前端可选 `clang`。RTL 仿真另需 Verilator 与
RISC-V 工具链；PPA 需 Yosys / OpenROAD / OpenSTA。建议在 Linux 或 WSL2 下运行。

```bash
git clone https://github.com/229226/GPCP.git
cd GPCP

# 1) 安装编译器并跑 Python 测试
python3 -m pip install -e ./cgracc pytest
(cd cgracc && python3 -m pytest tests -q)

# 2) 仓库不变量检查（CI 运行项）
python3 tools/check_contracts.py
python3 tools/check_layout.py --refs --strict
```

`cgracc` 全量测试为 **393 passed、11 xfailed** + 98 subtests：11 个 xfail 是早期陈旧单测
（登记在 [`docs/reports/TECH-DEBT.md`](docs/reports/TECH-DEBT.md) 的 TD-11，标 `xfail` 而非留作失败）；
CI 跑完整测试集，见 [`.github/workflows/ci.yml`](.github/workflows/ci.yml)。

### 编译器 CLI

```bash
cd cgracc
python -m cgracc --help
python -m cgracc info --arch ref_4x4 --target-path tests/fixtures/targets
python -m cgracc conformance --arch ref_4x4 --target-path tests/fixtures/targets
python -m cgracc workload --help          # SoC 级规划（S0-S6）
```

完整编译器手册见 [`cgracc/README.md`](cgracc/README.md)。

### RTL 仿真、门禁与 PPA

RTL 门禁经 `GPCP_RTL/sim/soc/Makefile` 在 Verilator 下运行，例如：

```bash
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be        # WiFi 11be 整链 bit-exact 门禁
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke # NR tiled smoke bit-exact 门禁
```

统一门禁计划（bit-exact RTL / 同二进制 A/B / PPA 阈值）见
[`docs/contracts/gate-plan.json`](docs/contracts/gate-plan.json)，由 `tools/gate_template.py` 执行；
综合/STA 脚本位于 `GPCP_RTL/syn/`。

## 文档导航

| 入口 | 内容 |
|---|---|
| [`docs/INDEX.md`](docs/INDEX.md) | 全部设计文档与阶段报告索引 |
| [`docs/STATUS.md`](docs/STATUS.md) | 一页纸状态 |
| [`docs/TRUTH.md`](docs/TRUTH.md) | 主指标唯一真相源 |
| [`docs/DEVELOPMENT-PLAN-2027.md`](docs/DEVELOPMENT-PLAN-2027.md) | 开发路线 |
| [`docs/PERF-BOTTLENECK-METHODOLOGY.md`](docs/PERF-BOTTLENECK-METHODOLOGY.md) | 瓶颈与「是否到顶」判定方法 |
| [`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`](docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md) | SoC 级编译器路线（S0–S6，已完成） |
| [`docs/reports/COMPILER-ROADMAP.md`](docs/reports/COMPILER-ROADMAP.md) | 编译器优先搬运/布局路线（C0–C4） |
| [`docs/history/README-LEGACY-2026-12-31.md`](docs/history/README-LEGACY-2026-12-31.md) | 旧版详细 README（历史口径与进展记录，已归档） |

设计文档与阶段报告以中文为主；`README*.md`、`CONTRIBUTING.md`、`SECURITY.md`、`CHANGELOG.md`
为双语或英文。

## 参与贡献

欢迎贡献——bug 报告、文档修订、新内核、编译器 pass，以及 RTL/验证改进。
请先读 [`CONTRIBUTING.md`](CONTRIBUTING.md)；本项目遵循 [`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md)。
安全问题请按 [`SECURITY.md`](SECURITY.md) 私下报告。

AI 辅助开发所用的仓库内部工作规则见 [`AGENTS.md`](AGENTS.md)。

## 许可证

本项目使用 [Apache License, Version 2.0](LICENSE) 许可。除遵守许可证外，不得使用本项目。

## 致谢

GPCP 基于多个开源硬件与 EDA 项目：CVA6（OpenHW Group）、Verilator、Yosys、OpenROAD/OpenSTA 与
FreePDK45/nangate45 库，并使用 Clang/LLVM 做 C 前端解析。第三方源码**未**随仓库分发（`third_party/`
已 git 忽略），仍受各自许可证约束。
