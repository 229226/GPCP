# 内核 ABI 契约（Kernel ABI Contract）

> **Contract version: 0.3.0**
> 目标：`gpcp_4x4_tiled`（api_version = 1）
> 状态：active。任何字段/布局变更必须 bump 版本并重跑 `python3 tools/check_contracts.py`。
> v0.2.0：arch 新增 FFT 描述符（0x0700）与 AGU lane 表扩 64 项；本 ABI 的参数/布局/端序约定不变。

## 1. 范围

本契约定义 **C 内核 ↔ cgracc 主机桩 ↔ CGRA RTL/HAL** 之间的调用约定：
参数类型、量化格式、SPAD 布局、上传/运行/下载顺序、字节序、对齐和 manifest 字段。

不定义：具体算子的算法、调度策略（见 `compiler.md`）、benchmark 结果字（见 `bench.md`）。

## 2. 调用模型

主机只能通过以下 HAL 入口访问 CGRA（实现位于 `GPCP_RTL/compiler/targets/gpcp_4x4_tiled/runtime/cgracc_target.c`）：

```c
int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words);
int cgracc_target_upload_bcast(uintptr_t base, uint32_t local_word,
                               const uint32_t *src, uint32_t words);
int cgracc_target_run(uintptr_t base, const uint64_t *prog,
                      uint32_t prog_words, uint32_t cycles);
int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words);
int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t row);
int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles);
int cgracc_target_reg_write(uintptr_t base, uint32_t reg, uint32_t value);
```

标准调用顺序：

1. 按 `<K>_IN_P<n>_Q` 量化输入数组 → 写进 `<K>_IN_P<n>_BASE` 起的 `<K>_IN_P<n>_WORDS` 个 SPAD 字；
2. 标量参数写进 `<K>_SCALAR_BASE`（共 `<K>_SCALAR_WORDS` 个）；
3. 常量区（全局常量表/常量/返回字）只在第一次调用或换内核后上传一次；
4. 按 `<K>_seg_offset` / `<K>_seg_cycles` 逐段装载 IMEM 并启动，SPAD 跨段保持；
5. 从 `<K>_OUT_P<n>_BASE` 读回 `<K>_OUT_P<n>_WORDS` 个字，按 `<K>_OUT_P<n>_Q` 还原。

`cgracc_target_run` 的 `prog_words` 是 **64-bit 槽数**；`cycles` 不得超过目标单次 run 上限（tiled：512 拍/段，见 `arch.yaml`）。HAL 返回值 0 = 成功，非 0 = 失败；失败由生成桩累加到 `cgracc_stub_err`。

## 3. 参数类型与编码

| C 参数类型 | 线上格式（SPAD 32-bit 字） | 编码/还原 | 备注 |
|---|---|---|---|
| `double*` | 每个元素 1 个 `int32_t` | `round(x * 2^Q)`，Q 由编译器按元素区间选择；下载 `(int32)u * 2^-Q` | 主通路；精度按 kernel Q 表 |
| `float*` | 每个元素 1 个 IEEE-754 binary32 位型 | `float` ↔ `uint32` 位型直传 | 仅 `--float32` 目标/核 |
| `i16*` | 每个元素 1 个 `int32_t`（符号扩展） | 原始整数，不做 Q | 位域/整数核 |
| `i32*` | 每个元素 1 个 `int32_t` | 原始整数，不做 Q | 位域/整数核 |
| `double` / `float` 标量 | 1 个 32-bit 字 | 同指针元素的 Q / fp32 规则 | 出现在 `<K>_SCALAR_BASE` |
| `i16` / `i32` / `i8` 标量 | 1 个 32-bit 字 | 原始整数 | 符号扩展 |
| `i64` 标量 | 2 个 32-bit 字（lo, hi） | 小端拼接 | 仅编译器生成的拆分路径 |
| `i1` 布尔 | 1 个 32-bit 字 | 0 / 1 | 用于 `inverse` 等标志 |

不支持：`opaque ptr` 参数、含 i64/指针字段的结构体主机搬运、非 void/非 double/float/i32 返回值（`eligible()` 直接判 host）。

## 4. SPAD 布局

内核的 SPAD 地址是 **字索引**（`ld/st` 的 `imm` 一致），不是字节地址：

```
[in_base, split)       动态前缀：输入数组 + 标量 + 局部 scratch，每次调用重传
[split, in_end)        常量区：全局常量表/常量/返回字，第一次调用后常驻
输出区间                按真实 out/return/inplace 区间下载（可能多段）
```

- 常量区上传一次后常驻；主机若绕过生成桩直接改写 SPAD，必须调用 `cgracc_spad_invalidate()` 使缓存视图失效。
- 批量调用同一内核时可调用 `cgracc_prime_<K>()` 预热常量。
- 输出下载区间允许从偶数地址开始：HAL 按 8B 拍搬运，起点向下取偶，多读一个字再由桩按原地址取值。

## 5. 字节序与对齐

- **Little-endian**（CVA6/RISC-V，AXI 数据按 8B beat）。
- SPAD 字 = 32 bit；微码槽 = 64 bit；`i64` 按 `lo, hi` 两个 32-bit 字存放。
- RAM 源/目标地址必须 **8 字节对齐**（AXI 复制引擎要求）；SPAD 字数跨度按偶数补齐。
- 单次 DMA 长度上限 **1024 字**（`DMA_MAX_WORDS`），超过由主机桩分块。

## 6. tiled 私有 SPAD 特别规则

- 每 tile：**2 bank × 64 字 = 128 字**；全阵列 16 × 128 = 2048 字。
- 编译器对每个数组实例使用 `addr = base + 128 * instance`，确保 `addr[10:7]` 等于 PE/tile 号。
- 一个 PE **只能**访问自己 tile 的 128 字；跨 tile 数据只能走 `link`（1 拍寄存）。
- SPAD 读是 **registered**：`ld` 结果下一拍可用（`op_latency.ld = 2`）。
- 广播常量用 `cgracc_target_upload_bcast`：同一 `(bank, word)` 一次写全部 16 tile。

## 7. `kernels.h` / `manifest.json` 字段

每个内核在 `kernels.h` 中必须导出：

| 宏/字段 | 含义 |
|---|---|
| `<K>_PES` | 阵列 PE 数（tiled=16） |
| `<K>_SEGMENTS` / `<K>_SEG_ROWS` / `<K>_SEG_CYCLES` / `<K>_SEG_OFFSET` | 段数、每段起始行/拍数/微码偏移 |
| `<K>_IN_P<n>_BASE` / `_WORDS` / `_Q` | 第 n 个输入指针的 SPAD 起始、字数、Q |
| `<K>_OUT_P<n>_BASE` / `_WORDS` / `_Q` | 输出指针的 SPAD 起始、字数、Q |
| `<K>_SCALAR_BASE` / `_SCALAR_WORDS` / `_scalar_q[]` | 标量区与每标量 Q |
| `<K>_prog[]` / `<K>_prog_words` | 64-bit 微码槽数组与槽数 |

`manifest.json` 每条内核记录：`name`, `sig`, `segments`, `inputs`, `input_words`, `outputs`, `output_words`, `scalars`。`partition.json` 每条函数记录：`name`, `kind`（kernel/host）, `reason`, `blockers`, `features`, `calls`, `stub`。

## 8. 版本与变更

- `api_version`（target model.yaml）= **1**，本契约版本 = **0.1.0**。
- 任何参数布局、Q 规则、HAL 函数签名、SPAD 分区规则变更，必须 bump minor/major 并更新 `arch.yaml` / `bench.md`。
- 变更后必须重跑：`python3 tools/check_contracts.py` + 对应 E0/E1 门禁。
