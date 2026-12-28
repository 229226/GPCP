# 待用户确认的重大硬件修改决策

> 自动循环期间，任何需要改 RTL / SPAD / AGU / DMA / 阵列规模或改变 bit-exact 契约的方案，先记录在此，不得自行实施。用户确认后再执行。

## H-01 LDPC post 缓冲驻留（SPAD 扩容）

- 背景：LDPC 译码 post 缓冲 4,160×4B = 16.6KB > 当前 SPAD 8KB，42 层只能逐层 gather→kernel→scatter；
  LDPC 内部 profile：gather 30.5% + scatter 31.4% = 61.9% 搬运等待、kernel 仅 7.4%（慢路径稳态）。
- 收益预估：SPAD ≥16.6KB 可使 post 全驻留，LDPC 窗口 51k 拍中约 20–25k 搬运可省（NR 整链约 −15~20k）。
- 风险：SPAD 容量/布局属架构变更，影响面积/时序，需重综合+STA（nangate45/2ns，面积 ≤+5%、fmax ≥500MHz 门禁）。
- 建议：优先做 16KB SPAD 评估（含 bank 组织与 fmax 影响）。

## H-02 AGU 多层描述符/层队列

- 背景：小层每层固定 AGU 配置+轮询+描述符启动开销；AGU 忙但总线仅 40%，属逐层串行延迟而非带宽。
- 收益预估：多层合并（4 层/批，deg≤6 每层 1.9KB）可让 [6] 窗口 69k→50–55k，CGRA 41%→52–56%。
- 风险：AGU/DMA 硬件队列与序列器改动，需 RTL+综合 STA。
- 建议：软件可先做 4 层/批原型（用现有 AGU lane 表）；若受 lane 表 32 项限制再动硬件。

## H-03 FFT64 kernel 首装移入 boot（非硬件）

- 背景：TX/RX FFT64 窗口各含约 8k 拍 `wl_tslice_fft8_spad()`/cmul 首装。
- 方案：在 `wl_state_init`（boot，实际运行口径已排除）预装 FFT 串链。
- 风险：只改善「实际运行」口径会计，不改变含仿真门禁总拍数；需用户确认口径是否允许 boot 预装。
- 建议：若你认可 boot 预装语义，可实施（预计实际运行口径 −7~8k，门禁不变）。

