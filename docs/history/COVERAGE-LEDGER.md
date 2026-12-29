# 算子覆盖账本（Coverage Ledger）

> 机器可读源：`docs/coverage_ledger.json`；校验：`python3 tools/check_coverage_ledger.py`
> 更新：2026-12-26（P3.5：NR 基线改为同源码 CPU-FX `run-wlbench-cgra-v1cfx-cpu-profile`，
> net baseband 2,764,374；accelerated=[2],[6a],[9]，pure-CGRA stage-level 91.6% / runtime 53.4%。
> [2]/[9] CGRA 净加速 2.40×（362,943→151,205）；详细归因见
> `docs/reports/P3.5-CGRA-ATTRIBUTION.md`。旧 V1c double 基线 70.3% 仅作历史参考。）

---

## 0. 两个口径必须分开

| 指标 | 公式 | 回答的问题 |
|---|---|---|
| **offload_coverage** | `Σ(cpu_baseline_cycles of accelerated stages) / Σ(cpu_baseline_cycles of all net-baseband stages)` | 加速器"理论上一共覆盖了多少计算量"→ Amdahl 上限 |
| **runtime_share** | `Σ(current_cycles of accelerated stages) / Σ(current_cycles of all net-baseband stages)` | 当前这次运行里，CGRA 实际占多少墙钟 → 利用率 |

> **不能混用**。同一个 NR 链路，offload_coverage 可以是 ~87%，而 runtime_share 只有 ~8%——因为 LDPC 在 CPU 上极慢、在 CGRA 上极快，运行时占比被压缩了。

---

## 1. NR 1 PRB smoke（1 PRB / 1 slot / simplified / 1 LDPC iter / seed=1）

**数据源**：`GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_tiled_prof_dump.txt`（current）与 `wlbench_cgra_v1c_cpu_prof_dump.txt`（V1c CPU 基线，2026-12-24）
**总账**：current net baseband = **641,195** 拍；V1c CPU 基线 = **3,083,830** 拍。

| stage | 算子 | current cycles | CPU 基线（V1c） | current 占比 | CPU 占比 | 已加速 | 计划 | 数据质量 |
|---|---|---:|---:|---:|---:|---|---|---|
| [0] | TX 载荷/CRC/LDPC编码/速率匹配/加扰 | 41,180 | 36,062 | 6.4% | 1.2% | 否 | P3 | same_source_tiled_cgra_off |
| [1] | 信道构建 + h_fft | 60,982 | 317,857 | 9.5% | 10.3% | 否 | P2 | same_source_tiled_cgra_off |
| [2] | 每符号 TX IFFT+CP+信道卷积 | 214,637 | 220,411 | 33.5% | 7.1% | 否 | P2 | same_source_tiled_cgra_off |
| [3] | 每符号 RX 噪声 + 写 grid | 114,325 | 94,889 | — | — | — | N/A | 仿真侧，不计 |
| [4] | DMRS LS/CE/平滑/噪声估计 | 3,522 | 3,597 | 0.5% | 0.1% | 否 | P3 | same_source_tiled_cgra_off |
| [5] | 均衡 + 解调（LLR） | 69,696 | 140,308 | 10.9% | 4.5% | 否 | P3 | same_source_tiled_cgra_off |
| [6a] | **LDPC 译码（BG2 Zc=80，42 层，1 iter）** | **51,621** | **2,168,148** | **8.1%** | **70.3%** | **是** | 已下沉 | split_estimated_cpu_reference |
| [6b] | CB RX 其余：LLR 合并 + 逐 CB CRC24B | 38,525 | 38,525 | 6.0% | 1.2% | 否 | P3 | split_estimated |
| [7] | TB 级 CRC24A + 统计收尾 | 3,905 | 4,157 | 0.6% | 0.1% | 否 | N/A | same_source_tiled_cgra_off |
| [8] | 每符号 QAM 映射/资源置换 | 20,538 | 23,247 | 3.2% | 0.8% | 否 | P3 | same_source_tiled_cgra_off |
| [9] | 每符号 RX FFT | 136,526 | 131,462 | 21.3% | 4.3% | 否 | P2 | same_source_tiled_cgra_off |
| [10] | CRC 校验 + 统计收尾 | 63 | 56 | 0.0% | 0.0% | 否 | N/A | same_source_tiled_cgra_off |

**两个覆盖率（V1c 最终候选）**：
- `offload_coverage ≈ 70.3%`（V1c same-source tiled CGRA-off 基线：3,083,830 拍）
- `runtime_share ≈ 8.1%`（当前 CGRA 实际占墙钟 51,621 / 641,195）
- 参考比值：3,544,611 / 1,106,941 = **3.20×**
- **W2 稳态（估算）**：641,195 − 51,621 + 649,804 = **1,239,378 拍**；LDPC `[6a]` 占 **52.4%**，FFT 族 `[1]+[2]+[9]` 占 **33.3%**。这是真实译码负载下的性能口径，P1.0 后转实测。

**V1c 实测结果（2026-12-24）**：
- 新增 `run-wlbench-cgra-v1c-cpu-profile`：保留 `WL_CGRA_TILED`（tiled 位域/CRC CPU 路径），关闭 `WL_PHY_FX_FFT` 与 LDPC 的 CGRA 分派；全链 **3,548,350 拍**（init 109,945 / run 3,427,263 / pack 7,403；net baseband 3,083,830）。
- CPU 全链 `[6]` = **2,206,673 拍**；拆分 [6a]≈2,168,148 + [6b] 38,525。
- **功能对拍：296/296 + header 24/24 与 golden 一致**；`array_busy=0` 是 CPU-only 构建的预期值（不参与判定）。
- **E3 正式门候选已满足**：coverage 70.3% ≥60%，Amdahl 上限 3.37× ≥2.5×。
- **限制**：V1c 关闭了 `WL_PHY_FX_FFT`，不是严格 same-binary；严格 same-binary A/B 已升级为 **P1.0 前置门**（见计划 v3.1）。V1c 足够作为 P0.1 规划基线。

**修正后的结论（P0.1）**：
1. 按 V1c 基线，LDPC `[6a]` ≈ **2.17M / 3.08M = 70.3%**，Amdahl 上限 **3.37×**；当前 runtime_share 仍只有 **8.1%**。
2. FFT/IFFT `[2]+[9]` 在 V1c CPU 基线中占 **11.4%**，不是"决胜 55%"——55% 是 tiled 当前墙钟占比，不是 CPU 基线占比。**两种口径不能混用。**
3. **独立 `run-wlbench-ldpc-cpu` 的 4,065,440 不是全链口径**（全链 [6] 只有 2.2M）；它只适合做 LDPC 微基准，不能做 coverage 分母。
4. P0.1 结论：**NR 1 PRB 已有候选 70.3% coverage / 3.20× 参考加速**。v3.1 的优先级：**P1.0 strict same-binary A/B → P1 LDPC 稳态效率（W2 占 52.4%）→ P2 FFT 族（W1 占 64.3% / W2 占 33.3%）→ P3 EQ/demap + 位域小批**。"补覆盖率"不再是主线，"绝对墙钟 + 稳态"才是。

**V1/V1b/V1c 对照**：

| 版本 | 构建 | 全链拍 | `[6]` | 候选 coverage |
|---|---|---:|---:|---:|
| V1 | `WL_CGRA_LEAF=0` 纯 CPU | 3,951,508 | 2,239,803 | 63.1% |
| V1b | `WL_CGRA_LEAF=1` + CPU 块核 + CPU LDPC | 3,628,071 | 2,237,553 | 69.5% |
| **V1c** | **tiled 结构（`WL_CGRA_TILED`）+ CPU 块核/FFT/LDPC** | **3,548,350** | **2,206,673** | **70.3%** |

---

## 2. WiFi 11be（802.11be EHT SU 20MHz MCS0 / 7 OFDM symbols / N648_R12）

**数据源**：`GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt`（2026-12-24）
**总账**：当前整链 **932,002** 拍；CPU 基线 **1,279,607** 拍。

| stage | 算子 | current cycles | CPU 基线 | current 占比 | CPU 占比 | 已加速 | 计划 | 数据质量 |
|---|---|---:|---:|---:|---:|---|---|---|
| chain | DMRS + 256 点 FFT + 信道估计 + 均衡 + 解调 | 593,763 | 593,763 | 63.7% | 46.4% | 否 | P4 | measured |
| viterbi | K=7 BCC Viterbi（SIG） | 281,606 | 281,606 | 30.2% | 22.0% | 否 | P4 | measured |
| ldpc | 802.11 N648_R12 LDPC 译码（10 iter 早停） | 56,633 | 404,238 | 6.1% | 31.6% | 是 | 已下沉 | measured |
| preheat | tiled LDPC 一次性预热 | 1,913 | — | 不计 | — | — | N/A | 一次性 |

**覆盖率**：
- `offload_coverage ≈ 31.6%`（只有 LDPC）
- `runtime_share ≈ 6.1%`
- 实测整链加速比 **1.37×**；Amdahl 上限 `1/(1−0.316)=1.46×`；实测达到上限的 **94%**。这个交叉验证说明：**当只有 LDPC 可加速时，1.37× 已经是合理结果；要更高必须扩覆盖。**

**下一步拆分**：`chain` 里 FFT/估计/均衡/解调混在一起，P4 需要拆成独立计时（新增 bench 字段，不改行为）。

---

## 3. LTE Turbo（仅有单步 ACS 块核，尚无全链）

**数据源**：`GPCP_RTL/sw/soc/bench/new_kernels_bm.c` `case_turbo`；`TURBO_ACS_PROG_CYCLES=8`。

| stage | 算子 | current cycles | CPU 基线 | 状态 |
|---|---|---:|---:|---|
| turbo_acs | Turbo 单步 ACS | 未测 | 未测 | `unmeasured`：只有 8 拍块核，无全链 bench |
| turbo_decode_full | Turbo 全链（fwd/bwd/交织/硬判） | — | — | `not_implemented`，P4 目标 |

**结论**：LTE Turbo 目前只是"块核存在"，不能算覆盖；P4 前必须补 CPU 参考链与全链 bench，否则不能进入 E4 矩阵。

---

## 4. P0.1 产出与待验证项

| 项 | 状态 | 下一步 |
|---|---|---|
| 三 workload 账本 | ✅ 完成（NR/WiFi 数值完整；LTE block-only 标注） | — |
| 两个覆盖率口径 | ✅ 定义并计算 | 写入 `TRUTH.md` / 计划 |
| **V1 纯 CPU 全链 profile** | ✅ 完成：3,951,508 拍；`[6]`=2,239,803 | `run-wlbench-cgra-cpu-profile` |
| **V1b same-leaf-ABI CPU baseline** | ✅ 完成：3,628,071 拍；`[6]`=2,237,553 | `run-wlbench-cgra-sameabi-cpu-profile` |
| **V1c tiled CGRA-off baseline** | ✅ 完成：3,548,350 拍；`[6]`=2,206,673；候选 offload=70.3%、参考 3.20×；296/296 功能对拍 | `run-wlbench-cgra-v1c-cpu-profile` |
| NR LDPC 独立 bench 4.07M | ❌ 已否定为全链口径（只作微基准确认） | 不作为 coverage 分母 |
| 严格 same-binary A/B | ⚠ V1c 关闭 `WL_PHY_FX_FFT`，非严格 same-binary | 列入 P3 性能主表前补齐 |
| NR FFT 优先级 | ✅ V1c 基线显示 FFT/IFFT 仅占 CPU 基线 11.4% | P1/P2 优先级按 P0.1 结论文本重排 |
| WiFi chain 拆分 | ⚠ 未拆 | **P0.1-V2**：给 `t_chain` 加子计时（FFT/CE/EQ/demap），只加观测不改行为 |
| LTE Turbo 全链 | ❌ 无 | **P0.1-V3**：补 CPU 参考链与全链 bench（P4 前置） |
| 账本校验脚本 | ✅ `tools/check_coverage_ledger.py` PASS | — |

---

## 5. 复现命令

```bash
# NR profile
python3 GPCP_RTL/tools/checks/parse_chain_prof.py \
  GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_tiled_prof_dump.txt

# V1b same-leaf-ABI CPU profile
python3 GPCP_RTL/tools/checks/parse_chain_prof.py \
  GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_sameabi_cpu_prof_dump.txt

# V1c tiled CGRA-off profile
python3 GPCP_RTL/tools/checks/parse_chain_prof.py \
  GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_v1c_cpu_prof_dump.txt

# LDPC CPU baseline (microbench, not full-chain)
python3 GPCP_RTL/tools/checks/parse_ldpc_cpu.py \
  GPCP_RTL/build/sw_cgra_tiled_smoke/wlbench_ldpc_cpu_dump.txt

# WiFi 11be
python3 GPCP_RTL/tools/checks/check_wifi_11be.py \
  GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt

# 账本校验
python3 tools/check_coverage_ledger.py
```

---

> **一句话结论**：账本第一版最大的价值不是数字，而是暴露了"覆盖率口径"问题——**按 V1c same-source tiled CGRA-off 基线 LDPC 约占 70.3%，按运行时占比只有 8.1%**；独立 CPU LDPC bench 的 4.07M 已证明不是全链口径。V1c 的候选参考加速约 **3.20×**，E3 正式门候选已满足；严格 same-binary A/B 列入 P3 主表前补齐。
