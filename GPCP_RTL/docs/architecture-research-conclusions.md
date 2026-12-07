# GPCP 架构研究最终结论（本轮收口）

> 本文件是"从门外汉 AI benchmark 到真实化基准 + 架构研究"这一整轮的**最终结论与路线**，供后续接手者/评审使用。
> 细节见各专题文档（见末尾索引）。研究流程遵循根 `README.md`（R1 体系结构探索用 VP、R3 编译产物正确性由 VP 对账）。

## 0. 起点与目标
- 起点：一份 AI 生成、**有效性存疑**的 wlbench（功能对不上、构建跑不通、口径不清）。
- 目标（用户）：设计**商用通用通信处理器芯片（CVA6+CGRA 基站基带 SoC）**，用 benchmark **证明芯片性能（加速比+能效）**——即"真实化 benchmark → 用它研究架构 → 指导架构改进"。

## 1. Benchmark 侧：从"代理"到"贴近真实基站"（全部两仓 + 硬件对账）
| 板块 | 内容 | 状态 |
|---|---|---|
| 规范 | Spec-F（功能一致性）/Spec-P（性能测量） | ✅ |
| 契约治理 | `perf_work` 分域、去 232 硬编码（check_wlbench 从 contract 动态读） | ✅ |
| 构建打通 | `src→core`、`ld -r` 合并、内存 4M→32M、宏 `#ifdef→#if`、API 适配 | ✅ |
| 真实化 A | 流量(FULL/泊松/ON-OFF/MIX)、信道(TDL-A/B/C)、干扰(含 IRC) | ✅ 两仓 |
| 真实化 B | 多载波/CA、多小区(逐slot)、大规模MIMO(ULA+DFT码本) | ✅ 两仓 |
| 真实化 C | QoS 调度、RLC-ARQ+PDCP、前传 eCPRI（C4 真实 trace 待数据） | ✅ 两仓 |
| 结果字 v5 | per-class/carrier/cell/layer 细分 KPI（**309 字 / 7 段**） | ✅ 主+变体+硬件对账 |
| combo 工作点 | combo-s/m/l（全维度组合） | ✅ |
| 自改进 A–E | **13-preset 回归门禁 / result golden / v5 报告 / meta 自检 / 清注释** | ✅ 两仓 |

**质量**：每维默认零回归、`check/gate/meta` 全 PASS、确定性、契约单一来源（gen_contract）、物理方向正确。

## 2. 架构研究结论

### 2.1 R1 baseline（VP 上 CPU-only vs CPU+CGRA，口径已修真实）
| 档 (combo) | slots | 加速比 | CGRA 时间利用率 | CRC 对账 |
|---|---|---|---|---|
| combo-s | 10 | **1.046×** | 0.026% | PASS |
| combo-m | 10 | **1.032×** | 0.021% | PASS |
| combo-l | 5 | **1.032×** | 0.021% | PASS |

- **关键规律：加速比 ≈ 1 + 已下沉算子的 CPU 占比。** 当前**只下沉 CRC24A（占 CPU 3–4%）**，故 1.03–1.05×；维度放大后 CRC 占比被稀释、加速比略降。
- CGRA 利用率仅 0.02–0.03%（几乎闲着——只有 CRC 一点点活）。
- **重要修复**：VP 原记账"不随 offload 扣减、阵列周期额外累加"导致加速比恒 ≤1；已修为"扣减下沉内核 CPU self 指令 + 阵列周期"，口径现在真实。

### 2.2 R2 瓶颈 / 高价值下沉（含 unattributed 归属审计）
- **归属缺口 = 0**（Σ全函数 self == total 100%；R2 数值可信）。
- **LDPC 是压倒性第一热点**（原只列 layer_0..3 低估 2.8×）：
| 档 | 真实 LDPC 占比 | 理论加速比上界 1/(1−占比) |
|---|---|---|
| combo-s | **57.6%** | **2.36×** |
| combo-m | **64.1%** | **2.79×** |
| combo-l | **65.2%** | **2.87×** |
- 其余均 <8%：phy_drv 6–8%、chan_conv 6–7%、CRC 3–4.6%（已沉，上界=实测）、chan_est 3–4%、fft 3%、demap 1–2%、**MMSE 仅 0.04%（此配置几乎不耗，非热点）**；`q16_mul` 1.5%（跨算子共享底算，随叶核带入）。
- **无独立比 LDPC 更大的隐藏热点**。

### 2.3 LDPC 逐层叶核 probe（T44 → T47 收敛）
- **形状可下沉（已确认）**：`wl_ldpc_layer_*_cgra` 宏生成、Zc=80 定长、度数与层下标编译期固化、无动态内存/不定长循环。
- **T44**：3 个编译器前端阻塞（跨 TU 内联 / i64 区间 / 16 位乘法）。
- **T47 已消除上述 3 项**（仅改 `cgracc/frontend/llvm.py` 5 处，可回退；既有 fft/mmse/demap/crc probe 零回归）：`layer_22`(DEG=3) **已能完整 lower 成 DFG 并进入调度**。
- **但实测 DFG 规模超 T44 估算**：layer_22 lower 出 **12729 节点**、深度 42（T44 估 ≈7.7k，**偏低 1.65×**）→ ⌈12729/16⌉ ≈ **796 拍 > 512**，**最小的 DEG=3 层也不能单 run**。
- **新阻塞（非前端）**：① spad 1024 字寻址窗口装不下真实叶核输入（`post` 2640 / `msg` 9920 字）；② 段间传递区 112 字、路由中转区 64 字不足 → 切段失败。
- **结论：LDPC 整层下沉必须做架构改动**（逐层紧凑 ABI + spad 跨页/更大寻址 + 段间区容量/按分量切段），**不存在免架构改动的捷径**。
- **T48（架构改动评估，仅设计未改码）** 给出 MVP：**紧凑 gather ABI**（host 桩把本层 DEG×80 的 post 列/msg 边 gather 成稠密缓冲 + 编译器把 GEP 常量偏移重映射为槽下标）+ **按"独立迭代分量"切 2 段** + **两 IMEM bank 分段常驻**；layer_22 目标 **2 段各 ~400–480 拍、spad ≈650–780 字（<1024）**，无需 RTL 面积改动；退化方案=IMEM 8192→16384 词/bank 单段 796–900 拍。**预计加速比 2.33–2.84×（达上界 ~99%）**；只做 6 个 DEG=3 层仅 ~1.06×，不值得单点做；8×8 阵列不是前置。详见 `vp/build/ldpc-cgra-arch-change-design.md`。

## 3. 架构改进优先级（基于 R2/T44）
| 优先级 | 算子 | 占比 | 现可下沉性 | 改进方向 |
|---|---|---|---|---|
| **P0** | **LDPC（逐层叶核）** | 57–65% | 形状可、**前端已通（T47）**、容量/ABI 卡 | **逐层紧凑 ABI + spad 跨页/更大寻址 + 段间区容量**（架构改动） |
| **P1** | **FFT** | ~3% | 大 n 超容量 | **8×8 / 扩路由中转槽**让 4096 FFT 可沉 |
| P2 | chan_conv / chan_est | 6–7% / 3–4% | **T46：as-is 不可沉**（RNG/运行期下标/libm） | 需 outline+去RNG+定长（中改）；上界仅 1.07–1.14×、实测因逐点 run 更低 → **非低垂果实** |
| P3 | demap | 1–2% | LLR=0 未达标 | 修内核（动态大表/循环） |
| 已沉 | CRC24A | 3–4% | 达标 | —（实测 1.03–1.05×） |
| — | MMSE | 0.04% | 可沉 | 收益极小，低优先 |

> 一句话：**LDPC 是最大收益但需"编译器前端 + 容量"两项投入；FFT 需 8×8 扩容；这两项才是架构改进的主线，不是继续在 benchmark 上打补丁。**

## 4. 关键方法论（本轮沉淀）
- **加速比 ≈ 1 + 已下沉算子 CPU 占比**（R2 上界公式与 R1 实测 CRC 交叉验证一致）。
- **R1/R2 用 per-function self 指令** 做瓶颈归因（不依赖真实 GEM5/RTL）；软件行归属审计可把"未归属"精确拆解。
- **叶核 vs 整段**：整段搬运计账（uint32 指针截断/PROFILE/IPA 破坏传参等）是坑；定长叶核更可控（但受编译器前端/容量限制）。
- **VP 记账必须支持 offload 扣减**，否则测不出收益。

## 5. 遗留 / 待数据 / 既存问题
- **待数据**：C4 真实运营商 trace（阶段 C 唯一缺口）；3GPP 38.901 TDL 精确逐 tap 表（现为近似 PDP）。
- **主版 VP drift（T45 已修）**：根因是 `libwlbench_prog.a` 旧布局对象覆盖了 `wl_config`（`slot_ms`→−1）；已重打包 lib + 重标 default 表；`gpcp-vp default` 正常、`make check/gate`、`test_calib --fast` 全 PASS。（残留：`nr-full` 表项仍旧，需时重标。）
- combo 全量（100/50 slot）VP 跑有时间瓶颈（m≈44min/l≈54min），多 seed/参数扫描需并行/降采样。
- 数值口径：指令统计仅计"有 C 源行归属的 in-manifest 指令"（与 R1/R2 同口径，已用 CRC 上界=实测自洽）。

## 6. 文档索引
- 流程：`README.md`（R1–R5）、`GPCP_RTL/docs/master-roadmap.md`
- 真实化：`wlbench/docs/realism-stage-A.md`、`-B.md`、`-C.md`、`wlbench/docs/spec/result-extension-v5.md`、`wlbench/docs/representativeness-roadmap.md`
- 架构研究：`vp/build/cgra-baseline-combo-s.md`（+m/l）、`vp/build/cgra-bottleneck-r2.md`、`vp/build/r2/audit/`、`vp/build/ldpc-layer-probe.md`、`vp/build/cc-c/T47-summary.md`、`vp/build/ldpc-cgra-arch-change-design.md`（T48）
- 其他：`GPCP_RTL/docs/p3-cgra-feasibility.md`、`vp/docs/phy-cgra-status.md`、`GPCP_RTL/docs/rework-session-log.md`

## 7. 复现要点
- benchmark：`make -C wlbench check|gate|meta`；`--preset combo-s/m/l` 报告含 V5 段。
- 架构研究：`vp/tools/calibrate_cpu.sh`（profile + 小 slots）→ `gpcp-vp`(CPU) vs `gpcp-vp-cgra`(CRC offload) → `report_cgra_util.py` / `mixed_check.py`；R2 归因用 `vp/tools/audit_self.py` 与 `vp/tools/gcda2insn.py`（`--kernel-names`）。
- LDPC probe：`cgracc compile-c --function <layer> --src .../wl_ldpc_cgra.c --auto`，产物在 `vp/build/ldpc-probe/`。

## 8. 下一步（未启动）
> T46 已排除"低垂果实"捷径：chan_conv/chan_est as-is 不可沉、需中改且上界仅 1.07–1.14×（逐点 run 开销更大）；demap 收益微（上界 ~1.02×）。**T47 已证明连 DEG=3 的最小层也需 ≥2 段（796 拍 > 512），LDPC 整层下沉无免架构改动的路径。唯一真正高价值路线仍是 LDPC + 架构改动。**
1. **LDPC 下沉：T48 已定 MVP 方案，待拍板实施**（P0 主线，中量级，无 RTL 面积改动）：紧凑 gather ABI（host 桩把本层 DEG×80 的 post 列/msg 边 gather 成稠密缓冲 + 编译器把 GEP 常量偏移重映射为槽下标；改 `cgracc/cgracc/frontend/llvm.py` 地址映射(1059-1110)/GEP(1650-1710) 与 `cgracc/tools/hostgen.py` 的 `_spad_layout`(79-145)/桩体(512-666)/回写(718-790)）+ 按"独立迭代分量"切 2 段（`segments.py`/`route.py`）+ 两 IMEM bank 分段常驻（需同步放开 `check_stub_contract.py:196-198` 的"总行数≤512"或 IMEM 2×）。~~目标 layer_22 2 段各 400–480 拍、spad ≈700 字~~ → **T50 实测：1024 字窗口硬性不足**（数据 512 + 路由 225–243 + 段间 >276，三档预算均差 1 字；证据 `vp/build/ldpc-spad-window-probe.md`）。**下一步门禁是扩 spad 寻址**（`imm[9:0]`→`[10:0]`/`[11:0]`，RTL ~150–300 行、风险中-高，见 T48 §1），与 FFT 大 n 共用同一改动。**T51 已把窗口扩到 4096**（`model.yaml` banks 64→256、`segments.py` limit=4096），既有内核零回归（fft8 62 拍/7 段、crc24_step 242 拍）；**但 layer_22 仍编不出**——瓶颈转为**编译器分段策略**：路由峰值随 cap 增长恒差 1、段间区与路由区共享同一窗口互挤（证据 `vp/build/ldpc-spad-window-probe.md` §4）。**RTL/VP 的 4096 实现暂缓**：先重做分段策略，否则改硬件是无效投入。**T52（C 方案 spill 到 RAM）已否证**：把每刀跨段值上限压到 80/40，spill 数总顶到给定容量（cap=80→恰 80、cap=40→恰 40），完整切点需 **139**；微码一次写完，这 139 个值**必须先占 139 个 spad 槽**，spill 到 RAM 只是"离开前的最后一站"，**不减少 spad 需求**（证据 `vp/build/ldpc-spad-window-probe.md` §6）。**最终结论：在当前架构（16 PE / 4096 spad / 无硬件循环）上，LDPC 整层下沉不可行**——要继续必须先做**硬件循环**（消除每次 run 32 拍启动 + 段间重载），使"多段小切"变便宜，再谈 spad 再扩容。加速比上界 **2.33–2.84×** 不变。验收：既有 crc24a/fft8/mmse/demap 微码零回归 + layer_22 段级 RTL 对账。**T49 已完成编译器侧支持**：`_imem_placement` 改为按段跨 bank（顺序单调）、逐段 load/run 生成、契约按段校验；跨 bank 产物端到端 PASS、默认模式零回归（证据 `vp/build/imem-bank1-feasibility.md`、`cgracc/build/wb_part5/`）。**RTL 侧 bank1 已冒烟 PASS**（`sim/cgra/tb_cgra.cpp` 新增 `--bank`；`sim/cgra/bank_smoke.py` 同一微码装 bank0/bank1 各跑一次，832 字 spad dump 逐字一致；`rot_test.py` 15 项回归全 OK）。仍未验证的只有「多段合并成一次 run」（历史事故组合，不使用）。`CGRACC_IMEM_PARTITION` 可用于 LDPC 产物（新产物仍需 `--allow-bank1` 显式开启）。
2. **CGRA 扩容**（8×8 阵列/更大 IMEM/多段 run）→ FFT 大 n 与 LDPC 高层可沉（与上一条同源，可合并评估）。
3. C4 真实 trace、TDL 精确表（待数据）。
4. ~~修主版 VP drift~~（**T45 已完成**）。
5. ~~补 cgracc 前端（跨TU内联/i64/范围/16位乘法）~~（**T47 已完成**，llvm.py 5 处最小改动、零回归）。