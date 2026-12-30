# 内核 ABI 契约（Kernel ABI Contract）

> **Contract version: 0.3.0**
> 目标：`gpcp_4x4_tiled`（api_version = 1）
> 状态：active。任何字段/布局变更必须 bump 版本并重跑 `python3 tools/check_contracts.py`。
> v0.2.0：arch 新增 FFT 描述符（0x0700）与 AGU lane 表扩 64 项；本 ABI 的参数/布局/端序约定不变。
> v0.3.0（S4 补注）：新增 §8 描述符运行时（动态 shape）与同步/一致性契约；既有参数/布局/签名不变。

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

## 8. 描述符运行时与同步/一致性契约（S4）

> 本节固化「运行期按 shape 选描述符」与「引擎 ↔ CPU 之间数据可见性」的契约，依据
> `cgracc.rtdesc`（生成 `wlbench_cgra/core/rtdesc_wifi_ldpc.h`）、
> `wlbench_cgra/core/wl_ldpc_tiled_rg.c` 与 `GPCP_RTL/compiler/targets/gpcp_4x4_tiled/runtime/cgracc_target.c`
> 的既有实现；详见 `docs/reports/S4-RUNTIME-DESC.md`。

### 8.1 描述符与动态 shape

- **注册表**（`rd_shape_t`）：`id / n / z / mb / nb / e / groups / chunk_rows / msg_words /
  base / desc / est_cycles_per_iter`。推导式（编译器 `cgracc.rtdesc` 计算并按 `expect` 与
  表头宏交叉校验）：`chunk_rows = ceil(z/row_align)*row_align`、
  `groups = mb*ceil(z/row_align)`、`msg_words = sum(layer_deg)*chunk_rows`、
  `e = sum(layer_deg)*z`。
- **运行期解析**：按 shape 键（码长 `n` 或 `Zc=z`）查 `rd_find_n/rd_find_z`；**未知 shape 必须
  拒绝**（返回 0；任务图 `rd_sched_init` 返回 -1）；`msg` 缓冲容量必须 ≥ `msg_words`（否则 init
  拒绝）；`rd_decode(shape, ...)` 是下发到通用 runner 的唯一入口。
- **同内核族切换 shape 的代价契约**：同一执行族共用 `kernel_row / kernel_cycles / kernel_deg`
  （tiled LDPC 全码长共用 `ldpcbig` 五核链 353 拍），IMEM/常量仅 `wl_tiled_rg_preheat()`
  装载一次；切换 shape 只换描述符与按组装载的 lane 表（`wl_tiled_rg_group` 内），**不重装内核、
  不需要额外屏障**。若整合方改了 `kernel_row/cycles/deg`，必须重新 `preheat`（或 `_patch(deg)`）。
- **运行期任务图语义**（`rd_job_t` / `rd_worker_t` / `rd_sched_t`）：`deps` 为事件位图
  （job i 完成 → 依赖者就绪）；`rd_sched_plan` 按 `worker->est(shape, max_iter)`（缺失时用
  `est_cycles_per_iter*max_iter`）做「最早完成 + 最少负载」分配并产出 `plan[]`/`vfinish`/
  `makespan_est`（依赖成环返回 -1）；`rd_sched_exec` 按 `plan[]` 调用
  `worker->run(ctx, shape, job)`（同步返回 0 为成功，非 0 中止），`worker->now` 非空时以其差值
  记 `job->cycles`。当前为**单线程协同模型**（`run` 同步返回，不假设并发）；多 worker 真正并行时
  共享数据一致性由整合方负责（见 §8.2 末尾）。

### 8.2 数据可见性与屏障（HAL ↔ 驱动职责边界）

| 方向 / 场景 | 机制（实现位置） | 契约 |
|---|---|---|
| CPU 写 RAM → 引擎读（AGU / DMA / 阵列） | CVA6 D$ 为写穿（WT），CPU 写直达 RAM；启动前 `fence iorw, iorw` | 直接写融合寄存器/控制寄存器前必须 fence 保序（`wl_tiled_rg.c` 的 `rg_run` 与生成桩的启动路径已内含）；调用方改 RAM 输入后由启动原语前 fence 保证可见 |
| 引擎写 RAM → CPU 读 | `rt_dcache_flush()`：CSR `0x7c1` 使能位 0→1（排空写缓冲 + 整片 D$ 失效，32 KiB ≈ 4k 拍） | 引擎写 RAM **不会**使 D$ 失效；CPU 读前必须调用。`wl_tiled_rg_decode` 每迭代后调用一次再硬判/伴随式；`wl_wifi_preheat`/bench 读回前同理 |
| 主机直写 SPAD（绕过生成桩） | `cgracc_spad_invalidate()` / `cgracc_spad_invalidate_keep_imem()` | 改写 SPAD 后调用；仅换常量并希望保留 IMEM 时用 `keep_imem` 变体 |
| DMA 同步 `upload/download` | 寄存器轮询 done（`cgracc_target.c`） | 返回 0 即完成；完成前不得复用源/目标区域；单笔 ≤ 1024 字、8B 对齐（§5） |
| DMA 异步 `download_async` | 返回前确认 start 生效（BUSY 或 done 清）；`dma_wait_fast` 收敛 | 仅当 target 声明 `move.engines.dma.download_async=true` 可用（tiled）；异步期间不得改写 SPAD 区/目标区；`upload_async` 在 tiled 为 `false`（未实现） |
| 阵列异步 `run_row_async` / `array_wait` | 写 `NUM_CYCLES[31]=start`，行号 `row ≤ 0x1FF`（512 行）；`array_wait` 轮询**同址** | `array_wait` 收敛前不得再次启动或改写其输入 SPAD；`row > 0x1FF` 返回 -1；同址 store→load 保序（CVA6 NR_NI） |
| 异步能力开关 | target `model.yaml` 声明（S3：`time_model.async_launch`、`dma.upload_async/download_async/issue_cycles`） | 编译器 `socsched` 的 `Caps` 按声明裁剪；未声明一律按同步占满建模 |

- **一致性边界**：本 SoC 无 L2/互联缓存一致性，RAM 共享全部依赖上表显式维护；
  多核/多 worker 并发访问共享 RAM 时由整合方保证一致（non-cacheable 区或各自 `rt_dcache_flush`）；
  描述符运行时单线程协同模型下按上表串行保序即可。
- **描述符切换开销口径**：`rd_find_n/z` 为 3 项线性查表（O(ND)，微秒级）；同内核族切 shape 无
  IMEM/常量重装；跨内核族须先 `preheat`（按 HAL 实测计入）。bench 记录查表拍数与各 shape 解码
  实测拍数（`docs/reports/S4-RUNTIME-DESC.md`）。

## 9. 版本与变更

- `api_version`（target model.yaml）= **1**，本契约版本 = **0.1.0**。
- 任何参数布局、Q 规则、HAL 函数签名、SPAD 分区规则变更，必须 bump minor/major 并更新 `arch.yaml` / `bench.md`。
- 变更后必须重跑：`python3 tools/check_contracts.py` + 对应 E0/E1 门禁。
