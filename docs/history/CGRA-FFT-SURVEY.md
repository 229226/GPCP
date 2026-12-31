# CGRA 处理 FFT 的外部做法调研（2026-12-25）

> 触发：`docs/history/P2-RTL-PLAN.md` 立项后，用户要求先调研"别人的 CGRA 如何应对 FFT"，再修改计划。
> 范围：学术 CGRA-FFT 映射（MorphoSys / ADRES / reMORPH / DRRA / CREMA / XPP / REMUS / Plasticine）
> + 工业通信基带（CEVA-XC / Sandbridge / NXP VSPA / Tensilica / Xilinx AI Engine / 5G ASIC）。
> 证据层级：论文摘要/厂商白皮书级（未逐篇精读全文），数值仅作方向性对标，不写进验收门。
> 与项目的关系：**本调研推翻了 P2-RTL 计划中的一条架构假设（R2 单 tile 可行），确认了另一条风险（IMEM 512 行），并确认了另外三条方向。**

## 0. 结论先行：对 P2-RTL 计划的 8 条影响

| # | 调研发现 | 对计划的影响 |
|---|---|---|
| 1 | 64 点 FFT 的专用硬件水平是 **48–71 周期/符号**（802.11a/n/p 多款芯片实测），我们当前阵列 kernel 约 300 拍/符号、含主机胶水约 12k 拍/符号 | 瓶颈确认在"主机胶水 + 调度"，不在蝶形算力；R1 的"消灭主机往返"方向正确 |
| 2 | **BFP 是专用 FFT 的核心竞争力**（逐级共享指数 + 银行家舍入，128–4096 点 SQNR>75 dB，省 2 bit 字宽/约 10% 面积）；CGRA-FFT 文献里反而少见系统化 BFP | 原计划把 BFP 列为"先软件 kernel、RTL 可选"是**低估**；应升级为 R1 必做硬件微操作 |
| 3 | **旋转因子不能指望全表驻留**：reMORPH 的 512 字 tile 装不下 N/2 个 W，必须运行时重载；DRRA2/Liu&Liu 用专用 W 生成器/CORDIC，ROM 只存最长表 | 原计划**完全没写 W64 表放哪里**——必须补进 R0：tiled 每 tile 常量池 64 字，一个 8 点 FFT 组只需 8 个复点（16 字），可行但必须做资源账本 |
| 4 | **数据重排（bit-reversal）要结构性解决**：ADRES 把混洗和地址倒序嵌入向量蝶形；XPP 用预初始化地址 FIFO；reMORPH 用 vcp/hcp 交叉通道；REMUS 用数据块位置重排 | 原计划没写 64 点 FFT 的输入/输出顺序与重排位置，R0 SPEC 必须补一张"数据顺序图" |
| 5 | **描述符/定序器/配置预取是工业界标准解法**：多级缓存协同 CGRA 的双层配置存储在 FFT 负载上 1.55×；CONFERM 多上下文使启动间隔缩短 46% | R1 的 FFT 描述符方向有工业先例，保留并可作为论文引用点 |
| 6 | **"单 tile 放一个 64 点 FFT"工程上不可行**：每 tile SPAD 共 128 字（2 bank × 64），但数据区实际是 64 字/页（bank 双缓冲）；64 点复数需 128 字数据，占满全部 SPAD 后既无 W64/常量空间，也无下一符号的缓冲 | **P2-RTL-PLAN §R2 的"单 tile"方案必须改为"8 tile/符号全流水"**（容量能塞下但工程不可用） |
| 7 | **IMEM 每 tile 只有 512 行**（`imem[0:511]`、9 位 PC；主机窗口=全部）。共享架构 `cgra_pkg` 的 32768 槽/2048 行不适用于 tiled top | 原计划"IMEM 512→1024 行"的担忧**成立**，必须保留为 R2 前置检查：FFT64 微码链 ≤512 行，超了拆链或扩 IMEM |
| 8 | CGRA vs 专用 FFT：1024 点 65nm 下能效差 **3.45×**，但 EDP 反而好 **≥10.9×**；工业 LTE FFT CGRA 面积效率可反超 ASIC（107.57 vs 90.91 GOPS/mm²），工程效率高 10× | 我们的"通用 CGRA 做通信基带"叙事有量化支撑；不需要追 ASIC 级周期，只要把结构做对 |

## 1. 我们的处境（用于对照的基线）

| 项 | 数值 | 来源 |
|---|---:|---|
| `[2]+[9]` FFT 族 | 347,069 拍 | `docs/history/P2.0-FFT-GLUE.md` |
| 其中主机胶水 f[0]+f[2]+f[4] | 204,739 拍（59%） | 同上 |
| 其中 AGU 往返 f[5..7] | 约 19–28k | `docs/history/P2-RTL-PLAN.md` |
| 其中阵列 kernel | 约 46k（13%） | 同上 |
| 64 点 FFT 调用 | 29 符号/链，core2 每次 2 符号 | `wl_phy.c` |
| 折算每符号含胶水 | 约 12k 拍 | 347k/29 |
| 折算每符号纯 kernel | 约 300 拍 | 8.6k/14 次调用？按 46k/29 ≈ 1.6k 含搬运 |

结论：**我们的 kernel 已经比专用硬件慢 4–6×，但胶水让它慢 170×。** 这与文献的判断一致：CGRA-FFT 的瓶颈是存储/重排/调度，不是蝶形。

## 2. 学术 CGRA 的六种做法

### 2.1 FFT 分解：基的选择比架构微调更值钱

- **DRRA（65nm）实测**：1024 点纯基 2 实现比基 2⁴ 实现差 **9.64×（能效）和 255×（EDP）**——"分解方式的选择对能效影响大于架构本身"（Kallapu et al., J. Signal Processing Systems 91(5), 2019）。
- 基 4 每次迭代的复数乘法比基 2 少约 25%，存储器型 FFT 普遍用基 4（UC Davis 混合基工作）。
- 混合基/逐级可选基：DRRA VLSID 2023 让**每一级独立选基**，比既有 FFT 架构快约 2×，配专用旋转因子生成器压缩存储。
- 非 2 的幂：PACT XPP / Montium 用 PFA 实现 1920 点（DRM COFDM），1920 = 128×15；128 点拆成 2×(基4 的 64 点)+64×基2。**对 5G NR 的 2^a3^b5^c 场景，混合基是必须的**（我们当前只做 2^n，见 §5 的通用性影响）。

我们的 64 点 = 8×8（两级 radix-8，每级内部 3 级基 2）是合理分解，**不需要动**。

### 2.2 蝶形到阵列的四种映射范式

| 范式 | 做法 | 代表 | 对我们的适用性 |
|---|---|---|---|
| 时间复用 SIMD | 每周期并行多个蝶形，级间迭代 | ADRES：8 个基 4 蝶形/周期，混洗+地址倒序嵌入向量蝶形 | 需要宽向量寄存器，我们每 PE 单 ALU，不适用 |
| 空间流水（列=级） | 每列 tile 对应一级，列间通道交换 | reMORPH：N/M 行 × log₂N 级；1024 点需 8–80 tile；1024 点各级 BF 2.7–4.4µs、vcp 789ns、hcp 1557ns | **最接近我们的 tiled 结构**；重排通信是真实成本项 |
| 局部串行+跨阵列并行 | 低阶 stage 在 RCA 内串行，交换后高阶并行 | REMUS-II_MB / REMUS_LPP：流水气泡消除 + 数据块位置重排，比同类快 1.15–12.6× | 我们的 stage1/stage2 正是"局部 8 点 FFT + 跨 tile 中间级" |
| 空间+时间混合折叠 | 阵列内多级流水 + 时间复用 | ADRES 架构探索、DRRA 单/多 cell | R2 的候选形态 |

**关键公式（reMORPH）**：一个 tile 放 M 点复数的蝶形进程需要 `3M+41`（复用输入位置）或 `5M+41`（不复用）个数据存储位置。我们每 tile 数据区 64 字/页（2 bank × 64，bank 可双缓冲）：
- 若 M=8 复点（16 字）+ W 放常量池 → 16 ≤ 64，余量充足（现状 core2 用 16 字/tile）；
- 若 M=16 复点（32 字）→ 32 ≤ 64，可行，但 W 必须放常量池；
- **M=64 复点（128 字）→ 占满全部 128 字 SPAD（跨两 bank），无常量池、无双缓冲，工程不可行**。

### 2.3 旋转因子存储：三条路线，没有一条是"全表常驻"

- **查表**：预计算 W^m 存 ROM/分布式存储，速度快但占内存。
- **运行时重载 + 与计算重叠**：reMORPH 明确指出 tile 数据存储只 512 字，N/2 个旋转因子装不下；第一列可预处理加载，后续三列运行时部分加载并与计算重叠（1024 点各级 W 需求：BF0–BF2 各 128 个，BF9 仅 1 个）。
- **硬件生成器**：DRRA 混合基架构的 twiddle factor generator 压缩存储并简化硬件（VLSID 2023）；DRRA2（2025）把 **AGU + W 生成器 + 蝶形单元**一起实例化，22nm/1GHz/0.24mm²，相对误差 0.0857%。
- **CORDIC/CSD 现场生成**：Liu & Liu TVLSI 2019 的 ROM 只存最长 N 点表（N/8 段），其余点数 CORDIC 生成，ROM 大小 = `N + M/8`；连续流 radix-16 方案用 CSD+CORDIC 完全不要 ROM。
- Xilinx XAPP1356 用 `sincos()` 现场算 W，省 3×1024×4B = 12 KB。

**对我们的直接含义**：64 点 FFT 的 W64 表共 32 个复点 = 64 字（全表）。tiled 每 tile 常量池是逻辑地址 64..127（固定 bank1，64 字），每个 8 点 FFT 组实际只需要 k0 固定的 8 个复点 = 16 字。**结论：W64 子表可以放 per-tile 常量池（16 字），Q16 比例再占 8 字，余量 40 字；但必须把"哪个 tile 放哪 8 个 W"算清楚。** 这是 R0 的新增必做项。

### 2.4 bit-reversal / 数据重排：五种结构性手段

| 手段 | 做法 | 代表 |
|---|---|---|
| 混洗嵌入蝶形 | 数据 shuffle 与地址倒序在向量蝶形内完成，隐藏倒序时间 | ADRES（《现代雷达》2022） |
| 地址 FIFO 间接寻址 | 中间值存外部 RAM，用预初始化 FIFO 的地址按正确次序读出 | PACT XPP（FFT-1920） |
| 交叉通道 | 同列 tile 垂直交换 vcp、向右列水平传递 hcp；每个 tile 只把一半输出交给另一个 tile | reMORPH（RAW 2013） |
| 数据块位置重排 | 重排与片上存储布局联合优化，本地存储开销降到 7.0%–28.1% | REMUS |
| 2D 折叠 + 乒乓 | 大点数矩阵转置 + 乒乓缓冲 + bank 数/位宽定制 | 3D-FFT / CN115080503A |

我们当前的实现是**"输入按 [word][tile] 转置写入"**（`wl_phy.c`: `t = i&7, w = i>>3`），即把 64 点自然序输入重排成 8 个 tile 的 stride-8 子序列。这是 radix-8 DIT 的输入转置，发生在主机 C 代码里——正是 f[0] 的 59k 拍来源。**R1/R2 必须把这个转置搬进 AGU/硬件地址生成**（对应文献的"地址 FIFO / 混洗嵌入"），而不是让 CPU 逐点写。

### 2.5 BFP：专用 FFT 的标配，CGRA 文献的空白

- 定义：一组数据共享由最大绝对值决定的公共指数，只对尾数做定点运算、逐级移位调整指数；比定点 SNR 高、比浮点省硬件。
- **5G 终端 BFP 加速器（陈洋、石晶林等，《高技术通讯》2023）**：逐级迭代、动态调整共享指数 + **银行家舍入（round-half-to-even）** + 无地址冲突顺序访存；128–4096 点 SQNR 均 >75 dB（比无 BFP 高 8–15 dB），28nm 0.193mm²、600MHz、4096 点平均 16.3mW。
- Liu & Liu TVLSI 2019：14 bit 复数据 + **BFP 指数存储器**，指数逐块保存；SQNR 66.1 dB。
- 台湾 split-radix 2/4/8 MDC 论文：分组共享指数 + 只存指数，省 2 bit 字宽、约 10% 面积。
- **CGRA 映射文献里系统化 BFP 很少**：VWR2A（DAC 2022）有 16.15 定点单周期乘法；多数 CGRA 只做"逐级 scaling"（MorphoSys 16+16 bit 补码 + scaling）。这是一个可以写进论文的空白点。

我们的现状：f[2] 中间级 BFP 在主机做，`sh = 13 - bitlen(mb)`，每个 k0 组一次；f[4] 输出缩放用 `g = (64/sc)*2^-sh`。**这正是文献说的"应该做成硬件"的部分**——每符号 8 组 BFP，29 符号 = 232 次，主机成本 107k 拍。

### 2.6 存储层次与带宽：决胜项

- "计算速度与存储带宽不匹配"是 DIT 混合基 FFT 的公认问题；专用架构用无冲突访问 + 硬件地址生成应对。
- CGRA 侧四类应对：分布式本地存储 + 多访问（ICMAI 2020，1024 点 1.93–6.22×）；扩展存储架构（DRRA 2019，通用于点数/容量/寄存器文件大小）；very-wide registers + 宽 scratchpad 替代 cache（VWR2A）；banked scratchpad + 可配置地址解码 + scatter-gather（Plasticine）。
- 规模约束：reMORPH 的 `3M+41 ≤ DM` 公式（见 §2.2）。

### 2.7 多符号流水：CGRA 的标准答案

- **乒乓 + 两组算子并行**：ICSP 2023（清华+中国移动）把蝶形转 DFG 映射到 PEA，访存优化 + ping-pong 让两组算子并行，单级计算时间减半；改配置支持 256/512 点。
- **局部串行—跨阵列并行 + 气泡消除**（REMUS）：多个 FFT/符号的流水段填满阵列空闲周期。
- **连续流混合基**（CFMR，UC Davis ISCAS 2009）：16–4096 点运行时可配。
- Plasticine：16 通道 SIMD 与 64B 突发对齐（16 通道的选择就是为匹配 64B burst）。

我们的 core2 双符号批处理就是"乒乓 + 两符号"，方向一致；不足是**每次仍由主机发起**，而文献的做法是硬件连续流。

## 3. 工业通信基带的做法

### 3.1 "全软件 FFT"只在低吞吐场景成立

- **Sandbridge SB3500**（65nm，3×SBX DSP @500/600MHz，每核 4 线程）：RPU 有 `fftbfly` 指令（**4 个复数蝶形/指令**）+ 变体 `rffths/hs`（后续阶段元素间隔 1/7+ 复数）+ Saturating 版本；W 表按向量操作数管理，软件按阶段装入。BDTI OFDM benchmark：500MHz、3 核处理 **6 路 20MS/s OFDM**（每路 2 线程，2 帧延迟）。LTE 全基带可在单 SB3500 跑通（3GPP 一致性余量 0.8–2 dB）。
- **NXP LA12xx/LA9310**：VSPA3-16 矢量引擎（16 complex MAC/cycle @614.4MHz，≈80 GFLOPS），FFT/OFDM **纯 C 代码**；整芯片 8×VSPA = 1.3 TFLOP、2MB SRAM、FEC 硬件加速。
- **Tensilica ConnX BBE16**：8 路 SIMD、3 路 VLIW、16 个 16×16 MAC；**每周期 1 个基 4 蝶形**；明确宣传"**具备自适应范围管理的精确 FFT 运算**"（BFP-like 的向量规格化/移位/截断指令）。
- **Imagine**（流处理器）：1024 点 FP32 FFT **7.4 µs**、6.9 GFLOPS（232MHz、0.15µm），靠 SRF 128KB 让频域数据留在片上。

### 3.2 大带宽 5G 下，厂商把 FFT 放进硬件加速器

- **CEVA-XC 5G gNB 参考集群**（每 320MHz 载波一个 cluster，4×XC12）：白皮书明确"**所有 Rx/Tx 天线的前端 FFT/IFFT 全部由硬件实现（含 CP 去/加）**，单符号处理延迟 ≈1 个符号（约 4.46µs）"；FEC 编解码也是硬件；软件核只做信道估计/均衡/MIMO。
- **Xilinx XAPP1356（AI Engine）**：4096 点拆到 4 个 AI Engine（512/1024 点）+ 第 5 个做末尾 2/4 点；3-bit 控制字按块选 FFT/IFFT 和长度；`sincos()` 现场算 W 省 12KB；单模块 1.85 GSPS、5×2 阵列两个模块 **3.7 GSPS**。工程约束：单 AI Engine 128KB 装不下 4096 点（需约 150KB）。
- **5G NR 内接收机专利 CN116055278B**：FFT 协处理器 → PDSCH 信道估计协处理器 → 均衡协处理器，三级之间用**可配置非标准浮点格式压缩/解压**传递数据（FFT 输出带指数 → 估计前解压），避免级间定点化精度浪费与带宽膨胀。

**对我们的含义**：FFT 本身做成"接近固定功能"的硬件序列并不丢通用性——CEVA 的 DSP 核照样是通用处理器，FFT 单独硬件化。我们的 CGRA 可以保留"通用阵列 + FFT 专用模式"的双模，就像 XAPP1356 的 AI Engine 按块配置 FFT 一样。

### 3.3 5G ASIC 的 BFP 与 W 生成（可直接抄的工艺）

| 工作 | 关键做法 | 数据 |
|---|---|---|
| Liu & Liu, TVLSI 2019 | 16 路并行 memory-based；可重构蝶形（8×基2 / 4×基3/4 / 2×基5/8 / 1×基16）；CORDIC 生成 W，ROM = N+M/8；16-bank 乒乓 28-bit（14+14）+ BFP 指数存储 | 16–4096 点 + 12–2400 点 DFT 共 54 模式；4096 点 972MS/s @250MHz 65nm、1.46mm²、68.64mW、SQNR 66.1dB |
| 陈洋等 2023 | 逐级迭代 BFP + 银行家舍入 + 无冲突顺序访存 | 128–4096 点 SQNR>75dB；28nm 0.193mm²、600MHz、16.3mW@4096 |
| 连续流 radix-16（UMC 65nm） | 3 个 radix-16 蝶形（内部流水 radix-4）+ CFMA；CSD+CORDIC 无 ROM | 延迟 2.43µs、4GS/s@4096、SQNR 51.2dB |

## 4. 量化对标

### 4.1 64 点 FFT 的周期基准（专用硬件，用于校准而非要求）

| 实现 | 工艺/频率 | 64 点周期 | 结构 |
|---|---|---:|---|
| 802.11n 64/128 点处理器 | HJTC 0.18µm / 300MHz | **48** | 单蝶形 4 路并行 + 块浮点 |
| 802.11a 64 点处理器 | HJTC 0.18µm / 300MHz | **63** | 单蝶形 4 路并行 + 4 路无冲突地址 + 双乒乓 |
| 802.11n 处理器（专利 CN102063411A） | SMIC 0.13µm / 240MHz | **63**（128 点 144） | 改进基 4 + 块浮点 |
| MS1030 商用 IP | TSMC 90nm / 80MHz | **71**（延迟） | 1 point/clock，Spinor 压缩 |
| 低功耗 R8-FFT（ISCAS 2006） | TSMC 0.13µm / 20MHz | **8**（延迟，激进全并行） | R8-FFT + MAW |

**结论**：64 点 FFT 在专用硬件上 48–71 周期是常态。我们的阵列 kernel 约 300 拍/符号（差 4–6×），含胶水 12k 拍（差 170×）。**P2 的目标不是追到 71 周期，而是把"每符号总成本"从 12k 压到 ~2–4k——把胶水消灭，kernel 保持或略优化。**

### 4.2 CGRA vs ASIC 的能效/面积（给论文的叙事）

- DRRA（65nm，后布局门级）：1024 点，按 FFT 操作/单位能量，DRRA-1/2 比所有 CGRA 好 ≥2×，但**比 ASIC 差 3.45×**；按 EDP，DRRA-2 比 CGRA 好 ≥1.66×、**比专用 FFT 处理器好 ≥10.9×**。2048 点：能效约 10×、EDP 94.84× 优势。
- 工业 LTE FFT + UMTS 相关池 CGRA：39.94 GOPS/W、56.20 GOPS/mm²；两个内核定制后 49.05 GOPS/W、107.57 GOPS/mm²；ASIC 63.84 GOPS/W、90.91 GOPS/mm² → **ASIC 计算能效仅好约 1.3–1.6×，CGRA 面积效率反超，工程效率高 ≥10×**。
- CREMA：64 点基 2/基 4 从 CGRA 模板生成专用加速器，比通用 CGRA **小 4–5×、快 4×**。
- VWR2A：相对专用 FFT 加速器性能相当或更优，但孤立核能耗差距显著；价值在应用级节能。

## 5. 与 P2-RTL 原计划逐条对照

| 原计划假设 | 外部证据 | 判定 |
|---|---|---|
| R1 描述符+定序器方向 | 工业 CGRA 双层配置存储 FFT 1.55×；CONFERM 启动间隔 −46%；GPU/NPU"小 kernel 频繁启动吃亏、kernel fusion/描述符队列" | ✅ **保留并强化** |
| R1 "BFP 先软件 kernel，RTL 可选" | 专用 FFT 全部硬件 BFP，SQNR 75dB；软件 BFP 是 f[2] 107k 的主因 | ❌ **改为必做硬件** |
| R1 预期 −180~200k 主机时间、目标 260k | 与"消灭胶水"一致；但目标 260k 仍留 60k 胶水，偏保守 | ⚠️ **目标收紧到 240–250k，冲刺 220k** |
| R2 "每 tile 128 字放 64 点复数" | 128 字总量够（2 bank × 64），但会占满全部 SPAD：无 W64/常量池、无下一符号缓冲；IMEM 也未知 | ⚠️ **容量可行但工程不可用 → R2 改为 8 tile/符号全流水** |
| R2 "IMEM 512→1024 行" | 每 tile `imem[0:511]`、9 位 PC（共享架构的 2048 行不适用 tiled） | ✅ **担忧成立，保留为 R2 前置检查** |
| R2 目标 ≤180k、stretch 150k | 业界 64 点 48–71 周期；我们 29 符号 × 2k = 58k + 其他 78k ≈ 136k 可达 | ⚠️ **目标收紧到 ≤160k、stretch ≤120k** |
| 计划未提 W64 表位置 | 所有 FFT 实现都必须回答 W 放哪；我们常量池 64 字/tile | ❌ **R0 新增资源账本** |
| 计划未提 bit-reversal | 五种结构性方案；我们目前靠主机 C 转置 | ❌ **R0 新增数据顺序图** |
| 64 点 = 8×8 两级分解 | 基选择影响 >架构；8×8 是合理 radix-8 分解 | ✅ 保留 |
| 双符号批处理 core2 | 多符号/乒乓是标准做法 | ✅ 保留，R2 扩展到 16 tile 全并行 |

## 6. 修订后的方案骨架（详见 `docs/history/P2-RTL-PLAN.md` v2）

1. **P2.R0（3–5 天）**：`P2-RTL-SPEC.md` 增加三张表——①W64/常量资源账本（每 tile 常量池 64 字：W64 子表 16 字 + Q16 比例 8 字 + BFP 指数/预留 40 字）；②数据顺序图（输入自然序 → [word][tile] 转置 → stage1 → mid → stage2 → 输出自然序，标出每一步的地址生成器）；③SPAD 容量核算（每 tile 128 字 = 2 bank × 64；数据区 64 字/页可双缓冲，常量池 64 字；"单 tile 放 64 点"会占满全部 SPAD，工程不可用）。
2. **P2.R1（2–3 周）**：FFT 描述符 + 定序器 + AGU 多槽 + **BFP/SCALE 硬件微操作（必做）**；目标 `[2]+[9] ≤ 250k`，冲刺 220k。
3. **P2.R2（2–3 周）**：改为 **"FFT64 全流水模式"**——8 tile/符号 × 2 符号，IMEM 常驻微码链（stage1→mid→stage2→scale 一条链），主机只做首尾搬运；目标 ≤160k、stretch ≤120k。**不是单 tile 模式。**
4. **P2.R2-alt（可选，仅在 R2 达不到 200k 时评估）**：专用 FFT 引擎（借鉴 CREMA/DRRA2：AGU + W 生成器 + 蝶形单元），需重新做面积预算（原 +15% 可能不够）。

## 7. 证据缺口（诚实说明）

- 多数数值来自论文摘要/厂商白皮书，未逐篇精读全文；DRRA/CREMA 的性能倍数基线各不相同，不可横向拼表。
- Plasticine、CGRA-ME 的公开摘要未给 FFT 逐项数据，只能作架构机制参考。
- CEVA-XC / NXP VSPA 未公开 FFT 逐周期、W 表容量、BFP 方案；"硬件 FFT 1 符号延迟"是 CEVA 白皮书口径，非第三方实测。
- 64 点 48–71 周期是**专用 ASIC**，不是 CGRA；用它校准"下限"而非"目标"。
- 国内中文论文（ADRES 2022、BFP 2023）的 1.1–10×、SQNR 75dB 为作者自报，未经独立复现。

## 8. 主要来源

**学术 CGRA**
1. Kamalizad, Pan, Bagherzadeh, "Fast Parallel FFT on a Reconfigurable Computation Platform", SBAC-PAD 2003（MorphoSys M2）
2. Bouwens et al., "Architecture Enhancements for the ADRES Coarse-Grained Reconfigurable Array", HiPEAC 2008, LNCS 4917:66–81
3. 李世平、陈铠、陈晓东、周海斌、何国强，《基于ADRES处理器的并行FFT设计及实现》，《现代雷达》2022, 44(10):59–63
4. Shahraki Moghaddam, Paul, Balakrishnan, "Design and Implementation of High Performance Architectures with Partially Reconfigurable CGRAs", RAW 2013（reMORPH）
5. Kallapu, Stathis, Boppu, Hemani, "Configurable FFT Processor Using Dynamically Reconfigurable Resource Arrays", J. Signal Processing Systems 91(5):459–473, 2019（DRRA）
6. Kallapu et al., "DRRA-based Reconfigurable Architecture for Mixed-Radix FFT", VLSID 2023
7. Hussain, Garzia, Nurmi, "Evaluation of Radix-2 and Radix-4 FFT Processing on a Reconfigurable Platform", DDECS 2010（CREMA）
8. Zhang, Wolkotte, Smit, "Low Power Implementation of Non Power-of-Two FFTs on Coarse-Grain Reconfigurable Architectures", University of Twente（PACT XPP / Montium, FFT-1920）
9. Rivaton, Quévremont, Zhang, Wolkotte, Smit, "Implementing Non Power-of-Two FFTs on CGRA", SoC 2005
10. 东南大学 REMUS 组，《基于粗粒度可重构架构的并行 FFT 算法实现》，《东南大学学报》2013, 43(6):1174–1179；ICCSNT 2017 "An Efficient Implementation of FFT based on CGRA"
11. "Efficient FFT Implementation on a CGRA", ICMA 2020
12. 清华+中国移动, ICSP 2023（FFT-256/512 DFG + ping-pong）
13. Prabhakar et al., "Plasticine: A Reconfigurable Architecture for Parallel Patterns", ISCA 2017
14. Chin et al., "CGRA-ME: A Unified Framework for CGRA Modelling and Exploration", ASAP 2017；CGRA-ME 2.0, DATE 2024
15. "VWR2A: A Very-Wide-Register Reconfigurable-Array Architecture for Low-Power Embedded Devices", DAC 2022
16. "R-Blocks: A Reconfigurable Block-Based Architecture", ACM TRETS 2024
17. CN122064608A《面向流处理的多级缓存协同 CGRA 处理器架构》（双层配置存储，FFT 1.55×）
18. CONFERM: 面向多周期、多上下文 CGRA 的递归感知时序映射（2026 预印本，启动间隔 −46%，吞吐 2.18×）

**工业基带**
19. CEVA, "5G NR base-stations redefine the SDR paradigm"（CEVA-XC 白皮书）：前端 FFT/IFFT 全硬件、含 CP，1 符号延迟 ≈4.46µs
20. Sandbridge SB3500 / Sandblaster 2.0 用户手册；BDTI Communications (OFDM) Benchmark 认证结果（EDN 报道）
21. Tu, Yu, Iancu, Moudgill, Glassner, "On the performance of 3GPP LTE baseband using SB3500", SoC 2009
22. NXP Layerscape Access LA12xx 产品页 / LA9310 VSPA3-16（16 complex MAC/cycle @614.4MHz）
23. Tensilica ConnX BBE16 发布资料（8 路 SIMD、3 路 VLIW、1 基4 蝶形/周期、自适应范围管理）
24. Xilinx XAPP1356 "AI Engine FFT"（4096 点拆 5 引擎、sincos 省 12KB、1.85/3.7 GSPS）
25. Liu & Liu, "A High-Flexible Low-Latency Memory-Based FFT Processor for 4G, WLAN, and Future 5G", IEEE TVLSI 2019
26. 陈洋、石晶林、刘攀等，《面向5G终端基带处理的高量化信噪比FFT加速器设计》，《高技术通讯》2023, 33(9):905–915
27. "Continuous Flow 4096-Point FFT/IFFT Hardware Architecture for 5G Applications"（UMC 65nm, radix-16, 4GS/s）
28. CN116055278B（5G NR 内接收机 FFT/信道估计/均衡三级协处理器 + 级间压缩）
29. Xilinx LogiCORE LTE FFT IP（128–4096 点、4 种架构、可选缩放计划）

**64 点 FFT 基准**
30. 《802.11n系统中FFT/IFFT处理器的设计与实现》（64 点 48 周期 @300MHz）
31. 《基于802.11a的FFT/IFFT处理器设计》（64 点 63 周期 @300MHz）
32. CN102063411A《一种基于802.11n的FFT/IFFT处理器》（64 点 63 周期、128 点 144 周期）
33. MS1030 商用 FFT IP（64 点 71 周期、128 点 135 周期 @80MHz）
34. Lin, Yu, Van, "A low-power 64-point FFT/IFFT design for IEEE 802.11a WLAN application", ISCAS 2006
35. 《用于802.11p的低功耗紧凑型FFT处理器的研究》（64 点、单蝶形并行 + 块浮点）
