# wlbench_cgra 变体：CGRA 可下沉清单与 VP 运行报告口径

本文件记录 `wlbench_cgra/` 变体在 `gpcp_4x4` 上的可下沉叶核清单、对账容差与
运行命令。设计依据 `.codeartsdoer/plans/wlbench-cgra-variant/design.md` §2.2。

原 `wlbench/` 零改动；变体只保留 `default` 主链路（273 PRB / 4096 FFT / LDPC BG2
Zc=80 / QAM map+demap / DMRS CE / MMSE / TB+CB CRC24）。

## 1. 可下沉叶核清单

实际下沉路径为 **C-BLK@1**（`include/wl_cgra_blk.h`）：参数为 `double*`/标量、禁止
`restrict`、数组索引全为编译期常量、无 `i32/i16` load/store、循环单层可全展开。
C-FIXED@1 / C-FFT@1 / C-LDPC@1 / C-MMSE@1 / C-DEMAP@1 的 `wl_q16*`/int32 叶核因整数
load/store 被判 host，仅保留为 host 侧参考实现。

### 1.1 下沉目标（probe 门禁对象）

| 组 | 源文件 | 入口 | 数量 | 参数 |
|---|---|---|---|---|
| FFT 蝶形块 | `core/wl_fft_blk.c` | `wl_fft8_blk` | 1 | `(double *re, double *im)`，8 点常量索引原地 |
| MMSE / demap | `core/wl_scalar_blk.c` | `wl_mmse_sc_blk`、`wl_demap_qpsk_blk`、`wl_demap_qam16_blk`、`wl_demap_qam64_blk` | 4 | 标量入 + `double *out`（2/4/6 个常量索引输出） |
| CRC | `core/wl_crc.c` | `crc24_step` `crc24_tail` `crc24b_step` `crc24b_tail` | 4 | `uint32_t` 裸标量 |

### 1.2 参考实现（不下沉，仅记录状态）

| 组 | 源文件 | probe 代表条目 | 说明 |
|---|---|---|---|
| 定点原语 | `core/wl_fixed.c` | `wl_q16_mul` | 整数比较/转换/除法 + i32 返回值 |
| FFT 逐级 | `core/wl_fft_cgra.c` | `wl_fft_stage_0` | 整数 load/store、函数调用、未展开控制流 |
| LDPC 逐层 | `core/wl_ldpc_cgra.c` | `wl_ldpc_layer_0_cgra` | 当前无 LDPC 下沉入口，`wl_ldpc_layer_0..41_cgra` 均为参考实现 |
| MMSE | `core/wl_mmse_cgra.c` | `wl_mmse_eq_cgra` | 同上（Q16 版为参考） |
| demap | `core/wl_demap_cgra.c` | `wl_demap_qpsk_sym_cgra` | 同上（Q16 版为参考） |
| 结果打包 | `core/wl_result.c` | `wl_result_words` | 函数调用、整数 load/store、非 double 数组 GEP |

主机侧调度入口（`wl_fft4096_blk`、`wl_ifft4096_blk`、`wl_mmse_run_blk`、
`wl_demap_run_blk`、`wl_ldpc_decode_cgra`）在主机执行，不下沉。

`tools/probe_cgra.sh` 的清单即上表：9 个 `role=sink` 下沉目标是 `--gate` 的判定
对象，6 个 `role=reference` 条目只记录状态、不参与门禁。

实测（`bash tools/probe_cgra.sh`，gpcp_4x4）：9 个下沉目标全部判为 `kernel`
（可下沉 9 / 不可下沉 0），6 个参考实现全部判为 `host`。其中 `core/wl_scalar_blk.c`
的 cgracc 在微码发射阶段报 `EmitError`（`wl_demap_qam64_blk` 分 3 段切分时
「操作数 n19 无法编码」），只产出 `partition.mk`，缺 `host_stubs.c`/`kernels.h`，
即该文件 4 个内核虽可下沉但桩未完整产出（`probe.json` 的 `emit_incomplete`）；
`core/wl_result.c` 同样 rc≠0（`wl_result_pack` 的 `icmp eq i32*` 无法解析），
但那只是参考实现，不影响下沉。

## 2. 对账口径与容差

| 类别 | 判据 |
|---|---|
| 整数核 CRC24（`crc24*`） | host 与 CGRA 下沉构建**逐位一致**（同一份 C 代码） |
| FFT / OFDM（`wl_fft8_blk` 块核对上参考浮点） | 相对误差 **rel ≤ 2e-3** |
| MMSE 均衡（`wl_mmse_sc_blk`） | 相对误差 **rel ≤ 2e-3** |
| demap（`wl_demap_*_blk`） | QPSK 硬判比特逐位一致；16/64QAM 相对误差 **rel ≤ 5e-3** |

`vp/tools/mixed_check.py --kind int` 对结果字逐字比较（结果字布局仍为 schema 5 /
309 字）；浮点核容差由 `tools/check_layered.py` 按上表固定阈值给出 PASS/FAIL 与首差异。

## 3. 运行命令

全部在 WSL 中、以变体目录为基准执行（脚本自行推导 `ROOT`）：

```bash
cd <ROOT>/wlbench_cgra

# a) 编译性探测：逐叶核跑 cgracc compile-c --auto --emit-build
bash tools/probe_cgra.sh
bash tools/probe_cgra.sh --gate     # 回退门禁（相对上次 probe.json）

# b) 混合构建 + VP 运行 + 逐字对账 + 利用率/周期
bash tools/run_vp_cgra.sh           # 默认 slots=200 seed=1
bash tools/run_vp_cgra.sh 5 1       # 自定义 slots / seed

# c) 等价 Makefile 入口
make                # host 运行器 build/wlbench_cgra_host
make golden         # 重算 testbench/golden/default_s200_seed1.txt
make cgra           # WB=<变体> ARCH=gpcp_4x4 vp/tools/gen_mixed.sh
make vp-check       # tools/run_vp_cgra.sh
```

## 4. 产物

| 路径 | 内容 |
|---|---|
| `build/cgra-gen/probe.json` | 逐叶核 `role` / `name` / `file` / `status` / `compilable` / `blockers` / `cgracc_rc` / `emit_stubs` + 汇总（含 `emit_incomplete` / `regressions`） |
| `build/cgra-gen/probe/<stem>/partition.json` | 各源文件的 cgracc 划分清单 |
| `build/cgra-gen/probe/<stem>/cgracc.log` | 该源文件 compile-c 的完整日志（定位 blocker 用） |
| `<vp>/build/gpcp-vp-cgra` | CGRA 混合构建可执行（命令行与 `gpcp-vp` 一致） |
| `<vp>/build/cgra-vp/base.txt` | host 参考结果字 |
| `<vp>/build/cgra-vp/vp_result.txt` | 混合构建结果字 |
| `<vp>/build/cgra-vp/vp_cycles.txt` | VP 周期账本（C-LEDGER） |
| `<vp>/build/cgra-vp/mixed_check.txt` | 逐字对账结论与首差异 |
| `<vp>/build/cgra-vp/util.txt` | CGRA 利用率报告（时间/槽/PE/算力/MAC/bank 冲突） |

## 5. 环境变量

| 变量 | 含义 | 默认 |
|---|---|---|
| `ARCH` | 目标架构 | `gpcp_4x4`（本变体唯一支持） |
| `BUILD` | VP 构建目录 | `build` |
| `GEN` | 探测输出目录 | `wlbench_cgra/build/cgra-gen` |
| `OUT` | 运行产物目录 | `<vp>/build/cgra-vp` |
| `KERNEL_JSON` | C-SELECT 清单 | 变体 `build/cgra-gen/selected_kernels.json`，缺省用 vp 既有清单 |
| `CGRA` / `TARGETS` | cgracc 仓库 / 目标描述目录 | `<ROOT>/cgracc`、`<ROOT>/GPCP_RTL/compiler/targets` |
| `PYTHON` | Python 解释器 | `python3` |

## 6. 约束

- 探测与运行只读变体源树，全部产物落在 `build/` 下，不向源树写入。
- 不复制也不修改 `vp/tools/`；只通过 `WB` 等环境变量指向变体。
- 不使用浮点运行时、动态内存或新三方库；结果字布局不变，仅 golden 属于变体自有。