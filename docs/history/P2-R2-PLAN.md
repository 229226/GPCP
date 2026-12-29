# P2.R2 全流水计划（R2.0 设计 + R2.1 硬件序列）

> 目标：`[2]+[9]` 从 347,069 拍降到 **≤160k**，纯 CGRA（全部算术在 16 个 PE tile 上）。
> 依据：`docs/history/P2-RTL-SPEC.md` v1.1 §8.3、`docs/reports/P2.R1d-1-RTL.md`。
> 状态：**R2.0 / R2.1 / R2.2 完成（2026-12-25，`[2]+[9]`=151,126）。**
> **2026-12-25 19:34 v3.9 决策：本文件的 G_BFP 专用路线封存为“专用扩展参考”，默认关闭；后续转 `docs/history/P2-GENERALITY-PLAN.md`（通用性优先）。**

## 1. 关键修正：64 点 FFT 只需一次跨 tile 转置

之前的 R0 模型把 stage1→mid 和 mid→stage2 都算成转置（2 次），实际 Cooley-Tukey
分解为 64 = 8×8：

1. stage1：每 tile `n1` 对 `n0` 做 8 点 FFT（tile 内原地）；
2. **一次转置**：tile `n1` 的 word `k0` → tile `k0` 的 word `n1`；
3. mid：每 tile `k0` 乘 `W64[k0*n1]`；
4. stage2：每 tile `k0` 对 `n1` 做 8 点 FFT（tile 内原地），输出
   `X[k0 + 8*k1]` 在 tile `k0` word `k1`。

因此 R2 的预算变为（每符号）：gather 64 + stage1 86 + shuffle 66 + cmul 72 +
stage2 86 + scatter 64 + sched 20 = **458 拍**；29 符号理想 91.3k，按 1.75×
保守 **159.7k**（160k 内），双符号乒乓 **156.4k**。模型见
`tools/agu_shuffle_model.py` / `docs/reports/P2.R1d-0-shuffle-model.md`。

## 2. R2.0 数据布局（每 tile 0..63 字，避开 cgracc 的 tile 私有数组限制）

| 区域 | 用途 |
|---|---|
| `0..15` | 输入 `x[0..7]`（实/虚）；stage1 输出；cmul 输入/输出；stage2 输出 |
| `16..21` | `wl_tslice_fft8` 编译期常量（6 字） |
| `32..47` | 每 tile W64 常量：`32..39` 实、`40..47` 虚（按 tile k0 预装） |
| `16..31` | CMUL W64 常量：`16..23` 实、`24..31` 虚（每批 shuffle 后重装） |
| `48..63` | stage1 输出副本：`48..55` 实、`56..63` 虚（AGU copy 目标 / shuffle 源区） |

流水（每 2 个符号共享 16 tile）：

```
host 上传输入 0..15（16 tile）
→ wl_tslice_fft8（0..15 原地，172 拍/16 tile）
→ AGU copy（0..15 → 48..63，258 拍/16 tile）
→ shuffle 实：48..55 → 0..7（8×8 单字，66 拍/8 tile；两组共 132 拍）
→ shuffle 虚：56..63 → 8..15（同上，132 拍）
→ 上传 W64 到 16..31（每批）
→ wl_tslice_cmul16x8（0..15，常量 16..31，129 拍/16 tile）
→ wl_tslice_fft8（0..15 原地，172 拍/16 tile）
→ host 下载 0..15（tile k0 word k1 = X[k0 + 8*k1]，按 k 重排）
```

总（2 符号）：172+258+66×4+129+172 = **995 拍**，不含 host；约 **498 拍/符号**，
与模型 458 接近（模型未计 AGU copy，实际 copy 可用 16 tile 一次搬 256 字）。

> R2.0 已实测：4 批×2 符号=8 符号、512 个输出字 **bit-exact diff=0**；
> `run-fft-pipeline` PASS。报告 `docs/reports/P2.R2.0-PIPELINE.md`。

## 3. R2.1 0x0540 序列器扩展（已实现，2026-12-25）

现有 0x0540 支持 `ROW/WAIT_ROW/AGU/END`，但 `kcyc/krow` 整条程序共享、AGU 只能
burst。R2.1 已增加：

1. **阶段表 0x0560..0x05DF**（16 项 × 32-bit，8 字节步进；使能 `0x055C[0]=1`）：
   - ROW 项：`[15:0]=cycles`、`[24:16]=row`；
   - AGU 项：`[10:0]=src_word`、`[21:11]=dst_base`、`[25:22]=tiles-1`、
     `[29:26]=lanes-1`、`[30]=dual_bank`、`[31]=tstep128`。
2. **uop 编码扩展**：`[15:13]=阶段表项号`（0..7）；`[12]=1` 表示 AGU 走
   `addr_mode=2` SPAD shuffle/copy（进 `G_SHUF`，不经 AXI）；`[9:4]=lane 基址`。
3. **12 条微程序**：
   `ROW fft8 → WAIT → AGU copy(0..15→bank1 64..79) →
     AGU shuf.re0 → AGU shuf.im0 → AGU shuf.re1(1088→1024) →
     AGU shuf.im1(1096→1032) → ROW cmul → WAIT → ROW fft8 → WAIT → END`
4. **cmul 布局**：`wl_tslice_cmul16x8_w64m` 的 W64 放 **22..37**、舍入常量放
   **38**，避开 fft8 常驻区 16..21 与 fft8 的 16 字 spill 区 39..54；
   emit 自动行 129 与 fft8(0..171) 重叠，R2.1 手工把其微码装到 **IMEM row 200**。
5. 主机每批：上传输入（2 符号×8 tile×16 字）、写一笔 0x0540 描述符、轮询一次 done。

**实测（`run-fft-chain`，2026-12-25）**：4 批 × 2 符号 = 8 符号、512 复点
**bit-exact diff=0**；分段自检（stage1/copy/shuffle/cmul）全 0；链核心
**1047 拍/2 符号**（≈523/符号，含 12 条 uop 调度开销）；`p2_accept` 不退化。

## 4. 子阶段与门

| 子阶段 | 内容 | 门 |
|---|---|---|
| R2.0 | 内核变体 + C 流水 bench（host 串链） | **已完成：8 符号 diff=0；数据面 995 拍/2 符号** |
| R2.1 | 0x0540 阶段表 + shuffle uop + 12 条微程序 | **已完成：`run-fft-chain` PASS（8 符号 bit-exact，链核心 1047 拍/2 符号）** |
| R2.2 | 29 符号整链 / dual-symbol 乒乓 / E2 A/B | `[2]+[9] ≤160k`，SNR ≥ 现有路径 |
| R2.3 | E0/E1 回归 + 综合/OpenSTA + 报告 | 不退化；面积 ≤+5%、fmax ≥500MHz |

### 4.1 R2.2 实测（2026-12-25）

- **BFP 硬件**：`G_BFP` 三阶段 FSM（17 读 max + 1 算 sh + 260 流水移位），16 tile
  并行 max、单 32-bit 桶形移位器；移位量 0x05E0..0x05EC 回读。链核心
  **1324 拍/2 符号**（R2.1 1047 + BFP 277）。
- **W64 int16 钳位**：修复 `cos(0)*32768` 在 sx16 里变成 −32768 的符号翻转
  （主机 int32 路径逐位不变）。
- **IMEM**：cmul w64m 固定 row **383..511**。
- **胶水压缩**：静态 32 项 lane 表 + 常驻 stage/uop、8-lane 两遍 gather/scatter、
  `fmax.d` 无分支 maxabs、RX 输入 8× 展开、TX 直接写 CP 缓冲、L==3 卷积特化
  2× 展开、输出缩放展开。
- **实测**：`[2]` 93,471 + `[9]` 57,655 = **151,126**（P1.0a 351,163 的 −56.96%）；
  整链 smoke **906,518**（−17.8%，296/296）；BFP 移位回读 diff=0；
  tiled-phy-ops FFT8 833 ppm；E0 7/7 419.8s；严格同二进制 **3.502×**
  （906,518 vs 3,174,816）；PPA **346,132.8µm²（+4.56%）/ 226,839 cells /
  531.84MHz（WNS +0.1197ns）**。详见 `docs/reports/P2.R2.2-PIPELINE.md`。

> "双符号乒乓"落地为 **双符号批处理**（16 tile 满载、主机与阵列不重叠）；
> 当前已达标，剩余主机 conv/f0/f4 各 ~35k，做 host/DMA 重叠收益 <5%，留作 P3 备选。

## 5. 风险

- cgracc 单 tile 数组保持在 0..63；fft8 的常驻区 16..21 与 16 字 spill 区
  39..54 不能放 W64（R2.1 实测：`w64hi` 失败）；当前 W64 用 22..37 + 舍入 38；
- `wl_tslice_cmul16x8_w64m` 的 emit 自动行 129 与 fft8（0..171）重叠，R2.1
  手工装到 IMEM row 200；R2.2 必须在 cgracc 中固定行号；
- 0x0540 是 LDPC 共用序列器，扩展必须保持 `0x055C[0]=0` 时旧行为不变；
- stage2 输出顺序 `k0 + 8*k1` 不是自然序，host/后续 kernel 必须按此重排；
- 若 W64 常量按 tile 预装成本高，可改用每 tile 的 16 字常量区（已在 SPEC 账本）。
