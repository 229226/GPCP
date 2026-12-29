# 覆盖矩阵（P1 更新，2026-12-25）

> 来源：`GPCP_RTL/docs/generality-matrix.md`（2026-12-23 基线）+ P1 实测。
> 只认 RTL 用例；状态：✅ 有 RTL 门禁 / 🟡 有块核未接链 / 🟠 仅 CPU/VP / ❌ 无。

## 1. 制式 × 参数

| 制式/配置 | 参数 | 状态 | RTL 证据 | P1 更新 |
|---|---|---|---|---|
| NR LDPC BG2 | Zc=80 / 42 层 / 1 PRB | ✅ | `run-wlbench-ldpc-layers` 42/42 + 1/2/1 0 diff；`run-wlbench-cgra-tiled-smoke` | 不变 |
| NR LDPC BG2 | 其它 Zc | ❌ | — | 仍缺 |
| NR LDPC BG1 | 46 层 / maxd=20 | ❌ | 仅表 | 仍缺 |
| NR 多 PRB | 24/51/106/273 PRB | ❌ | — | 仍缺 |
| WiFi LDPC | N648 / N1296 / N1944 | ✅ | `run-wlbench-wifi-ldpc{,-1296,-1944}` 均 PASS | C1 后回归 PASS |
| WiFi 11be 整链 | 7 sym / 256 FFT | ✅ | `run-wlbench-wifi-11be`：1.37×，1.28M→0.93M | C1 后回归 PASS |
| LTE Turbo | 单步 ACS | 🟡 | `run-new-kernels` case_turbo | 仍缺全链 |
| Polar / PRACH | — | ❌ | — | 仍缺 |

## 2. 算子覆盖（P1 重点）

| 算子 | 状态 | 证据 | P1 变化 |
|---|---|---|---|
| LDPC decode（BG2 Zc=80） | ✅ | 42/42 层；51,621 拍/1 iter；W2 82,868 拍/iter | 不变 |
| FFT8（64 点） | ✅ | `run-wlbench-tiled-ops` 256/256；tiled 链内 29 次 | **新增同算法 A/B**：CGRA 比 CPU 快 90k 拍 |
| FIR8 / Viterbi ACS | ✅/🟡 | tiled-ops 128/128、24×64 | 不变 |
| QAM map（QPSK/16/64） | ✅ | 96 电平 0 diff；**4 个核已由 C1 生成器产出并接入产品构建** | **C0→C1** |
| 加扰 / LLR 解扰（mask） | 🟡→✅ E2 | `wlbench_bitdomain`：加扰 19.8k、LLR 解扰 74.3k | 新增 E2 基线 |
| LDPC encode / rate matching | 🟠 | CPU 25.9k / 24.5k（E2） | 待 tiled 核 |
| MMSE / demap / CE | 🟠/🟡 | demap QPSK E2 363k（tiled 1.87×） | E2 新证据 |

## 3. 关键结论（P1）

1. **C1 已达成**：生成器产出 4 个切片核（scrllr16、QPSK/16QAM/64QAM），cycles ≥1.00× 手写，已接入产品构建并通过 E0（`tiled-ops`、`ldpc-layers`）。
2. **B2 已达成**：位域 E2 1.85×（563,888 vs 1,043,082），是全项目除 LDPC 外第一个子系统级 A/B。
3. **P1 三轨 H2/C1/B2** 满足“最多领先一级”（差值 1）。
4. 下一批缺口按“性价比”排序：
   - LLR 解扰/rate matching（E2 里各 74k/24.5k，仍 1.00×）；
   - LDPC msg 16-bit 压缩（P1.1 唯一达标路径）；
   - NR BG1 / 其它 Zc（大工程，放 P2/P3）；
   - Polar/PRACH（负结果或 P4）。

## 4. 复现

```bash
bash tools/p1_accept.sh        # P1 6 项检查
make -C GPCP_RTL/sim/soc run-wlbench-bitdomain
make -C GPCP_RTL/sim/soc run-wlbench-bitdomain-cpu
```

## 4. 2026-12-25 补充：LDPC 编码 BG1/BG2 × Zc=20/64 标准算法向量

- `run-ldpc-enc`（CVA6）与 `run-ldpc-enc-cgra`（CGRA 阵列）各跑 4 组：
  BG2/Zc20、BG2/Zc64、BG1/Zc20、BG1/Zc64，全部与 `nr_ldpc.py` 逐位一致、syndrome=0。
- 这使 **BG1** 从"无 RTL 证据"升为"编码器有逐位证据"；BG1 的译码仍走参考路径，
  需在 P4 补 tiled 描述符表。
- 证据：`docs/reports/logs/P1.3-ldpc-stdvectors.log`。

## 5. 2026-12-26 补充：P2.G 通用性专项（G0 → G4）

- held-out 冻结 48 函数编译成功率：45.8% → 60.4%（G1a）→ **72.9%（35/48，G1b/G4）**，
  达标（门 ≥60%）；分项 bitfield 9/15、comm 9/14、control 4/5、dsp 9/10、matrix 4/4；
  existing 8/17、new 27/31。
- ISA v2（ABS/SHLV/SHRV/CLZ/POPC/BSWAP/OR，5-bit op）使 6 个 ISA-blocker 函数转绿
  （`h_abs16`/`h_scale16_var`/`h_clz32`/`h_popcount32`/`h_bitrev8`/`h_qam_demap_qpsk`）。
- 通用核验证（G3）：BFP16 纯 CGRA（ISA v2 通用 op）**286 拍/批 = 1.03×** 专用 `G_BFP`
  （277/278 拍），**136/136 bit-exact**；FIR8 运行期增益（SHRV）**190 拍**、
  **1024/1024 PASS**（旧 ISA 不可编译）。`G_BFP` 决策：**默认关闭**，封存
  `CGRA_DSP_EXT`；通用基线 FFT 链核心 **1333 拍/2 符号**（1047+286，TRUTH P-29）。
- 剩余 13 个失败主 blocker：CONTROL 6、ANALYSIS-Q 区间 2、SHAPE 1、MEMORY 全局指针 1、
  RESOURCE 路由中转区 1、OTHER 1、Q 格式 1（见 `docs/reports/P2.G4.md`）。
- 证据：`docs/reports/P2.G4.md` / `.csv` / `.json`、`docs/reports/P2.G3-KERNELS.md`；
  RTL 无新增 one-off（维持 G1b ISA v2：240,043 cells / 361,966 µm² / 543.61 MHz）。
