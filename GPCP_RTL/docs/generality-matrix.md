# 通用通信处理器 · 覆盖矩阵与可编程性盘点

> 目的：把 README §2.1 的“通用 = 参数×制式覆盖矩阵（每格有 RTL 用例）”和
> “可编程 = held-out kernel 编译成功率 + blockers”落成一张可执行的表。
> 只认 RTL 用例；VP/模型结果只作趋势，不作证据。

## 0. 证据等级

| 标记 | 含义 |
|---|---|
| ✅ | 有 RTL 整链/门禁用例（给出目标名） |
| 🟡 | 有 RTL 块核/单算子门禁，但未接入整链（给出目标名） |
| 🟠 | 只有 CPU 参考/VP 模型，没有 RTL 用例 |
| ❌ | 未实现或明确 blocker |

## 1. 制式 × 参数矩阵

### 1.1 NR LDPC

| 配置 | 参数 | 状态 | RTL 证据 | 缺口/下一步 |
|---|---|---|---|---|
| BG2 分层译码 | Zc=80，42 层，1 PRB | ✅ | `run-wlbench-ldpc-layers`（42/42 + 1/2/1 迭代 0 diff）、`run-wlbench-ldpc-perf`、`run-wlbench-cgra-tiled-smoke` | — |
| BG2 其它 Zc | Zc=20/64/… | ❌ | 无 | 先做 Zc 形状变体（内核固件按 Zc 生成） |
| BG1 分层译码 | 46 层，Kb=22，maxd=20 | ❌ | 仅表：`GPCP_RTL/sw/include/ldpc_bg1.h`、`wlbench_cgra/testbench/type_exp/exp2_ldpc.c` | 需 deg19/20 分块 stats→merge→apply 链 + SPAD 预算 |
| 多 PRB/带宽 | 24/51/106/273 PRB | ❌ | 无 | 先做 1/4/10 MHz 三档 RTL smoke |

### 1.2 NR TX/RX 位域链

| 算子 | 状态 | RTL 证据 | 缺口/下一步 |
|---|---|---|---|
| CRC24A/24B | 🟡 | `run-wlbench-cgra`（CRC 块核）、`run-wlbench-cgra-tiled-smoke`（CPU 路径） | 接入整链并把 CRC 块核用于每 CB |
| LDPC 编码 | 🟠 | CPU `wl_ldpc_encode`（约 35k 拍/1 PRB）；`run-new-kernels` 有 `ldpc_enc_acc`（共享阵列） | 写出 tiled 版编码核（Zc=80 特化） |
| Rate matching | 🟠 | CPU `wl_rm_select_blk`（约 11.5k 拍） | 新 tiled 核；probe 显示前端阻塞（见 §3） |
| 加扰（TX） | 🟠 | CPU `wl_scr_bits_mask_blk` | 新 tiled 核；按 32-bit 打包而非逐字节 |
| QAM 映射 | 🟡 | CPU `wl_map_run_blk`（double，约 20k 拍）；已新增 tiled Q15 核 `wl_tslice_map_qpsk/qam16/qam64`，`run-wlbench-tiled-ops` 96 电平 0 diff | **按符号直调会因 IMEM/启动开销整链 +26.8k**；需改“整 slot 批量映射”（16 RE/tile）后再接链 |
| 解扰/解速率匹配（RX） | 🟡 | `wl_tslice_scrllr16`（tiled）、`wl_scr_llr_mask_blk`（CPU） | 整链目前 CPU 侧，仍可优化 |

### 1.3 其它制式

| 制式/子系统 | 状态 | RTL 证据 | 缺口/下一步 |
|---|---|---|---|
| LTE Turbo | 🟡 | `run-new-kernels` `case_turbo`（单步 ACS，共享阵列）；`GPCP_RTL/sw/soc/gen/turbo_*_prog.h` | 全 Turbo 译码接链（fwd/bwd/交织） |
| WiFi LDPC | 🟡→🟢 | `run-wifi-kernels`（共享阵列 0 diff）；**`run-wlbench-wifi-ldpc`：N648_R12 完整分层解码上 tiled（复用 LTE 大层 DEG8 五核链，12 层整层 + 整解码 1/2/3 迭代 0 diff，续20）；**`run-wlbench-wifi-ldpc-1296`：N1296_R12（Z=54）第二张描述表实例（续23）；**`run-wlbench-wifi-ldpc-1944`：N1944_R12（Z=81，72 组/迭代）第三张描述表实例，1/2/3 迭代 0 diff（续24）；`run-wlbench-wifi-11be`：802.11be EHT SU 20MHz 整链（7 符号 256 点 OFDM）tiled 解码，与 CPU 参考逐位一致，LDPC 404k→56.6k 拍（7.14×）、整链 1.28M→0.93M（1.37×）（续24）；`run-wlbench-wifi-ldpc-iter`：648 稳态 40,356 拍/迭代、阵列 8,496（21%）（续24）** | 成对下发需先改 RTL 0x0520/0x0530 的 mod 硬编码；WiFi 整链的 FFT/Viterbi 仍在 CPU（594k/282k） |
| Polar | ❌ | 无 | catalog 明确标 ❌（逐位串行） |
| PRACH/同步 | ❌ | wlbench 有 CPU 参考，无 CGRA 用例 | 相关 MAC 核可后续评估 |
| CRC16/11/6/32/8 | ❌ | 只有 24A/24B | 表驱动小核，工作量低但优先级低于位域链 |

### 1.4 算子类型覆盖

| 类型 | 已有 tiled 核 | 状态 |
|---|---|---|
| LDPC min-sum（DEG≤6/8/10） | `wl_tslice_ldpc6`、`ldpcbig` 链 | ✅ |
| FFT8 / FIR8 | `wl_tslice_fft8` / `wl_tslice_fir8` | ✅（n_fft=64 链内；大 N 未覆盖） |
| Viterbi ACS | `wl_tslice_viterbi_acs` | ✅ 块核门禁；未接 LTE 链 |
| 符号打包 | `wl_tslice_signpack` | ✅ |
| 解扰 LLR | `wl_tslice_scrllr16` | ✅ |
| QAM 映射 | `wl_tslice_map_qpsk` / `map_qam16` / `map_qam64` | ✅ 块核门禁 96 电平 0 diff；整链接链需批量映射 |
| 速率匹配 / 加扰 / LDPC 编码 | 无 tiled 核 | ❌ 见 §2 |
| MMSE / demap / CE | 无 tiled 核（fp32 需求） | ❌ catalog 标 fp32 |

## 2. 位域链的量化缺口（1 PRB smoke，1,266,191 拍）

| 段 | 拍数 | 占比 | 现状 |
|---|---:|---:|---|
| TX 比特链 `[0]` | 96,460 | 7.6% | CPU（LDPC 编码 35k、CRC 约 11k、rate matching 11.5k、其它） |
| QAM 映射 `[8]` | 20,396 | 1.6% | CPU double |
| 解扰/LLR/LDPC `[6]` | 91,653 | 7.2% | LDPC 已 CGRA，解扰/合并仍 CPU |
| RX FFT `[9]` | 150,154 | 11.9% | 部分 tiled FFT8，剩余在 CPU |
| 均衡/解调 `[5]` | 69,447 | 5.5% | CPU double/Q12 |

> 结论：TX 位域链 + QAM 映射合计约 **116.9k 拍（9.2%）**，比 LDPC 译码的 4.1% 更大，
> 且全部是 `int-exact` / `qN-exact`，是“通用通信处理器”最划算的下一块。

## 3. held-out 编译扫描（gpcp_4x4_tiled）

> 运行：`python3 wlbench_cgra/tools/probe_catalog.py`
> 结果：`wlbench_cgra/build/cgra-gen/catalog_probe.{json,md}`

首轮（`core/wl_bitops.c`，9 个位域函数）：**0/9 可直接作为通用核**（2 个能发射 kernel，但 `n` 未特化）。逐函数 blocker：

| 函数 | 前端 blocker | 归类 |
|---|---|---|
| `wl_rm_select_blk` | `if/else 两条分支没有汇合点` | 非结构化控制流（环形缓冲/NULL 跳过） |
| `wl_rm_combine_blk` | 同上 | 非结构化控制流 |
| `wl_rm_combine_i16_blk` | `load i16` 指针未支持 | 16-bit 访存模型 |
| `wl_scr_bits_blk` | `trunc i32 → i8 需要掩码` | 逐字节 bit 数组模型 |
| `wl_scr_bits_mask_blk` | 同上 | 逐字节 bit 数组模型 |
| `wl_scr_llr_blk` | `load i16, i16*` 未支持 | 16-bit 访存模型 |
| `wl_scr_llr_mask_blk` | `ptrtoint i16* → i64` 未支持 | 指针→整数转换 |
| `wl_harq_combine_blk` | auto 扫描可发射 kernel（26 拍），但 `input_words=1`、`n` 未特化 | 只对 n=1 正确 |
| `wl_llr_clip_blk` | auto 扫描可发射 kernel（24 拍），但 `input_words=1`、`n` 未特化 | 只对 n=1 正确 |

**已修的通用 blocker**：`icmp eq/ne <ptr>, null` 之前会让所有带 `if (!p)` 防御的 host 函数在
前端整体失败；`cgracc/frontend/llvm.py` 现在按“切片核数组参数非空”折叠为常量，
新增 `cgracc/tests/test_pointer_null.py` 锁定。修完后上述函数进入下一层 blocker（上表）。

完整扫描（5 个源文件、17 个候选函数）结果：**13 host/blocker，4 个被判为 kernel 但均不可直接当通用核**：

| 文件 | 函数 | 结果 | 说明 |
|---|---|---|---|
| `wl_bitops.c` | `wl_harq_combine_blk` | kernel（26 拍） | `input_words={%0:1,%1:1}`，运行期 `n` 未特化 → 只对 n=1 正确 |
| `wl_bitops.c` | `wl_llr_clip_blk` | kernel（24 拍） | 同上，`n` 未特化 |
| `wl_fft_blk.c` | `wl_fft8_blk` | kernel | double 参考实现，不是 tiled int32 通路 |
| `wl_scalar_blk.c` | `wl_mmse_sc_blk` | kernel | double 参考实现；且 MMSE 需 fp32 |
| `wl_scalar_blk.c` | `wl_demap_qam64_blk` | 不下沉 | 路由中转区 17 字 > 16，切片粒度 blocker |
| 其余 13 个 | — | host | 见下表 capability blockers |

**结论**：现有 host 位域函数不是“差一点就能编”，而是**存储模型/ABI 不匹配**——
逐 bit/byte 数组、i16 指针、多数组+标量、非结构化循环、运行期形状。正确路线不是逐个修前端，
而是按 `wl_tslice_*` 的切片核约定写**32-bit 打包位核**（P1）。


## 3.1 P2.G0 扩展审计（2026-12-25）

冻结 **48 函数**（17 既有库函数 + 31 新增能力探针）跑 `cgracc compile-c --auto`：
**22/48 = 45.8%** 可直接编译；existing 4/17（24%）、new 18/31（58%）。
主要 blocker：`MEMORY-*` 10 个（i16/u8 访存、全局表动态索引、指针索引）、
`CONTROL-*` 4、`ANALYSIS-*` 3、`ISA-*` 7（ABS 3、变量移位/CLZ/POPCNT/BSWAP 各 1）。
结论：先补存储/ABI 与前端，再补 ISA；详见 `docs/history/reports/P2.G0-GENERALITY-AUDIT.md`。

## 3.2 P2.G 收口（2026-12-26，G1b ISA v2 → G3 核验证 → G4 验收）

`python3 tools/p2g0_generality_audit.py --label P2.G4` 重跑冻结 48 函数：
**35/48 = 72.9%** 可直接编译（门 ≥60% PASS；G0 45.8% → G1a 60.4% → G1b/G4 72.9%）。
分项：bitfield 9/15、comm 9/14、control 4/5、dsp 9/10、matrix 4/4；
existing 8/17（47%）、new 27/31（87%）。
剩余 13 个失败主 blocker：CONTROL-非结构化控制流 6、ANALYSIS-Q区间未知 2、
SHAPE-运行期循环 1、MEMORY-全局指针 1、RESOURCE-路由中转区 1、OTHER 1、
ANALYSIS-Q格式 1（多标签：MEMORY-指针算术 11、整数访存 11、ARITH-整数除法/转换 9、
CONTROL 8、ABI-返回值 7、ABI-函数调用 2）。
证据：`docs/history/reports/P2.G4.md` / `.csv` / `.json`；通用核验证 `docs/history/reports/P2.G3-KERNELS.md`
（BFP16 纯 CGRA 286 拍 = 1.03× G_BFP；FIR8 运行期增益 190 拍；G_BFP 默认关闭）。
无新增 one-off RTL（RTL 维持 G1b ISA v2 版本：240,043 cells / 361,966 µm² / 543.61 MHz）。

## 4. PPA / 能效

| 指标 | 当前值 | 证据 |
|---|---:|---|
| cells | 217,940 | `cgra_top_tiled` 综合（nangate45，2 ns） |
| 面积 | 331,033.0 µm² | 同上 |
| fmax | 552.74 MHz | OpenSTA 3.2，WNS +0.1908 ns |
| 功耗 / pJ/bit | **缺** | 需补功耗流程 |

## 5. 缺口优先级（按“通用价值 / 工作量”）

| 优先级 | 事项 | 预期产出 |
|---|---|---|
| P0 | 本矩阵 + held-out probe 常态化（每次加核/改编译器跑一次） | 可编程性证据、blocker 清单 |
| P1 | TX 位域链下沉：QAM map → 加扰 → rate matching → LDPC encode | 整链 -40~60k 拍，覆盖“位域子系统” |
| P2 | 第二制式：NR BG1 46 层 / WiFi LDPC 单码字 / LTE Turbo 全链 | 每格至少 1 个 RTL 用例 |
| P3 | fp32 路径（MMSE/demap/CE） | 真通用扩展；面积/时序代价高 |
| P4 | 8×8 + 大 IMEM + 通用描述符运行时 | 容量/调度升级；等矩阵证明瓶颈后再立项 |

### 5.1 已启动的 P1 切片（2026-12-23）

- 已实现 `wl_tslice_map_qpsk` / `wl_tslice_map_qam16` / `wl_tslice_map_qam64` 三个 tiled Q15
  映射核；`run-wlbench-tiled-ops` 新增 3 模式 × 16 RE × I/Q = 96 电平，**0 diff PASS**
  （gate 总拍 764,800）。
- 按符号直调 `wl_phy_map` 的集成实测 **整链 +26.8k 拍**（1,266,191→1,292,949），原因是
  map 与 FFT 交替导致 IMEM 反复重装/启动开销；已回退，核保留在块核层。
- 正确的接链形态是 **整 slot 批量映射**（每 tile 多 RE，一次装载 IMEM），下一步实现。

## 6. 复现

```bash
# held-out 编译扫描（WSL）
python3 wlbench_cgra/tools/probe_catalog.py

# LDPC 主指标与整链
make -C GPCP_RTL/sim/soc run-wlbench-ldpc-perf
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke

# 块核
make -C GPCP_RTL/sim/soc run-wlbench-tiled-ops
make -C GPCP_RTL/sim/soc run-wlbench-tiled-phy-ops
```

## 7. 本轮验证记录（2026-12-23）

| 门禁 | 结果 |
|---|---|
| `run-wlbench-tiled-ops` | PASS（FFT8 256/256 + 锚点、FIR8 128/128、Viterbi 24×64、QAM 96 电平，全 0 diff；764,800 拍） |
| `run-wlbench-cgra-tiled-smoke` | PASS（296/296 逐字；perf_cycles 1,266,274，与基线 1,266,191 差 +83；stub_err/sat=0） |
| `run-wlbench-ldpc-perf` | rdcycle 52,025 / perf_cycles 52,353，stub_err=0（与基线同量级） |
| `run-wlbench-tiled-phy-ops` | PASS（rx_ok=1、FFT 1202 ppm、FIR 66 ppm、10,584,136 拍） |
| `cgracc pytest` | **11 failed / 221 passed / 98 subtests**（基线 11 failed / 220 passed；新增 `test_pointer_null` 1 项 PASS，无新增失败） |

## 8. 本轮验证记录（2026-12-24）

| 门禁 | 结果 |
|---|---|
| `run-wifi-kernels`（新增） | PASS：`wifi_vn` 16 PE ×24 消息（400 汇值）+ `wifi_cn8_wb` 8 边 ×20 行（220 值）逐值 0 diff、stub_err=0；38,549 拍 |
| `run-new-kernels` | 既有门仍有 574 个汇值不一致（与本次 WiFi 微码无关；旧生成头/模型口径遗留，未作为本轮回退基线） |

## 6. 2026-12-25 更新（P1/P2 实测补入）

| 项 | 旧状态 | 新状态 | 证据 |
|---|---|---|---|
| LDPC 编码（BG1/BG2 × Zc=20/64） | 🟠 仅 CPU | 🟡 **CGRA 编码核逐位通过**（共享阵列；tiled 编码核未做） | `run-ldpc-enc-cgra` 8/8（`docs/history/logs/P1.3-ldpc-stdvectors.log`） |
| 位域子系统 E2 | 无 A/B | ✅ **1.85×**（563,888 vs 1,043,082） | `docs/history/P1.3-BITDOMAIN.md` |
| FFT 族（[2]+[9]） | 351,163 拍 | **347,069 拍**（P2.0 倒数表；−0.60% 整链） | `docs/history/P2.0-FFT-GLUE.md` |
| 整链严格 A/B | 无 | ✅ **2.959× 同二进制**（1,102,257 vs 3,261,592） | `docs/history/P1.0c-SAMEBIN-AB.md` |
| BG1 译码 | ❌ | ❌ 仍无 tiled 描述表（编码已有证据） | — |
| 多 PRB | ❌ | ❌ 仍只有 1 PRB（n_fft=64） | — |
| held-out 可编程性 | 0/9 位域函数 | 0/9（未变；C1 生成器 4 核走模板路线） | `probe_catalog.py` |

> 结论不变：**"通用"仍是最短板**——编码/译码覆盖在扩，但 held-out 编译成功率还没动；
> P1.4/P4 必须继续投入描述符生成器和 32-bit 打包位核。

> **E4 状态（2026-12-25）**：`run-soc-suite` 重跑 **FAIL**（至少 sum16/bitop/clamp8/maxmin8/
> dot256/matvec4/crc24b_rep 失败，115.4s）。这是共享架构旧用例的已知红区，**不能引用
> 2026-12-12 的 PASS 作为当前结论**；P4 前需逐 case 修复或明确移出验收集。
