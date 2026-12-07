# wlbench 目标架构设计（独立通用无线协议 benchmark）

> **分层现状（AM 重构后，最新）**：仓库已按"一生一芯 AM"重新分层 ——
> `core/`（纯计算，无 main / 无 I/O）、`programs/`（CLI + 主流程 + 文本打印，只经 4 原语）、
> `am/<platform>/`（4 原语 + main，唯一允许 I/O 的地方）、`include/`（C11 + C++17 双兼容契约）。
> 依赖方向严格单向 `am → programs → core`；换平台只换 `am/<platform>/`。
> 本文以下内容描述的是**分层前的基线**（`src/` + `host_main.c`），
> 最新的分层图、AM 契约与新增平台指南见 [`docs/am.md`](am.md) 与
> [`docs/architecture-am.md`](architecture-am.md)。

> **版本指针**：本文描述**基线架构**（提交 `e67ce28` 时代，8 PRB / 256 点 FFT / K=7 卷积码）。
> NR 规模化改造（273 PRB / 4096 FFT / LDPC BG2 / CB 分割 / schema 4 / heavy 重定位）的
> **增量与最终定案**见 [`docs/architecture-nr-scale.md`](architecture-nr-scale.md)；
> 两者冲突时以增量文档为准，本文仅保留历史与分层理由。

> 架构师：高见远（Gao）｜输入：`docs/prd.md` + 现有 34 个跟踪文件的逐文件读码核查
> 本文同时承担 PRD 第 4.2 节中 `docs/architecture.md` 专题的职责（源码分层与数据流）。
> **重要结构决策**：把 `wlbench/` 子目录整体提升到仓库根 `<repo>/`，删除 GPCP 专属的
> 根 `AGENTS.md` / `README.md`，因此本文写在 `<repo>/docs/architecture.md`。
> 理由见 §2.1。

---

## 1. 实现方案与框架选型

### 1.1 技术栈（不引入新框架）

| 层 | 选型 | 理由 |
|---|---|---|
| benchmark 核心 | **C11**（`-std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off`） | 现有核心已是纯 C11、无 libc/libm、无动态内存；可原样在任意后端编译。不需要重写语言。 |
| 数值内核 | `src/wl_math.h`（自实现 sqrt/log10/exp） | 保持硬件无关，禁止引入 libm 依赖。 |
| 主机运行器 | C11 + `stdio`（仅 `host_main.c` 使用 libc） | I/O 只存在于后端边界，核心保持纯净。 |
| 工具链 | **Python 3 标准库**（argparse/json/csv/subprocess/re/tempfile） | 现有 5+4 个脚本已覆盖对账、参考模型、评分、多种子；无第三方依赖，CI 友好。 |
| 编排 | GNU Make | `make test / gate / contract-check / names / heavy-golden` 统一入口。 |
| 文档 | Markdown + Mermaid（内嵌于 `docs/`） | 无需构建系统即可阅读。 |

**明确不引入**：CMake、msgpack/protobuf、pytest、numpy、前端框架、任何 CGRA/SoC SDK。

### 1.2 核心技术难点与对策

| 难点 | 现状 | 对策 |
|---|---|---|
| **契约多处镜像漂移** | `wlbench.h` enum、`result_spec.py`、`ref_model.py`、`score.py` 各写一份下标（含 `232`、`216`、`0x80320000` 等硬编码），改一处必漏三处 | 建立**单一权威**：C 头文件 enum + 行尾元数据注释；`tools/gen_contract.py` 生成 Python 契约模块与 docs 表格；`make contract-check` 重新生成并 diff，不一致即 FAIL（P1-1/P1-2） |
| **60KB/1739 行 `wlbench.c` 混杂** | MAC 调度、信道、RNG、CRC kernel、结果打包、分项 API 全在一个文件 | 按职责拆 7 个 `.c` + 1 个内部头；每个文件单一职责、可独立测试 |
| **GPCP 耦合残留** | `WL_PHY_FFT_CGRA`、`wl_fft_cgra.*`、`ofdm_loop_demo.c`、`--heavy-result` 的 0x80320000 布局、`WL_HEAVY` SoC 编译宏、`soc-check`、`check_soc.py` | 全部删除或按通用口径重写；重负载输出改为自描述、机器可读的 32 字契约（§4.2） |
| **结果字不自描述** | 头部只有 magic/schema/slots/ues，长度靠调用方 `wl_result_words()` 外带 | 头部扩为 16 字自描述：magic/version/length/field_count/config_hash/slots/ues/flags + 三段分区表；总长由 `WL_RESULT_WORDS` 常量导出 |
| **目录结构不属于独立项目** | clone 下来先看到 GPCP 的 33KB `AGENTS.md` 和 8KB `README.md`，真正代码在 `wlbench/` | 提升 wlbench 到根，重写 README（100–130 行）+ 8 篇 docs 专题（§2） |
| **确定性可复现** | PCG32 + 固定运算顺序已实现，但浮点/定点版本混编时 golden 需重新生成 | 保留 PCG32；新增 `--repeat` 逐值一致检查；新 schema 下重建 golden 并验证跨 seed 稳定 |

### 1.3 架构模式

- **分层架构**：`公开契约层(include/)` → `核心算法层(src/ 纯 C11)` → `主机/后端 I/O 层(host_main.c)` → `验证与评分层(Python)`。依赖严格单向向下。
- **静态激励 / 计时区分离**：`*_prepare()` 在计时区外生成 stimulus，`*_run()` 只跑 DUT（沿用现有 `wl_phy_prepare/wl_phy_rx`、`wl_bench_prepare/wl_bench_run`）。
- **桥接模式（PHY 变体）**：浮点与定点 PHY 通过相同函数语义（不同后缀）并存，编译期 `WL_PHY_Q16` 选择；结果字布局与单位**完全一致**，仅数值精度不同。

---

## 2. 目标目录树

### 2.1 是否提升到仓库根：是

**决策**：`wlbench/` 下的全部内容上移到 `<repo>/`，仓库根即 wlbench 本身。
**理由**：① PRD US1 要求"clone 下来就能用"，当前根是 GPCP 门面，违背独立定位；
② 根 `AGENTS.md`(33KB)/`README.md`(8KB) 描述的是 RISC-V+CGRA 项目，会误导使用者；
③ 外部仓 `GPCP_RTL/ cgracc/ vp/` 已由 `.gitignore` 排除且明确不做兼容，保留 `wlbench/` 嵌套层没有意义；
④ 提升后所有路径少一层，`make test`、文档链接、CI 配置更简洁。
**落地位置**：本设计文档写于 `<repo>/docs/architecture.md`；`prd.md` 一并上移到 `docs/prd.md`。

### 2.2 完整目标树（每个文件标注职责）

```
<repo>/
├── .gitignore                        # 重写：通用 C/Python 构建忽略，删 GPCP_RTL/cgracc/vp/.archive 段
├── README.md                         # 重写：wlbench 精简版 100–130 行（定位/快开始/导航/契约入口/回归入口）
├── Makefile                          # 迁移+重写：all/test/gate/contract-check/names/score/heavy-golden/clean
│
├── include/                          # 公开契约层（唯一权威定义处）
│   ├── wlbench.h                     # 配置结构、状态结构、公开 API、结果字 enum（含分区表与元数据注释）
│   ├── wl_phy.h                      # 浮点 PHY：cfg/stats/ctx/stim + prepare/rx/link/原语
│   ├── wl_phy_fixed.h                # 定点 PHY：Q16 格式 cfg/stats/ctx + link/fft（删 CGRA 措辞）
│   ├── wl_heavy.h                    # 重负载：cfg/stats + heavy_run/selftest；新增结果字布局常量
│   ├── wl_ldpc_bg2.h                 # 生成物：TS 38.212 BG2 基矩阵（构建无关，随仓提交）
│   └── wl_ldpc_golden.h              # 生成物：BG2 编解码 FNV 校验和（去 GPCP 来源注释）
│
├── src/                              # benchmark 核心（纯 C11，无 libc/libm）
│   ├── wl_internal.h                 # 【新】内部共享声明：RNG/复数/MCS/CRC/辅助宏，不对外暴露
│   ├── wl_config.c                   # 【拆自 wlbench.c】默认配置、配置哈希、MCS/BLER 表
│   ├── wl_rng.c                      # 【拆】PCG32 确定性 RNG + 复数工具 + memzero
│   ├── wl_channel.c                  # 【拆】TDL 信道、多普勒、EESM/有效 SINR、rank 选择、spread
│   ├── wl_mac.c                      # 【拆】wl_state_init/slot_step/run_to_end + DL/UL 调度、PRACH、LTE、WiFi
│   ├── wl_result.c                   # 【拆】结果字打包（含自描述头部与分区表）+ ppm/ clamp/ u64 拆分
│   ├── wl_bench.c                    # 【拆】分项 API（单链路 + slot 级 MAC/RX 回放）
│   ├── wl_crc.c                      # 【拆】CRC24A / CRC24B kernel，供 PHY 与自检共用
│   ├── wl_ldpc.c                     # 【新·唯一内核】3GPP BG2 LDPC（Zc 参数化），主链路与重负载共用
│   ├── wl_math.h                     # 保留：去 GPCP 字样，纯数学原语
│   ├── wl_phy.c                      # 浮点链路（FFT/CE/均衡/LLR/LDPC/CB 分割/两级 CRC）
│   ├── wl_phy_fixed.c                # 重写：删 #ifdef WL_PHY_FFT_CGRA 与 weak 计数钩子
│   ├── wl_heavy.c                    # 保留算法：宽 FFT / LDPC BG2 / MMSE MIMO；删周期/地址概念
│   ├── host_main.c                   # 重写：分组 CLI + 自描述结果输出 + 精简摘要打印
│   ├── phy_selftest.c                # 适配：新 API 名 + 新契约下标
│   └── heavy_selftest.c              # 适配：新 API 名
│
├── testbench/                        # 正确性判定层（Python）
│   ├── contract.gen.py               # 【生成】由 tools/gen_contract.py 产出：下标/字段/单位/类别/布局常量
│   ├── result_spec.py                # 重写为薄封装：import contract.gen + 容差档位 + named_values/tolerance
│   ├── check.py                      # 重写：去 GPCP dump 措辞，加头部 self-describe 校验与 9 变异自检
│   ├── ref_model.py                  # 重写：下标全部来自 contract.gen，跨字段不变量用字段名索引
│   ├── heavy_check.py                # 重写：读重负载新契约（§4.2），不再写死 22 字/0x80320000
│   └── heavy_golden.txt              # 重建 v3：4 个 case × 3 个 checksum，适配新布局
│
├── eval/                             # 评分与统计层（Python）
│   ├── score.py                      # 重写：parse_heavy 读新契约；删 profile/SoC 地址口径；派生 workload 走 contract.gen
│   ├── multiseed.py                  # 重写：下标来自契约；--repeat 逐值一致；gate 结论不变
│   ├── sweep.py                      # 重写：参数扫描引用新 CLI 分组
│   └── heavy_report.py               # 重写：按分项算子汇总，不再引用 SoC 周期布局
│
├── tools/                            # 契约生成与数据生成（Python）
│   ├── gen_contract.py               # 【新】解析 wlbench.h enum+元数据 → contract.gen.py + docs/result-contract.md；--check 模式
│   ├── gen_ldpc_bg2.py               # 重写：从仓库内置 3GPP 表生成，不依赖 GPCP_RTL/tools/ldpc5g.py
│   └── ldpc_bg2_table.py             # 【新】内置 TS 38.212 BG2(i_LS=2) 42×52 移位系数（标准公开数据）
│
└── docs/                             # 文档（README 只导航，此处展开）
    ├── prd.md                        # 迁移：产品需求文档（保留）
    ├── architecture.md               # 本文：源码分层、依赖、迁移映射、任务分解
    ├── api.md                        # 公开 C API 权威语义、生命周期、确定性约束
    ├── result-contract.md            # 【生成】字段下标/名称/单位/位宽/容差表，与 contract.gen.py 同源
    ├── cli.md                        # CLI 分组、preset 覆盖规则、机器输出格式
    ├── scenarios-and-scoring.md      # 场景覆盖、评分公式、预算/按时率、cycles/bit/energy/bit
    ├── correctness.md                # 同源对账、容差分档、9 变异自检、参考不变量、golden
    ├── phy-variants.md               # 浮点 / Q16 定点两种变体的编译选择、数值口径、自检判据
    └── heavy-kernels.md              # 宽 FFT / LDPC BG2 / MMSE MIMO 输入、工作点、校验和约定
```

**不生成/已删除**：`build/`（gitignore）、`testbench/diag_phy`、`testbench/fft_fixed_test`、
`testbench/phy_fixed_test`、`testbench/tq`（本地编译产物，未跟踪或删除）、
`src/wl_fft_cgra.c`、`include/wl_fft_cgra.h`、`src/ofdm_loop_demo.c`、`tools/check_soc.py`。

---

## 3. 新 API 契约

### 3.1 命名与职责（重写 `include/wlbench.h`，头文件即权威）

| 旧 API | 新 API | 语义变化 |
|---|---|---|
| `wl_default_config` | `wl_config_default` | 无语义变化，命名与类型对齐 |
| — | `wl_config_validate(const wl_config*, char *err, size_t cap)` | **新增**：返回 0/负值，写出人类可读错误；`host_main` 用它做前置校验 |
| `wl_init` | `wl_state_init` | 明确初始化的是 `wl_state` |
| `wl_slot` | `wl_slot_step` | 明确"恰好推进一个时隙" |
| `wl_run` | `wl_run_to_end` | 明确"从当前 slot 跑到 cfg.slots" |
| `wl_result` | `wl_result_pack` | 新增 `out_cap` 参数，防缓冲区溢出；返回实际写入字数（应等于返回值） |
| `wl_result_words` | `wl_result_capacity` | 返回 `WL_RESULT_WORDS`，运行期与编译期同源 |
| — | `wl_result_version` | 返回 `WL_RESULT_VERSION`，避免主机硬编码 schema |

签名（C11，全部无动态内存）：

```c
/* ---- 生命周期 ---- */
void wl_config_default(wl_config *c);
int  wl_config_validate(const wl_config *c, char *err, size_t err_cap);
void wl_state_init(wl_state *s, const wl_config *c);
void wl_slot_step(wl_state *s);
void wl_run_to_end(wl_state *s);

/* ---- 结果 ---- */
int  wl_result_pack(const wl_state *s, uint32_t *out, int out_cap);
int  wl_result_capacity(void);   /* = WL_RESULT_WORDS */
int  wl_result_version(void);    /* = WL_RESULT_VERSION */

/* ---- 分项（沿用并规范化命名）---- */
int  wl_phy_prepare(wl_phy_ctx *p, const wl_phy_cfg *c, double snr_db,
                    int qm, double rate, uint64_t seed, wl_stim *stim);
int  wl_phy_rx(wl_phy_ctx *p, const wl_phy_cfg *c, const wl_stim *stim);
int  wl_phy_link(wl_phy_ctx *p, const wl_phy_cfg *c, double snr_db,
                 int qm, double rate, uint64_t seed);
int  wl_q16_link(wl_phy_ctx_fx *p, const wl_phy_cfg_fx *c, double snr_db,
                 int qm, double rate, uint64_t seed);   /* 由 wl_phy_link_fx 重命名 */

int  wl_bench_prepare(wl_state *s, const wl_config *c, wl_bench_link_stim *stim);
int  wl_bench_run(wl_state *s, const wl_config *c, const wl_bench_link_stim *stim);
void wl_bench_record(wl_state *s);
int  wl_bench_run_mac(wl_state *s, wl_bench_stats *stats);
int  wl_bench_run_rx(wl_state *s, wl_bench_stats *stats);
```

**删除**：`extern uint64_t (*wl_bench_cycle_fn)(void)` —— 周期计数是后端职责，
benchmark 不内置、不提供回调（PRD 范围边界）。`wl_bench_stats` 保留 ops/jobs/mismatches，
周期由运行方在计时区自行测量。

### 3.2 配置清理

- `wl_config` 保留全部协议参数（slots/n_ue/seed/nr_*/coreset_*/rbg_size/lte_*/wifi_*/o*/ul_*/delay_*/speed/carrier/slot_ms/cqi_delay/scenario_mixed/phy）。
- 经逐行核查：`wl_config` 中**没有**名为 `color` 的字段；GPCP 痕迹实际集中在头文件注释、
  `WL_PHY_FFT_CGRA` 宏、`wl_phy_fixed.h` 的"与 CGRA 对接"注释、`wl_heavy.h` 的 22 字地址布局、
  `check_soc.py` 与 `Makefile soc-check`。这些是本次清理的确切对象。
- 编译宏重命名：`WL_PHY_FIXED` → **`WL_PHY_Q16`**（通用数值格式语义，不再暗示硬件）；
  `WL_HEAVY` / `WL_PHY_FFT_CGRA` **删除**（重负载改为运行期 CLI `--heavy` 开启）。
- `WL_LDPC_*`、`WL_HEAVY_*` 位掩码保留（纯算子语义），但注释中"SoC dump"字样全部改写。

### 3.3 类图（Mermaid classDiagram）

```mermaid
classDiagram
    class wl_config {
        +int slots
        +int n_ue
        +int seed
        +int nr_prb
        +double slot_ms
        +int scenario_mixed
        +wl_phy_cfg phy
    }
    class wl_state {
        +wl_config cfg
        +wl_rng rng
        +int slot
        +wl_ue ues[16]
        +wl_wifi wifi[16]
        +wl_kpi kpi
        +wl_phy_ctx phy_ctx
    }
    class wl_kpi {
        +int64_t nr_dl_tb
        +int64_t nr_dl_tb_first
        +uint64_t nr_dl_bits
        +int64_t nr_ul_tb
        +uint64_t nr_ul_bits
        +int64_t lte_dl_tb
        +int64_t wifi_attempt
    }
    class wl_phy_ctx {
        +wl_ph_c grid[14][3276]
        +uint8_t info[64000]
        +wl_phy_stats st
    }
    class wl_phy_stats {
        +int64_t tb_ok
        +int64_t tb_fail
        +double evm_acc
        +int64_t fft_ops
    }
    class wl_heavy_cfg {
        +int only_mask
        +int fft_n
        +int ldpc_blocks
        +int ldpc_iter
        +int mimo_trials
        +int seed
    }
    class wl_heavy_stats {
        +uint64_t fft_ops
        +uint64_t ldpc_edges
        +uint32_t fft_checksum
        +uint32_t ldpc_checksum
        +uint32_t mimo_checksum
    }
    class ResultContract {
        +uint32_t words[WL_RESULT_WORDS]
        +pack(s, out, cap) int
        +capacity() int
        +version() int
    }
    class ContractGenerator {
        +parse_header(path) Layout
        +emit_python(layout) str
        +emit_markdown(layout) str
        +check(generated) bool
    }
    class ResultSpec {
        +LAYOUT
        +FIELDS
        +named_values(words) dict
        +tolerance(cat, golden, profile) float
    }

    wl_state *-- wl_config : 配置快照
    wl_state *-- wl_ue : 16 个用户
    wl_state *-- wl_kpi : 累计计数
    wl_state *-- wl_phy_ctx : 物理层上下文
    wl_phy_ctx *-- wl_phy_stats
    wl_heavy_cfg ..> wl_heavy_stats : wl_heavy_run
    ResultContract ..> wl_state : 读取
    ContractGenerator ..> ResultContract : 解析 enum 生成契约
    ResultSpec ..> ContractGenerator : --check 一致性校验
```

---

## 4. 新结果字契约

### 4.1 主结果字（自描述，长度常量导出）

**设计原则**：固定 `uint32_t` 数组；头部自描述；**禁止任何文件硬编码 232/216/56**；
所有下标由 `wlbench.h` 的 enum 与 `WL_*_WORDS` 常量导出，Python 侧由 `contract.gen.py` 镜像。

**单位约定（不变，写入 docs/result-contract.md）**：

| 后缀 | 含义 | 还原 |
|---|---|---|
| `_ppm` / `_ppm_signed` | 百万分之一 | value / 1e6；signed 走 `int32_t` 解释 |
| `_mdb` | 毫 dB（有符号） | `(int32_t)value / 1000` |
| `_milli` | 千分之一 | value / 1000 |
| `_mslot` | 千分之一时隙 | value / 1000 |
| `_lo/_hi` | 64 位无符号拆分 | `lo | (hi << 32)` |

**头部布局（16 字，`WL_R_HEAD_WORDS`）**：

| 下标 | 常量名 | 含义 | 值 |
|---|---|---|---|
| 0 | `WL_R_MAGIC` | 魔数 | `0x574C4243`（"WLBC"，保留便于识别） |
| 1 | `WL_R_VERSION` | schema 版本 | **`4`**（3 = 卷积码时代；NR/LDPC 改造后升 4） |
| 2 | `WL_R_LENGTH` | 数组总字数 | `WL_RESULT_WORDS`（编译期常量） |
| 3 | `WL_R_FIELD_COUNT` | 数据区字段数 | `WL_R_DATA_WORDS = KPI+UE+PHY 数据字数` |
| 4 | `WL_R_CONFIG_HASH` | 配置确定性哈希 | 非 0 |
| 5 | `WL_R_SLOTS` | 实际时隙数 | > 0 |
| 6 | `WL_R_UES` | 实际 UE 数 | [1,16] |
| 7 | `WL_R_FLAGS` | 位标志 | bit0=PHY 启用；bit1=Q16；bit2=重负载启用 |
| 8 | `WL_R_KPI_OFF` / 9 `WL_R_KPI_WORDS` | KPI 分区(offset,count) | 16 / 52 |
| 10 | `WL_R_UE_OFF` / 11 `WL_R_UE_WORDS` | UE 分区(offset,count) | 68 / 160 |
| 12 | `WL_R_PHY_OFF` / 13 `WL_R_PHY_WORDS` | PHY 分区(offset,count) | 228 / 16 |
| 14 | `WL_R_SECTION_COUNT` | 分区数 | 3 |
| 15 | `WL_R_HEAD_RESERVED` | 保留（未来扩展） | 0 |

**分区与数据字段**：

```c
#define WL_R_HEAD_WORDS      16
enum { /* KPI 数据区，紧接头部 */
    WL_R_NR_DL_TB = WL_R_HEAD_WORDS,
    WL_R_NR_DL_TB_FIRST, WL_R_NR_DL_RETX, WL_R_NR_DL_NACK, WL_R_NR_DL_NACK_FIRST,
    WL_R_NR_RANK2, WL_R_NR_LAYERS_SUM,
    WL_R_NR_DL_BITS_LO, WL_R_NR_DL_BITS_HI,
    WL_R_NR_UL_TB, WL_R_NR_UL_TB_FIRST, WL_R_NR_UL_NACK, WL_R_NR_UL_NACK_FIRST,
    WL_R_NR_UL_RETX, WL_R_NR_UL_DROP, WL_R_NR_UL_BITS_LO, WL_R_NR_UL_BITS_HI,
    WL_R_NR_PDCCH, WL_R_NR_SSB, WL_R_NR_SIB1, WL_R_NR_PRACH, WL_R_NR_RA_OK, WL_R_NR_RA_FAIL,
    WL_R_LTE_TB, WL_R_LTE_NACK, WL_R_LTE_BITS_LO, WL_R_LTE_BITS_HI,
    WL_R_WIFI_ATT, WL_R_WIFI_COLL, WL_R_WIFI_BITS_LO, WL_R_WIFI_BITS_HI,
    WL_R_NR_NACK_PPM, WL_R_NR_FIRST_BLER_PPM, WL_R_NR_EXP_BLER_PPM,
    WL_R_UL_NACK_PPM, WL_R_UL_FIRST_BLER_PPM, WL_R_UL_EXP_BLER_PPM,
    WL_R_LAT_MEAN_MSLOT, WL_R_LAT_MAX_MSLOT, WL_R_UL_LAT_MEAN_MSLOT,
    WL_R_JAIN_PPM, WL_R_FS_GAIN_PPM, WL_R_CCE_UTIL_PPM, WL_R_CCE_BLOCKED,
    WL_R_OLLA_MEAN_MDB, WL_R_UL_POWER_MEAN_MDB, WL_R_UL_SINR_MEAN_MDB,
    WL_R_LAYERS_MEAN_MILLI, WL_R_RBG_PER_TB_MILLI, WL_R_SPREAD_MDB,
    WL_R_RBG_SPREAD_MDB, WL_R_KPI_END
};
#define WL_R_KPI_WORDS  (WL_R_KPI_END - WL_R_HEAD_WORDS)       /* 52 */

#define WL_R_UE_OFF     (WL_R_HEAD_WORDS + WL_R_KPI_WORDS)      /* 68 */
#define WL_UE_STRIDE    10
/* WL_UE_DL_BITS_LO/UL_BITS_LO/DL_QUEUE/UL_QUEUE/DL_NACK/UL_NACK/OLLA_MDB/UL_POWER_MDB 不变 */
#define WL_R_UE_WORDS   (WL_MAX_UE * WL_UE_STRIDE)              /* 160 */

#define WL_R_PHY_OFF    (WL_R_UE_OFF + WL_R_UE_WORDS)           /* 228 */
enum {
    WL_R_PHY_TB_OK = WL_R_PHY_OFF, WL_R_PHY_TB_FAIL,
    WL_R_PHY_BITS_LO, WL_R_PHY_BITS_HI, WL_R_PHY_BLER_PPM,
    WL_R_PHY_RAW_BER_PPM, WL_R_PHY_POST_BER_PPM, WL_R_PHY_EVM_MDB,
    WL_R_PHY_NMSE_MDB, WL_R_PHY_SNR_EST_MDB, WL_R_PHY_RATE_MILLI,
    WL_R_PHY_FFT_OPS, WL_R_PHY_LDPC_OPS, WL_R_PHY_LINKS,
    WL_R_PHY_PRB_MILLI, WL_R_PHY_LDPC_ITERS, WL_R_PHY_END
};
#define WL_R_PHY_WORDS  (WL_R_PHY_END - WL_R_PHY_OFF)           /* 16 */
#define WL_R_DATA_WORDS (WL_R_KPI_WORDS + WL_R_UE_WORDS + WL_R_PHY_WORDS) /* 228 */
#define WL_RESULT_WORDS (WL_R_HEAD_WORDS + WL_R_DATA_WORDS)     /* 244 —— 不再是 232 */
```

> 结果字从 232 → **244**（头部扩 12 字）。这个变化是刻意的：任何仍写死 232 的代码都会在
> `contract-check` 与 `check.py` 的头部校验中立刻失败。

### 4.2 重负载结果字（去 SoC，纯 host 可读）

`--heavy-result FILE` 写「索引 值」文本，头部与算子段同样自描述；**不再有 0x80320000、
不再有"0..5 是周期且 host 写 0"的约定**。周期由运行方在计时区自行测量，通过 `--cycles` 交给评分器。

```c
#define WL_HEAVY_MAGIC   0x574C4856u   /* "WLHV" */
#define WL_HEAVY_VERSION 1u
#define WL_HEAVY_RESULT_WORDS 32u      /* 常量导出 */
enum {
    WL_H_MAGIC = 0, WL_H_VERSION, WL_H_LENGTH, WL_H_FIELD_COUNT,
    WL_H_CONFIG_HASH, WL_H_SEED,
    WL_H_FFT_N, WL_H_FFT_OPS, WL_H_FFT_CHECKSUM,
    WL_H_LDPC_BLOCKS, WL_H_LDPC_ITERS_LO, WL_H_LDPC_ITERS_HI,
    WL_H_LDPC_EDGES_LO, WL_H_LDPC_EDGES_HI, WL_H_LDPC_BITS_LO, WL_H_LDPC_BITS_HI,
    WL_H_LDPC_CHECKSUM, WL_H_LDPC_ERRORS, WL_H_LDPC_UNCORRECTED,
    WL_H_MIMO_NRX, WL_H_MIMO_NTX, WL_H_MIMO_TRIALS, WL_H_MIMO_OPS,
    WL_H_MIMO_CHECKSUM, WL_H_MIMO_ERRORS, WL_H_MIMO_SYMS,
    WL_H_SCHEDULE,                       /* 0=flooding, 1=layered */
    WL_H_END
};
```

`eval/score.py::parse_heavy()` 与 `testbench/heavy_check.py` 按**字段名**读取此布局，
不再按数字位置硬编码。`heavy_golden.txt` 重建为 v3（追加 version/length 头部断言）。

### 4.3 与 `result_spec.py` 的一一对应机制（杜绝漂移）

```
wlbench.h enum + 行尾注释 /* @unit:ppm @cat:ppm @sign:u */
        │  tools/gen_contract.py 解析（唯一权威）
        ├──> testbench/contract.gen.py   （LAYOUT / FIELDS / UNIT_OF / CAT_OF / RESULT_WORDS）
        ├──> docs/result-contract.md     （自动生成表格）
        └──> make contract-check         （重新生成 + diff + 校验 host 输出头部）
                    │
                    └──> result_spec.py / ref_model.py / score.py / multiseed.py 一律 import contract.gen
```

- `result_spec.py` 只保留**容差档位** `PROFILES`（tight/default/loose）与
  `named_values()` / `tolerance()` 函数，下标与字段名**全部来自生成物**。
- `check.py --print-names`、`ref_model.py` 的 `W` 字典、`score.py::derive_workload()` 的
  `rd64(11)`、`multiseed.py` 的 `w.get(2/4/13/229)` 全部改为 `C.LAYOUT["nr_dl_bits_lo"]` 形式。
- `make test` 第一步执行 `contract-check`；C enum 与 Python 契约任何不一致直接 FAIL。
- 新增字段的标准流程：改 `wlbench.h` enum + 元数据注释 → `python3 tools/gen_contract.py`
  → 提交生成物 → `make test`。**禁止直接编辑生成文件**。

---

## 5. 新 CLI 契约

### 5.1 参数分组（`--help` 按组输出，与 `docs/cli.md` 一致）

| 组 | 参数（保留原值语义） |
|---|---|
| **场景** | `--scenario nr-only\|mixed`、`--preset default\|overload\|cell-edge\|high-mobility\|phy-heavy`、`--slots N`、`--ues N`、`--seed N` |
| **规模** | `--nr-prb N`、`--slot-ms F`、`--lte-prb N`、`--wifi-sta N`、`--wifi-shared on\|off`、`--carrier-ghz F` |
| **传播** | `--speed-kmh F`、`--delay-spread NS`、`--coherence N`、`--cqi-delay N` |
| **调度** | `--coreset-rb N`、`--coreset-sym N`、`--rbg-size N`、`--layers N`、`--mimo-loss-db F`、`--sinr-map eesm\|lin`、`--olla on\|off`、`--mismatch-db F`、`--ul-pc on\|off`、`--ul-loss-db F`、`--ul-target F` |
| **业务** | `--dl-bits N`、`--ul-p F`、`--ul-bits N` |
| **PHY** | `--phy on\|off`、`--phy-prb N`、`--phy-bits N`、`--phy-ce 0\|1`、`--phy-scs KHZ`、`--phy-sym N` |
| **分项** | `--heavy on\|off`、`--heavy-only all\|fft\|ldpc\|mimo`、`--heavy-fft N`、`--heavy-ldpc N`、`--heavy-iter N`、`--heavy-schedule layered\|flooding`、`--heavy-ldpc-snr F`、`--heavy-mimo-snr F`、`--heavy-mimo-trials N`、`--heavy-mimo-nrx N`、`--heavy-mimo-ntx N` |
| **输出** | `--result FILE`、`--heavy-result FILE`、`--quiet`、`--json FILE`、`--repeat N`、`--help/-h` |

### 5.2 废弃 / 变更项

| 项 | 处理 | 原因 |
|---|---|---|
| `--heavy-result` 的文件内容 | **重写**为 §4.2 的自描述 32 字布局 | 删除 0x80320000 地址约定与 22 字 SoC 布局 |
| SoC 相关开关 / `--soc-dir` 等 | **删除** | 无关独立 benchmark |
| `--dump`（`check.py`） | 改名为 `--against FILE`，帮助文本去 "GPCP" | 语义通用化为"待检结果文件" |
| `wlbench.h` 中 `WL_HEAVY` 编译宏 | **删除** | 改为运行期 `--heavy` |
| `--repeat N` | **新增**（host 侧） | 支持 P0-7 逐值一致；原仅在 multiseed 有 |
| `--help` 输出 | 按上表分组、标注默认值 | 与 `docs/cli.md` 一一对应 |

**preset 覆盖规则**（写入 `docs/cli.md`）：preset 在参数流中出现时立即套用，后续显式参数覆盖；
`--scenario nr-only` 会额外把 `wifi_sta=0`。

---

## 6. 文件迁移映射表（覆盖全部 34 个跟踪文件）

| # | 旧路径（提交 `ca64054`） | 新路径 | 动作 | 说明 |
|---|---|---|---|---|
| 1 | `.gitignore` | `.gitignore` | **重写** | 删除 `GPCP_RTL/ cgracc/ vp/ .archive/`、`wlbench/build/` 段；保留通用 C/Python 忽略 + `build/` |
| 2 | `AGENTS.md` | — | **删除** | 33KB GPCP 接手手册，新项目不需要；由精简 README + docs 取代 |
| 3 | `README.md`（根） | `README.md` | **重写** | 由 GPCP 门面 8KB → wlbench 100–130 行精简版 |
| 4 | `wlbench/.gitignore` | — | **合并删除** | 规则并入根 `.gitignore`（含 `testbench/diag*` 等本地产物） |
| 5 | `wlbench/Makefile` | `Makefile` | **重写** | 删 `soc-check`/`ofdm-loop`/`WL_PHY_FFT_CGRA`/`WL_HEAVY`；加 `contract-check`/`names` |
| 6 | `wlbench/README.md` | `README.md` + `docs/*.md` | **拆分重写** | 379 行 → 精简 README（导航）+ 8 篇专题，去重 3–4 遍的命令/表格 |
| 7 | `wlbench/eval/heavy_report.py` | `eval/heavy_report.py` | **重写** | 去 SoC 周期布局，按 §4.2 字段名汇总 |
| 8 | `wlbench/eval/multiseed.py` | `eval/multiseed.py` | **重写** | 下标走 contract.gen；`--repeat` 逐值一致；gate 不变 |
| 9 | `wlbench/eval/score.py` | `eval/score.py` | **重写** | `parse_heavy` 读新契约；删 `parse_profile`/SoC 地址口径；派生 workload 走 contract.gen |
| 10 | `wlbench/eval/sweep.py` | `eval/sweep.py` | **重写** | 引用新 CLI 分组与新契约 |
| 11 | `wlbench/include/wl_fft_cgra.h` | — | **删除** | FFT-CGRA 变体随 GPCP 解耦移除 |
| 12 | `wlbench/include/wl_heavy.h` | `include/wl_heavy.h` | **重写** | 删地址/周期注释；新增 §4.2 常量与 enum |
| 13 | `wlbench/include/wl_ldpc_bg2.h` | `include/wl_ldpc_bg2.h` | **保留** | 生成物，内容不变 |
| 14 | `wlbench/include/wl_ldpc_golden.h` | `include/wl_ldpc_golden.h` | **重写注释** | 去"GPCP_RTL/tools/ldpc5g.py"来源字样，改为"由 tools/gen_ldpc_bg2.py 生成" |
| 15 | `wlbench/include/wl_phy.h` | `include/wl_phy.h` | **保留+注释清理** | 去 `232 字`措辞，改"自描述结果字" |
| 16 | `wlbench/include/wl_phy_fixed.h` | `include/wl_phy_fixed.h` | **重写注释/命名** | 删"与 CGRA 对接"；`wl_phy_link_fx` → `wl_q16_link` |
| 17 | `wlbench/include/wlbench.h` | `include/wlbench.h` | **重写（权威）** | 新 API、自描述结果字 enum + 元数据注释、`WL_PHY_Q16` |
| 18 | `wlbench/src/heavy_selftest.c` | `src/heavy_selftest.c` | **适配** | 新 API 名、新契约 |
| 19 | `wlbench/src/host_main.c` | `src/host_main.c` | **重写** | 分组 CLI、自描述输出、`--repeat`/`--json`、`wl_config_validate` |
| 20 | `wlbench/src/ofdm_loop_demo.c` | — | **删除** | int16 OFDM 回环演示，属 SoC 集成 |
| 21 | `wlbench/src/phy_selftest.c` | `src/phy_selftest.c` | **适配** | 新 API 名、新契约 |
| 22 | `wlbench/src/wl_fft_cgra.c` | — | **删除** | FFT-CGRA 内核 |
| 23 | `wlbench/src/wl_heavy.c` | `src/wl_heavy.c` | **保留+清理** | 算法不动；删周期/地址相关注释与 weak 钩子 |
| 24 | `wlbench/src/wl_math.h` | `src/wl_math.h` | **注释清理** | 去"在主机与 GPCP 上语义一致"字样 |
| 25 | `wlbench/src/wl_phy.c` | `src/wl_phy.c` | **保留+适配** | 沿用 prepare/rx/link；去 232 字注释 |
| 26 | `wlbench/src/wl_phy_fixed.c` | `src/wl_phy_fixed.c` | **重写** | 删 `#ifdef WL_PHY_FFT_CGRA` 整段与 `wl_fft_cgra_account` |
| 27 | `wlbench/src/wlbench.c`（1739 行） | `src/wl_config.c`, `src/wl_rng.c`, `src/wl_channel.c`, `src/wl_mac.c`, `src/wl_result.c`, `src/wl_bench.c`, `src/wl_crc.c`, `src/wl_internal.h` | **拆分为 8 文件** | 按职责切分；原文件删除；CRC kernel 独立便于 PHY/自检共用 |
| 28 | `wlbench/testbench/check.py` | `testbench/check.py` | **重写** | `--dump`→`--against`；头部自描述校验；9 变异自检下标走契约 |
| 29 | `wlbench/testbench/heavy_check.py` | `testbench/heavy_check.py` | **重写** | 读 §4.2 布局，去 22 字硬编码 |
| 30 | `wlbench/testbench/heavy_golden.txt` | `testbench/heavy_golden.txt` | **重建 v3** | 新 schema 下重跑 `--write` |
| 31 | `wlbench/testbench/ref_model.py` | `testbench/ref_model.py` | **重写** | 下标全部来自 contract.gen，跨字段不变量不变 |
| 32 | `wlbench/testbench/result_spec.py` | `testbench/result_spec.py` + `testbench/contract.gen.py` | **拆分重写** | 下标/单位抽到生成物；本文件只留容差与还原逻辑 |
| 33 | `wlbench/tools/check_soc.py` | — | **删除** | SoC 双构建/镜像体积/_bss_end 断言，随 GPCP 解耦移除 |
| 34 | `wlbench/tools/gen_ldpc_bg2.py` | `tools/gen_ldpc_bg2.py` + `tools/ldpc_bg2_table.py` | **重写** | 去除对 `../GPCP_RTL/tools/ldpc5g.py` 依赖，改用内置标准表 |
| +1 | （未跟踪）`wlbench/docs/prd.md` | `docs/prd.md` | **纳入+上移** | PRD 保留为需求基线 |
| +2 | （新）— | `docs/architecture.md`, `docs/{api,result-contract,cli,scenarios-and-scoring,correctness,phy-variants,heavy-kernels}.md` | **新增** | 本文及其余 7 篇专题；`result-contract.md` 由生成器产出 |

---

## 7. 模块依赖图与程序调用流程

### 7.1 模块依赖图（Mermaid）

```mermaid
graph TD
    subgraph Public[公开契约层 include/]
        WB[wlbench.h<br/>config/state/API/结果字enum]
        PH[wl_phy.h]
        FX[wl_phy_fixed.h]
        HV[wl_heavy.h]
        BG[wl_ldpc_bg2.h]
        GD[wl_ldpc_golden.h]
    end

    subgraph Core[核心层 src/ 纯C11]
        INT[wl_internal.h]
        CFG[wl_config.c]
        RNG[wl_rng.c]
        CH[wl_channel.c]
        MAC[wl_mac.c]
        RES[wl_result.c]
        BEN[wl_bench.c]
        CRC[wl_crc.c]
        MATH[wl_math.h]
    end

    subgraph PHYLayer[PHY 变体]
        FP[wl_phy.c]
        XQ[wl_phy_fixed.c]
    end

    subgraph HeavyLayer[重负载算子]
        FH[wl_heavy.c]
    end

    subgraph Host[后端 I/O]
        HM[host_main.c]
        PS[phy_selftest.c]
        HS[heavy_selftest.c]
    end

    subgraph Tools[Python 工具链]
        GEN[tools/gen_contract.py]
        CG[testbench/contract.gen.py]
        SPEC[testbench/result_spec.py]
        CHK[testbench/check.py]
        REF[testbench/ref_model.py]
        HCHK[testbench/heavy_check.py]
        SCORE[eval/score.py]
        MULTI[eval/multiseed.py]
        SWEEP[eval/sweep.py]
        HREP[eval/heavy_report.py]
    end

    CFG --> WB
    RNG --> INT
    CH --> RNG
    CH --> MATH
    MAC --> CH
    MAC --> CFG
    MAC --> FP
    MAC --> XQ
    RES --> WB
    RES --> CH
    BEN --> MAC
    BEN --> FP
    CRC --> FP
    CRC --> PS
    FP --> PH
    FP --> CRC
    FP --> MATH
    XQ --> FX
    XQ --> MATH
    FH --> HV
    FH --> BG
    FH --> GD
    HM --> WB
    HM --> HV
    HM --> FH
    PS --> PH
    PS --> FP
    HS --> HV

    WB -.enum+元数据.-> GEN
    GEN -.生成.-> CG
    GEN -.生成.-> DOC[docs/result-contract.md]
    SPEC --> CG
    CHK --> SPEC
    REF --> CG
    HCHK --> HV
    SCORE --> CG
    MULTI --> CHK
    SWEEP --> MULTI
    HREP --> HCHK

    style GEN fill:#f9d
    style CG fill:#f9d
    style RES fill:#9df
    style MAC fill:#9df
```

### 7.2 程序调用流程（Mermaid sequenceDiagram）

```mermaid
sequenceDiagram
    participant U as 使用者/CI
    participant M as Makefile
    participant H as host_main.c
    participant W as wlbench.h API
    participant C as wl_mac.c/wl_channel.c
    participant P as wl_phy.c 或 wl_phy_fixed.c
    participant R as wl_result.c
    participant F as wl_heavy.c
    participant G as tools/gen_contract.py
    participant T as testbench.check/ref_model
    participant S as eval.score/multiseed

    Note over M,G: 阶段 0 —— 契约一致性门禁（make test 第一步）
    U->>M: make test
    M->>G: gen_contract.py --check
    G->>G: 解析 include/wlbench.h enum + @unit/@cat 注释
    G->>G: 重新生成 contract.gen.py 与 docs/result-contract.md 并 diff
    alt 契约不一致
        G-->>M: exit 1 (CONTRACT DRIFT)
        M-->>U: FAIL
    else 一致
        G-->>M: exit 0
    end

    Note over H,R: 阶段 1 —— 主 benchmark
    U->>H: wlbench_host --preset overload --seed 1 --slots 200 --result r.txt
    H->>H: parse_cli() 按分组解析；apply_preset()
    H->>W: wl_config_default(&c)
    H->>W: wl_config_validate(&c, err, cap)
    alt 配置非法
        W-->>H: 负返回值 + err
        H-->>U: stderr + exit 1
    else 合法
        H->>W: wl_state_init(&s, &c)
        loop slot = 0 .. slots-1
            H->>W: wl_slot_step(&s)
            W->>C: wl_slot_channels → wl_schedule_dl/ul → wl_prach → wl_lte_tick → wl_wifi_tick
            C->>P: wl_phy_link / wl_q16_link (snr, qm, rate, seed)
            P-->>C: ack/nack + stats(tb_ok, evm, ber ...)
            C->>C: 累加 wl_kpi 与每 UE 计数
        end
        H->>W: wl_run_to_end(&s)  %% 未显式循环时的整段执行入口
        H->>W: wl_result_pack(&s, words, WL_RESULT_WORDS)
        R->>R: 写自描述头部(magic/version/length/field_count/flags/分区表)
        R->>R: 写 KPI(52) → UE(16×10) → PHY(16)
        R-->>H: 实际写入字数 (244)
        H->>U: --result r.txt (index value) + 精简摘要
    end

    Note over H,F: 阶段 2 —— 重负载分项（可选，--heavy）
    U->>H: ... --heavy on --heavy-only all --heavy-result h.txt
    H->>F: wl_heavy_default_config(&hc) + wl_heavy_run(&hc, &hs)
    F->>F: 宽 FFT → LDPC BG2 → MMSE MIMO（固定 seed，纯 C11）
    F-->>H: wl_heavy_stats(ops/checksum/errors)
    H->>U: h.txt：WLHV 自描述 32 字（无地址约定、无周期占位）

    Note over T,S: 阶段 3 —— 正确性与评分
    M->>T: check.py --against candidate.txt --selftest
    T->>T: parse_words → 校验 magic/version/length == 契约常量
    T->>T: named_values() + 分档容差比较 + 9 变异自检 → JSON/退出码
    M->>T: ref_model.py --result r.txt [--strict]
    T->>T: 计数/ppm/聚合/Jain/PHY 不变量（下标来自 contract.gen）
    M->>T: heavy_check.py --host HOST
    T->>T: 4 case × 3 checksum 与 heavy_golden.txt(v3) 逐值比对
    M->>S: multiseed.py --gate --repeat 2 --heavy --no-timing
    S->>S: (preset,seed) 网格 + 逐值一致 + LDPC BER/MIMO SER 门禁
    S-->>M: GATE PASS/FAIL + JSON
    M-->>U: make test / make gate 退出码
```

---

## 8. 有序任务列表（给工程师）

> **硬约束**：5 个任务；每任务 ≥3 个文件；T01 为基础设施且包含全部配置文件；
> T03 与 T04 都只依赖 T02（可并行），T05 收口。

### T01 — 仓库提升与项目基础设施（P0，依赖：无）

**源文件**：`.gitignore`、`README.md`、`Makefile`、`docs/prd.md`（上移）、
`docs/{api,cli,scenarios-and-scoring,correctness,phy-variants,heavy-kernels}.md`（骨架）、
`include/`+`src/`+`testbench/`+`eval/`+`tools/`（目录建立）
**动作**：
1. 将 `wlbench/` 下全部内容 `git mv` 到仓库根；删除根 `AGENTS.md` 与旧根 `README.md`。
2. 重写根 `.gitignore`（去外部仓段）；删除 `wlbench/.gitignore`（规则合并）。
3. 重写 `Makefile`：保留 `all/host/phy/heavy/test/check/score/names/gate/clean`，
   **删除** `soc-check`、`ofdm-loop`、`WL_PHY_FFT_CGRA`、`WL_HEAVY`，
   **新增** `contract-check`、`repeat` 变量；`test` 第一步为 `contract-check`。
4. 写精简 README（100–130 行）+ 7 篇 docs 骨架（正文由 T02–T05 填充）。
**验收**：`make clean && make` 在根目录下可编译（此时可暂用旧源码，后续任务替换）；
仓库根不再出现 GPCP_RTL/CGRA/SoC 字样。

### T02 — 契约层与单一来源生成（P0，依赖：T01）

**源文件**：`include/wlbench.h`、`include/wl_heavy.h`、`include/wl_phy_fixed.h`、
`tools/gen_contract.py`、`testbench/result_spec.py`、`testbench/contract.gen.py`（生成）、
`docs/result-contract.md`（生成）、`docs/api.md`、`docs/cli.md`
**动作**：
1. 按 §3/§4 重写 `wlbench.h`：新 API 签名、16 字自描述头、3 段分区 enum、元数据注释。
2. 按 §4.2 重写 `wl_heavy.h` 的 32 字布局常量。
3. 实现 `gen_contract.py`：解析 enum + `#define` + `@unit/@cat/@sign` 注释 → 生成 Python 与 Markdown；
   提供 `--check`（生成到临时目录并 diff）。
4. `result_spec.py` 瘦身为容差 + 还原逻辑；新增 `contract.gen.py` 与 `docs/result-contract.md` 生成物。
**验收**：`make contract-check` 通过；故意改一个 enum 值后 `contract-check` 必须 FAIL。

### T03 — C 核心拆分、去 GPCP 与后端入口（P0，依赖：T02）

**源文件**：`src/wlbench.c`→`src/{wl_config,wl_rng,wl_channel,wl_mac,wl_result,wl_bench,wl_crc}.c`
+`src/wl_internal.h`；`src/wl_phy_fixed.c`、`src/wl_math.h`、`src/wl_heavy.c`、
`src/host_main.c`、`include/wl_phy.h`
**动作**：
1. 按 §2.2 切分 `wlbench.c`（建议顺序：CRC → RNG → config → channel → result → bench → mac）。
2. `wl_result.c` 实现自描述打包，禁止出现任何字面量 232/216。
3. 删除 `src/wl_fft_cgra.c`、`include/wl_fft_cgra.h`、`src/ofdm_loop_demo.c`；
   删除 `wl_phy_fixed.c` 中 `WL_PHY_FFT_CGRA` 分支与 weak 钩子；宏 `WL_PHY_Q16`。
4. 重写 `host_main.c`：§5 分组 CLI、`--repeat/--json`、`wl_config_validate`、§4.2 输出。
5. 删除 `wl_bench_cycle_fn` 回调；更新所有调用点到新 API 名。
**验收**：`make && ./build/wlbench_host --help` 输出分组；`--result` 头部 `length` == 契约常量。

### T04 — Python 验证与评分工具链适配（P0，依赖：T02，可与 T03 并行）

**源文件**：`testbench/{check,ref_model,heavy_check}.py`、`testbench/heavy_golden.txt`、
`eval/{score,multiseed,sweep,heavy_report}.py`、`tools/{gen_ldpc_bg2,ldpc_bg2_table}.py`
**动作**：
1. 全部下标改为 `contract.gen` 字段访问；`check.py` 增加头部自描述断言与 9 变异自检适配。
2. `score.py` 删除 `parse_profile` 与 SoC 布局注释，`parse_heavy` 读新 32 字。
3. `gen_ldpc_bg2.py` 去 `../GPCP_RTL/tools/ldpc5g.py` 依赖，改读内置 `ldpc_bg2_table.py`。
4. 用新 host（T03 完成后）重建 `heavy_golden.txt` v3 与 golden 结果。
**验收**：`make test` 中 check/ref_model/heavy_check 全过；`make heavy-golden` 可重建。

### T05 — 自检、文档收口与门禁验证（P0，依赖：T03、T04）

**源文件**：`src/phy_selftest.c`、`src/heavy_selftest.c`、
`docs/{correctness,scenarios-and-scoring,phy-variants,heavy-kernels,architecture}.md`（收口）、
`README.md`（导航复核）、`Makefile`（gate 终调）
**动作**：
1. 自检源文件改用新 API 名与新契约；确认 `make phy`/`make heavy` 通过。
2. 填充 4 篇 docs 专题，与 `--help`、`result-contract.md` 交叉核对，无重复大段内容。
3. 验证 `make test`、`make gate`、`make contract-check`、`make names` 全绿；
   `--repeat 2` 逐值一致；跨 seed/场景 golden 稳定。
**验收**：全部门禁 PASS，README 行数 100–130，无 GPCP_RTL/SoC/CGRA/0x80320000 残留字样。

### 8.1 任务依赖图（Mermaid）

```mermaid
graph LR
    T01[T01 仓库提升与基础设施<br/>P0] --> T02[T02 契约层与单一来源生成<br/>P0]
    T02 --> T03[T03 C核心拆分/去GPCP_RTL/后端入口<br/>P0]
    T02 --> T04[T04 Python验证与评分工具链<br/>P0]
    T03 --> T05[T05 自检/文档收口/门禁验证<br/>P0]
    T04 --> T05
    style T01 fill:#ffe9b3
    style T02 fill:#ffd1a3
    style T05 fill:#b3e5c0
```

---

## 9. 共享知识 / 跨文件约定

1. **契约唯一权威**：`include/wlbench.h` 的 enum + 元数据注释；生成物 `contract.gen.py` 与
   `docs/result-contract.md` **禁止手改**；任何下标变化必须通过生成器。
2. **禁止硬编码**：`232`、`216`、`56`、`0x80320000`、`22 字` 等数字在全部源码/文档中为禁用字面量。
3. **单位**：ppm / mdb / milli / mslot / u64-lo-hi 见 §4.1 表；有符号 dB 字段一律 `(int32_t)` 解释。
4. **确定性 RNG**：PCG32，state+inc；主链路与重负载**共用 `--seed`**；新增随机源必须走
   `wl_rng.c`，禁止直接使用 `rand()` 或时间。
5. **浮点一致性**：所有 Makefile 保持 `-ffp-contract=off`；不得引入 libm；
   数学函数只能来自 `wl_math.h`。
6. **编译宏**：`WL_PHY_Q16`（默认 0）选择定点 PHY；无 `WL_HEAVY` / `WL_PHY_FFT_CGRA`；
   两种 PHY 的结果字布局与单位完全一致，仅数值精度不同。
7. **结果字边界**：`wl_result_pack` 必须写满 `WL_RESULT_WORDS` 字并清零保留区；
   `flags` bit0=PHY 启用、bit1=Q16、bit2=重负载启用；分区表 offset/count 必须与 enum 派生值一致。
8. **Python 侧解析**：统一 `parse_words()` 语义（跳过 `#`，`int(x,0) & 0xFFFFFFFF`）；
   结论 JSON 统一含 `correct`/`verdict`/`schema`；退出码 0=PASS、1=FAIL。
9. **CLI 语义**：preset 在参数流中出现即生效，后续显式参数覆盖；`--seed` 同步主链路与 heavy；
   `--quiet` 只写文件不打印；未知参数立即 exit 1。
10. **评分口径**：`correct` 未提供时 score = `n/a`、verdict = `UNVERIFIED`（不默认满分）；
    公式只写在 `eval/score.py` 与 `docs/scenarios-and-scoring.md`，README 只链接。
11. **文档分工**：README 只导航（100–130 行）；一个主题只在一处讲透；`docs/result-contract.md`
    由生成器产出，其余专题人工维护但与生成物交叉引用。
12. **外部依赖**：`GPCP_RTL/ cgracc/ vp/` 已被 `.gitignore` 排除，代码与工具链**不得**引用其路径或符号。

---

## 10. 待明确事项

| # | 事项 | 当前假设（不阻塞开工） | 影响面 |
|---|---|---|---|
| A1 | schema version 取 3 还是 4 | 取 **3**（2 为旧 schema，中间无发布版本） | `WL_R_VERSION`、所有 golden 头部 |
| A2 | 旧 232 字结果是否保留为历史附录 | **不做** P2-1 对照附录；PRD 已明确不承诺兼容，如后续需要再补 | 文档篇幅 |
| A3 | `wlbench.c` 拆分后是否保留薄入口文件 | **不保留**，8 个新文件取代；Makefile 直接列全部 `.c` | T03 文件数 |
| A4 | 定点 PHY 函数重命名 `wl_phy_link_fx` → `wl_q16_link` 是否值得 | **改名**，与 `WL_PHY_Q16` 一致；同步改 selftest/host 调用点 | T03 改动量 |
| A5 | `docs/phy-variants.md` 标题是否还提"三种变体" | **改为两种**（浮点/Q16）；FFT-CGRA 已删除 | PRD §4.2 表格措辞需同步 |
| A6 | `--json` 输出结构是否统一到单一 schema 名 | 暂沿用 `wlbench-score/2`、`wlbench-multiseed/1`，`check.py` 新增 `wlbench-check/1` | eval 脚本 |
| A7 | `heavy_golden.txt` 重建所需 host 尚未就绪（T03 在 T04 之后完成） | T04 先完成代码改造，golden 重建放在 T03 完成后的 T05 统一执行 | 任务顺序 |

> 以上均为实现细节层面的默认决策，架构层面已自洽；若 team-lead 有不同拍板，只需改动对应常量/命名，不影响分层与依赖结构。
