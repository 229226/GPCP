# 重负载算子

重负载算子独立于主链路运行，用于宽 FFT、LDPC BG2 与 MMSE MIMO 的可复现记账。
运行期用 `--heavy on` 开启，`--heavy-only` 选择分项；不再存在编译期开关。

## 算子与工作点

| 算子 | 输入 | 工作点参数 | 输出 |
|---|---|---|---|
| 宽 FFT | 确定性随机复数序列 | `--heavy-fft`（默认 **8192**） | 操作数与 FNV 校验和 |
| LDPC BG2 | 标准基矩阵 + 噪声比特 | **Zc=208**（K=2080/N=10816/E=40976）；`--heavy-ldpc`、`--heavy-iter`、`--heavy-ldpc-snr`、`--heavy-schedule` | 边数、误码数、校验和 |
| MMSE MIMO | 确定性信道矩阵 | `--heavy-mimo-trials`、`--heavy-mimo-nrx`、`--heavy-mimo-ntx`、`--heavy-mimo-snr` | 操作数、符号错误率、校验和 |

BG2 基矩阵由 `tools/ldpc_bg2_table.py` 中的 3GPP 标准表提供；
`tools/gen_ldpc_bg2.py` 生成 `include/wl_ldpc_bg2.h`，
`make ldpc-golden`（`tools/ldpc_golden.c`）生成 `include/wl_ldpc_golden.h` 的两个工作点 FNV。

## 与主链路的分工（去重后为何不是重复劳动）

主链路吸收 FFT/LDPC 后，重负载算子改跑**不重叠的工作点**，逐项论证：

| 算子 | 主链路 | heavy | 独立价值 |
|---|---|---|---|
| FFT | 4096 点（273 PRB 上限），radix-2，每 slot 14 符号 | **8192 点**，含 mixed-radix 非 2 幂点（1200/1536） | 8192 超出主链路最大工作点；混合基走另一条代码路径 |
| LDPC | BG2/**Zc=80**（K=800, E=15760），LLR 来自真实 OFDM 均衡 | BG2/**Zc=208**（K=2080, E=40976），LLR 来自 AWGN 模型 | 单码字 2.6×、边数 2.6×；同一内核不同提升因子，算的是不同规模的图 |
| MIMO | 逐 RE 单抽头 MMSE 合并（2×2 rank 自适应） | 4×4 复数矩阵求逆 `hc_inv` + 32 试次 + SER | 算子层级不同（标量合并 vs 矩阵求逆） |

因此 `WL_HEAVY_VERSION` 由 1 升到 **2**，防止旧工作点的 golden 被误判为通过。

## 结果字

`--heavy-result FILE` 写自描述结果字：magic `WLHV`、版本、长度、字段数、配置哈希、
seed，随后是 FFT / LDPC / MIMO 三段算子统计。布局常量与字段名定义在
`include/wl_heavy.h`；`testbench/heavy_check.py` 与 `eval/score.py` 按字段名读取。

所有输入由同一个 `--seed` 驱动，结果逐值可复现。周期与能量由运行方在计时区测量，
通过评分器 CLI 提供，benchmark 内部不记录周期。

## 校验和

校验和采用 FNV-1a 32 位变体，覆盖算子输入与输出的关键字；`make heavy-golden`
在算法变更后重建 `testbench/heavy_golden.txt`。Golden 头部包含版本与长度断言，
防止旧布局被误用。
