# GPCP — 面向基站的通用通信处理器（RISC-V + CGRA）

> 目标：用 **RISC-V CPU + CGRA 阵列**实现 gNB 侧完整无线协议（LTE + 5G NR 双模），
> 优先复用开源项目。当前阶段为**纯仿真原型**（科研性质）。

> **接手开发请先读工作区根 [`README.md`](../README.md)**：体系结构研究流程（R1–R5，铁律）、判定口径、工具快查。
> **验收**：`bash tools/verify.sh quick|full`（`make verify` / `make verify-full`）。
> **门禁**：`make devcheck`。

## 当前状态

- **里程碑**：M0 / B2 / L1 数据面 + DMA / L2（描述符环、PLIC、接收链）/ FFT + IFFT /
  slot 时基 / B4-SSB 采样级 / PDCCH-DCI / PDSCH（QPSK、16QAM、64QAM、HARQ）/
  PUSCH / PUCCH / PRACH / RACH / SIB1 / PPA 均已闭环。B3 Linux 停在 `late_init`
  （未到用户态）；M3 8×8 支持 ADL 与规则映射。
- **wlbench 整机**：3 内核（`crc24_step` / `crc24_tail` / `wl_result_words`）+
  `ph_viterbi`（ACS bank1）混合运行，232 字与 host 逐字一致；
  `wl_exp` / `wl_default_config` 留在 CPU。
- **分项 profile**：`WL_PROFILE=1` + `make -C sim/soc run-wlbench-profile` 输出
  20 字 profile（TX / STIM / RX / MAC）；`WL_BENCH_SPLIT=1` 走 slot 级
  record → MAC oracle → RX replay。
- **宿主对拍**：SoC 交叉编译固定 `-ffp-contract=off`，`tools/checks/check_wlbench.py`
  扫描产物里的 `fmadd`，避免宿主 double 与 RV64 的 1-ULP 分歧被误诊为 CGRA bug。

## 验证命令

```
# M0：CGRA 单元测试
python3 tools/cgra.py test

# B2：CVA6 + CGRA 端到端
make -C sim/soc run

# L1：DMA / 中断 / 描述符环 / 接收链
make -C sim/soc run-dma
make -C sim/soc run-irq
make -C sim/soc run-ring
make -C sim/soc run-rxchain

# FFT 256/1024/4096 与 slot 时基
make -C sim/soc run-fft
make -C sim/soc run-slot

# SSB / Polar
make -C sim/soc run-sync
make -C sim/soc run-sss
make -C sim/soc run-ssb
make -C sim/soc run-polar

# 协议链
make -C sim/soc run-pdcch
make -C sim/soc run-pdsch-full
make -C sim/soc run-pusch
make -C sim/soc run-prach
make -C sim/soc run-rach
make -C sim/soc run-sib1

# 整机 wlbench（混合镜像，先过 L0 契约检查）
make -C sim/soc run-wlbench
make -C sim/soc run-wlbench WL_VIT_CGRA=1
make -C sim/soc run-wlbench-profile WL_VIT_CGRA=1

# B3 Linux 栈（当前停在 late_init）
bash scripts/build_b3.sh
make -C sim/soc linux
```

## 目录结构

```
docs/            架构、编译器、软件、协议、验证、性能、项目流程文档（入口 docs/README.md）
rtl/cgra/        CGRA RTL（pkg / pe / array / top / axi_lite）
rtl/soc/         SoC：CVA6 + 地址译码 + RAM + CGRA + PLIC/CLINT/UART
sim/cgra/        CGRA Verilator 模型 + CPU 总线 BFM（M0）
sim/soc/         SoC Verilator 模型 + 全部 run-* 门禁
sw/include/      CGRA 软件 ABI（布局 / 描述符 / 环 / 运行时 / 性能计数器）
sw/examples/     裸机用例（ABI 编译检查）
sw/soc/          B2/B4 裸机 benchmark（bench/）、阶段实现（stages/）、生成微码（gen/）
cgra/            kernel YAML、target.yaml、规则映射与微码生成器
proto/           协议描述层（HLL / lowering / emit / 运行器）
tools/           黄金模型、检查器、生成器、verify.sh、devlog.py
syn/             综合与 STA/功耗（Yosys+slang → Nangate45 / sky130 HD → iEDA）
scripts/         fetch_cva6.py（GitHub 受限时的拉取脚本）、gen_flist.py、env.sh
third_party/cva6/ CVA6 源码（不纳入 git）
build/           各 kernel 的微码/预装载/样本/dump
```

## 快速开始

依赖（已在本机安装）：`verilator>=5.0`（oss-cad-suite 2026-12-21，含
Yosys 0.72 + slang）、`OpenSTA 3.2.0`（`third_party/eda/opensta`，
`make -C syn tools` 自动源码构建）、`python3`、`gcc-riscv64-unknown-elf`、
`qemu-system-misc`、`clang/llvm`。

```bash
cd /mnt/d/Data/GPCP/GPCP_RTL

python3 tools/cgra.py build           # 只编译 CGRA 模型
python3 tools/cgra.py test            # 跑全部 CGRA kernel 测试
python3 tools/cgra.py test --kernel fir16

make soc                              # 编译 CVA6 + CGRA SoC 模型（约 35 s）
make soc-run                          # 编译裸机程序 + 跑端到端联调
make soc-run-dma                      # 编译裸机程序 + 跑 DMA 双缓冲联调
make soc-run-irq                      # 编译裸机程序 + 跑中断驱动联调
make soc-run-ring                     # 编译裸机程序 + 跑描述符环/突发拷贝联调
make soc-run-rxchain                  # 编译裸机程序 + 跑 L1 接收链（chnest→MMSE→LDPC）
make soc-run-fft                      # 编译裸机程序 + 跑 FFT 256/1024/4096 联调
make soc-run-slot                     # 编译裸机程序 + 跑 slot 时基调度联调
make -C sim/soc run-wlbench            # 整机 wlbench 混合镜像（30~50 分钟）

# 协议链与其余门禁直接走子目录目标，例如：
make -C sim/soc run-pdcch
make -C sim/soc run-pdsch-full
make -C sim/soc run-prach
make -C sim/soc run-rach
```

手工使用 Verilator/gtkwave 时先 `source scripts/env.sh`
（否则 IDE 注入的 `LD_LIBRARY_PATH` 会让 g++ 选错 libstdc++）。

交叉编译裸机示例（Ubuntu 的 riscv64-unknown-elf 工具链需要 picolibc specs）：

```bash
make sw-check     # 同时做 RV32 与 RV64 编译检查
# 等价于：
riscv64-unknown-elf-gcc --specs=/usr/lib/picolibc/riscv64-unknown-elf/picolibc.specs \
  -march=rv32im -mabi=ilp32 -O2 -Isw/include -c sw/examples/cgra_matmul.c -o /tmp/cgra_matmul.o
```

## 文档

文档按功能块组织，总入口见 [docs/README.md](docs/README.md)：

- [硬件架构](docs/architecture/README.md)：系统组成、地址空间、主机接口、平台状态
- [CGRA 微架构](docs/architecture/cgra.md)：阵列、spad、ISA、描述符
- [编译器与微码](docs/compiler/README.md)：kernel YAML → 微码、映射与自检
- [软件栈](docs/software/README.md)：描述符环、DMA、双页运行时、内存布局
- [协议链](docs/protocols/README.md)：HLL 动词、17 个场景、Proto 运行器
- [验证体系](docs/verification/README.md)：三层验证、门禁、失败排查
- [性能与 PPA](docs/performance/README.md)：基线数字、利用率、面积/频率/功耗
- [项目与流程](docs/project/README.md)：里程碑、目录地图、开发规则

## 开发规则（人与 AI 共同遵守）

体系结构研究流程与硬规矩见工作区根 [`README.md`](../README.md)（R1–R5）与 [`docs/project/README.md`](docs/project/README.md)。
本文件不再内联规则块，也不再有 CLAUDE/GEMINI/Cursor/Copilot 的重复入口文件。
