# SoC 通道设计：`wlbench_cgra` 块核 → CGRA（契约 WLKB@1）

> 任务 #2（架构设计，只设计不实现）。目标：给 `wlbench_cgra` 一条 **SoC(RTL/Verilator) 构建与运行通道**，
> 使 `make -C GPCP_RTL/sim/soc run-wlbench-cgra` 在 **≤5 分钟**内跑完、给出可对账判定，
> 且跑的是**块核 → CGRA**（真实下沉内核），不是 float 全 CPU 主链。
>
> 依据铁律：R1（性能只用 VP）／**R2（SoC 只跑关键算子保正确性）**／R3（编译产物正确性由 VP 对账）／
> **R4（主版难编 → 用 `wlbench_cgra` 变体）**／R5（结论 = VP+probe+PPA）。
> 关联文档：`README.md` §2/§8、`wlbench/README.md`、`vp/docs/phy-cgra-status.md` §5。

---

## 0. TL;DR

**推荐方案 C**：**M1 走 kernel-only 通道**（方案 B 的窄化实施）——新增一个裸机 bench
`sw/soc/bench/wl_cgra_kbm.c`，只把 `wlbench_cgra/core` 里**已下沉的真实块核**
（M1 = `crc24_step/tail` + `crc24b_step/tail`）经 **cgracc 生成的同名桩**跑到 CGRA 上，
激励用**同源确定性 PRBS**（host/SoC 一份代码），golden 由**同一份 bench 源的 host 编译**（真实 C 内核）逐字生成，
判定 = **SoC dump 与 golden 逐字一致 + stub_err==0 + 阵列确实忙过**。
M2 再按需加 FFT8 块核（容差口径）与 VP 同 emit 对账；**LDPC compact 层不进本通道**（见 §2.4/§9 的硬证据）。

预估：M1 稳态 **≈1.2×10⁵ 拍 / 仿真 2~3 秒**（+ Verilator 模型 35 s 上限），总墙钟 **≤1.5 min**，远优于 5 min 预算。
端到端**不改 `wlbench/`、`wlbench_cgra/` 的 `core/`**，既有 `run-wlbench-smoke` 一行不动。

---

## 1. 现状与约束（先对齐事实，再谈设计）

### 1.1 已实测事实（团队 lead 提供，直接引用）

| 事实 | 数值 |
|---|---|
| 现有 SoC smoke = 主仓 wlbench float 全链在 CVA6 上 | 1 PRB / 1 slot / 1 UE，**71.5M 拍 ≈ 40 min** |
| 拍数构成 | **83% 在逐字节清零 MB 级 struct**（`wl_memzero` 12.5 MB + `ph_zero` ~3 MB + start.S 清 .bss） |
| 真 PHY 计算 | ~6M 拍（11%） |
| 清零改 8 字节批量后 | **12.8M 拍 / 4 m 16 s**（⇒ Verilator 侧 ≈ **5×10⁴ 拍/秒**，本设计据此做预算） |

⇒ 结论（与 R2/R4 一致）：**分钟级都费劲不是算法太重，而是内存写风暴 + 用错了 workload**。

### 1.2 本仓库/通道的既有形状（我实读的代码事实）

| 项 | 事实 | 出处 |
|---|---|---|
| 弱符号替换范式 | `objcopy --globalize-symbol` + `--weaken-symbol` 降级 + `host_stubs.c` 强符号接管；**CGRACC_WEAK 列表来自 emit 目录的 `partition.mk`** | `sw/soc/Makefile:293-304`、`cgracc/build/wb_mixed/partition.mk` |
| 现役 RTL 侧的 cgracc 通道 | 只有 **CRC24A/B 5 个标量核**（`upload/load_segment/run_row/download`，无 2D、无 async） | `cgracc/build/wb_mixed/host_stubs.c`（HAL 调用统计：5×download、5×load_segment、5×run_row、10×upload） |
| RTL 侧 HAL 实现 | `cgracc_target_upload/run/load_image/load_segment(_bank)/run_row(_bank)/download/forget_prog` | `GPCP_RTL/compiler/targets/gpcp_4x4/runtime/cgracc_target.c` |
| RTL 侧 **没有**的 HAL | `upload_2d/download_2d`、`set_view`、`*_async`、`run_row_page*`、`wait`、`dma_wait` | `grep cgracc_target_upload_2d GPCP_RTL/` → **0 命中**；只存在于 `vp/src/gpcp_vp.cpp` |
| RTL 硬件包络 | IMEM **32768 槽/bank**（2048 行 × 16 PE）、单 run **≤2048 拍**、**SPAD 64 bank×32 字×4B = 2048 字（8 KiB）**、DMA 有 STRIDE/ROW 寄存器 | `rtl/cgra/cgra_pkg.sv:18-19,172-187` |
| VP 侧 spad | 双视图组 **4096**（= 2×2048 页，`spad 逻辑地址 bit10` 选页） | `README.md §8.1`、`vp/src/gpcp_vp.cpp` |
| 变体 LDPC 默认下沉清单真实形状 | VP 的 emit 产物对 **47 个内核**生成了桩：`upload_2d` **84**、`download_2d` **84**、`set_view` **210**、`run_row_page_bank_async` **42**、`upload_async` **42** | `vp/build/cgra-gen/host_stubs.c`（HAL 调用统计）+ `manifest.json`（47 内核） |
| cgracc 桩「硬件契约」静态检查器 | 默认**禁止**「多段合并成一次 run」与「用 IMEM bank 1」（真机未验证），校验 spad/imem 容量 | `cgracc/tools/check_stub_contract.py` 头注释 |
| 变体 `core/wl_crc.c` **与主版不同** | 变体把 `crc24_parity_fold` 收成 `static inline`（主版是外部函数）⇒ **微码必须按变体源重新 emit**，不能复用 `wb_mixed` | `diff wlbench/core/wl_crc.c wlbench_cgra/core/wl_crc.c` |
| 变体块的静态形状（可引用为预算依据） | `crc24_parity` 24 行、`crc24_step` **98 行**、`crc24_tail` 66 行、`crc24b_step` **523 行**、`crc24b_tail` 345 行（行×16 = 微码字） | `cgracc/build/wb_mixed/manifest.json` |
| 变体 `core/` 里还有正在进行的改动（`ldpc_iter` 未提交） | ⇒ **不写 `wlbench_cgra/core/`**，只编译其子集 | lead 任务说明 |
| 现有 `run-wlbench*` 门禁**不在** `verify.sh` 任何 tier | 手动目标；新通道应注册为 opt-in（§8.3） | `GPCP_RTL/tools/verify.sh:91-95` |

### 1.3 由此推出的设计边界（硬约束）

1. **M1 只用「RTL 硬件包络内 + 已由现役通道验证过」的核形状**：标量入参、无 spad 视图、同步 `upload/load_segment/run_row/download`。
2. **LDPC compact 42 层不进 M1/M2**：它依赖 VP 独有的 `upload_2d/set_view/async`，RTL spad 只有 2048 字（无双视图），
   属**架构/HAL 级缺口**，不是本通道的范围（见 §9 风险 R2、§10 开放问题 Q3）。
3. 判定口径**不复用 309 字**（那要求跑整链、周期不可控），改**新增一份 194 字小契约 WLKB@1**（§5.1），
   理由与「golden 怎么来 / `check_*.py` 怎么改」见 §5.6-§5.7。
4. **不发明第二套机制**：仍走 weak+stub、仍用 `cgracc compile-c --emit-host/--emit-build`、仍用 `check_stub_contract.py` 做毫秒级前置门。

---

## 2. 方案对比与推荐

### 2.1 方案 A：全变体主链上 SoC（`wlbench_cgra_bm.c` + `WLBENCH=../../../wlbench_cgra`）

照 `wlbench_bm.c` 骨架，跑变体 **smoke 主链**（`WL_CGRA_LEAF=1`，FFT/MMSE/demap 叶核走 cgracc 桩），结果仍是 309 字。

### 2.2 方案 B：kernel-only 通道（推荐 M1）

只把 1~2 个已下沉内核 + 最小数据搬运搬到 SoC 上跑，主干（`wl_run`/`wl_state`）**完全不链接**。

### 2.3 方案 C：混合（**M1 = B，M2 = A 的窄化**）

M1 先用 B 建立可信通道；M2 再把「变体块核子链」逐步扩（FFT8 / 若 HAL 就绪再加 LDPC 层），
而不是一步到位跑整链。

### 2.4 对比表（工作量 / 周期预期 / 覆盖度 / 口径风险 / R2–R4 符合度）

| 维度 | **A 全链** | **B kernel-only** | **C = B→A 窄化（推荐）** |
|---|---|---|---|
| 工程工作量 | 2~4 人日：新增 `wlbench_cgra_bm.c` + `WLBENCH` 参数化 + `link_wlbench_cgra.ld`（变体 `wl_state` 更小但需实测）+ 变体 core 子集交叉编译 + `check_wlbench.py` 对接变体契约 | **1~2 人日**：bench 单源双编 + emit 目标 + checker + Makefile 接线 | **M1 1~2 人日**；M2 每加一个核 0.5~1 人日 |
| 周期预期（RTL 拍数） | **不可控**：变体 smoke 的 CPU 指令数未知；且 `WL_CGRA_LEAF` 下 `wl_mmse_run_blk`/`wl_demap_run_blk` 是**逐子载波/逐符号**调叶核 ⇒ **run 数 O(n_sc·n_sym)**（VP 实测同类路径 >13 min 未完成，见 `phy-cgra-status.md §5.9`）。保守估 **≥10⁷ 拍 / ≥20 min** | **≈1.2×10⁵ 拍**（见 §5.5 账）⇒ 仿真 **2~3 s** | M1 同上；M2 FFT8 每 8 点块 ~0.4k 拍，64 块 ≈ 3×10⁴ 拍 |
| 墙钟（含 Verilator 模型 35 s） | **>20 min，大概率破 5 min 预算** | **≤1.5 min** | **M1 ≤1.5 min** |
| 覆盖度 | 309 字整链（含 MAC/信道/编排） | 2 个真实下沉核（CRC24A/B），**逐字**；只覆盖「核 + CGRA 通道」 | M1 同 B；M2 追加 FFT8（块核、浮点定标）+ 可选 LDPC 层 |
| 口径风险 | **高**：①float 容差 2e-3 会经 ACK/译码判决级联（`phy-cgra-status.md §5.9` 记录过 94/309 字错）；②变体 smoke 的 golden 是否与主机同参需重新确认；③`WL_CGRA_LEAF` 下 `-fno-inline`/IPA 已知坑 | **极低**：整数核 **bit-exact**，无容差、无级联 | 低；FFT8 单列容差口径 |
| R2 符合度 | **违背**（R2 明令 SoC 不跑全链，只跑关键算子） | **完全符合**（正是「关键算子抽样」） | 符合 |
| R4 符合度 | 符合（用变体） | 符合（用变体的块核与 cgracc 产物） | 符合 |
| 回退安全性 | 需新建 `run-*`，但会把 5 min 预算押在未知周期上 | 纯新增，零侵入 | 纯新增 |

**结论：推荐 C。** 理由：
1. R2 是**硬规则**，A 即便跑通也违反仓库铁律；而 B 正是 R2 要求的形态。
2. A 的周期风险**不可估**且历史上已出现过「逐符号下沉 → run 数爆炸」的实测教训（同仓文档记录）。
3. B 的判定最简单最硬：**整数核逐字**，不需要容差、不需要对账口径协商，天然可进 CI。
4. B 的通道（emit → 弱符号桩 → HAL → dump → 逐字判定）与 A 完全相同，**B 打通的正是 A 缺的那条通道**，后续要扩到子链只是加核。

---

## 3. 推荐方案的接口总览（一张图看清「谁编译什么、谁比什么」）

```
                 ┌──────────────────────── 同一份 bench 源 ────────────────────────┐
                 │ sw/soc/bench/wl_cgra_kbm.c  (int wlkb_run(uint32_t *out))       │
                 └───────┬───────────────────────────┬──────────────────────────┬──┘
        -DWLKB_HOST      │                           │ -DWLKB_HAS_STUBS         │ (M2 可选)
                         ▼                           ▼                          ▼
   host 参考 / golden 生成              SoC 裸机镜像（riscv）              VP 混合对账
   gcc + 真实 C 内核                    + wl_crc.host.o(弱化)              + vp cgracc HAL
   → bench/golden/wl_cgra_kb.txt        + host_stubs.o(强)                 → 逐字/容差
                                        + cgracc_target.o
                                        → 0x81E00000 (WLKB@1, 194 字)
                                                 │ Verilator --dump
                                                 ▼
                                   check_wl_cgra_kb.py  ⇄  golden 逐字
                                   （+ exit 0x600D / stub_err=0 / 阵列忙过）
```

---

## 4. 文件清单（新增 / 修改）

> 路径相对 `<repo>`。**不改** `wlbench/`、`wlbench_cgra/core/`、`wlbench_cgra/include/`（用户正在改 `ldpc_iter`）。

### 4.1 新增

| # | 文件 | 职责 |
|---|---|---|
| N1 | `GPCP_RTL/sw/soc/bench/wl_cgra_kbm.c` | **通道主体**。含：确定性 PRBS 激励、`wlkb_crc24a/wlkb_crc24b`（12 行比特打包，口径与 `wl_phy.c:458 ph_crc24` 完全一致）、`wlkb_run()`（纯函数，填结果字）、`#ifndef WLKB_HOST` 下的 `main()`（写 0x81E00000 + perf + `fence` + `EXIT_ADDR`）、`#ifdef WLKB_HOST` 下的文本 `main()`（golden 格式）。M2 追加 FFT8 段（`WLKB_SEL` 位开关）。 |
| N2 | `GPCP_RTL/sw/soc/bench/golden/wl_cgra_kb.txt` | golden（`index 0xvalue` 文本，首行注释记录生成命令 + bench sha256 + 变体 commit）。由 `make -C sw/soc wl_cgra_kb_golden` 生成。 |
| N3 | `GPCP_RTL/tools/checks/check_wl_cgra_kb.py` | 判定器（`0=PASS`）。结构门 + 逐字对账 + 反向证据（阵列忙过）+ 周期/CPI 报告。 |
| N4 | `GPCP_RTL/tools/checks/wlkb_spec.py` | 契约唯一定义（`MAGIC/SCHEMA/NWORDS/字段下标/perf 偏移`），被 N3 import；C 侧同样下标在 N1 顶部 enum 中，N3 用**正则解析 N1 的 enum** 交叉校验（漂移即 FAIL）。 |
| N5 | `GPCP_RTL/docs/soc-wlbench-cgra-channel.md` | 本文档。 |
| N6 | `GPCP_RTL/docs/soc-wlbench-cgra-channel.class.mermaid` / `.sequence.mermaid` | 类图/时序图（Mermaid，正文内嵌同源）。 |
| N7 | `wlbench_cgra/tools/selected_soc_smoke.json` | **M2**：SoC 专用 C-SELECT 子集（`--exclude` 掉不需要的核；显式**不带 `--dma2d`**、不启用 IMEM 静态分区）。M1 不需要（M1 走 `--src <dir> --auto`）。 |

### 4.2 修改

| # | 文件 | 改动 |
|---|---|---|
| M1f | `GPCP_RTL/sw/soc/Makefile` | 新增：`WB_CGRA`/`CGRACC_WB_KB`/`CGRACC_WEAK_KB` 变量、`wlkcore/%.o`（交叉编译变体核子集，`-DWL_CGRA_LEAF=1 -fno-inline`）、`wlkcore/%.host.o`（globalize+weaken）、`wl_cgra_stubs.o`、`wl_cgra_kbm.elf/.bin`、`wl_cgra_kbm` 目标、`WLKB_FLAGS_STAMP`、**`cgra-stubs-kb` emit 目标 + `.emit_stamp`**、`wl_cgra_kbm_host`（`HOSTCC` 规则）、`wl_cgra_kb_golden`、`wl_cgra_kb_sym`（nm 断言）。全部**新增**，不动既有规则。 |
| M2f | `GPCP_RTL/sim/soc/Makefile` | 新增 `run-wlbench-cgra`、`run-wlbench-cgra-smoke` 两个目标（独立 `BUILD=../../build/sw_cgra[_smoke]`），加入 `.PHONY`；`check_stub_contract.py` 前置；`--max-cycles` 显式封顶。 |
| M3f | `GPCP_RTL/tools/verify.sh` | **（QA 阶段）** 把 `run-wlbench-cgra` 注册为 opt-in tier（见 §8.3），并在 `changed` 模式的输入指纹映射里登记新增输入路径（N1/M1f）。 |
| M4f | `GPCP_RTL/sw/soc/README.md` | 追加一节「wlbench_cgra 块核通道」：命令、结果区、golden 重算流程。 |

> **注意**：N1 放在 `sw/soc/bench/`（而不是变体 `programs/`）是**有意的**：`bench/*_bm.c` 是既有约定
> （`proto_runner.c`/`crc24_bm.c`/`cgracc_dot_bm.c` 都是直接调核、不经 AM），因此**不新造 AM 平台层**，
> 也避免把「整链程序」的依赖（`programs/` + `libwlbench`）拖进来。代价：SoC 侧无 `putstr` 输出 —— 这本来就
> 是裸机 bench 的既有形态（结果落 RAM，由 tb dump）。

---

## 5. 接口与契约（WLKB@1）

### 5.1 结果区布局（新增小契约，取代 309 字用于本通道）

基址 `RESULT_BASE = 0x81E00000`（**复用**，与 `wlbench_bm` 相同；本镜像与被测镜像互斥运行，不存在共存需求）；
`EXIT_ADDR = 0x40010000`，退出魔数 `0x600D`（沿用既有 tb 约定，`check_wlbench.py` 同款）。

| 下标（uint32） | 名称 | 含义 | M1 | M2 |
|---:|---|---|---|---|
| 0 | `MAGIC` | `0x574C4B31`（"WLK1"） | ✓ | ✓ |
| 1 | `SCHEMA` | `1` | ✓ | ✓ |
| 2 | `NWORDS` | `194`（本契约总字数） | ✓ | ✓ |
| 3 | `SEL` | 内核选择位掩码（编译期 `WLKB_SEL`） | ✓ | ✓ |
| 4 | `K_N` | 实际执行的内核个数 | ✓ | ✓ |
| 5 | `A_N` | CRC24A 处理字数 | ✓ | ✓ |
| 6 | `A_CRC` | CRC24A 结果（低 24 位有效） | ✓ | ✓ |
| 7 | `B_N` | CRC24B 处理字数 | ✓ | ✓ |
| 8 | `B_CRC` | CRC24B 结果 | ✓ | ✓ |
| 9 | `A_STIM` | 激励字序列 FNV-1a(low32)（证明两侧同一激励） | ✓ | ✓ |
| 10 | `B_STIM` | 同上（B 序列） | ✓ | ✓ |
| 11 | `STUB_ERR` | `cgracc_stub_err`（**必须 0**） | ✓ | ✓ |
| 12 | `STUB_SAT` | `cgracc_stub_sat`（整数核必须 0；FFT8 只报告） | ✓ | ✓ |
| 13-14 | `RSVD` | 0 | ✓ | ✓ |
| 15 | `EPI` | `0x600D` | ✓ | ✓ |
| 16..127 | `PAYLOAD` | 内核明细区（M1 只用 16..27 存每个内核的 mid-state；M2 追加 FFT8 输出字） | ✓ | ✓ |
| 128..191 | `PERF[64]` | CGRA 性能计数器 `perf_read(0x0100 + 4i)` 快照（`proto_runner.c` 同款口径） | ✓ | ✓ |
| 192..193 | `MINSTRET` | `rdinstret` lo/hi（算 CPI，区分「指令多」vs「停等多」） | ✓ | ✓ |

* `NWORDS = 194` ⇒ tb 侧 `--nwords 97`（**tb 的 `--nwords` 是 64-bit 字**，`checklib.words32()` 会摊成 32 位两半，见 `tools/checks/checklib.py:47`）。
* 基址 8 字节对齐（0x81E00000 ✓），且 `.bss` 不会碰到结果区（`link_wlbench.ld` 已有 `ASSERT(_bss_end <= 0x81E00000)`）。
* **为什么不用 309 字**：309 字是**整链结果**，跑它就必须链 `wl_run`/`wl_state`/`wl_phy`（⇒ 12.5 MB .bss 清零 = lead 实测的 83% 拍数），
  与 R2 直接冲突（§2.4）。本通道要判的是「块核在 RTL CGRA 上算得对不对」，用 20 来个字就够，且必须**bit-exact**。
* `check_wlbench.py` **不改**（它绑 309 字/`--against` host 参考，仍服务 `run-wlbench*`）；本通道用 N3 独立判定器。

### 5.2 bench 源结构与函数签名（N1）

```c
/* ---- 内核入口：SoC 侧解析到 host_stubs.c 的强桩；host 侧解析到真实 C 内核 ---- */
uint32_t crc24_step(uint32_t crc, uint32_t word);      /* C-BLK@1 叶核，98 行微码 */
uint32_t crc24_tail(uint32_t crc);
uint32_t crc24b_step(uint32_t crc, uint32_t word);     /* 523 行微码 */
uint32_t crc24b_tail(uint32_t crc);
#ifdef WLKB_FFT8
void wl_fft8_blk(double *re, double *im);              /* M2：8 点块核（16 double） */
#endif

#ifdef WLKB_HAS_STUBS
extern uint32_t cgracc_stub_err, cgracc_stub_sat;      /* emit 产物导出，非 static */
#endif

/* ---- 纯计算入口：host 与 SoC 唯一共享的“同一份代码” ---- */
/* out: NWORDS 个 uint32（调用方给 0x81E00000 或 host 栈数组）
 * 返回 0 = 成功；非 0 = 内部自检失败（写进 PAYLOAD 便于定位） */
int wlkb_run(uint32_t *out);
```

编译期开关（全部进 `WLKB_FLAGS_STAMP`，见 §6.2）：

| 宏 | 默认 | 含义 |
|---|---|---|
| `WLKB_SEL` | `0x3` | 位 0=CRC24A、位 1=CRC24B、位 2=FFT8（M2） |
| `WLKB_A_N` | `256` | CRC24A 处理字数（1 KB，接近一个 CB 的 776 信息位口径） |
| `WLKB_B_N` | `64` | CRC24B 处理字数（24B 步长 = 523 行微码，故意取小） |
| `WLKB_FFT_BLK` | `64` | M2：FFT8 块数 |
| `WLKB_HOST` | — | 编译 host 参考（文本输出） |
| `WLKB_HAS_STUBS` | — | 编译 SoC/VP 侧（读 `cgracc_stub_*`） |

**激励**：`wlkb_prbs()`（xorshift32，种子常量）在**两侧同源生成**，不落 `.bin`、不做 `--load`。
> 取舍说明：lead 建议「stimulus 由 host 预生成并 `--load`」。我选**同源 PRBS**，理由：①彻底消除 bin/golden 漂移（同一份 C 在两侧算同一列数）；
> ②tb 命令只留一个 `--load`（镜像），排障更快；③`--load` 通路已被 40+ 个 bench 覆盖，本通道不必重复测它。
> 若后续需要**真实波形/大块激励**，再加 `--load stimulus.bin@0x80400000` + `WLKB_STIM_LOADED`（接口已预留，见 §10 Q1）。

**CRC 语义**：`wlkb_crc24a()` 逐字调 `crc24_step`、末尾 `crc24_tail`，比特打包顺序与 `wl_phy.c:458 ph_crc24` **逐行对齐**
（12 行：`w |= (bits[i+k]&1) << k`，字尾补零）。**这是本通道唯一的“复制”**，故在源码里注明来源行号，并由 golden 反向钉死。

### 5.3 内存布局（SoC 镜像）

沿用 `link_wlbench.ld`（32 MB RAM，`0x80000000` 起）：

| 区间 | 内容 | 目标体积 |
|---|---|---|
| `0x80000000+` | `.text/.rodata/.data`：bench + `wl_crc` 变体核 + `host_stubs` + **微码常量数组**（`crc24_step` 98 行×16×8B≈12.5 KB，`crc24b_step` 523×16×8B≈67 KB） | ~120 KB |
| `.bss` | bench 的 PRBS 状态 + 输出缓冲（**不链 `wl_state`/`wl_phy_ctx`**） | **<4 KB** |
| `0x81E00000` | 结果区（194 字） | 776 B |
| `0x82000000` | 栈顶（向下） | — |

* **`WL_BSS_CLEAR` 保持默认 1**（不清零是仿真专用作弊，`run-wlbench-smoke` 才用）。本通道 `.bss` <4 KB ⇒ 清零 ≈ 64 拍，**没有理由作弊**。
* `.rodata` 里的微码常量由 DMA 从 RAM 读（`imem_load_words` 的 `DMA_SRC` 是 CPU 地址）⇒ 必须走真实 RAM 路径，符合上板语义。

### 5.4 dump 对齐与 tb 参数

```
Vgpcp_soc --load build/sw_cgra/wl_cgra_kbm.bin@0x80000000 \
          --results 0x81E00000 --nwords 97 \
          --max-cycles 2000000 \
          --dump sim/soc/build/wl_cgra_kb_dump.txt
```
* `--nwords 97` = 194/2（tb 按 64-bit 读，`tb_soc.cpp:728-734`；`checklib.words32()` 摊平）。
* `--max-cycles 2000000`（默认 2×10⁸ 太大，出错时会挂很久）；预期用量 ≈1.2×10⁵（§5.5），留 16× 余量。
* 排障开关（不改代码）：`--pc-hist <N>`（lead 已用它拆出 83% 清零账，落 `*.pchist`）。

### 5.5 周期账（预算依据，来自实际微码形状）

每个内核的桩调用序列（`host_stubs.c` 现役形状，已 RTL 验证）：
`load_segment`（IMEM 行×16 个 64-bit 槽，8B/beat）→ `run_row`（行数拍）→ （有输出时）`download`；
`cgracc_imem_owner` 未变时**不重装**（同行号连续调用）。

| 内核 | 行数 | 首次调用 | 后续每次 |
|---|---:|---:|---:|
| `crc24_step` | 98 | 98×16=1568 槽 DMA + 98 拍 run | 98 拍 + MMIO |
| `crc24_tail` | 66 | 1056 + 66 | 66 |
| `crc24b_step` | 523 | 8368 + 523 | 523 |
| `crc24b_tail` | 345 | 5520 + 345 | 345 |

M1（`A_N=256, B_N=64`，`step*N + tail`，同核连续调用不重装）：
`1568+256×98+1056+66` + `8368+64×523+5520+345` ≈ **7.6×10⁴ + 6.2×10⁴ ≈ 1.4×10⁵ 拍**
⇒ 按 5×10⁴ 拍/秒 ≈ **2.8 s 仿真**；加模型构建/加载/落盘 ≈ **1 min 内**。

> **重要**：`crc24b_step`(523 行) 是「每次调用 523 拍」的大核，务必让 `B_N` 保持小（≤64），否则线性放大。
> M2 的 FFT8：31~40 行/块（待 emit 实测）+ 上传 32 字 ⇒ 每块 ≈0.4k 拍，64 块 ≈ 2.6×10⁴ 拍。

### 5.6 host 参考与 golden 从哪里来

**唯一真值链**（不引入第二套机制）：

```
变体真实 C 内核 (wlbench_cgra/core/wl_crc.c, host gcc)
        │  ← 同一份 bench 源 (wl_cgra_kbm.c, -DWLKB_HOST)
        ▼
bench/golden/wl_cgra_kb.txt        ← 逐字语义权威（整数，bit-exact）
        │ 比
        ▼
SoC dump（弱化核 + cgracc 桩 + RTL CGRA）
```
* golden **不入 309 字体系**，也不由 Python 重新实现算法（避免"实现第二份数学"这种漂移源）。
* golden 文件首行注释写清：`# WLKB@1 golden: cmd=... bench_sha256=... wl_crc_sha256=... cgracc_emit=<dir>`，**改动即失效可查**。
* R3（编译产物由 VP 对账）：本通道**沿用既有覆盖**——`bash wlbench_cgra/tools/run_vp_cgra.sh --smoke` 已经用**同一 emit 口径、同一批内核**在 VP 上做过 `mixed_check`；M2 可选把同一 `wlkb_run()` 链到 VP（复用 `vp/src/gpcp_vp.cpp` 的 `cgracc_target_*`）做「同源三方」（host / VP / RTL）对账（§10 Q4）。

### 5.7 `check_wl_cgra_kb.py` 判据（伪代码）

```python
def main(dump, golden, max_cycles=1_000_000):
    st = parse_dump(dump); w = words32(st)              # checklib 复用
    # 1) 硬门：跑完、没超时、没异常
    require(st["exit_code"] == 0x600D, "exit code")
    require(st["timeout"] == 0, "timeout")
    require(len(w) >= S.NWORDS, "dump 太短")
    # 2) 契约自描述
    require(w[S.MAGIC] == 0x574C4B31); require(w[S.SCHEMA] == 1)
    require(w[S.NWORDS] == S.NWORDS);   require(w[S.EPI] == 0x600D)
    # 3) 桩没报错、整数核没饱和
    require(w[S.STUB_ERR] == 0, "cgracc_stub_err != 0（搬运/装载/启动失败）")
    require(w[S.STUB_SAT] == 0, "cgracc_stub_sat != 0（量化饱和；整数核不该出现）")
    # 4) 逐字对账（header + payload 共 128 字；perf 段不比，硬件相关）
    g = load_golden(golden)
    diff = [(i, w[i], g[i]) for i in range(S.PAYLOAD_END) if w[i] != g[i]]
    require(not diff, "与 golden 不一致：%s" % diff[:8])
    # 5) 反向证据：真的跑过阵列（避免“全 0 也算过”）
    require(w[S.PERF + PERF_ARRAY_BUSY] > 0, "阵列没忙过")
    require(w[S.PERF + PERF_INST_ISSUED] > 0, "阵列没发过指令")
    # 6) 预算（防止悄悄退化成长仿真）
    require(st["cycles"] <= max_cycles, "cycles %d > %d" % (st["cycles"], max_cycles))
    # 7) 报告（非判定项）：cycles / CPI / array_busy / dma_beats / runs
    print_report(w, st)
```

契约字段下标（`S.*`）来自 N4 `wlkb_spec.py`；该文件在 import 时**正则解析 N1 的 enum**，两侧不一致直接 `exit 2`（防漂移）。

### 5.8 类图（结构视图）

```mermaid
classDiagram
    class WlCgraKbBench {
        +uint32_t out[194]
        +int wlkb_run(uint32_t *out)
        +uint32_t wlkb_prbs(uint32_t *s)
        +uint32_t wlkb_crc24a(const uint8_t *bits, int n)
        +uint32_t wlkb_crc24b(const uint8_t *bits, int n)
        -wlkb_emit_result(uint32_t *out)
    }
    class KernelDriverCrc {
        +crc24_step(uint32_t crc, uint32_t word) uint32_t
        +crc24_tail(uint32_t crc) uint32_t
        +crc24b_step(uint32_t crc, uint32_t word) uint32_t
        +crc24b_tail(uint32_t crc) uint32_t
    }
    class CgraccStub {
        +uint32_t cgracc_stub_err
        +uint32_t cgracc_stub_sat
        -int cgracc_spad_owner
        -int cgracc_imem_owner
        +cgracc_spad_invalidate()
    }
    class CgraccTargetHal {
        <<interface>>
        +upload(uintptr_t base, uint32_t spad_word, const uint32_t *src, uint32_t words) int
        +load_segment(uintptr_t base, const uint64_t *seg, uint32_t words, uint32_t off) int
        +run_row(uintptr_t base, uint32_t row, uint32_t cycles) int
        +download(uintptr_t base, uint32_t spad_word, uint32_t *dst, uint32_t words) int
    }
    class RtlHal {
        +rt_dma_run(...)
        +rt_array_run(...)
        +rt_wait_array(...)
        +rt_dcache_flush()
    }
    class ResultArea {
        +uint32_t MAGIC
        +uint32_t SCHEMA
        +uint32_t SEL
        +uint32_t A_N
        +uint32_t A_CRC
        +uint32_t B_N
        +uint32_t B_CRC
        +uint32_t STUB_ERR
        +uint32_t PERF[64]
        +uint32_t MINSTRET[2]
    }
    class GoldenCheck {
        +parse_dump(path) dict
        +words32(st) list
        +check(dump, golden, max_cycles) int
        +report(w, st)
    }
    class EmitPipeline {
        +compile_c(src_dir, arch, emit_dir)
        +partition_mk: CGRACC_WEAK
        +check_stub_contract(emit_dir) int
    }

    WlCgraKbBench --> KernelDriverCrc : 调用（host: 真实 C / SoC: 桩）
    KernelDriverCrc <|-- CgraccStub : SoC 侧同名强符号接管
    CgraccStub --> CgraccTargetHal : 只用 4 个同步 HAL
    CgraccTargetHal <|-- RtlHal : GPCP_RTL runtime 实现
    WlCgraKbBench --> ResultArea : 填 194 字
    ResultArea --> GoldenCheck : dump 后逐字比
    EmitPipeline --> CgraccStub : 生成 stubs + partition.mk
```

### 5.9 时序图（运行视图）

```mermaid
sequenceDiagram
    autonumber
    participant TB as Vgpcp_soc (tb_soc.cpp)
    participant CPU as CVA6 main()
    participant KB as wlkb_run()
    participant K as crc24_step() [stub]
    participant HAL as cgracc_target_*
    participant ARR as CGRA 阵列
    participant PY as check_wl_cgra_kb.py

    Note over TB,ARR: 构建期（不在仿真里）：compile-c --emit-host/--emit-build → host_stubs.c/kernels.h/partition.mk
    TB->>CPU: --load wl_cgra_kbm.bin@0x80000000
    CPU->>CPU: start.S 清 .bss(<4KB)
    CPU->>KB: wlkb_run((uint32_t*)0x81E00000)
    KB->>KB: wlkb_prbs() 生成激励（与 host 同源）
    loop i in 0..A_N-1
        KB->>K: crc24_step(crc, word_i)
        Note over K,HAL: load_segment 仅首次或换核时发生（imem_owner 未变则跳过）
        HAL->>ARR: DMA → IMEM rows
        K->>HAL: run_row(0, 98)
        HAL->>ARR: 启动，等 98 拍
        ARR-->>K: 结果寄存器
        K-->>KB: crc
    end
    KB->>K: crc24_tail(crc)
    K->>HAL: load_segment(tail) ; run_row ; read
    KB->>KB: 同法跑 crc24b_step/B_N 次 + crc24b_tail
    KB->>KB: 填 header/payload → 0x81E00000
    KB->>ARR: 读 64 个 perf 计数器 → PERF[0..63]
    KB->>CPU: rdinstret → MINSTRET
    CPU->>TB: fence iorw ; EXIT_ADDR = 0x600D
    TB->>TB: --results 0x81E00000 --nwords 97 → dump.txt
    PY->>PY: parse_dump + words32
    PY->>PY: 结构门 + stub_err==0 + 逐字 vs golden + 阵列忙过 + cycles≤预算
    PY-->>TB: PASS/FAIL(exit code)
```

---

## 6. 构建接线

### 6.1 变量与目标（`GPCP_RTL/sw/soc/Makefile`，全新增，不改既有规则）

```make
# ---- wlbench_cgra 块核 → CGRA 通道（WLKB@1）----
WB_CGRA        ?= ../../../wlbench_cgra
WC_CORE_DIR    := $(WB_CGRA)/core
CGRACC_WB_KB   ?= ../../../cgracc/build/wb_cgra_soc
CGRACC_WEAK_KB ?= $(shell sed -n 's/^CGRACC_WEAK := //p' $(CGRACC_WB_KB)/partition.mk 2>/dev/null)
# M1 内核子集：只 CRC（M2: += $(WC_CORE_DIR)/wl_fft_blk.c）
WLKB_CORE_SRCS := $(WC_CORE_DIR)/wl_crc.c
# 编译期口径（全部进 stamp）
WLKB_SEL  ?= 3
WLKB_A_N  ?= 256
WLKB_B_N  ?= 64
```

目标：

| 目标 | 作用 |
|---|---|
| `cgra-stubs-kb` | 生成/刷新 `$(CGRACC_WB_KB)`（`host_stubs.c`/`kernels.h`/`cgracc_target.h`/`manifest.json`/`partition.mk`） |
| `wl_cgra_kbm` | SoC 镜像 `$(BUILD)/wl_cgra_kbm.bin` |
| `wl_cgra_kbm_host` | host 参考可执行（`HOSTCC`，链真实 C 内核） |
| `wl_cgra_kb_golden` | 用 host 参考重算 `bench/golden/wl_cgra_kb.txt` |
| `wl_cgra_kb_sym` | `nm` 断言：`crc24_step` 等在 `.host.o` 里是弱符号、在 `host_stubs.o` 里是强符号 |

关键规则骨架（与既有 `wlbench_bm` 同构，便于审阅）：

```make
$(BUILD)/wlkcore/%.o: $(WC_CORE_DIR)/%.c $(WC_HDR) $(WLKB_FLAGS_STAMP) | $(BUILD)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WB_CGRA)/include -I$(WC_CORE_DIR) \
	    -DWL_CGRA_LEAF=1 -fno-inline -c $< -o $@

$(BUILD)/wlkcore/%.host.o: $(BUILD)/wlkcore/%.o $(CGRACC_WB_KB)/partition.mk
	cp $< $@
	@test -n "$(CGRACC_WEAK_KB)" || { echo "缺少 $(CGRACC_WB_KB)/partition.mk 的 CGRACC_WEAK" >&2; exit 1; }
	@for s in $(CGRACC_WEAK_KB); do \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=$$s $@ || exit 1; \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=$$s $@ || exit 1; \
	done

$(BUILD)/wl_cgra_kbm.elf: $(BUILD)/wl_cgra_kbm.o $(BUILD)/wlkcore/wl_crc.host.o \
                          $(BUILD)/wl_cgra_stubs.o $(BUILD)/cgracc_target.o \
                          start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S $^ -o $@    # 注意：剔除依赖里的 ld/start.S 重复见实现
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_cgra_kbm.dis
```

### 6.2 依赖与 stamp（避免旧产物静默复用）

三个**独立** stamp，缺一即重建（照 `WL_FLAGS_STAMP`/`VFLAGS_STAMP` 的 `FORCE` + `cmp` 手法）：

| stamp | 签名内容 | 防的是什么 |
|---|---|---|
| `$(BUILD)/.wlkb_flags` | `WLKB_SEL/A_N/B_N/FFT_BLK + WB_CGRA + CGRACC_WB_KB + CC + CFLAGS` | 换口径不重编（`WL_PROFILE` 曾踩过） |
| `$(CGRACC_WB_KB)/.emit_stamp` | **完整 emit 命令行** + `WC_CORE_SRCS` 的 `sha256` + `compiler/targets/gpcp_4x4/model.yaml` 的 `sha256` + cgracc 版本(`git rev-parse --short`) | ①变体源变了没重 emit（`wl_crc.c` 变体版已与主版不同！）；②`wl_phy_cfg` 新增 `ldpc_iter` 这类字段改动后桩必须重 emit；③把 `wb_mixed` 与 `wb_cgra_soc` 混用 |
| `$(BIN)`(sim/soc) | 既有 `VFLAGS_STAMP`（不动） | Verilator 选项漂移 |

emit 目标（放在 `sw/soc/Makefile`，因为它是「镜像构建输入」）：

```make
WLKB_EMIT_CMD := compile-c --auto --src $(WC_CORE_DIR) -I $(WB_CGRA)/include \
                 --arch gpcp_4x4 --target-path ../../compiler/targets \
                 --max-prog-words 16384 \
                 --emit-host $(CGRACC_WB_KB) --emit-build $(CGRACC_WB_KB)

cgra-stubs-kb: $(CGRACC_WB_KB)/.emit_stamp
$(CGRACC_WB_KB)/.emit_stamp: $(WLKB_CORE_SRCS) ../../compiler/targets/gpcp_4x4/model.yaml FORCE
	@mkdir -p $(CGRACC_WB_KB)
	@sig="$(WLKB_EMIT_CMD) | sha=$$(sha256sum $(WLKB_CORE_SRCS) ../../compiler/targets/gpcp_4x4/model.yaml | sha256sum | cut -d' ' -f1) | cgracc=$$(git -C ../../../cgracc rev-parse --short HEAD 2>/dev/null || echo unknown)"
	@printf '%s\n' "$$sig" > $@.new
	@if cmp -s $@.new $@; then rm -f $@.new; else \
	  ( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc $(WLKB_EMIT_CMD) ) || { rm -f $@.new; exit 1; }; \
	  mv $@.new $@; fi
```

> **为什么不复用 `vp/tools/gen_mixed.sh`**：它会**强制** `CGRACC_IMEM_PARTITION=1`（bank1 静态分区）并构建 VP 二进制，
> 而 `check_stub_contract.py` 默认把「bank1」判为真机未验证。本通道要的是**与现役 `wb_mixed` 完全同形状**的 emit（无分区、无 dma2d、无 async），
> 因此直接调 `compile-c`；M2 若需要 `--exclude`/`extra_args`，则改用 `gen_mixed_merge.py` + N7 的 C-SELECT（仍是同一生成器，不新增机制）。

### 6.3 `sim/soc/Makefile` 目标

```make
WLKB_BUILD   := $(ROOT)/build/sw_cgra
WLKB_SMOKE_BUILD := $(ROOT)/build/sw_cgra_smoke

.PHONY: run-wlbench-cgra run-wlbench-cgra-smoke
run-wlbench-cgra: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc BUILD=../../build/sw_cgra \
	    cgra-stubs-kb wl_cgra_kbm
	python3 $(ROOT)/../cgracc/tools/check_stub_contract.py $(ROOT)/../cgracc/build/wb_cgra_soc
	env -u LD_LIBRARY_PATH $(BIN) \
	    --load $(WLKB_BUILD)/wl_cgra_kbm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 97 --max-cycles 2000000 \
	    --dump $(ROOT)/$(OBJ)/wl_cgra_kb_dump.txt
	python3 $(ROOT)/tools/checks/check_wl_cgra_kb.py \
	    $(ROOT)/$(OBJ)/wl_cgra_kb_dump.txt \
	    --golden $(ROOT)/sw/soc/bench/golden/wl_cgra_kb.txt --max-cycles 1000000

# 最快档：只 CRC24A、A_N 很小；用来在改动构建脚本后 30 秒内确认通道没断
run-wlbench-cgra-smoke: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc BUILD=../../build/sw_cgra_smoke \
	    cgra-stubs-kb wl_cgra_kbm WLKB_SEL=1 WLKB_A_N=32
	... --dump $(ROOT)/$(OBJ)/wl_cgra_kb_smoke_dump.txt
	python3 .../check_wl_cgra_kb.py ... --golden .../wl_cgra_kb_smoke.txt --max-cycles 200000
```

* `check_stub_contract.py` 放在**编译之后、仿真之前**（毫秒级）：调用序列不合 RTL 形状就直接失败，不浪费一次 Verilator 运行
  （这正是 2026-11-26 那次「90M 拍仍未结束」教训制度化后的位置）。
* 独立 `BUILD` 目录（`build/sw_cgra`），与 `build/sw`（`wlbench_bm`）/`build/sw_heavy`/`build/sw_prof*` 互不覆盖。

---

## 7. 任务分解（M1 = 最小可跑，M2 = 口径对齐；共 5 个任务）

| ID | 任务 | 源文件 | 依赖 | 档 | 验收点 |
|---|---|---|---|---|---|
| **T01** | **通道骨架：单源双编 bench + 结果区 + golden 生成** | N1 `wl_cgra_kbm.c`、N4 `wlkb_spec.py`、`sw/soc/Makefile`（`wl_cgra_kbm_host`/`wl_cgra_kb_golden`/`WLKB_FLAGS_STAMP`） | — | M1 (P0) | `make -C sw/soc wl_cgra_kb_golden` 产出 194 字 golden；`./wl_cgra_kbm_host` 两次运行**逐字一致**（确定性）；golden 首行含命令与 sha |
| **T02** | **cgracc 变体 emit + 弱符号 SoC 镜像** | `sw/soc/Makefile`（`cgra-stubs-kb`/`.emit_stamp`/`wlkcore/%.o`/`.host.o`/`wl_cgra_stubs.o`/`wl_cgra_kbm.elf|bin`/`wl_cgra_kb_sym`）、`cgracc/build/wb_cgra_soc/*`（产物） | T01 | M1 (P0) | `make cgra-stubs-kb` 生成 5 个核；`check_stub_contract.py` PASS；`nm` 断言弱/强符号配对；`readelf -S` 显示 `.bss<4KB`、`.rodata` 含微码 |
| **T03** | **SoC 门禁 + 判定器（M1 完成）** | N3 `check_wl_cgra_kb.py`、`sim/soc/Makefile`（`run-wlbench-cgra`/`-smoke`）、`sw/soc/README.md` | T02 | M1 (P0) | `make -C sim/soc run-wlbench-cgra` **PASS**，cycles ≤1.0×10⁶、墙钟 ≤5 min；**故意改 golden 一位 → FAIL**（变异自检）；`run-wlbench-smoke` 仍 PASS（未回归） |
| **T04** | **M2-a：FFT8 块核（浮点定标，容差口径）** | N1（`WLKB_FFT8`/`WLKB_FFT_BLK` 段）、N7（若需 exclude）、`sw/soc/Makefile`（`WLKB_CORE_SRCS += wl_fft_blk.c`）、N3（容差分支）、golden 重算 | T03 | M2 (P1) | 64 块 FFT8 vs host double 参考 **rel ≤2e-3**（逐字比对 + 容差双档报告）；`cgracc_stub_sat` 报告入档；cycles 增量 <1.0×10⁵ |
| **T05** | **M2-b：VP 同源三方对账 + 周期/利用率入档（R3 闭环）** | 新增 `vp/tests/wlkb/`（同一 `wlkb_run()` 链 VP cgracc HAL）、`tools/checks/report_wlkb.py`（cycles/CPI/array_busy 表）、`docs` 结果节 | T03（T04 可选） | M2 (P1) | host / VP / RTL 三方 194 字逐字（FFT 段容差）一致；产出 `cycles/CPI/array_busy/dma_beats` 三行表写进文档 |

依赖图：

```mermaid
graph LR
  T01[T01 骨架: bench 单源双编 + golden] --> T02[T02 emit + 弱符号 SoC 镜像]
  T02 --> T03[T03 SoC 门禁 + 判定器 (M1 完成)]
  T03 --> T04[T04 FFT8 块核 + 容差口径]
  T03 --> T05[T05 VP 三方对账 + 周期入档]
  T04 -.-> T05
```

> 说明：按仓库「≤5 任务 / 每任务 ≥3 文件 / 配置与入口同任务」的规则合并后上限正好用满。
> **M1 只占 T01–T03**（3 个任务，可独立交付）；T04/T05 是口径与覆盖度增强，可裁剪。

---

## 8. 验收与回退

### 8.1 判定命令

```bash
# M1 主门（约 1.5 min）
make -C GPCP_RTL/sim/soc run-wlbench-cgra
# M1 快速档（约 40 s；只 CRC24A / 32 字）
make -C GPCP_RTL/sim/soc run-wlbench-cgra-smoke
# golden 重算（仅在算法/口径变更后）
make -C GPCP_RTL/sw/soc BUILD=../../build/sw_cgra wl_cgra_kb_golden
```

### 8.2 期望量级（判定阈值写成常量，退化即 FAIL）

| 指标 | M1 期望 | 阈值 |
|---|---|---|
| Verilator cycles | ≈1.2~1.4×10⁵ | **≤1.0×10⁶**（8× 余量） |
| 墙钟 | ≈1~1.5 min（含模型 35 s） | **≤5 min**（超时即视为退化） |
| `stub_err` | 0 | **必须 0** |
| `stub_sat` | 0 | **必须 0** |
| golden 逐字 | 194 字中 header+payload 128 字全同 | **必须全同** |
| `array_busy` | >0（净算 ≈3.1×10⁴ 拍：256×98+64×523+tail） | **必须 >0** |

### 8.3 门禁注册（qa 阶段，M3f）

`run-wlbench*` 现在**不在** `verify.sh` 任何 tier（`verify.sh:91-95` 已确认）。本通道周期可控（≤1.5 min），建议：

```bash
SOC_CGRA="run-wlbench-cgra"          # 新增 opt-in tier
# slow|smart 时：SOC_SET+=($SOC_CGRA)；其余 tier 保持不含（默认 full 仍是 67 门 ≈10-12 min）
# changed 模式：把 sw/soc/bench/wl_cgra_kbm.c / sw/soc/Makefile 指纹映射到该门
```

### 8.4 失败时的回退

| 层 | 回退动作 | 影响 |
|---|---|---|
| 新增代码 | 纯新增，**零侵入**：删 `run-wlbench-cgra*` 目标即完全退出 | 既有 `run-wlbench`/`-lite`/`-smoke`/`-perf`/`-heavy` **一行不改**，不受影响 |
| 产物 | `rm -rf cgracc/build/wb_cgra_soc GPCP_RTL/build/sw_cgra*` | 不碰 `wb_mixed`（主链门禁仍用它） |
| 口径 | 若判定过严（例如后期允许容差）：只改 N3 的比对分支，**不动 bench 与构建** | golden 不用重算 |
| 极端 | 本通道整体下线，只保留「kernel-only 通道可行性结论」进文档 | R2 抽样仍可由 `run-smoke-ops`/`run-cgracc-dot` 覆盖（但缺 wlbench 真实核） |

---

## 9. 风险与缓解（按严重度排序）

| # | 风险 | 证据/机理 | 缓解 |
|---|---|---|---|
| **R1** | **cgracc 产物过期 → 静默跑旧微码** | 变体 `core/wl_crc.c` 已与主版不同（`crc24_parity_fold` 改 `static inline`）；`wl_phy_cfg` 新增 `ldpc_iter` 后桩必须重 emit；历史上「结果一字不变先查构建」 | `.emit_stamp` = 完整命令 + 源 sha256 + `model.yaml` sha256 + cgracc commit；`nm` 双符号断言；`manifest.json` 内核数断言（M1 必须含 5 个 CRC 核） |
| **R2** | **LDPC compact 在 RTL 上根本跑不了**（若有人把它塞进本通道） | RTL **无** `upload_2d/download_2d/set_view/*_async`；spad 只有 2048 字（VP 是双视图 4096）；VP 的 47 核桩里有 84×`upload_2d`、210×`set_view`、42×`run_row_page_bank_async` | **明确排除本通道**；若要做，另立项目：先给 `GPCP_RTL/.../cgracc_target.c` 补 2D/视图/异步 HAL（`rt_dma_run` 已有 `stride/row` 参数，可行）+ 同步非 2D 的 C-SELECT + `check_stub_contract --allow-bank1` 的实测放开；预算 ≥3~5 人日 |
| **R3** | **契约漂移**（194 字下标在 C/Python 两处） | 两处手写下标必漂 | N4 `wlkb_spec.py` **正则解析** N1 的 enum 并在 import 期对齐；golden 首行记 sha；判定器对 `MAGIC/SCHEMA/NWORDS` 三查 |
| **R4** | **`.bss`/`.rodata` 体积**：链多了会把 lead 实测的「清零 83%」搬回来 | `wl_state`≈3.8 MB/份、`wl_phy_ctx`≈3 MB；一旦链 `wl_phy.o`/`wl_bench.o`，start.S 清零立刻变成 1.5~6M 拍 | 只链 `wl_crc.o` 一个核文件（`WLKB_CORE_SRCS` 白名单）；`readelf -S` 断言 `.bss<4KB`；`WL_BSS_CLEAR` 保持 1（不靠仿真作弊） |
| **R5** | **`-fno-inline`/IPA 破坏叶核传参** | 已知坑：块核在 `WL_CGRA_LEAF=1` 下被 GCC IPA 破坏 → 叶核 `noipa`（`wl_cgra_blk.h` 已加）+ 整包 `-fno-inline`（`sw/soc/Makefile:251-260` 记录：放开内联后 smoke 306/309） | 交叉编译沿用 `-fno-inline` 整包；判定含 `stub_err` 与逐字双保险；不允许「少几个字也算过」 |
| **R6** | **`crc24b_step` 523 行**：`B_N` 取大就线性放大 | 每调用 523 拍 + 8368 槽 IMEM 装载 | `WLKB_B_N` 默认 64 且写进 stamp；`check` 侧 `--max-cycles` 兜底 |
| **R7** | 变体 `core/` 正被用户改动（`ldpc_iter` 未提交） | 编译期读到半成品会失真 | 只编译白名单文件（不整目录）；`sha256` 进 stamp（内容一变就重 emit，结果可追） |
| **R8** | 与主链 emit 目录互相污染 | 同一 cgracc 仓库、同名产物 | 独立 `wb_cgra_soc` 目录 + `RTL/` `build/sw_cgra*` 独立 BUILD；**绝不改写 `wb_mixed`** |

---

## 10. 未决问题（需 lead/用户拍板）

| # | 问题 | 选项 | 我的建议 |
|---|---|---|---|
| **Q1** | 激励来源：同源 PRBS（代码内生成）vs host 预生成 `--load` | (a) 同源 PRBS；(b) `--load stimulus.bin@0x80400000`；(c) 两者都要（PRBS 默认 + `WLKB_STIM_LOADED` 开关） | **(a)**：零漂移、命令最短；(c) 作为 M2 扩展点已预留宏 |
| **Q2** | 判定口径：新增 194 字小契约 vs 复用 309 字 | (a) 新契约 WLKB@1（本设计）；(b) 309 字（=跑整链，周期不可控、违反 R2） | **(a)**；`check_wlbench.py` 保持服务既有 `run-wlbench*`，不混用 |
| **Q3** | LDPC 是否纳入本通道（M2 还是单独立项） | (a) 本通道 M3 立项（需补 RTL 2D/视图/异步 HAL，3~5 人日）；(b) 另立"LDPC-on-RTL"项目；(c) 不做（RTL 上 LDPC 由既有 `pdsch_bg2_bm`（`cgra/tools` 微码）覆盖） | **(c) 先说清既有覆盖**，若用户要"cgracc 桩路径的 LDPC 正确性"，选 (b) 单独立项（本通道只留接口） |
| **Q4** | 是否要求 VP 也跑同一 `wlkb_run()`（R3 严格闭环） | (a) M2-b（T05）；(b) 复用既有 `run_vp_cgra.sh --smoke` 的对账结论即可 | **(b) M1 先复用**，(a) 作为 T05 加分项 |
| **Q5** | 门禁归属 | (a) 新增 `SOC_CGRA` opt-in tier（slow/smart 才跑）；(b) 进 `SOCCORE_QUICK`；(c) 保持手动 | **(a)**：≤1.5 min 但会拖慢 quick 23%（20→21 门） |
| **Q6** | 是否也建 `run-wlbench-cgra-lite`（更大 `A_N/B_N`，如 4 KB）用于带宽压测 | 是（+2 min）/ 否 | **否**：性能结论只从 VP 出（R1），本通道不承压 |

---

## 附录 A：证据索引（本设计所引用的实测/代码位置）

| 事实 | 位置 |
|---|---|
| R2/R4 铁律原文 | `README.md:27-34` |
| 主链 smoke 拍数/清零占比 | lead 实测（本任务输入 §2） |
| 变体块核契约 C-BLK@1 | `wlbench_cgra/include/wl_cgra_blk.h:1-58` |
| 变体下沉目标清单（probe） | `wlbench_cgra/tools/probe_cgra.sh:56-59` |
| 变体 LDPC 默认下沉清单 + dma2d/inwords | `vp/tools/selected_sinkable.json` |
| VP 47 核桩的 HAL 形状（84×upload_2d 等） | `vp/build/cgra-gen/host_stubs.c`、`manifest.json` |
| RTL HAL 缺 2D/视图/异步 | `GPCP_RTL/compiler/targets/gpcp_4x4/runtime/cgracc_target.c`（仅 9 个导出函数） |
| RTL 硬件包络（IMEM 32768/2048 拍/SPAD 2048 字） | `GPCP_RTL/rtl/cgra/cgra_pkg.sv:18-19,172-187` |
| 桩「硬件契约」静态检查（禁 merged-run / bank1） | `cgracc/tools/check_stub_contract.py:1-33` |
| 弱符号替换范式 | `GPCP_RTL/sw/soc/Makefile:293-304` |
| `-fno-inline` 的实测理由（306/309） | `GPCP_RTL/sw/soc/Makefile:251-260` |
| `.bss` 清零代价与 `WL_NO_BSS_CLEAR` | `GPCP_RTL/sw/soc/start.S:28-36`、`sw/soc/Makefile:60-66` |
| 结果区/profile/heavy 基址与 link 断言 | `GPCP_RTL/sw/soc/link_wlbench.ld`、`bench/wlbench_bm.c:61-66` |
| `--nwords` 是 64-bit 字 | `GPCP_RTL/sim/soc/tb_soc.cpp:728-734`、`tools/checks/checklib.py:47-53` |
| 既有 `check_wlbench.py` 口径（309 字） | `GPCP_RTL/tools/checks/check_wlbench.py` |
| `run-wlbench*` 不在 verify tier | `GPCP_RTL/tools/verify.sh:91-95` |
| 逐符号下沉 run 数爆炸的实测教训 | `vp/docs/phy-cgra-status.md §5.9`（含 215/309 复盘） |

---

## 附录 B：方案 A 若真要做，具体缺口清单（本设计**不做**，仅留档给拍板）

方案 A = 把变体 smoke 主链整体放到 SoC 上（`sw/soc/bench/wlbench_cgra_bm.c`，`WLBENCH=../../../wlbench_cgra`，
`WL_CGRA_LEAF=1` 让 FFT/MMSE/demap 叶核走 cgracc 桩）。**它能给 309 字整链结果**，但要付这些代价：

| 缺口 | 具体工作 | 为什么难/不可控 |
|---|---|---|
| ① 变体 core 子集交叉编译 | `WB_CORE_SRCS` 换成变体的 17 个 `core/*.c`（含 `wl_phy.c`/`wl_bench.c`/`wl_fixed.c`/…），`-DWL_CGRA_LEAF=1`，`ld -r` 合并后按变体 `partition.mk` weaken | 变体 `core/` 正被用户改（`ldpc_iter`），跨编译窗口内源不稳定 |
| ② `.bss` 体积 | 变体 `wl_state` 仍 MB 级 ⇒ start.S 清 .bss 复现 lead 实测的「清零占 83%」；要么 `WL_BSS_CLEAR=0`（仿真专用作弊），要么在 SoC 侧加 8 字节批量清零（= 任务 #1 正在做的事） | 与「不靠仿真作弊」原则冲突 |
| ③ **run 数爆炸** | `WL_CGRA_LEAF` 下 `wl_mmse_run_blk`/`wl_demap_run_blk` 是**逐子载波/逐符号**调叶核 ⇒ 每符号一次阵列 run + DMA；同仓实测同类路径 VP 侧 >13 min 未完成（`phy-cgra-status.md §5.9`） | **周期不可估**，5 min 预算押在未知量上 |
| ④ 判定口径 | 必须用 `check.py`/`mixed_check.py` 的**float 容差**（2e-3）＋ `TOL_ABS` 的 ±2 mdB；且 Q 定点误差经 LDPC 译码放大曾造成 94/309 字错（同文档复盘） | 容差口径要重新与 VP 对齐，等于再走一遍 R3 |
| ⑤ 契约 | 复用 309 字 + `check_wlbench.py` 需参数化到变体 host（`--cpu` 指 `wlbench_cgra/build/wlbench_cgra_host`） | 可做，但 `check_wlbench.py` 会同时服务两套 host（需 `WLBENCH_CONTRACT` 指变体契约，已支持） |
| ⑥ 与 R2 冲突 | README R2 明令「SoC 只跑关键算子/关键路径，不全量」 | 需要用户显式豁免 R2 才能成立 |

**结论**：A 可以作为一个**独立可选项**（例如 `run-wlbench-cgra-full`）在 M3 之后评估，
但**不能**作为「SoC smoke」的默认形态——默认形态必须是 §2.2 的 kernel-only（R2 合规 + 周期可控）。
