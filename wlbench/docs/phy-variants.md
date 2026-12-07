# PHY 变体

wlbench 提供两种 PHY 变体：浮点与 Q16 定点。两者共享相同的结果字布局（244 字、schema 4）
与单位，差异是数值精度**与本期功能边界**：只有浮点变体跑 NR 满带宽 + LDPC。

> **本期明确边界**：Q16 定点变体仍是 K=7 卷积码 + Viterbi 主路径，**暂不支持 NR 满带宽**。
> 该变体的 `phy_ldpc_ops` / `phy_ldpc_iters` 恒为 0，`ref_model.py` 会把它记为
> `[WARN] Q16 变体暂不支持 NR 满带宽`（结果字 flags bit1 识别），**不进门禁、也不静默通过**。

## 编译选择

| 变体 | 选项 | 源文件 | 函数 |
|---|---|---|---|
| 浮点（默认，NR 满带宽 + LDPC BG2） | 默认 | `src/wl_phy.c` | `wl_phy_prepare` / `wl_phy_rx` / `wl_phy_link` |
| LDPC 唯一内核（两变体共用重负载部分） | — | `src/wl_ldpc.c` | `wl_ldpc_encode` / `wl_ldpc_decode` |
| Q16 定点（卷积码，暂不支持 NR 满带宽） | `make WL_PHY_Q16=1` | `src/wl_phy_fixed.c` | `wl_q16_link` |

`WL_PHY_Q16` 是唯一的变体选择开关。主机与被测后端必须使用相同选项，否则
结果字不可能逐值一致。结果字 flags 的 bit1 标记 Q16 模式。

**变体产物分目录**：浮点输出到 `build/`，Q16 输出到 `build/q16/`
（`make WL_PHY_Q16=1` 自动切换，`make clean` 一次清两套）。这是刻意的：两种变体的
源文件集与 `CFLAGS` 不同但目标同名，若共用目录，先浮点后切 Q16 会因 mtime 判定被
跳过编译、静默复用浮点二进制，Q16 回归随之失真。

## 数值口径

- 浮点链路使用 `src/wl_math.h` 中的自实现原语（sqrt/log10/exp），不链接 libm。
- 定点链路使用 Q16 定标、整数 FFT 与查表近似；相位/增益的定标在头文件注释中给出。
- 两条路径都以 PCG32 生成的比特与噪声为输入；同一 seed 下激励逐值相同。
- 所有 Makefile 保持 `-ffp-contract=off`，避免不同编译器的融合乘加差异。

## 自检判据

`make phy` 覆盖 FFT 对拍、星座功率、AWGN BER、LDPC 编解码回环、11 点 BLER 单调性与
273 PRB 满带宽单链路，跑的是浮点参考路径；
`make WL_PHY_Q16=1` 构建定点主机并用 `--repeat` 做逐值一致性验证，重负载算子自检
（`make heavy`）两条路径共用。跨变体的结果比对使用分档容差（见
`docs/correctness.md`），而不是逐值相等。`make test` 默认检查浮点路径。
