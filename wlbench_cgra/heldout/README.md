# P2.G0 held-out 用例集（冻结）

> 2026-12-25 冻结。用途：测量 cgracc 对**未手工优化函数**的通用编译能力。
> 跑法：`python3 tools/p2g0_generality_audit.py`（WSL）。

## 规则

1. **不删、不改语义**：已冻结的函数保持原名、原签名、原语义；只能新增版本（`_v2`）并单独记账。
2. 新增/修改必须同步 `tools/p2g0_generality_audit.py` 的 `SUITE` 与 `docs/history/P2-GENERALITY-PLAN.md`。
3. 本目录函数只用于编译性审计，不参与产品构建；性能由 G3 的迁移核另行测量。

## 文件

| 文件 | 类别 | 函数数 |
|---|---|---:|
| `wl_heldout_dsp.c` | DSP / 定点向量 | 10 |
| `wl_heldout_matrix.c` | 矩阵 / 线性代数 | 4 |
| `wl_heldout_bitfield.c` | 位域 / 打包 | 6 |
| `wl_heldout_comm.c` | 通信 PHY 片段 | 6 |
| `wl_heldout_control.c` | 控制流 / 选择 / 结构体 | 5 |

另有 5 个既有源文件（17 函数）由审计脚本一并扫描：`core/wl_bitops.c`、`core/wl_map_blk.c`、`core/wl_viterbi.c`、`core/wl_fft_blk.c`、`core/wl_scalar_blk.c`。
