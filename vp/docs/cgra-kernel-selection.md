# CGRA kernel 下沉选型（C-SELECT@1）

> 契约：`design.md §2.2 C-SELECT@1`。本文件为其**人读说明**。
> 机读产物：`vp/build/cgra-gen/selected_kernels.json`，由 `vp/tools/probe_kernels.sh`
> 生成，供 T2（混合构建）/T4（分层对账）/T5（架构扫描）消费。

## 1. 目标

用 `cgracc compile-c` 对 wlbench 代表性 PHY kernel **逐一试编**，判定「可下沉 / 保留纯 C」，
并记录下游构建所需的：

- `kind ∈ {int, float}`：决定对账方式（C-CHECK：int 逐字、float 容差）；
- `extra_args`：该 kernel 下沉所需的额外编译参数（如 `--outline`）；
- `exclude`：为下沉该 kernel 需强制保留主机的函数（通常为空）。

`compilable=false` 的项由 T2 保留其纯 C 实现、不接管，并在构建报告显式标注（R6）。
探测只读 `wlbench/`，不向其源树写任何文件。

## 2. 探测方法

工具：`bash vp/tools/probe_kernels.sh`。可用环境变量覆盖
`ROOT`（项目根）、`OUT`（默认 `vp/build/cgra-gen`）、`ARCH`（默认 `gpcp_4x4`）、
`PRESETS`（默认 `nr-full`）、`SLOTS`（默认 `5`）、`PYTHON`。

依赖：WSL 中的 `clang`（`compile-c` 前端）、Python ≥ 3.10、PyYAML
（`pip install -e cgracc` 或 `pip install PyYAML`）。

等价调用（每个源文件做一次全文件 `--auto` 扫描，再逐候选归类）：

```bash
PYTHONPATH=cgracc python -m cgracc compile-c --auto --arch gpcp_4x4 \
    --target-path GPCP_RTL/compiler/targets -I wlbench/include -I wlbench/core \
    --src wlbench/core/wl_phy.c \
    --partition vp/build/cgra-gen/probe/wl_phy/auto/partition.json
```

两轮探测：

1. **baseline**：`--auto`，不加额外参数；
2. **`--outline`**：对含「规则数据并行自环」的内层再做一次子内核提取下沉尝试。

判定规则（读取 cgracc 生成的 `partition.json`）：

- 函数 `kind == "kernel"` 且已生成同名强符号桩（`stub`）→ **可下沉** `compilable=true`；
- 仅 baseline 可下沉 → `extra_args = []`；
- baseline 不可、仅 `--outline` 可下沉 → `extra_args = ["--outline"]`；
- 均不可下沉 → `compilable = false`，保留纯 C。

缺省保护：若整体**没有任何** `partition.json` 产出（cgracc/clang 不可用），脚本
**不写** `selected_kernels.json` 并以非 0 退出，让 T2 按其 C-SELECT 内置最小集合
（至少 `crc24_step`, int）兜底，避免用一份全 `false` 的清单误导构建。

## 3. 候选与结论

候选（`file` 相对 `wlbench/`）：

| kernel | file | kind | 说明 / 预期 |
|---|---|---|---|
| `crc24_step` | `core/wl_crc.c` | int | CRC24A 单字步进；**已证实可下沉**（见下） |
| `crc24_tail` | `core/wl_crc.c` | int | CRC24A 尾部；预期可下沉 |
| `crc24b_step` | `core/wl_crc.c` | int | CRC24B 单字步进；预期可下沉 |
| `crc24b_tail` | `core/wl_crc.c` | int | CRC24B 尾部；预期可下沉 |
| `wl_phy_fft` | `core/wl_phy.c` | float | OFDM FFT；循环上界依赖 `n`，多数情况需 `--outline`/区间 |
| `wl_phy_demap` | `core/wl_phy.c` | float | LLR 解映射；含运行期标量 `sigma2`，需 `--cases` 定区间，量化风险高 |
| `wl_phy_map` | `core/wl_phy.c` | float | QAM 映射；含指针/复数数组，可能保留纯 C |
| `wl_phy_slice` | `core/wl_phy.c` | float | 星座切片；预期可下沉（算术密集） |
| `ph_conv_channel` | `core/wl_phy.c` | float | 信道卷积；参数化长度，可能需区间 |
| `ph_gold_next` | `core/wl_phy.c` | int | Gold 加扰单步；预期可下沉 |
| `xor_shifted` | `core/wl_ldpc.c` | int | LDPC 编码内层，`static`、指针/动态下标 |
| `decode_flooding` | `core/wl_ldpc.c` | int | LDPC 泛洪译码内层，多层控制流 |
| `decode_layered` | `core/wl_ldpc.c` | int | LDPC 分层译码内层，多层控制流 |

**确定结论**：`crc24_step`（`core/wl_crc.c`, int）已由既有 `cgracc/build/wb_mixed`
混合构建证实可下沉——其 `manifest.json` 同时含 `crc24_step / crc24_tail /
crc24b_step / crc24b_tail`，`partition.mk` 以强符号桩接管这些函数。

**其余候选**以 `selected_kernels.json` 的实际探测结果为准（本文件给预期，不作权威）。
预期分层：

- CRC 系列（int）→ 可下沉；
- `wl_phy_fft / wl_phy_demap / ph_conv_channel`（float，运行期标量/复数）→ 多数需
  `--outline` 或 `--cases` 才能下沉，否则保留纯 C；
- LDPC 内层（`static`、指针/动态下标/多层控制流）→ 预期多数不可下沉，保留纯 C。

`compilable=false` 的项统一由 T2 保留纯 C，构建报告中标注「未下沉」。

## 4. 对账与量化 / 误差风险

- **int kernel**：C-CHECK `--kind int` 逐字一致，无量化误差（CRC、Gold、LDPC 若下沉属此类）。
- **float kernel**：C-CHECK `--kind float --tol-rel` 容差对账。cgracc 前端做定点（Q）定标，
  硬件乘法仅 16 位有符号，存在量化误差；FFT / 解映射需关注 EVM 不劣化、BER 不退化。
- `wl_phy_demap` 含运行期标量 `sigma2`：无 `--cases` 时扫描阶段会判为 host；下沉需提供
  测试向量以确定 Q 区间（`--cases FILE`）。
- 主要风险点：复数定点拆分、动态下标展开、跨 PE spad 中转带来的精度与延迟变化；
  需要容差对账兜底的项应在 `selected_kernels.json` 中保持 `kind="float"`。

## 5. 产物与消费者

`vp/build/cgra-gen/selected_kernels.json`（schema 见 C-SELECT@1）：

```json
{"arch":"gpcp_4x4",
 "kernels":[{"name":"crc24_step","file":"core/wl_crc.c","compilable":true,
             "kind":"int","extra_args":[],"exclude":[]}],
 "workload":{"presets":["nr-full"],"slots":[5]}}
```

- **T2 `gen_mixed.sh`**：读 `compilable / extra_args / exclude`，据此决定下沉集合与编译参数；
  `compilable=false` 项保留纯 C。JSON 缺失时用内置最小集合兜底。
- **T4 `mixed_check.py`**：据每项 `kind` 选择 `int` 逐字或 `float` 容差对账。
- **T5 `sweep_arch.py`**：透传选定集合，在 `gpcp_4x4` / `gpcp_8x8` 下批量构建运行。
## 6. wl_phy 内层子内核 `--ll` + bound 下沉实验（T9）

为绕过 Windows 侧 clang 依赖，先预生成 `.ll`，再用 `--ll` 跑 `compile-c`：

```bash
cd /mnt/d/Data/GPCP
clang -S -emit-llvm -O1 -I wlbench/include -I wlbench/core \
  wlbench/core/wl_phy.c -o vp/build/fft-probe/phy.ll
cd cgracc
PYTHONPATH=$PWD python3 -m cgracc compile-c \
  --ll /mnt/d/Data/GPCP/vp/build/fft-probe/phy.ll \
  --auto --arch gpcp_4x4 --target-path /mnt/d/Data/GPCP/GPCP_RTL/compiler/targets \
  --partition <out.json> --outline --outline-bound %P=LO:HI [--cases <json>]
```

关键机制（决定 bound 怎么给）：

- `--outline` 的**可降低性预检**只用**全局** `--outline-bound %P=LO:HI`（无函数前缀）；
  某 `sub_*` 若在此被回滚，就不会被提取，后续任何参数都救不回。
- `--outline-inwords FUNC:%P=N` 与 `FUNC:%P=LO:HI` 形式只作用于预检之后的 `lower`，
  **无法让已回滚的 `sub_*` 复活**。
- 每个 `sub_*` 的循环上界是它的一个函数参数（phi/icmp 的上界操作数），需按该参数编号给
  `--outline-bound` 才能把循环展开到编译期。

### 6.1 逐候选实验结果

| 子内核 | 内层角色 | 上界参数 | 已尝试参数 | 结果 | 根因 |
|---|---|---|---|---|---|
| `sub_wl_phy_fft_5` | **FFT radix-2 蝶形主体** | `%46` | `--outline-bound %46=1:64`（并试 4/8/16/64） | 回滚 | 访存全局旋转因子表 `@s_tw` 的 GEP；`%0` 是 `%struct.wl_ph_c*` struct 指针，均不支持 |
| `sub_wl_phy_fft_6` | 逆变换缩放 `x[i]*s`（极小辅助核） | `%95` | `--outline-bound %95=1:32` | 回滚 | `%98` 访问 `%struct.wl_ph_c*` struct 指针字段，无法解析成 spad 地址 |
| `sub_wl_phy_map_10` | map re 打包（reduction 内层） | `%51`(+`%56`=qm) | `%51=1:4 %56=2:8` | lower 成功但 **0 节点** | 仅累加、无输出写，DCE 后为空 → 非可用核 |
| `sub_wl_phy_map_11` | map im 打包（reduction 内层） | `%52`(+`%61`) | `%52=1:4 %61=2:8` | **0 节点** | 同上（reduction 无输出） |
| `sub_wl_phy_slice_12` | 硬判决量化 `i<2`（极小辅助核） | 常量 `i<2` | 试 `%6/%10/%11/%12` | 回滚 | 乘法 `%17(load)*%6(nrm)` 操作数区间未知；需 `--cases` 提供输入值域 |

`--auto --outline` 下留主机的宿主函数及原因：

- `wl_phy_fft`：if/else 未结构化（bit-reversal 交换）；
- `wl_phy_map`：运行期除数 `nbits/qm`；
- `wl_phy_demap`：运行期位移量 `m` + 全局表 `s_ginv` 动态下标；
- `wl_phy_slice`：全局星座表 `s_norm` 动态下标；
- `ph_conv_channel`：i64 运算 / struct 指针。

### 6.2 结论（区分「极小辅助核」与「真实主体」）

- **真实 FFT/map 内层主体不可下沉**：`sub_wl_phy_fft_5`（radix-2 蝶形）依赖全局旋转因子表
  `@s_tw` 与 `%struct.wl_ph_c*` 指针传参；`wl_phy_map/demap/slice` 依赖全局星座表
  `s_norm`/`s_ginv` 与运行期位移/除数。这些是 cgracc **编译器能力边界**（不支持全局表动态
  下标、struct 字段指针），**并非循环上界问题**，`--outline-bound` / `--cases` 均无法解决。
- **reduction 极小辅助核不可用**：`sub_wl_phy_map_10/11` 虽是内层，但只是 bit 打包累加，
  累计值不导出（无输出写），lower 后 0 节点，无实际工作。
- **唯一可下沉的 wl_phy 内核是完整小函数**：`ph_abs2`（float，`a.re*a.re+a.im*a.im`，
  6 节点）、`ph_gold_next`（int，36 节点），均 baseline `--auto` 直接下沉、无需任何额外参数。
- 因此 wl_phy.c 在本 cgracc 版本下只能提供「极小纯算术辅助核」作 float 下沉点；
  FFT/map/demap/slice/channel 全部保留纯 C（`compilable=false`），与 C-SELECT 的
  `compilable=false → 保留纯 C` 语义一致。

### 6.3 误差风险

- `ph_abs2`（float）下沉需容差对账：`a.re²+a.im²` 动态范围大，Q 定标须防溢出/精度损失，
  建议 `--tol-rel 1e-3` 起步并观察 EVM。
- 当前 FFT/DEMAP 等真实主体不下沉，无量化误差；若后续扩展 cgracc 支持全局表/struct 指针后
  再尝试下沉，必须重新做 EVM/BER 量化。
- reduction 辅助核（0 节点）下沉无收益，不纳入构建。