# S4 — 描述符运行时 + 动态 shape（WiFi LDPC 三码长单镜像，运行期查表）

> 路线图：`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md` §3 S4 / §8 第 12 条（对应 C3 原规划）。
> 交付：`cgracc/cgracc/rtdesc.py`（描述符注册表 + 运行期任务图调度器生成）、
> `cgracc/workloads/wifi_ldpc_shapes.json`、`wlbench_cgra/core/rtdesc_wifi_ldpc.h`（生成物）、
> `GPCP_RTL/sw/soc/bench/wlbench_wifi_ldpc_rtdesc.c`（单镜像多 shape 差分台）、
> `GPCP_RTL/tools/checks/check_wifi_ldpc_rtdesc.py`；契约补注 `docs/contracts/abi.md` §8。

## 0. 一句话

把「同族内核 × 多码长」从**一 shape 一镜像**（此前 N648/N1296/N1944 三份表头、三个 bench、
各自编译）变成**一份注册表 + 一个镜像**：编译器由基图元数据推导各 shape 的
groups/msg_words/边数并校验，生成「描述符注册表 + 运行期查表 + 任务图调度器」C 头；
WiFi 11be LDPC 三个码长（Z=27/54/81）在**同一二进制**里运行期选描述符解码，
**9/9 用例（3 shape × max_iter 1/2/3）对通用 golden 逐位一致**，切换（查表）开销实测
**15.2 拍/次**。

## 1. 目标与验收对照

| 路线图 S4 目标 | 本轮交付 | 证据 |
|---|---|---|
| descriptor-driven、多码长不重编译 | `rtdesc` 生成 `rd_shapes[]` 注册表 + `rd_find_n/z` 运行期查表 + `rd_decode`；bench 循环注册表，无按码长分支 | `rtdesc_wifi_ldpc.h`、bench 源码（`test_s4_rtdesc.py` 断言无 `#if`/码长常量） |
| 运行期调度（task graph、事件/负载均衡） | `rd_job_t`（`shape_n` 运行期解析、`deps` 事件位图）+ `rd_worker_t`（`est/run/now`）+ `rd_sched_init/plan/exec`（最早完成/最少负载分配、依赖成环拒绝） | `test_s4_rtdesc.py` 可执行 harness（2 worker 均衡、事件先后、时钟钩子、拒绝分支）；bench 9 job 走调度器 |
| DMA 屏障/缓存维护/一致性 HAL 契约明确 | `docs/contracts/abi.md` 新增 §8（描述符与动态 shape 语义 + 可见性/屏障职责表 + 一致性边界） | `abi.md` §8、`check_contracts.py` PASS |
| **验收：同一内核 ≥2 shape bit-exact、无需重编译；切换开销可测** | **3 shape × 3 max_iter 全 0 diff**（单镜像 `wlbench_wifi_ldpc_rtdesc`）；查表开销 768 次 / 11,643 拍 = **15.2 拍/次** | RTL 门禁 `run-wlbench-wifi-ldpc-rtdesc` PASS（§4） |

## 2. 编译器：`cgracc.rtdesc`

### 2.1 规格（最小元数据 + 编译器推导）

`cgracc/workloads/wifi_ldpc_shapes.json` 每个 shape 只给：`id / n / z / layer_deg / 表头名 /
基图表头与符号 / expect`；共用 `mb=12, nb=24, row_align=16` 与内核参数
（`lanes=8, tdst=128, kernel_row=0, kernel_cycles=353, kernel_deg=8, msg_burst=1`）。
编译器推导（全部写入注册表）：

```
chunk_rows = ceil(z / row_align) * row_align
groups     = mb * ceil(z / row_align)
msg_words  = sum(layer_deg) * chunk_rows
e          = sum(layer_deg) * z
est_cycles_per_iter = groups * kernel_cycles      # 仅调度估算（算力下界）
```

| shape | n | z | chunk_rows | groups | msg_words | e | 描述符来源 |
|---|---:|---:|---:|---:|---:|---:|---|
| n648 | 648 | 27 | 32 | 24 | 2,816 | 2,376 | 注册表生成 `rd_desc_n648`（该表头无 desc） |
| n1296 | 1,296 | 54 | 64 | 48 | 5,568 | 4,698 | 表头自带 `wl_wifi1296_desc` |
| n1944 | 1,944 | 81 | 96 | 72 | 8,256 | 6,966 | 表头自带 `wl_wifi1944_desc` |

校验（任一失败即 `ValueError` 并汇总原因）：`n == nb*z`、`len(layer_deg) == mb`、
`deg <= kernel.lanes`、`z>0`、`row_align` 2 的幂、`expect`（groups/msg_words/e）与推导一致
（防规格与已生成表头脱节）、id/n/z 与表头/符号不重复。`test_s4_rtdesc.py` 覆盖 8 类坏规格。

### 2.2 生成物 `wlbench_cgra/core/rtdesc_wifi_ldpc.h`（294 行，自包含）

- 基图头在同 TU 里逐个 include 并 `#undef WIFI_LDPC_*`（三份基图定义同名宏）；
- `rd_shape_t`：`id / n / z / mb / nb / e / groups / chunk_rows / msg_words / base / desc /
  est_cycles_per_iter`；`rd_shapes[3]`；`RD_MAX_N=1944 / RD_MAX_MSG_WORDS=8256 / RD_MAX_E=6966`；
- `rd_find_n(n)` / `rd_find_z(z)`：运行期查表（未知返回 0）；`rd_decode(sh, llr, msg, max_iter,
  cw, syndrome_ok)`：`wl_tiled_rg_decode(sh->desc, ..., sh->n, ...)` 单一下发口；
- **运行期任务图调度器**（纯 C11 + `<stdint.h>`，无 libc）：
  - `rd_job_t`：`shape_n`（运行期 shape 键）/ `shape`（解析结果）/ `deps`（事件位图）/
    `arg` / 输出 `worker/vfinish/cycles/n_iter/done`；
  - `rd_worker_t`：`est(shape, max_iter)`（缺省用 `est_cycles_per_iter × max_iter`）/
    `run(ctx, shape, job)`（同步，返回 0 成功）/ `now(ctx)`（可选时钟钩子）；
  - `rd_sched_init`：按 `shape_n` 解析描述符；未知 shape、`msg_cap_words < msg_words`、
    依赖越界、空 worker / 超上限（16 job / 4 worker）均返回 -1；
  - `rd_sched_plan`：按 `deps` 就绪判定 + 「最早完成、并列取小 worker/job 号」做负载均衡分配，
    产出 `plan[]` / 各 job `vfinish` / `makespan_est`；依赖成环返回 -1；
  - `rd_sched_exec`：按 `plan[]` 调 `worker->run`；有 `now` 钩子时记录实测拍数。

CLI：`python3 -m cgracc.rtdesc --spec workloads/wifi_ldpc_shapes.json --out <header>`；
Makefile 重生成规则挂在 `rtdesc.py` / 规格 / 三个 lane 表头变更时。

## 3. 运行期：单镜像多 shape 差分台

`GPCP_RTL/sw/soc/bench/wlbench_wifi_ldpc_rtdesc.c`（**无按码长分支**，只 `#include
"rtdesc_wifi_ldpc.h"`）：

1. 计时 `rd_find_n`（256 轮 × 3 shape = 768 次）→ 切换（查表）开销；
2. 动态 shape 校验：`rd_find_n(1234/0) == 0`、`rd_find_z(z) == &rd_shapes[s]`；
3. `wl_tiled_rg_preheat()` 一次（`ldpcbig` 内核/常量常驻，**三 shape 共用**，切换不重装）；
4. 构造 3 shape × `max_iter` 1/2/3 = **9 个 job**（只填 `shape_n` 与 `arg`），
   `rd_sched_init/plan/exec`（1 worker = `rt_worker_run`：`rd_decode` → 通用 golden
   `wl_wifi_gen_decode` 对拍 post/cw/迭代数，并 `rdcycle` 记实测拍数）；
5. 结果区写 `n_shapes / stub_err / 查表拍数 / sched 信息 / rt_err / 各 shape 元数据与每用例
   post_diffs/cw_diffs/it_hw/it_gold/cycles`，结尾 `0x600D`。

与旧三个差分台（`wlbench_wifi_ldpc_iter_bm`、`wlbench_wifi_ldpc_1296`、`wlbench_wifi_ldpc_1944`）
的差别：旧者各自只编一个码长的表头/描述符；本 bench 单镜像内运行期换描述符，
bench 源码里不出现任何码长常量或条件分支（`test_s4_rtdesc.py` 锁定）。

## 4. 门禁与实测（`run-wlbench-wifi-ldpc-rtdesc`）

命令：`make -C GPCP_RTL/sim/soc run-wlbench-wifi-ldpc-rtdesc`（日志
`docs/reports/logs/S4-rtdesc-gate.log`，dump `docs/reports/data/S4-wifi-ldpc-rtdesc-dump.txt`）。
**PASS**：`n_shapes=3 stub_err=0 rt_err=0 sched_jobs=9 magic=0x600d`。

### 4.1 逐位一致（post / cw / 实际迭代数，3 shape × 3 max_iter = 9/9 全 0 diff）

| shape (Z, groups, msg_words) | max_iter | post_diffs | cw_diffs | it_hw / it_gold | 实测拍数 | 每迭代 |
|---|---:|---:|---:|---|---:|---:|
| 648 (27, 24, 2,816) | 1 | 0 | 0 | 1 / 1 | 335,178 | 335,178 |
|  | 2 | 0 | 0 | 2 / 2 | 606,263 | 303,131 |
|  | 3 | 0 | 0 | 3 / 3 | 881,894 | 293,964 |
| 1296 (54, 48, 5,568) | 1 | 0 | 0 | 1 / 1 | 653,608 | 653,608 |
|  | 2 | 0 | 0 | 2 / 2 | 1,203,990 | 601,995 |
|  | 3 | 0 | 0 | 3 / 3 | 1,737,513 | 579,171 |
| 1944 (81, 72, 8,256) | 1 | 0 | 0 | 1 / 1 | 979,571 | 979,571 |
|  | 2 | 0 | 0 | 2 / 2 | 1,786,675 | 893,337 |
|  | 3 | 0 | 0 | 3 / 3 | 2,571,749 | 857,249 |

- 逐组归一：3 迭代口径下 **648 12,248 / 1296 12,066 / 1944 11,906 拍/组·迭代**（三码长一致，
  说明描述符切换未引入额外按组成本）；内核算力仅占 `353/≈12,000 ≈ 3%`，瓶颈与既有认知一致
  在 AGU gather/scatter（与 S3.1 的结论同向）。
- 首迭代比边际迭代贵 ≈60k 拍（648：335k vs 边际 ~273k；1296：654k vs ~542k；1944：980k vs
  ~796k）——含一次性 msg 清零/表缓存冷启动，未被 S4 建模（见 §6）。

### 4.2 切换开销（可测）

- **描述符查表**（`rd_find_n`，3 项线性扫描）：768 次 / 11,643 拍 = **15.2 拍/次**；
  相对一次解码（0.3M–2.6M 拍）可忽略。
- **同内核族切 shape 无需重装**：三码长共用 `ldpcbig` 五核链（`kernel_row=0/cycles=353/deg=8`），
  IMEM/常量 `wl_tiled_rg_preheat()` 只在 bench 开头装一次；lane 表由 `wl_tiled_rg_group`
  按组从描述符装载，故切 shape 不需要额外屏障/重载（契约见 `abi.md` §8.1）。
- 跨内核族切换需要重做 `preheat`（本族不涉及）；`est_cycles_per_iter = groups*353` 仅用于
  调度排序/均衡估算，**未校准**（9 job 的 `makespan_est = 304,992` vs 实测总解码 ≈10.76M 拍，
  差 ≈35×，因其只含算力下界、不含 AGU/搬运/迭代开销）。

## 5. 契约补注（`docs/contracts/abi.md` §8，不改既有签名/布局）

- §8.1 描述符与动态 shape：注册表字段/推导式、`rd_find_*` 未知 shape 拒绝、`msg` 容量 ≥
  `msg_words`、同内核族切换语义（不重装内核/无额外屏障）、任务图调度器语义（`deps`/`est`/
  `plan`/`exec`/单线程协同模型）。
- §8.2 数据可见性与屏障：CPU 写→引擎读（WT + `fence iorw, iorw`）；引擎写 RAM→CPU 读
  （`rt_dcache_flush()`，0x7c1 使能位 0→1，≈4k 拍，`wl_tiled_rg_decode` 每迭代一次）；
  主机直写 SPAD（`cgracc_spad_invalidate[_keep_imem]`）；DMA 同步/异步（`download_async`+
  `dma_wait_fast`；tiled 无 `upload_async`）；阵列异步（`run_row_async` 行号 ≤0x1FF、
  `array_wait` 同址轮询、未收敛不得改输入）；一致性边界（无 L2/互联一致性；多 worker 并行
  由整合方负责，当前 runtime 为协同单线程模型）。
- `docs/contracts/compiler.md` 同步 S4 条目；`tools/check_contracts.py` **PASS**。

## 6. 测试与验证证据

- `cgracc/tests/test_s4_rtdesc.py`：**8 passed**
  1. 基图元数据推导（3 shape 的 chunk/groups/msg_words/e/est）与 `expect` 交叉校验；
  2. 坏规格拒绝 8 类（n≠nb*z、layer_deg 长度、deg>lanes、expect 脱节、重复 id/n/表头、缺字段）；
  3. 生成头结构（guard/宏/648 desc 生成/查表/调度器符号/`#undef` 三次）；
  4. 提交的 `rtdesc_wifi_ldpc.h` 与生成器**逐字一致**；
  5. CLI 重生成一致；
  6. bench 注册表驱动（无 `#if`/码长常量/具体码长表直引）；
  7. gcc host harness #1：`rd_find_n/z`（含未知返回 0）、648 描述符字段、`rd_decode` 把
     `desc/n/max_iter/syndrome_ok` 原样交给 runner、空 shape 返回 0；
  8. gcc host harness #2：2 worker 负载均衡（4 独立 job → worker `[0,1,0,1]`、makespan 200）、
     事件依赖（deps 位图 → 依赖者后调度且 `vfinish ≥ dep + cost`、执行序 dep 在前）、
     `now` 时钟钩子记 50 拍、拒绝分支（未知 shape / msg 容量不足 / 超 16 job / 无 worker /
     依赖越界 / 依赖成环 plan=-1）。
- 全量 `pytest tests -q`：**344 passed / 11 failed / 98 subtests**（11 项为 master 既有基线失败，
  与 S1–S3 各轮一致，非本轮引入）。
- 既有生成物未变：仅新增 `rtdesc_wifi_ldpc.h` / bench / checker；`wl_fft256_xfer_gen.inc`、
  `s3_viterbi_step.h`、`kernels.h`/`host_stubs.c` 无 diff（门禁构建虽因新增 `.py` 触发一次
  emit，产物逐字一致）。

## 7. 局限与下一步

1. **调度器接真链只用了单 worker**：SoC 上只有一块阵列，9 个 job 顺序执行；2 worker 负载均衡
   与事件排队由 host harness 验证（模型正确但未在 RTL 上并行——需要第二个真实引擎/多核）。
   当前 `rd_sched_exec` 是协同单线程（`run` 同步返回），不是抢占/异步运行时。
2. **`est` 未校准**：`groups × kernel_cycles` 是算力下界估算（与实测差 35×），只用于排序/均衡；
   接 S1/S2 标定（每组 AGU 搬运 ≈11.6k 拍、首迭代额外 ≈60k）后可做有意义的运行期负载决策。
3. **覆盖范围到 WiFi LDPC 族（多码长/Zc）**：多 PRB（LTE 链）与 NR LDPC 多 Zc 未接入；同机制
   可扩（NR runner 签名/表结构不同，需要各自的 `run_symbol`/表头/基图符号规格）。
4. **表与驱动本体仍手写/外部工具生成**：三个 lane 表由 `wlbench_cgra/tools/gen_wifi_lanes.py`
   生成，`wl_tiled_rg_decode` / `wl_ldpc_tiled_rg.c` 仍是手写通用 runner；`rtdesc` 只负责
   注册表推导/校验/调度器与 648 的描述符补全。把表生成并进 `cgracc`（由基图直接出表 + 注册表）
   是后续（与 S1 的 `xfer_gen` 合流）。
5. **切换开销只度量了查表**：首次 `preheat`（IMEM/常量装载）在计时外；跨内核族切换成本需单独
   门禁量化（S3.1 已测得 `_preheat` 为同步跑一次全链）。

## 8. 文件清单

| 文件 | 变更 |
|---|---|
| `cgracc/cgracc/rtdesc.py` | 新增：shape 规格解析/推导/校验 + 注册表与运行期调度器 C 头生成 + CLI |
| `cgracc/workloads/wifi_ldpc_shapes.json` | 新增：WiFi LDPC 三码长规格（最小元数据 + expect） |
| `wlbench_cgra/core/rtdesc_wifi_ldpc.h` | 新增生成物（294 行：注册表 + 查表 + `rd_decode` + 调度器） |
| `GPCP_RTL/sw/soc/bench/wlbench_wifi_ldpc_rtdesc.c` | 新增：单镜像多 shape 差分台（9 job 走调度器） |
| `GPCP_RTL/tools/checks/check_wifi_ldpc_rtdesc.py` | 新增：门禁结果校验（9 用例 + 元数据 + 查表/sched 字段） |
| `GPCP_RTL/sw/soc/Makefile` | 新增 `wlbench_wifi_ldpc_rtdesc` 目标 + `rtdesc_wifi_ldpc.h` 重生成规则 |
| `GPCP_RTL/sim/soc/Makefile` | 新增 `run-wlbench-wifi-ldpc-rtdesc` 门禁 |
| `cgracc/tests/test_s4_rtdesc.py` | 新增 8 项（含两个 gcc harness） |
| `docs/contracts/abi.md` | 新增 §8（描述符运行时 + 同步/一致性契约）；原 §8 顺延为 §9 |
| `docs/contracts/compiler.md` | 新增 S4 条目 |
| `docs/reports/logs/S4-rtdesc-gate.log`、`docs/reports/data/S4-wifi-ldpc-rtdesc-dump.txt` | 门禁日志与结果 dump |
| `docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`、`docs/reports/COMPILER-BACKLOG.md`（CB-11）、`docs/reports/COMPILER-ROADMAP.md`、`docs/INDEX.md`、`cgracc/README.md` | 账本与索引 |
