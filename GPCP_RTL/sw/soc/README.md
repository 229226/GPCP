# sw/soc/ 目录结构

裸机程序、共享阶段实现与生成的微码头文件按类型分目录存放。

```
sw/soc/
├── bench/   44 个裸机程序（*_bm.c、proto_runner.c）
├── stages/  11 个阶段实现（*_stages.inc）
├── ops/     18 个场景算子表（*_ops.inc，供 -DPROTO_OPS_INC）
├── lib/     6 个共享算法库（fft_cpu、ssb_fft、ldpc_enc、gold_seq、zc_corr、dft_bluestein）
├── gen/     103 个生成头文件（*_prog.h / *_layout.h / *_tab.h / *_luts.h）
├── start.S / start_irq.S / link.ld / Makefile
└── README.md
```

## 各目录职责

| 目录 | 内容 | 约定 |
|---|---|---|
| `bench/` | 每个程序对应 `sim/soc/Makefile` 的一条 `run-*` 门禁 | 新程序加入 `PROGS`，并在 `verify.sh` 注册 |
| `stages/` | 协议阶段实现，手写基准与 `proto_runner` 共用 | 只写一次，不在两处复制算法 |
| `ops/` | 协议运行器的 `proto_ops[]` + 锚点块 | 编译期由 `-DPROTO_OPS_INC='"<scenario>_ops.inc"'` 选择 |
| `lib/` | FFT/LDPC 编码/Gold/ZC 等共享算法 | 被多个 stage/bench 复用 |
| `gen/` | `cgra/kernels/*.yaml` 与各生成器的输出 | **勿手改**；改 YAML 后 `make kernels` |

## 构建

Makefile 在 `sw/soc` 下运行，关键变量：

- `VPATH := bench:gen:stages:ops:lib`：规则里的裸文件名（如 `pdsch_stages.inc`、
  `pdsch_cn_prog.h`）自动在这些目录里查找。
- `CFLAGS` 带 `-I. -I../include -Igen -Istages -Iops -Ilib`。
- 显式编译命令用 `$(BENCH)/xxx_bm.c`；`start.S`、`link.ld` 留在根。

新增/移动文件时：

1. 源文件放对应目录，保持裸 include 名（`"pdsch_stages.inc"`）；
2. 如新增目录，更新 `VPATH` 与 `CFLAGS -I`；
3. 相对包含 `../include/...` 要按新深度改成 `../../include/...`（bench/stages/ops/lib
   比根深一层）。
4. 生成器的输出路径统一写到 `sw/soc/gen/`；不要直接写根目录。

## wlbench 重负载分项

`wlbench_bm` 支持 `WL_HEAVY=1`：在 `wl_run` 之后的计时区里追加跑
`wl_heavy_run`（宽 FFT / 3GPP BG2 LDPC / MMSE MIMO），三个 kernel 分开计时，
周期、校验和与运算量写到 `0x80320000` 的 22 个字，**不改变** `0x81E00000`
的 v5 结果契约（309 字）。

```bash
make -C sw/soc BUILD=../../build/sw_heavy wlbench_bm WL_HEAVY=1
# 或从 sim/soc 一键构建 + 仿真 + 解析：
make run-wlbench-heavy
```

输出布局见 `bench/wlbench_bm.c` 的 `WL_HEAVY` 段，解析器是
`wlbench/eval/heavy_report.py`。默认 `WL_HEAVY=0`，普通构建与门禁不受影响。

## 生成物

`gen/` 里的头文件全部由脚本生成：

- `*_prog.h`：`cgra/tools/gen_kernel_prog.py`（默认输出 `sw/soc/gen/`）；
- `*_layout.h`：`cgra/tools/layout_contract.py`；
- `*_tab.h` / `*_luts.h` / `rev4_lut.h` 等：`tools/gen/*` 或 `cgra/tools/*`。

改 kernel/表后运行：

```bash
make kernels
make -C sw/soc -j16 all
```

## wlbench_cgra 块核 → CGRA 通道（契约 WLKB@1）

把 `wlbench_cgra/core` 里**已下沉的真实块核**（M1 = 5 个 CRC 标量核）经
cgracc 生成的同名桩跑到 RTL CGRA 上，用**同源 host 参考**逐字对账。
它**不跑整链**：不链 `wl_state`/`wl_phy`，故 `.bss` 只有几十字节（构建期
`readelf/size` 断言 `< 4 KB`），不存在 MB 级清零开销——这是按铁律 R2
「SoC 只跑关键算子」做的形态，和 `run-wlbench-smoke`（整链 309 字）互不替代。

### 怎么跑

```bash
# 主门：5 个核 × 每核连续 2 次（首装 + 免重装复用 + 4 次换核重装），K_N=10
make -C GPCP_RTL/sim/soc run-wlbench-cgra
# 快速档：只 CRC24A 三核各 2 次（K_N=6）
make -C GPCP_RTL/sim/soc run-wlbench-cgra-smoke
# golden 重算（只在 bench 口径 / 内核算法变化后）
make -C GPCP_RTL/sw/soc wl_cgra_kb_golden          # SEL=3
make -C GPCP_RTL/sw/soc wl_cgra_kb_golden_smoke    # SEL=1
# 判定器变异自检（证明判定器真的在逐字比，而不是恒 PASS）
make -C GPCP_RTL/sim/soc wl_cgra_kb_mutate
```

### 判据（缺一不可）

exit `0x600D` / 无 timeout / `MAGIC+SCHEMA+NWORDS+EPI` /
`stub_err==0 && stub_sat==0` / **header+payload 共 128 字与 golden 逐字一致**
（整数核 bit-exact，无容差）/ `array_busy>0 && inst_issued>0 && array_runs==K_N`
（反向证据：阵列真动过）/ `cycles ≤ 预算`。

### 结果区（194 字，基址 `0x81E00000`，tb `--nwords 97`）

| 下标 | 内容 |
|---|---|
| 0..15 | header：MAGIC `0x574C4B31` / SCHEMA / NWORDS=194 / SEL / K_N / A_N / A_CRC / B_N / B_CRC / A_STIM / B_STIM / STUB_ERR / STUB_SAT / RSVD×2 / EPI `0x600D` |
| 16..127 | payload：+0..+9 十个内核返回值（按调用顺序），+10 A 组终值，+11 B 组终值 |
| 128..191 | `PERF[64]`（CGRA 计数器快照，**不参与** golden 比对） |
| 192..193 | `rdinstret` lo/hi（算 CPI） |

契约为**唯一定义**在 `tools/checks/wlkb_spec.py`；它 import 时正则解析
`bench/wl_cgra_kbm.c` 的 `enum` 做交叉校验，两侧漂移直接 `exit 2`
（`python3 tools/checks/wlkb_spec.py --selfcheck`）。

### `.bss < 4 KB` 为什么重要

`run-wlbench-smoke` 的 71.5M 拍里 ~83% 花在逐字节清 MB 级 struct（`.bss` 12.5 MB）。
本通道把内核清单收成白名单（只有 `wlbench_cgra/core/wl_crc.c`），`.bss` 掉到几十字节，
所以 `WL_BSS_CLEAR` **保持默认 1**（不清零是仿真专用捷径，这里没有理由用）。
`make ... wl_cgra_kb_sym` 会在构建期断言这条，防止有人后来把大结构链进来。

### 构建接线要点

- **独立 emit 目录** `cgracc/build/wb_cgra_soc`：变体 `core/wl_crc.c` 与主版不同
  （`crc24_parity_fold` 收成 `static inline`），微码必须按变体源重新生成，
  **不能**复用主链的 `wb_mixed`。
- `cgracc/build/wb_cgra_soc/.emit_stamp` = emit 命令（含
  `CGRA_CUT_BUDGET_S=600`）+ 源/头 sha256 + `model.yaml` sha256 + cgracc
  commit。变了才重 emit（一次约 200 s；预算降回默认 20 s 会切丢 crc24b_tail）。
- 变体核 `wlkcore/wl_crc.o` → `.host.o`（objcopy globalize+weaken）→ 由
  `host_stubs.o` 的**同名强符号**接管；`wl_cgra_kb_sym` 用 `nm` 断言
  5 个核都是「host.o 里 `W` / stubs.o 里 `T`」。
- 链接用 `link_wlbench.ld`（32 MB RAM），结果区与栈不与既有 bench 冲突。

### 纯新增 / 怎么退出

本通道全部是新增目标与新增文件，既有 `run-wlbench` / `-lite` / `-smoke` /
`-perf` / `-heavy` 一行未改。删掉 `run-wlbench-cgra*` 目标 +
`rm -rf cgracc/build/wb_cgra_soc build/sw_cgra*` 即完全退出，不影响任何现有门禁。

## wlbench_cgra 变体**整链** smoke → CGRA CRC（B0@1）

跑变体 `wlbench_cgra/core/wl_phy.c` 的完整 TX/信道/RX 链（C-BLK@1 叶核编排），
结果写 v5 309 字结果区，与变体 golden
`wlbench_cgra/testbench/golden/smoke_s1_seed1.txt` 逐字对账。
**B0 阶段只有 5 个 CRC 标量核下沉到 RTL CGRA**（`cgracc/build/wb_cgra_soc`
的强桩接管变体 `wl_crc.c` 的弱符号）；MMSE / demap / FFT / LDPC 全部保持
CPU double/int 实现——这是与 golden 逐字一致的唯一保证（不引入 Q14 定点语义）。

```bash
make -C GPCP_RTL/sim/soc run-wlbench-cgra-chain-smoke
# 等价的手工构建（前提：wb_cgra_soc 已存在；干净检出请先 make cgra-stubs-kb）：
make -C GPCP_RTL/sw/soc BUILD=../../build/sw_cgra_chain_smoke \
     WL_BSS_CLEAR=0 WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_bm
```

**冷启动**：`cgracc/build/` 被 gitignore，干净检出不带 `wb_cgra_soc`。
`run-wlbench-cgra-chain-smoke` 的第一条 recipe 会先以独立 make 调
`cgra-stubs-kb`（按 stamp 补跑 emit，约 200 s；自带 `check_stub_contract` +
manifest 检查），**单次 make 即可从零成功**。emit 固定 `CGRA_CUT_BUDGET_S=600`
（进 stamp）：cgracc 默认 20 s 墙钟预算在冷启动时会把 `crc24b_tail` 的切段搜索
切超时、保留主机，manifest 只剩 4 核而契约要 5 核。手工构建时若跳过
`cgra-stubs-kb`，会因 `partition.mk`/微码缺失而失败——不要省。

### 与两条既有 smoke 的区别

| 目标 | core | 结果契约 | 判据 |
|---|---|---|---|
| `run-wlbench-smoke` | 主仓 `wlbench/core` | v5 309 字 vs `wlbench_host --smoke` | 主链 309 字 + 结构门 |
| `run-wlbench-cgra-smoke` | 变体 `core/wl_crc.c` 单文件 | WLKB 194 字 | 块核通道，不跑整链 |
| `run-wlbench-cgra-chain-smoke` | 变体 `core/` 全 17 源 | v5 309 字 vs 变体 golden | 整链逐字 + CRC 真的走桩 |

### 参数（与 host `wlbench_cgra_host --smoke --seed 1` 完全同参）

1 PRB / 1 UE / 1 slot / 1 carrier / 1 cell / 简化信道 / LDPC 1 迭代 /
seed=1 / rbg_size=1；`phy.n_cells/cell_isolation_db/neighbor_load_*/slot`
按 `programs/wl_cli.c` 的 `--smoke` 后同步块显式写入。`config_hash`（结果字
`[4]`）与 golden 相同是"同参"的机器化证据。

### 判据（`tools/checks/check_wlbench_cgra_chain.py`，缺一不可）

exit `0x600D` / 无 timeout / header 24 字逐字 / **非 perf_work 296 字与 golden
逐字一致**（无容差）/ 尾部 marker `0x574C4243`、`slots==header.slots`、`seed==1`、
`0x600D` / `cgracc_stub_err==0 && cgracc_stub_sat==0` /
`array_busy>0 && array_runs>0 && inst_issued>0`（CRC 真的下发到阵列）/
`cycles ≤ 3e7`。

13 个 `cat=perf_work` 字（`phy_fft_ops`、`phy_ldpc_ops`、`phy_ldpc_iters`、
3 载波 × `(fft_ops,ldpc_ops)`、4 层 `phy_ops`）**不参与判定**，差异逐字报告；
口径与 `wlbench_cgra/testbench/result_spec.py` 的 `NON_CONFORMANCE_CATS` 一致。

### 结果区（381 个 32-bit 字，基址 `0x81E00000`，tb `--nwords 191`）

| 下标 | 内容 |
|---|---|
| 0..308 | v5 结果字（schema 5，与主链 smoke 同布局） |
| 309..312 | marker `0x574C4243` / slots / seed / `0x600D` |
| 313..376 | `PERF[64]`（CGRA 计数器快照，不参与 golden 比对） |
| 377..378 | `rdinstret` lo/hi（CPI 归因） |
| 379..380 | `cgracc_stub_err` / `cgracc_stub_sat`（必须都为 0） |

### 构建接线要点（`sw/soc/Makefile` 末尾的 `WCC_*` 节）

- **独立的 `WCC_CFLAGS`**：变体 `include/wlbench.h` 与主仓同名但布局不同，
  绝不能用含 `-I../../../wlbench/include` 的全局 CFLAGS（会先命中主仓头）。
- 17 个变体源用 `-DWL_CGRA_LEAF=1 -fno-inline`（内联会吞掉弱符号替换点）。
- `wlbench_cgra_chain.o`（`ld -r` 合并）上统一 objcopy 弱化 7 个符号：
  emit 的 5 个 CRC（从 `partition.mk` 读，不硬编码）+ `wl_memzero` + `ph_zero`。
  强符号来自 `host_stubs.o` 与 `bench/wl_fast_zero.c`；漏弱化会在链接期
  `multiple definition` 直接失败，不会静默退回 CPU。
- `WL_BSS_CLEAR=0` 只跳过 `start.S` 的 `.bss` 清零（Verilator RAM 初值即 0）；
  `wl_state_init`/`wl_phy_init` 的清零走 `wl_fast_zero.o` 的 8 字节批量实现。
  真机上板必须去掉 `WL_BSS_CLEAR=0`。
- 产物在独立 `build/sw_cgra_chain_smoke/`，不与主链 / WLKB 共用对象。

### 本次实测（2026-12-12，Verilator `sim/soc/build/Vgpcp_soc`）

冷启动（emit 目录与 chain build 均不存在）单次
`make -C GPCP_RTL/sim/soc run-wlbench-cgra-chain-smoke` 退出码 0、PASS：
emit 0.6 s→199 s（`CGRA_CUT_BUDGET_S=600`，5 核契约 + manifest 通过）、bench
编译 10 s、仿真 179 s、整目标墙钟 **389 s**；模型未重建（mtime 不变）。正常
复跑（stamp 命中跳过 emit）墙钟 180 s。

结果：cycles **9,350,682**（预算 3e7）、minstret **6,369,143**（CPI 1.47）；
header 24/24、非 perf_work **296/296** 与 golden 逐字一致，13 个 perf_work
字也与 golden 相同；`stub_err=0 stub_sat=0`，
`array_busy=6272 array_runs(CRC run)=64 inst_issued=90304 dma_beats=10060`。
（旧实测 9,347,690 对应的是此前某次 emit 的微码；重建后微码逐字确定，但拍数
差 +2,992 ≈ 0.03%，功能结果不变。）
dump 在 `GPCP_RTL/sim/soc/build/wlbench_cgra_chain_dump.txt`，结构化结论在
`.../wlbench_cgra_chain_check.json`。
