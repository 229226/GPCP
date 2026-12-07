# wlbench 主链路 NR 规模化 —— 目标架构设计（增量）

> 架构师：高见远（Gao）｜输入：`docs/prd-nr-scale.md`（142 行增量 PRD）、`docs/architecture.md`（基线）、`include/wl_phy.h`、`include/wl_heavy.h`、`include/wlbench.h` 及 34 个跟踪文件的逐文件读码核查。
> **文档性质**：增量。基线为 `docs/prd.md` + `docs/architecture.md`（提交 `e67ce28`）。本文只描述相对基线的 **delta**，基线已讲透的分层、目录树、CLI 分组、契约机制、评分公式 **不再重复**，需要时直接引用。
> **路径基准（重要）**：基线 §2.1 曾规划"把 `wlbench/` 提升到仓库根 `<repo>/`"，但实际仓库 `e67ce28` 的文件**仍全部位于 `<repo>/wlbench/` 子目录**。按 team-lead 已定约束「子目录保持不变、不提升、外部目录 GPCP_RTL/cgracc/vp 不碰」，**本文所有路径均以 `wlbench/` 为前缀**，不执行基线 §2.1 的提升动作。

---

## 0. 决策摘要（本文采用的架构决断）

| 议题 | 定案 | 依据 / 论证 |
|---|---|---|
| 目录 | 保持 `wlbench/` 子目录，不提升 | team-lead 约束；实际代码就在此 |
| 容量 | 273 PRB / FFT 4096 / SC 3276；coded 缓冲按满 256QAM 定容 | P0-1；满带宽满 MCS 不越界 |
| FEC | 新增**唯一** LDPC 内核 `src/wl_ldpc.c`（BG2/Zc=80），主链路 TX/RX 全切；`ph_viterbi` 主路径删除 | P0-2；去重 US4 |
| CB 分割 | 按 TS 38.212 做 CB 分割 + CRC24A（TB 层）+ CRC24B（CB 层），`WL_MAX_CB=80` 编译期常量；**超限在 `wl_config_validate` 显式拒绝，不静默截断** | PRD Q1 / team-lead Q1；见 §4.3 |
| 内存 | `wl_phy_ctx`≈4.05 MiB、`wl_stim`≈1.53 MiB；全部静态存储，修复 `hh[]` 栈数组 | P0-1；A8 无 malloc/裸机可移植 |
| heavy FFT | 默认 1024 → **8192**，`WL_HEAVY_MAX_FFT` 4096 → 8192 | team-lead Q3；8192 超出主链路工作点，非重复 |
| heavy LDPC | 内核共用，工作点换 **BG2/Zc=208**（大提升因子），golden 重建 | team-lead Q3；尺寸 2.6×，非重复 |
| heavy MIMO | **保留**，4×4 复数矩阵求逆 + 32 trials | team-lead Q3；主链路无多天线矩阵求逆，非重复 |
| 契约 | 主结果字 schema 3 → **4**，`WL_R_PHY_VITERBI_OPS` → `WL_R_PHY_LDPC_OPS`；heavy version 1 → 2；一律走 `gen_contract.py` | PRD Q2 / P0-5 |
| slots | 先测速后定；`slots_default=clamp(⌊48/T_slot⌋,1,500)`、`gate_slots=clamp(⌊10/T_slot⌋,2,50)` | P0-3 / team-lead Q4；见 §6 |
| Q16 | 本期**同步切 LDPC**，与主链路共用工作点；若实测阻塞则显式排除并在门禁标注 | PRD Q5 / P1-3；见 §12 R5 |

---

## 1. 实现方案与框架选型

### 1.1 技术栈（不引入新依赖）

沿用基线 §1.1，零新增框架/库：

| 层 | 选型 | 增量理由 |
|---|---|---|
| 核心算法 | 纯 C11（`-std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off`） | 大缓冲仍用编译期固定数组，无 malloc，裸机可移植（PRD 决策 4） |
| 数值内核 | `src/wl_math.h`（自实现 sqrt/log/exp） | FFT 4096 点仍不需要 libm |
| FEC | LDPC BG2（TS 38.212），基矩阵 `wl_ldpc_bg2.h`、内核 `src/wl_ldpc.c` | 复用 heavy 的 Zc=80 实现路径，抽取为唯一实现 |
| 工具链 | Python 3 标准库 + GNU Make | 契约生成、golden、测速数据落盘均已有脚本 |

明确不引入：CMake、numpy、任何第三方 LDPC 库、动态内存。

### 1.2 核心技术难点与对策

| 难点 | 现状 | 对策 |
|---|---|---|
| **大缓冲栈溢出** | `wl_phy.c:659` 有栈上 `wl_ph_c hh[WL_PHY_MAX_FFT]`；FFT 256→4096 后此数组 4 KB → **64 KB**；`wl_bench_link_stim` 含 `wl_stim`（新 1.53 MiB）若为栈变量直接爆栈 | `hh[]` 改为复用 `wl_phy_ctx` 内新增 `h_fft[]`（静态）；`host_main.c` 的 stim 提为文件级 `static`；`wl_state` 已是 `static`（`host_main.c:13`）✓；见 §3.3 |
| **卷积码→LDPC 的语义替换** | `phy_run()` 硬编码 `ph_conv_encode`/`ph_viterbi`/`enc_len=2*(info_len+6)` | TX/RX 双段改造 + CB 分割；统计字段改义；见 §4 |
| **LDPC 两套实现** | `ldpc_*` 全在 `wl_heavy.c`，全局 `g_*` 文件级 static | 抽取到 `src/wl_ldpc.c` + `include/wl_ldpc.h`，主链路与 heavy 共用唯一内核；Zc 参数化以支撑 heavy 的非重复工作点；见 §4.1/§5 |
| **满带宽 TB 超过单 CB 容量** | BG2/Zc=80 单 CB 仅 K=800 bits；满带宽需 ~79 CB | 做 CB 分割，`WL_MAX_CB=80`；TB 信息上限显式声明并在 validate 拒绝超限；见 §4.3 |
| **契约/ golden 假通过** | `phy_viterbi_ops` 语义已变；旧卷积码 golden 会被误判通过 | schema 3→4 + 字段改名 + 全量重建 golden + `contract-check` 负例；见 §7 |
| **默认 slots 失真** | `slots=500` 是旧算力口径，放大 ~28× 后单次运行不可用 | 先原型实测每 slot 耗时并落盘，用公式反推；见 §6 |

### 1.3 架构模式（沿用基线 §1.3，新增两点）

- **分层**：`公开契约层(include/)` → `核心算法层(src/ 纯 C11)` → `主机 I/O(host_main.c)` → `验证评分层(Python)`，依赖单向向下。
- **静态激励 / 计时区分离**：`wl_phy_prepare()` 在计时区外，`wl_phy_rx()` 只跑 RX（基线已有）。
- **【新】算子唯一实现 + 参数化实例化**：FFT/LDPC 各只保留一份内核；主链路与 heavy 通过**编译期/运行期参数**（FFT 点数、LDPC Zc）实例化不同工作点，实现"去重但不重复"。
- **【新】大对象静态单例**：`wl_phy_ctx` / `wl_stim` / `wl_state` 全部静态存储，函数内部只传指针，禁止值传递。

---

## 2. 文件变更清单（相对基线 `e67ce28`）

> 路径前缀统一为 `<repo>/wlbench/`。动作：**新增 / 修改 / 删除 / 重建（生成物）/ 保留**。

### 2.1 C 头文件与核心

| # | 文件 | old → new（关键变化） | 动作 |
|---|---|---|---|
| 1 | `include/wl_phy.h` | 容量常量 8→273 / 96→3276 / 256→4096；`WL_PHY_MAX_CODED` 8192→320000、`WL_PHY_MAX_ENC` 9216→332800、`WL_PHY_MAX_INFO` 4096→64000；新增 `WL_MAX_CB=80`、`wl_phy_ctx.h_fft[]`、`wl_phy_stats.ldpc_ops`/`ldpc_iters`/`cb_clamp_cnt`（替换 `viterbi_ops`） | **修改** |
| 2 | `include/wlbench.h` | `WL_RESULT_VERSION` 3→**4**；`WL_R_PHY_VITERBI_OPS`→`WL_R_PHY_LDPC_OPS`；`WL_R_PHY_RESERVED`→`WL_R_PHY_LDPC_ITERS`（总字数仍 244）；`WL_MAX_RB`/`WL_MAX_RBG` 100→273；新增 `WL_CB_OVERHEAD_BITS` 等元数据注释 | **修改** |
| 3 | `include/wl_ldpc.h` | — （新：`wl_ldpc_build/encode/decode/syndrome/channel` API + Zc 参数化声明） | **新增** |
| 4 | `include/wl_heavy.h` | `WL_HEAVY_MAX_FFT` 4096→8192；`WL_LDPC_Z` 80→参数化（新增 `WL_LDPC_Z_HOST=80`/`WL_LDPC_Z_HEAVY=208`）；`WL_HEAVY_VERSION` 1→2 | **修改** |
| 5 | `include/wl_ldpc_bg2.h` | 保留（BG2 shift 表与 Zc 无关，主链路/heavy 共用） | **保留** |
| 6 | `include/wl_ldpc_golden.h` | 新增 Zc=208 的 `WL_GOLDEN_CW_FNV_Z208`/`WL_GOLDEN_DEC_FNV_Z208` 等 | **修改** |
| 7 | `include/wl_phy_fixed.h` | Q16 定点若同步 LDPC 则对齐新 stats 字段；否则标注"暂不支持 NR 满带宽" | **修改** |
| 8 | `src/wl_ldpc.c` | — （新：从 `wl_heavy.c` 抽取的 LDPC 唯一内核，含 `g_*` 工作区，Zc 参数化） | **新增** |
| 9 | `src/wl_crc.c` | 保留 CRC24A；新增 CRC24B kernel（`crc24b_step/tail`，poly **`0x1800063`**，见实施勘误） | **修改** |
| 10 | `src/wl_internal.h` | 新增 `crc24b_step/tail` 声明；LDPC 公共宏 | **修改** |
| 11 | `src/wl_phy.c` | 删 `ph_trellis`/`ph_conv_encode`/`ph_viterbi`；TX/RX 改 LDPC+CB 分割+CRC24B；修 `hh[]` 栈数组；FFT 上限 4096 | **修改** |
| 12 | `src/wl_heavy.c` | 删 `ldpc_*` 实现与 `g_*`（改调用 `wl_ldpc.c`）；FFT 默认 1024→8192；LDPC 工作点 Zc=208 | **修改** |
| 13 | `src/wl_config.c` | `slots` 默认值由 §6 实测定；新增 `preset=nr-full` 参数；`wl_config_validate` 增 CB 上限检查 | **修改** |
| 14 | `src/wl_result.c` | 打包 `WL_R_PHY_LDPC_OPS`/`WL_R_PHY_LDPC_ITERS` | **修改** |
| 15 | `src/host_main.c` | 新增 `--preset nr-full`（可选 `--phy-fec conv` 为 P2）；stim 改静态；slots 默认同步 | **修改** |
| 16 | `src/phy_selftest.c` | 改 LDPC 编解码回环 + ≥9 SNR 点 BLER 单调 + CB 分割/CRC24B 测试 | **修改** |
| 17 | `src/heavy_selftest.c` | 适配 8192 FFT / Zc=208 / version 2 | **修改** |
| 18 | `src/wl_phy_fixed.c` | Q16 同步 LDPC 或显式标注排除 | **修改** |
| 19 | `src/wl_result.c`、`src/wl_mac.c`、`src/wl_bench.c`、`src/wl_channel.c`、`src/wl_rng.c`、`src/wl_math.h` | 仅随 `WL_MAX_RB=273` / stats 字段改名被动适配（下标/字段名走契约，无硬编码） | **修改（轻量）** |
| 20 | `Makefile` | `SRC` 加 `src/wl_ldpc.c`；`ARGS`/`SLOTS`/`gate --slots` 按 §6 定型；新增 `perf` 目标 | **修改** |

### 2.2 Python 工具链 / 文档 / 新文件

| # | 文件 | old → new（关键变化） | 动作 |
|---|---|---|---|
| 21 | `tools/gen_contract.py` | 解析新字段名/元数据（一般无需改解析逻辑，仅需确认 `@cat` 注释完整） | **修改（可能轻量）** |
| 22 | `tools/perf_probe.c`（或 perf harness） | — （新：包 `wl_phy_link` 的 per-slot 计时 harness，见 §6） | **新增** |
| 23 | `testbench/contract.gen.py` | schema 4 / `ldpc_ops` 字段 / heavy v2 | **重建（生成物）** |
| 24 | `testbench/result_spec.py` | 走生成物；容差档位适配 LDPC 计数口径 | **修改** |
| 25 | `testbench/check.py` | 9 变异 golden 按新字段重建；schema 4 头部断言 | **修改** |
| 26 | `testbench/ref_model.py` | `W` 字典用字段名；跨字段不变量把 Viterbi ops 派生改 LDPC ops | **修改** |
| 27 | `testbench/heavy_check.py` | golden 更新（8192 FFT / Zc208 / v2）；下标仍走契约 | **修改** |
| 28 | `testbench/heavy_golden.txt` | 4 case × 3 checksum 重建 | **重建** |
| 29 | `eval/score.py` | `derive_workload()` 的 FFT/VITERBI 派生改 LDPC ops；读 heavy v2 | **修改** |
| 30 | `eval/multiseed.py` | 下标走 `contract.gen`；新 slots/gate | **修改** |
| 31 | `eval/heavy_report.py` | 按 8192/Zc208 工作点汇总 | **修改** |
| 32 | `eval/sweep.py` | 支持 `nr-full` preset | **修改** |
| 33 | `docs/result-contract.md` | schema 4 字段表 | **重建（生成物）** |
| 34 | `docs/perf-baseline.md` | — （新：实测方法/环境/每 slot 耗时/slots 推导） | **新增** |
| 35 | `docs/architecture-nr-scale.md` | — （本文） | **新增** |
| 36 | `docs/{api,cli,correctness,phy-variants,heavy-kernels,scenarios-and-scoring}.md`、`README.md` | 同步 NR 工作点、FEC=LDPC、CB 上限声明、新 preset、perf-baseline 导航 | **修改** |
| 37 | `docs/architecture.md`、`docs/prd.md` | 加一段"NR 规模化后以本文为准"的指针，不改基线正文 | **修改（指针）** |

**明确不新增/不删除**：不提升目录、不删 `wlbench/` 任何跟踪文件（`wl_heavy.c` 只搬走 LDPC 段，MMSE/FFT 保留）、不新增第三方依赖、不改外部 GPCP_RTL/cgracc/vp。

---

## 3. 数据结构、容量常量与内存预算

### 3.1 容量常量（新值，编译期固定，无 malloc）

文件：`include/wl_phy.h`、`include/wlbench.h`、`include/wl_heavy.h`

```c
/* wl_phy.h —— 满带宽口径 */
#define WL_PHY_MAX_PRB      273
#define WL_PHY_MAX_SC       (WL_PHY_MAX_PRB * 12)   /* 3276 */
#define WL_PHY_MAX_FFT      4096
#define WL_PHY_MAX_SYM      14
#define WL_PHY_TAPS         3
#define WL_MAX_CB           80       /* 满带宽 CB 分割上限（编译期常量） */

/* 数据 RE 上界：3276 SC × (14-2) 数据符号 × qm_max(8) = 314496 */
#define WL_PHY_MAX_CODED    320000   /* 速率匹配后传输比特，向上取整 */
#define WL_PHY_MAX_INFO     (WL_MAX_CB * 800)   /* 64000：TB 信息 + CRC 空间 */
#define WL_PHY_MAX_ENC      (WL_MAX_CB * 4160)  /* 332800：各 CB codeword 拼接 */
#define WL_CB_OVERHEAD_BITS 1944     /* = CRC24A(24) + WL_MAX_CB*CRC24B(24) */

/* wlbench.h */
#define WL_MAX_RB           273      /* 原 100 */
#define WL_MAX_RBG          273      /* 原 100，与 RB 上限对齐 */

/* wl_heavy.h —— 非重复工作点 */
#define WL_HEAVY_MAX_FFT    8192     /* 原 4096 */
#define WL_LDPC_Z_HOST      80       /* 主链路 / 默认 LDPC */
#define WL_LDPC_Z_HEAVY     208      /* heavy 大提升因子工作点 */
```

### 3.2 内存预算表（新尺寸与总字节数）

约定：`wl_ph_c = {double re, im} = 16 B`；`double=8 B`；`int16_t=2 B`；`int32_t=4 B`；`uint64_t=8 B`；`uint8_t=1 B`。

#### `wl_phy_ctx`（含新增 `h_fft[]`、`cb_meta[]`）

| 字段 | 类型 / 元素数 | 字节 | 用途 |
|---|---|---:|---|
| `tx[]` | `wl_ph_c[4096]` | 65,536 | IFFT 输入 |
| `rx[]` | `wl_ph_c[4096]` | 65,536 | FFT 输入 |
| `td[]` | `wl_ph_c[4160]` | 66,560 | 时域（FFT+64 CP） |
| `grid[][]` | `wl_ph_c[14][3276]` | 733,824 | 资源栅格 |
| `h_ir[]` | `wl_ph_c[4096]` | 65,536 | 时域冲激响应 |
| `h_true[]` | `wl_ph_c[4096]` | 65,536 | 真实频响（指标） |
| `h_ls[]` | `wl_ph_c[3276]` | 52,416 | LS 信道 |
| `h_est[]` | `wl_ph_c[3276]` | 52,416 | 估计信道 |
| `eq[]` | `wl_ph_c[3276]` | 52,416 | 均衡输出 |
| **`h_fft[]`** | `wl_ph_c[4096]`（新） | 65,536 | **替换 `hh[]` 栈数组**，信道频响 FFT 缓冲 |
| `info[]` | `uint8_t[64000]` | 64,000 | TB 信息比特 |
| `enc[]` | `uint8_t[332800]` | 332,800 | 各 CB codeword 拼接 |
| `coded[]` | `uint8_t[320000]` | 320,000 | 速率匹配后比特 |
| `rx_info[]` | `uint8_t[64016]` | 64,016 | 译码输出 TB |
| `scr[]` | `uint8_t[320000]` | 320,000 | 加扰序列 |
| `dmrs_re[][]` | `double[2][3276]` | 52,416 | DMRS 参考 |
| `dmrs_im[][]` | `double[2][3276]` | 52,416 | DMRS 参考 |
| `llr[]` | `int16_t[320000]` | 640,000 | 解调 LLR |
| `llr_dec[]` | `int16_t[332800]` | 665,600 | 解速率匹配 LLR |
| `dec[]` | `uint64_t[64016]` | 512,128 | 打包译码比特 |
| **`cb_meta[]`** | `struct{int info,code,ok}[80]`（新） | 960 | CB 分割元数据 |
| `st` | `wl_phy_stats` | ~240 | 统计（含 `ldpc_ops/iters`） |
| **合计** | | **≈ 4,309,928 B ≈ 4.11 MiB** | 基线 ≈150 KiB，**约 28×** |

#### `wl_stim`（静态激励，计时区外生成）

| 字段 | 类型 / 元素数 | 字节 |
|---|---|---:|
| `grid[][]` | `wl_ph_c[14][3276]` | 733,824 |
| `dmrs_re[][]` / `dmrs_im[][]` | `double[2][3276]` ×2 | 104,832 |
| `h_true[]` | `wl_ph_c[4096]` | 65,536 |
| `info[]` | `uint8_t[64000]` | 64,000 |
| `coded[]` | `uint8_t[320000]` | 320,000 |
| `scr[]` | `uint8_t[320000]` | 320,000 |
| 标量字段 | `int/double × ~12` | ~96 |
| **合计** | | **≈ 1,608,288 B ≈ 1.53 MiB** |

#### 派生对象与 LDPC 工作区

| 对象 | 组成 | 字节 | 存储安排 |
|---|---|---:|---|
| `wl_state` | 含 `wl_phy_ctx phy_ctx`(4.11 MiB) + 16 UE + KPI | ≈ 4.2 MiB | **文件级 `static wl_state g_state;`**（`host_main.c:13` 已满足）✓ |
| `wl_bench_link_stim` | 含 `wl_stim phy`(1.53 MiB) | ≈ 1.53 MiB | **改为文件级 `static`**（当前栈分配会爆栈） |
| LDPC 工作区（`wl_ldpc.c`） | `g_*`：`g_edge_var[15760]`i16 + `g_chk_start/var_start/var_edge/v2c/c2v/llr/vsum` + `g_cw[4160]`/`g_info[800]`u8 | ≈ 282 KiB（按 Zc=80）／≈ 750 KiB（按 Zc=208 上限） | **文件级 static，主链路与 heavy 共享唯一一份** |

### 3.3 静态存储安排（避免栈溢出，A8）

1. **`wl_phy.c:659` 的 `wl_ph_c hh[WL_PHY_MAX_FFT]`** 是当前最大的栈隐患：256→4096 后 4 KB→64 KB。改为写入 `p->h_fft[]`（§3.2 新增，位于静态 `wl_state`），函数内只传指针。
2. **`host_main.c` 的 `wl_bench_link_stim`**：当前栈上 1.53 MiB 必爆栈；改为文件级 `static wl_bench_link_stim g_bench_stim;`。
3. **`phy_selftest.c:156` 的 `static wl_phy_ctx ctx`** 已是静态 ✓；其 `test_constellation` 内 `wl_ph_c sym[256]` 等小数组不变。
4. **`wl_phy_link/prepare/rx` 签名保持传指针**，禁止按值传递 `wl_phy_ctx`/`wl_stim`。
5. **编译期断言**：在 `wl_phy.h` 加 `_Static_assert(WL_PHY_MAX_SC == WL_PHY_MAX_PRB*12, ...)`；在 `wl_ldpc.c` 加 `_Static_assert(WL_BG2_NONZERO*WL_LDPC_Z_HOST == WL_LDPC_E_HOST, ...)` 防止常量漂移。
6. 裸机可移植性验证：`nm build/wlbench_host | grep -i malloc` 为空；`readelf -S` 确认大对象落在 `.bss`。

---

## 4. LDPC 接入主链路方案

### 4.1 唯一 LDPC 内核抽取（去重的根本手段）

现状：`ldpc_build`/`ldpc_encode`/`ldpc_channel`/`ldpc_decode`(flooding)/`ldpc_decode_layered`/`ldpc_syndrome_ok` 及全局 `g_*` 全在 `src/wl_heavy.c`（1012 行的大文件），主链路无法复用。

**改造**：新建 `src/wl_ldpc.c` + `include/wl_ldpc.h`，把这些符号**整体搬迁**为唯一实现，`wl_heavy.c` 与 `wl_phy.c` 都调用它。为支持 heavy 的 Zc=208 非重复工作点，内核做**Zc 参数化**：

```c
/* include/wl_ldpc.h */
void wl_ldpc_build(int Zc);                                    /* 建 Tanner 图，g_* 按入参 Zc 填充 */
void wl_ldpc_encode(int Zc, const uint8_t *info, uint8_t *cw);  /* K=KB*Zc → N=NB*Zc */
int  wl_ldpc_decode(int Zc, const int32_t *llr, int max_iter,
                    int layered, uint8_t *cw);                 /* llr 由调用方提供（解速率匹配后） */
int  wl_ldpc_syndrome_ok(int Zc, const uint8_t *cw);
void wl_ldpc_channel(int Zc, const uint8_t *cw, double snr_db,
                     uint32_t seed, int32_t *llr_out);          /* heavy 的 AWGN LLR 生成 */
```

关键接口变化：
- 原 `ldpc_decode(max_iter, cw)` 从全局 `g_llr[]` 读 LLR；新 API **显式接收 `llr` 入参**，使主链路能把自己 demap 出的 LLR 送进译码器（这是接入主链路的必要解耦）。
- `g_*` 工作区数组按 `max(WL_LDPC_Z_HOST, WL_LDPC_Z_HEAVY)=208` 定容（编译期），`wl_ldpc_build(Zc)` 按传入 Zc 只填充前 Zc 部分 → **一份代码、两个工作点**。
- `wl_ldpc_bg2.h` 的 shift 表与 Zc 无关，两个工作点共用。
- 迁移后 `wl_heavy.c` 的 `ldpc_*` 段删除，`wl_heavy_init()` 改为 `wl_ldpc_build(WL_LDPC_Z_HEAVY)`；Makefile 的 `SRC`/`SRC_HEAVY` 都加 `src/wl_ldpc.c`。

### 4.2 TX / RX 链路改造（`src/wl_phy.c::phy_run`）

#### TX（替换 `wl_phy.c:633-648`）

```
旧：ph_crc24(CRC24A) → ph_conv_encode(K=7) → ph_rate_match → Gold 加扰 → QAM → 资源映射
新：
  1. 生成 TB 信息比特 p->info[0..info_len-25]，附 CRC24A（现有 ph_crc24，保留）
  2. CB 分割：C = ceil(info_len / (WL_LDPC_K - 24))，逐 CB：
       - 取该 CB 的 info（≤ K-24 = 776 bits）
       - 附 CRC24B（新增 crc24b_step/tail）→ 800 bits
       - wl_ldpc_encode(80, cb_info[800], cb_cw[4160])  → 写 p->enc[cb*4160 ..]
       - 打孔前 2*Zc=160 bits（TS 38.212 打孔系统比特），得 4000 bits
       - 速率匹配：把 4000 bits 映射/重复/打孔到该 CB 的 E_cb 个传输位置
       - 写 p->coded[]（全局传输比特流），记录 cb_meta[cb]={info_len,code_len,crc_ok}
  3. Gold 加扰（不变）：p->coded[i] ^= p->scr[i]
  4. QAM 映射 → 资源映射 → IFFT（不变，FFT 上限 4096）
```

**删除**：`ph_trellis()`（369-392）、`ph_conv_encode()`（393-405）、`wl_phy.c:640` 调用、`enc_len=2*(info_len+6)`（630）改为 `enc_len = C*WL_LDPC_N`。

#### RX（替换 `wl_phy.c:900-920`）

```
旧：demap LLR → 解扰 → 解速率匹配 → ph_viterbi → CRC24A → ACK/NACK
新：
  1. demap LLR → 解扰（读 p->scr）→ 解速率匹配，按 cb_meta 切分到各 CB 的 llr_cb[]
  2. 打孔位置 LLR 置 0（擦除）
  3. 逐 CB：wl_ldpc_decode(80, llr_cb, ldpc_iter, layered, cb_cw)
            → 校验 CB 的 CRC24B → cb_meta[cb].ok
            → 成功则取回 info（去 CRC24B）
  4. 拼接所有 CB 的 info → p->rx_info[] → CRC24A 校验 → ACK/NACK
```

**删除**：`ph_viterbi()`（407-449）、`wl_phy.c:903` 调用、`p->st.viterbi_ops += (info_len+6)*64`（904）改为 `p->st.ldpc_ops += iters * WL_LDPC_E`。

**统计口径**（`wl_phy.h::wl_phy_stats`）：
- `viterbi_ops` → `ldpc_ops`：累计「迭代次数 × 边数」，单位 ops。
- 新增 `ldpc_iters`：累计迭代次数；`cb_clamp_cnt`：TB 超限被拒绝的次数（正常应为 0）。
- `phy_fft_ops` 保持（FFT 点数增大，蝶形计数自然增长）。

### 4.3 CB 分割与显式上限声明（PRD Q1 / team-lead Q1）

- **按 TS 38.212 做真分割**，不是把 TB 塞进一个 CB：每 CB info ≤ `WL_LDPC_K - 24`（CRC24B），C ≤ `WL_MAX_CB=80`。
- **上限来由**：满带宽 320000 coded bits ÷ 4000 bits/CB = 80 CB，故 `WL_MAX_CB=80` 恰好覆盖满带宽满 MCS；TB 信息上限 = `80*800 - 1944 = 62056 bits`（码率约 0.194，与 BG2/Zc=80 标称一致）。
- **禁止静默截断**：`wl_config_validate()`（`src/wl_config.c`）新增检查——若 `(coded_cap * rate) > WL_PHY_MAX_INFO - WL_CB_OVERHEAD_BITS` 或推得 C > 80，返回负值并写 err："tb exceeds CB cap; reduce --phy-bits/--nr-prb or rate"。`phy_run()` 内同样防御性校验。
- **默认工作点合法化**：`preset=nr-full` 固定 `nr_prb=273, max_prb=273, phy.max_prb=273, phy-bits=314496, rate=0.19, qm=2`，C≈78 ≤80，保证满带宽可跑通并产出 ACK/NACK（满足 A1）。
- **文档声明**：`docs/correctness.md` 与 `docs/phy-variants.md` 明确写"BG2/Zc=80 下 TB 信息上限 62056 bits / 80 CB；更高码率需扩大 Zc 或 CB 上限（P2）"。
- **退化预案**：若实测 CB 分割成本过高（见 §6），经 team-lead 同意后退到"显式限制 TB/MCS + 文档声明"，仍**不静默截断**。

### 4.4 CRC24A / CRC24B 处理

| 层 | 多项式 | 现状 | 处理 |
|---|---|---|---|
| TB 层 | CRC24A `0x1864CFB` | 已有 `crc24_step/tail`（`wl_crc.c`），`ph_crc24` 调用 | **保留不变** |
| CB 层 | CRC24B `0x1800063` | 不存在 | **新增** `crc24b_step/tail`（位串行 LFSR，`wl_crc.c`）；声明加到 `wl_internal.h` |
| 校验 | 译码后逐 CB 校验 CRC24B，全 CB 通过再校验 TB CRC24A | — | 两级 ACK/NACK；`cb_meta[].ok` 记录 |

> 注：`include/wl_ldpc_golden.h` 的参考向量是 Zc=80 的 codeword FNV；CB 层 CRC24B 改变 info 内容，需为"含 CRC24B 的 CB 编码"重建一组 golden（见 §7.3）。

---

> **实施勘误（T01/T02）**：本节原写 CRC24B 多项式 `0x1800005`，与 TS 38.212 不符。
> `gCRC24B = D^24+D^23+D^6+D^5+D+1`，即 **`0x1800063`**；实现按标准取值
> （`src/wl_crc.c::crc24b_bit`，反馈异或低 24 位 `0x800063`），并有单比特检错自检。

## 5. 重负载算子去重重定位（P0-4）

主链路吸收 FFT/LDPC 后，heavy 的 FFT(1024) 与 LDPC(BG2/Zc=80, 4 CB) 变成重复默认工作点。按 team-lead Q3：**FFT 提到 8192 + LDPC 换 Zc=208 + MIMO 保留**。逐项论证"不重复"：

| 算子 | 主链路工作点 | heavy 新工作点 | 为何不重复（独立价值） | 结果字字段变化 |
|---|---|---|---|---|
| **FFT** | 273 PRB → 4096 点，radix-2，每 slot 跑 14 符号 | 默认 **8192 点**（`WL_HEAVY_MAX_FFT=8192`），含 mixed-radix 非 2 幂点 | 8192 超出主链路最大工作点，代表更大带宽/滤波的算力压力；主链路只做 4096 以内的 2 幂点 | `WL_H_FFT_N` 默认 8192；`WL_H_FFT_OPS` 蝶形数随点数增长 |
| **LDPC** | BG2/**Zc=80**（K=800,N=4160,E=15760），每 slot 跑 ~78 CB，LLR 来自真实 OFDM 均衡 | BG2/**Zc=208**（K=2080,N=10816,E=40976），LLR 来自 AWGN 模型 | 单 CB codeword 2.6×、边数 2.6×，代表大提升因子算力；**内核唯一**（`wl_ldpc.c`），仅参数不同 → 去重而不重复 | `WL_H_LDPC_BLOCKS/EDGES/BITS/CHECKSUM` 反映 Zc=208；新增 Zc 校验和 golden |
| **MIMO** | 2×2 rank-adaptation，per-RE 1-tap MMSE 均衡（无矩阵求逆） | 4×4 复数矩阵求逆 `hc_inv` + 32 trials + SER 统计 | 主链路是多天线"等效信道合并"，heavy 是"多流检测矩阵求逆"，算子层级不同 | 字段不变；MIMO checksum/errors 保留 |

**结果字（32 字 heavy）调整**：
- 布局 enum 与字数不变（仍 32 字，`wl_heavy_result_pack` 不改下标），只改：
  - `WL_HEAVY_VERSION` 1 → **2**（工作点语义变了，防旧 golden 假通过）。
  - `wl_heavy_default_config()`：`fft_n=8192`、`ldpc_blocks` 对应 Zc=208、`ldpc_iter` 沿用（flooding/layered，见 PRD Q6）。
  - `heavy_golden.txt` 4 case × 3 checksum 重建（FFT@8192、LDPC@Zc208、MIMO 不变）。
  - `testbench/heavy_check.py`、`eval/heavy_report.py` 仍按字段名读布局（基线已做到），只需更新 golden 与版本断言。
- `docs/heavy-kernels.md` 更新三个算子的新工作点与"为何不重复"说明。

---

## 6. 原型测速与默认 slots 决策（P0-3）

> team-lead 要求把测速作为第一个任务。技术上需先有可运行的 NR 原型（T02）才能测；故排程为 T03，但它是**决策前置**——T05 的 slots/gate/golden 稳定值都依赖它。测速 harness 骨架在 T01 就绪。

### 6.1 测什么

单链路 `@273 PRB / 4096 FFT / LDPC BG2 Zc=80 / ~78 CB`（`preset=nr-full`）的**每 slot 耗时**，并分段计时：

| 段 | 计时点 | 说明 |
|---|---|---|
| FFT/IFFT | `wl_phy_fft` 调用累计 | 4096 点 × 14 符号 |
| CE + 均衡 | DMRS LS/DFT → MMSE | `ce_mode=1` |
| demap + LLR | `wl_phy_demap` | 满 256QAM 最坏口径另测 |
| **LDPC decode** | `wl_ldpc_decode` 逐 CB 累计 | 主导项，~78 CB × 迭代 |
| CB 分割/CRC | TX 段 | CRC24B kernel |

另外测：**每 slot 墙钟总耗时**（主指标）、LDPC 单 CB 平均耗时、峰值 RSS（确认静态内存落位）。

### 6.2 怎么测（环境必须落盘）

- 编译器：`gcc`（记录 `gcc --version` 全串）；优化档 `-O2`（基线）与 `-O3` 各测一轮，`-ffp-contract=off` 保持不变。
- 机器：记录 `lscpu`（型号/核数/频率）、OS 版本、是否容器；跨平台数据分别标注。
- 计时：host 侧 `clock_gettime(CLOCK_MONOTONIC)`（或 `rdtsc` + 校准），在 `tools/perf_probe.c` 中包 `wl_phy_link()`，固定 `seed=1`。
- 样本：**预热 50 slot 不计**，再测 **N=300 slot**，输出 p50/p95/mean/标准差；`--repeat 2` 确认逐值一致（确定性不丢）。
- 命令示例：`make perf OPT=-O2 SLOTS=300 PRESET=nr-full OUT=docs/perf-baseline.md`。

### 6.3 数据落盘

`docs/perf-baseline.md` 至少包含：环境表、编译档、样本数、每 slot 耗时（p50/p95/mean）、分段占比、LDPC 主导性结论、下面 §6.4 的 slots 推导表。纳入 README 导航（P1-4）。

### 6.4 反推默认 slots 与 gate slots（决策公式）

设实测每 slot 墙钟耗时 **T_slot**（秒，取 p95 更保守）。目标：默认单次运行 ≤ 60 s（CI 单 job），预留 20% 余量 → 预算 48 s；gate 预算 10 s。

```
slots_default = clamp( floor(48 / T_slot), 1, 500 )      // 向上取整到 10 的倍数便于阅读
gate_slots    = clamp( floor(10 / T_slot), 2, 50 )       // gate 更短
```

- 若 `T_slot > 48 s`（单 slot 就超预算）→ 触发告警：不得靠降工作点掩盖，需优化 LDPC 或扩 preset 的 CB/MCS 上限后重测。
- 若 `slots_default < 20`：说明工作点极重，gate 仍取 ≥2 保证统计意义（9 SNR 点自检另走 `phy_selftest`，不受 slots 影响）。
- 落地同步：`src/wl_config.c::wl_config_default().slots`、`Makefile` 的 `ARGS`/`SLOTS`、`gate` 目标的 `--slots`、`eval/multiseed.py` 默认参数、`docs/cli.md`。
- **示例**（假设实测 T_slot=0.09 s）：`slots_default=⌊48/0.09⌋=533→clamp 500`；`gate_slots=⌊10/0.09⌋=111→clamp 50`。若 T_slot=0.6 s：`slots_default=⌊48/0.6⌋=80`；`gate_slots=⌊10/0.6⌋=16`。**最终值以实测数据为准，禁止沿用旧 500 而不论证（A7）**。

---

## 7. 契约演进（schema 3 → 4）

### 7.1 字段变化清单

| 位置 | 旧（v3） | 新（v4） | 语义变化 |
|---|---|---|---|
| `WL_RESULT_VERSION` | 3 | **4** | schema 升级 |
| `WL_R_PHY_VITERBI_OPS`（PHY 段） | `viterbi_ops` | **`WL_R_PHY_LDPC_OPS`** = `ldpc_ops` | 网格步数×状态数 → LDPC 迭代数×边数 |
| `WL_R_PHY_RESERVED`（PHY 段末） | 保留 0 | **`WL_R_PHY_LDPC_ITERS`** = `ldpc_iters` | 新增累计迭代数（复用保留位，**总字数仍 244**） |
| `WL_HEAVY_VERSION` | 1 | **2** | heavy 工作点变更（8192/Zc208） |
| `WL_HEAVY_*` 字段 | 不变 | 不变（布局/下标） | 仅值与 golden 变 |

> 结果字**总长保持 244 字**、分区表偏移不变 → 降低 `check.py`/`ref_model.py`/`score.py` 的适配风险；变化的是 schema 号与两个字段的**名称/语义**，任何仍写 `viterbi_ops`/`version=3` 的代码都会在 `contract-check` 与头部校验立即失败。

### 7.2 `gen_contract.py` 重新生成流程（禁止手改生成物）

```
1) 改 include/wlbench.h 的 enum 名 + 行尾 @unit/@cat/@sign 元数据、WL_RESULT_VERSION=4
   （改 include/wl_heavy.h 的 WL_HEAVY_VERSION=2）
2) python3 tools/gen_contract.py                 → 重建 testbench/contract.gen.py + docs/result-contract.md
3) python3 tools/gen_contract.py --check         → make contract-check 通过（重新生成 + diff）
4) 负例验证：临时改一处 enum 值，contract-check 必须 FAIL，再还原
5) 提交生成物（contract.gen.py / result-contract.md）与头文件，禁止直接编辑生成文件
```
生成器（`tools/gen_contract.py`）已实现"解析两个头文件 enum + `#define` + 元数据 → 生成 Python 契约与 Markdown 表"（基线 architecture §4.3），本次一般无需改解析逻辑，只需确认新字段的 `@cat` 注释齐全。

### 7.3 testbench / eval 适配点

| 文件 | 适配 |
|---|---|
| `testbench/result_spec.py` | 下标/单位全部来自 `contract.gen`（已如此）；容差档位适配 LDPC 计数口径 |
| `testbench/check.py` | 头部断言 `version==4`；9 变异 golden 按 `ldpc_ops`/`ldpc_iters` 字段重建（用 `C.LAYOUT[...]`，不写死下标） |
| `testbench/ref_model.py` | `W` 字典用字段名；跨字段不变量中 Viterbi ops 派生改 LDPC ops；新增"ldpc_iters 与 ldpc_ops 比例合理"不变量 |
| `testbench/heavy_check.py` | golden 更新 + version=2 断言；下标走契约 |
| `testbench/heavy_golden.txt` | 4 case × 3 checksum 重建（`make heavy-golden`） |
| `eval/score.py` | `derive_workload()` 的 `fft_ops`/`viterbi_ops` 派生改 `fft_ops`/`ldpc_ops`；`parse_heavy()` 读 v2 |
| `eval/multiseed.py` / `sweep.py` | 下标走契约；新 slots/gate/`nr-full` preset |

LDPC golden 重建（`include/wl_ldpc_golden.h`）：
- Zc=80：CB 内容因加入 CRC24B 而变 → 重跑 `wl_ldpc_encode` 的 codeword FNV。
- Zc=208：新增一组 `WL_GOLDEN_CW_FNV_Z208`/`WL_GOLDEN_DEC_FNV_Z208`，由 `wl_ldpc_selftest` 生成。
- `make heavy-golden`、`make test` 中 `contract-check` 为第一步（基线已设），确保任何漂移即 FAIL。

---

## 8. 数据结构与接口（类图，Mermaid）

```mermaid
classDiagram
    class wl_phy_ctx {
        +wl_ph_c tx[4096]
        +wl_ph_c rx[4096]
        +wl_ph_c td[4160]
        +wl_ph_c grid[14][3276]
        +wl_ph_c h_fft[4096]
        +uint8_t info[64000]
        +uint8_t enc[332800]
        +uint8_t coded[320000]
        +uint8_t rx_info[64016]
        +int16_t llr[320000]
        +uint64_t dec[64016]
        +cb_meta_t cb_meta[80]
        +wl_phy_stats st
    }
    class wl_phy_stats {
        +int64_t fft_ops
        +int64_t ldpc_ops
        +int64_t ldpc_iters
        +int64_t cb_clamp_cnt
        +int64_t tb_ok
        +int64_t tb_fail
    }
    class wl_stim {
        +wl_ph_c grid[14][3276]
        +uint8_t info[64000]
        +uint8_t coded[320000]
        +uint8_t scr[320000]
        +int n_fft
        +int n_cb
    }
    class wl_ldpc_core {
        <<唯一实现 src/wl_ldpc.c>>
        +build(Zc) void
        +encode(Zc, info, cw) void
        +decode(Zc, llr, iter, layered, cw) int
        +syndrome_ok(Zc, cw) int
        +channel(Zc, cw, snr, seed, llr) void
        -g_edge_var[40976] int16
        -g_v2c[40976] int32
        -g_c2v[40976] int32
    }
    class wl_phy {
        <<修改 src/wl_phy.c>>
        +phy_run() int
        +cb_split() int
        +cb_decode() int
        -ph_crc24a() uint32
        -crc24b_step() uint32
    }
    class wl_heavy {
        <<修改 src/wl_heavy.c>>
        +wl_heavy_run() int
        +fft_any(8192) void
        +mimo_trial(4x4) int
    }
    class ResultContract {
        <<include/wlbench.h enum>>
        +WL_RESULT_VERSION = 4
        +WL_R_PHY_LDPC_OPS
        +WL_R_PHY_LDPC_ITERS
        +WL_RESULT_WORDS = 244
    }
    class ContractGenerator {
        <<tools/gen_contract.py>>
        +parse_header(path) Layout
        +emit_python(layout) str
        +check(generated) bool
    }

    wl_phy_ctx *-- wl_phy_stats : 统计
    wl_phy_ctx ..> wl_stim : prepare 生成
    wl_phy --> wl_ldpc_core : 调用(80, 真LLR)
    wl_heavy --> wl_ldpc_core : 调用(208, AWGN LLR)
    wl_phy --> wl_phy_ctx : 读写缓冲
    wl_heavy --> wl_phy_ctx : 无(独立算子)
    ResultContract ..> wl_phy : 读取 st 打包
    ContractGenerator ..> ResultContract : 解析 enum 生成
```

---

## 9. 模块依赖图（Mermaid）

```mermaid
graph TD
    subgraph Public[公开契约层 include/]
        WB[wlbench.h<br/>VERSION=4 / LDPC_OPS]
        PH[wl_phy.h<br/>273PRB/4096FFT/CB]
        FX[wl_phy_fixed.h]
        HV[wl_heavy.h<br/>8192FFT/Z208/V2]
        BG[wl_ldpc_bg2.h]
        GD[wl_ldpc_golden.h<br/>+Z208 golden]
        LDH[wl_ldpc.h<br/>新增]
    end
    subgraph Core[核心层 src/ 纯C11]
        CRC[wl_crc.c<br/>+CRC24B]
        INT[wl_internal.h]
        LD[wl_ldpc.c<br/>唯一LDPC内核]
        PHY[wl_phy.c<br/>LDPC+CB分割]
        HVY[wl_heavy.c<br/>FFT8192/Z208/MIMO]
        CFG[wl_config.c]
        RES[wl_result.c]
        OTH[wl_mac/channel/bench/rng.c]
    end
    subgraph Host[后端 I/O]
        HM[host_main.c<br/>nr-full preset]
        PS[phy_selftest.c]
        HS[heavy_selftest.c]
    end
    subgraph Tools[Python 工具链]
        GEN[tools/gen_contract.py]
        CG[testbench/contract.gen.py]
        CHK[check/ref_model]
        HCHK[heavy_check/golden]
        SC[eval/score/multiseed]
        PERF[tools/perf_probe.c]
    end

    LD --> LDH
    LD --> BG
    LD --> GD
    PHY --> PH
    PHY --> LD
    PHY --> CRC
    CRC --> INT
    HVY --> HV
    HVY --> LD
    CFG --> WB
    RES --> WB
    OTH --> CFG
    HM --> WB
    HM --> PHY
    HM --> HVY
    PS --> PHY
    HS --> HVY
    PERF --> PHY

    WB -.enum+元数据.-> GEN
    HV -.enum.-> GEN
    GEN -.生成.-> CG
    CG --> CHK
    CG --> SC
    HCHK --> HV
    GEN -.生成.-> DOC[docs/result-contract.md]

    style LD fill:#f9d,stroke:#333
    style PHY fill:#9df
    style GEN fill:#f9d
    style PERF fill:#ffd
```

---

## 10. 程序调用流程（Mermaid sequenceDiagram）

```mermaid
sequenceDiagram
    participant U as 使用者/CI
    participant M as Makefile
    participant H as host_main.c
    participant C as wl_config.c
    participant P as wl_phy.c
    participant L as wl_ldpc.c
    participant K as wl_crc.c
    participant F as wl_heavy.c
    participant R as wl_result.c
    participant G as gen_contract.py
    participant T as testbench

    Note over U,M: 阶段 0 —— 契约门禁（make test 第一步）
    U->>M: make test
    M->>G: gen_contract.py --check
    G->>G: 解析 wlbench.h(v4)/wl_heavy.h(v2) enum + 元数据
    G->>G: 重新生成 contract.gen.py / result-contract.md 并 diff
    alt 漂移
        G-->>M: exit 1 (CONTRACT DRIFT)
        M-->>U: FAIL
    end

    Note over H,C: 阶段 1 —— 初始化与校验
    U->>H: wlbench_host --preset nr-full --seed 1 --slots S
    H->>C: wl_config_default(&c)  %% slots 由 perf-baseline 定
    H->>C: apply_preset("nr-full")  %% 273PRB/4096FFT/rate0.19
    H->>C: wl_config_validate(&c, err, cap)
    C->>C: 检查 TB info ≤ 62056 / C ≤ 80（禁止静默截断）
    alt 超限
        C-->>H: -1 + "tb exceeds CB cap"
        H-->>U: stderr + exit 1
    end

    Note over P,L,K: 阶段 2 —— 单链路（每 slot）
    loop slot = 0 .. S-1
        H->>P: wl_phy_link(ctx, cfg, snr, qm=2, rate=0.19, seed)
        P->>P: CB 分割 C=ceil(info/(K-24))
        loop 每个 CB
            P->>K: crc24b_step/tail(cb_info) → 800 bits
            P->>L: wl_ldpc_encode(80, cb_info800, cw4160)
            L-->>P: p->enc[cb*4160 ..]
        end
        P->>P: 打孔 160 + 速率匹配 → p->coded[] → Gold 加扰
        P->>P: QAM → 资源映射 → IFFT(4096) → 信道+AWGN → FFT(4096)
        P->>P: DMRS LS/DFT 信道估计 → MMSE 均衡 → demap → LLR
        P->>P: 解扰 → 解速率匹配 → 按 cb_meta 切 LLR
        loop 每个 CB
            P->>L: wl_ldpc_decode(80, llr_cb, iter, layered, cw)
            L-->>P: cw + 迭代数
            P->>K: CRC24B 校验 → cb_meta[cb].ok
        end
        P->>K: CRC24A(TB) 校验 → ACK/NACK
        P->>P: st.ldpc_ops += iters*E ; st.ldpc_iters += iters
        P-->>H: ack + stats
    end

    Note over R: 阶段 3 —— 结果打包（v4）
    H->>R: wl_result_pack(&s, words, 244)
    R->>R: 头部 magic/version=4/length=244/分区表
    R->>R: KPI → UE → PHY(ldpc_ops/ldpc_iters)
    R-->>H: 244 words

    Note over F: 阶段 4 —— 重负载（可选 --heavy）
    H->>F: wl_heavy_default_config + wl_heavy_run
    F->>F: fft_any(8192) → wl_ldpc(208, Z_HEAVY) → mimo_trial(4x4)
    F-->>H: heavy stats (v2)
    H->>U: --result r.txt / --heavy-result h.txt

    Note over T: 阶段 5 —— 正确性与评分
    M->>T: check.py / ref_model.py / multiseed.py --gate
    T->>T: 校验 version=4 / 字段名 / golden / 9 变异 / LDPC 不变量
    T-->>M: PASS/FAIL + JSON
    M-->>U: 退出码
```

---

## 11. 有序任务列表（给工程师，文件级可落地）

> **硬约束**：5 个任务；T01 为基础设施且含全部新增配置/骨架；T02 与 T04 只依赖 T01（可并行）；T03 依赖可运行原型；T05 收口。任务 #3「实现」由工程师按此顺序执行。

### T01 — 基础设施：容量常量 + LDPC 唯一内核 + 构建骨架（P0，依赖：无）

**源文件**：`include/wl_phy.h`、`include/wlbench.h`、`include/wl_heavy.h`、`include/wl_ldpc.h`（新）、`src/wl_ldpc.c`（新）、`src/wl_crc.c`、`src/wl_internal.h`、`src/wl_heavy.c`、`Makefile`、`tools/perf_probe.c`（新）

**动作**：
1. 按 §3.1 改容量常量并加 `_Static_assert`；`wl_phy_ctx` 加 `h_fft[]`/`cb_meta[]`，stats 字段改名。
2. 从 `wl_heavy.c` 把 `ldpc_*` + `g_*` 整体搬到 `src/wl_ldpc.c`，按 §4.1 做 Zc 参数化与 `llr` 入参解耦；`wl_heavy.c` 改调用。
3. `wl_crc.c` 新增 CRC24B kernel（`tools/gen_crc24.py` 固化表）；`wl_internal.h` 加声明。
4. Makefile 的 `SRC`/`SRC_HEAVY` 加 `wl_ldpc.c`；新增 `perf` 目标骨架。
5. `wlbench.h` schema 4 / 字段改名；`wl_heavy.h` v2 / FFT 8192 / Zc 宏。
6. `tools/perf_probe.c` 计时 harness 骨架（能包 `wl_phy_link` 即可，此时先跑旧链路验证计时正确）。

**验收**：`make` 与 `make heavy` 通过；`make contract-check` 通过（T05 前 golden 可暂用旧值，但 schema 字段须一致）；`nm | grep malloc` 为空。

### T02 — 主链路 LDPC + CB 分割 + 栈修复（P0，依赖：T01）

**源文件**：`src/wl_phy.c`、`src/wl_config.c`、`src/host_main.c`、`src/phy_selftest.c`、`include/wl_phy.h`（微调）

**动作**：
1. 按 §4.2 改 TX/RX：删 `ph_conv_encode`/`ph_viterbi`/`ph_trellis`，接 LDPC + CB 分割 + CRC24B + 两级校验。
2. 按 §3.3 修 `hh[]`→`p->h_fft[]`；`host_main.c` stim 改静态；新增 `preset=nr-full`。
3. `wl_config_validate` 加 CB 上限检查（§4.3），超限显式报错。
4. `phy_selftest.c` 改：LDPC 编解码回环 + CB 分割/CRC24B + ≥9 SNR 点 BLER 单调（容差明写）+ 无 `ph_viterbi` 调用。

**验收**：`make phy` 通过；`--preset nr-full` 满带宽跑通并产出 ACK/NACK；BLER 单调；`--repeat 2` 逐值一致；超限配置被拒绝而非截断。

### T03 — 原型测速与 slots 决策（P0，依赖：T02）

**源文件**：`tools/perf_probe.c`、`Makefile`、`docs/perf-baseline.md`（新）、`src/wl_config.c`（slots 定型）、`eval/multiseed.py`（gate 参数）、`docs/cli.md`

**动作**：
1. 用 §6 方法测 `nr-full` 每 slot 耗时（含分段），`-O2`/`-O3` 两档，样本 N=300，环境落盘。
2. 按 §6.4 公式算 `slots_default`/`gate_slots`，写入 `wl_config_default()`、Makefile `ARGS`/`SLOTS`/`gate`、`eval/multiseed.py` 默认。
3. `docs/perf-baseline.md` 完整记录并纳入 README 导航。

**验收**：perf-baseline 含环境/样本/每 slot 耗时/推导表；默认单次运行 ≤60 s、`make gate` ≤约 10 s；slots 改动有数值依据（A7）。

### T04 — 重负载去重重定位（P0，依赖：T01，可与 T02 并行）

**源文件**：`src/wl_heavy.c`、`src/heavy_selftest.c`、`include/wl_heavy.h`、`include/wl_ldpc_golden.h`、`tools/gen_ldpc_bg2.py`（如需生成 Z208 golden 辅助）、`docs/heavy-kernels.md`

**动作**：
1. FFT 默认 1024→8192，`WL_HEAVY_MAX_FFT=8192`；LDPC 工作点 `wl_ldpc_build(208)` + Zc=208 编码/译码；MIMO 保留。
2. `wl_heavy_selftest` 适配 Zc=208；生成 `WL_GOLDEN_*_Z208`。
3. 按 §5 结果字 v2 更新 workpoint 与 golden 语义；`docs/heavy-kernels.md` 写"为何不重复"。

**验收**：`make heavy` 通过；FFT@8192 对拍、LDPC Zc208 回环、MIMO 无噪恢复全过；逐项非重复论证落实。

### T05 — 契约收口 / golden / 文档 / 门禁（P0，依赖：T03、T04）

**源文件**：`testbench/{contract.gen.py(生成),result_spec.py,check.py,ref_model.py,heavy_check.py,heavy_golden.txt}`、`eval/{score.py,multiseed.py,heavy_report.py,sweep.py}`、`docs/{result-contract.md(生成),api.md,correctness.md,phy-variants.md,scenarios-and-scoring.md,architecture.md,prd.md}`、`README.md`、`Makefile`

**动作**：
1. 跑 `gen_contract.py` 重建生成物；check/ref_model/score/multiseed 全部走 `C.LAYOUT[...]` 字段名。
2. 重建全部 golden：主结果 9 变异、LDPC golden（Zc80 含 CRC24B + Zc208）、`heavy_golden.txt`、`ref_model` 不变量。
3. 同步文档：NR 工作点、FEC=LDPC、CB 上限声明、新 preset、perf 导航；基线文档加指针。
4. 全量门禁：`make`、`make phy`、`make heavy`、`make test`、`make gate`、`make contract-check`、`make names` 全绿（浮点 + `WL_PHY_Q16=1` 若在本期范围）；`contract-check` 负例仍能检出漂移。

**验收**：A1–A8 全达标；无 `viterbi_ops` 残留；退出码/JSON 语义不变；Q16 处理符合 §12 R5。

### 11.1 任务依赖图（Mermaid）

```mermaid
graph LR
    T01["T01 基础设施<br/>容量+LDPC唯一内核+骨架<br/>P0"] --> T02["T02 主链路LDPC+CB<br/>P0"]
    T01 --> T04["T04 heavy重定位<br/>8192/Z208/MIMO<br/>P0"]
    T02 --> T03["T03 原型测速+slots决策<br/>P0"]
    T03 --> T05["T05 契约/golden/文档/门禁<br/>P0"]
    T04 --> T05
    style T01 fill:#ffe9b3
    style T03 fill:#ffd1a3
    style T05 fill:#b3e5c0
```

---

## 12. 共享知识 / 跨文件约定

1. **契约唯一权威**：`include/wlbench.h` + `include/wl_heavy.h` 的 enum 与 `@unit/@cat/@sign` 元数据；`testbench/contract.gen.py`、`docs/result-contract.md` 为生成物，**禁止手改**。
2. **禁止硬编码**：`244` 由 `WL_RESULT_WORDS` 导出；字段下标一律 `C.LAYOUT[...]`；`viterbi_ops`/`version=3`/`0x80320000` 为禁用字面量。
3. **容量常量单一来源**：273/4096/3276/80 定义在头文件，C 端 `_Static_assert` 校验；Python 侧不复制容量数字（golden 由 host 输出反推）。
4. **单位**：ppm / mdb / milli / mslot / u64-lo-hi 见基线 §4.1；`ldpc_ops` 单位为 ops（迭代×边数），`ldpc_iters` 为 count；分类 `@cat:count`。
5. **确定性 RNG**：PCG32（`wl_rng.c`）；LDPC 打孔/速率匹配/加扰的随机源必须走统一 seed，禁止 `rand()`/时间；`--repeat N` 逐值一致。
6. **浮点一致性**：`-ffp-contract=off` 保持；数学函数仅来自 `wl_math.h`；FFT 点数增大后运算顺序固定（同一份 `wl_phy_fft`）。
7. **编译宏**：`WL_PHY_Q16`（默认 0）；`WL_LDPC_Z_HOST=80` / `WL_LDPC_Z_HEAVY=208`；无 `WL_HEAVY`/`WL_PHY_FFT_CGRA`。
8. **大对象静态**：`wl_state`/`wl_stim`/`wl_phy_ctx` 静态单例，函数传指针；新增大数组必须落在 `.bss`，禁止栈。
9. **LDPC 唯一实现**：任何 LDPC 编码/译码只能调 `wl_ldpc.c`；`wl_heavy.c` 不得再保留 `ldpc_*` 本地实现。
10. **CRC 分工**：TB 用 CRC24A（`0x1864CFB`），CB 用 CRC24B（`0x1800063`）；两级校验都通过才 ACK。
11. **显式上限**：TB info ≤62056 bits / C≤80；超限在 validate 与 `phy_run` 双重拒绝，`cb_clamp_cnt` 记录；禁止静默截断。
12. **结果字边界**：`wl_result_pack` 写满 244 字并清零保留区；`flags` bit0=PHY、bit1=Q16、bit2=heavy 不变。
13. **Python 解析**：统一 `parse_words()`（跳过 `#`，`int(x,0)&0xFFFFFFFF`）；结论 JSON 含 `correct/verdict/schema`；退出码 0=PASS/1=FAIL。
14. **评分口径**：`correct` 未提供 → score=`n/a`、verdict=`UNVERIFIED`（沿用基线）；cycles/bit、energy/bit 按新 slots 与 new ops 口径重算。
15. **外部依赖**：`GPCP_RTL/ cgracc/ vp/` 不引用、不修改；目录不提升。

---

## 13. 风险与待明确事项

### 13.1 风险与应对

| # | 风险 | 影响 | 应对 |
|---|---|---|---|
| R1 | **内存/栈溢出**：4.11 MiB ctx + 1.53 MiB stim；`hh[]`/stim 栈分配 | 崩溃、裸机不可移植 | §3.3 全部静态 + `_Static_assert` + `nm`/`readelf` 验证落 `.bss` |
| R2 | **编译时间/体积**：新增 4096 FFT + 大数组，单 TU 编译变慢 | CI 时长 | LDPC 独立 TU（`wl_ldpc.c`）增量编译；-O2 为主；大表放 `.bss` 不进代码段 |
| R3 | **运行时间爆炸**：满带宽 ~78 CB × LDPC 迭代，单 slot 可能数百 ms | 默认 slots 不可用 | T03 实测后按公式下调 slots；LDPC 用 layered（收敛快，PRD Q6）；必要时 CB 并行化列 P2 |
| R4 | **LDPC 数值正确性**：Zc 参数化改 `g_*` 后 golden 变化，易假通过 |  Silent wrong | 双 golden（Zc80+Z208）+ `contract-check` 负例 + BLER 单调 + CB 回环 |
| R5 | **Q16 定点 LDPC 同步成本**：定点链路也要切 LDPC 且 golden 一致 | 可能阻塞 T05 | 默认同步切（P1-3）；若实测阻塞，经 team-lead 同意**显式标注"Q16 暂不支持 NR 满带宽"并从 NR 门禁排除**，浮点为唯一默认，不退化为静默通过（PRD Q5） |
| R6 | **TB/MCS 上限与"满 MCS"表述冲突**：Zc=80 码率~0.19，满 256QAM 时 coded bits 装不满 info | 评分/BLER 失真 | §4.3 显式声明上限；`preset=nr-full` 用合法组合；更高码率列 P2（BG1/大 Zc） |
| R7 | **契约漂移**：字段改名后残留 `viterbi_ops` | 假通过 | `gen_contract.py --check` 为 `make test` 第一步；grep 禁用字面量 |
| R8 | **heavy 去重后独立价值不足**：Zc=208 与 Zc=80 共用内核 | 疑似"换皮重复" | §5 逐项论证（尺寸 2.6×、LLR 来源不同、8192 超工作点、MIMO 算子层级不同）并写入 `heavy-kernels.md` |

### 13.2 待明确事项（不阻塞开工，均给默认）

| # | 事项 | 默认假设 | 影响面 |
|---|---|---|---|
| U1 | CB 上限 80 是否够 | 够（满带宽 320000/4000=80）；若改 Zc 需重算 | T01/T02 |
| U2 | LDPC 迭代上限 | 沿用 heavy 现默认值（`ldpc_iter`，flooding/layered），满带宽以实测校准（PRD Q6） | T02/T04 |
| U3 | `preset=nr-full` 的具体 rate/qm | rate=0.19、qm=2（QPSK，保证 C≤80）；满 256QAM 另测 | T02/T03 |
| U4 | 测速机器与优化档 | gcc -O2/-O3，x86_64，样本 300；以实际落盘为准 | T03 |
| U5 | CB 分割若实测成本过高 | 经 team-lead 同意退到"显式限制 TB/MCS + 文档声明"，仍不静默截断 | T02/T03 |
| U6 | heavy Zc 选 208 还是 BG1 | 默认 Zc=208（共用内核，改动小）；BG1 列 P2 | T04 |
| U7 | Q16 是否本期完整同步 | 默认同步；阻塞则显式排除（R5） | T01/T05 |

> 以上为实现细节层默认决策，架构已自洽；team-lead 若有不同拍板，只需调整对应常量/开关，不影响分层与依赖结构。
