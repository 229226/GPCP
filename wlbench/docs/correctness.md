# 正确性判定

## 单一来源

结果字段的下标、名称、单位与容差类别来自 `include/wlbench.h` 的 enum 与行尾元数据
注释，由 `tools/gen_contract.py` 生成 `testbench/contract.gen.py` 与
`docs/result-contract.md`。`make contract-check` 重新生成并比对，漂移即 FAIL。

## 同源对账

`testbench/check.py --against FILE` 将候选结果字与参考模型逐字段比对：

1. 解析「索引 值」文本，跳过 `#` 注释并把值规约到 32 位。
2. 校验头部 magic / version / length / field_count / 分区表与契约常量一致。
3. `named_values()` 按字段名取值，按类别套用容差档位。
4. 有符号字段先按 `int32_t` 解释再还原单位（ppm / mdb / milli / mslot）。

容差档位 `tight` / `default` / `loose` 定义在 `testbench/result_spec.py`，只描述
数值带宽，不描述字段位置。

## 九种变异自检

`check.py --selftest` 依次注入九类变异并确认工具能检出：头部版本错误、长度错误、
字段数错误、魔数错误、KPI 计数变异、64 位比特字段变异、UE 字段变异、PHY 字段变异、
头部预留区非零。每次注入都在内存中完成，不修改磁盘文件。

## 参考不变量

`testbench/ref_model.py` 检查跨字段关系：TB 计数与首次传输/重传之和、NACK 与 BLER
的比率一致性、64 位 lo/hi 拆分重组、Jain 公平性指数范围、PHY TB 成功/失败与
累计 bits 的一致性。下标全部通过 `contract.gen.py` 的字段名访问。

## 显式上限（禁止静默截断）

主链路单 TB 受 LDPC 码块容量约束：每码块系统比特 K=800，扣掉 CB 级 CRC24B 后信息位 776，
最多 `WL_MAX_CB=80` 块 → **TB 信息上限 62056 bits**（不含 CRC24A）。超限时
`wl_config_validate` 直接拒绝配置，`wl_phy_link` 运行期再拒一次并计入
`wl_phy_stats.cb_clamp_cnt`（返回 NACK）。**任何路径都不截断后假装跑通。**

该计数**不进 244 字结果字**（契约与 schema 不为此变更）：可见途径有两个 ——
① 库调用方读 `wl_phy_stats.cb_clamp_cnt`；② `wlbench_host` 在运行期发生拒绝时
向 **stderr** 打印 `wlbench: TB exceeds LDPC CB cap, run rejected (cb_clamp=N ...)`。
正常配置下该计数恒为 0；`make phy` 另有用例显式验证「超限必须被拒绝而不是截断」。

## 变换与计数口径（A2）

`make phy` 的第 1 组用例同时校验：32 点 FFT/IFFT 与朴素 DFT 对拍（<1e-9）、
**4096 点（满带宽工作点）正变换 vs 朴素 DFT**（表驱动 O(N²) 参考，实测 ~6e-12）、
4096 点往返（~4e-15），以及蝶形计数口径 `N/2·log2(N) × 28 变换/链路 = 688128`。

## BLER 单调性判据

`make phy` 在 11 个 SNR 点（0..20 dB，2 dB 步进）各跑 40 条链路，断言 BLER 随 SNR
**非增**，平台区容差 **0.08**（有限样本 + LDPC 错误平台）。同时断言低 SNR 基本全失败
（BLER(0 dB) > 0.90）、高 SNR 全部通过（BLER(20 dB) < 0.02）、CB 级 CRC24B 统计自洽。
容差是明写的常量，不做「看起来单调」的口头结论。

## Golden

`testbench/heavy_golden.txt` 保存重负载算子的校验和基线（4 case × 3 checksum），
头部包含 `schema heavy-v3`、`version 2` 与长度断言。算法或编译选项变更后用
`make heavy-golden` 重建，并复核跨 seed 稳定性。

LDPC 内核自身的 golden 在 `include/wl_ldpc_golden.h`：Zc=80 与 Zc=208 两个工作点的
码字/译码结果 FNV（由 `make ldpc-golden` 生成）。改内核后必须重建，`make heavy`
会用这两组 FNV + `H·cᵀ=0` 双重复核。

## 契约漂移负例

`make contract-check` 是 `make test` 的第一步：它重新生成 `contract.gen.py` 与
`docs/result-contract.md` 并逐字节比对。手动改头文件 enum（名字/顺序/元数据）而不重新
生成，或残留旧字段名（如 `phy_viterbi_ops`）都会立刻 FAIL。

## AM 分层重构的证据链（T03）

分层重构是**结构**变更，不允许任何数值/文本漂移。为此新增三条可复现门禁，
判据全部是"字节/符号表比对"，不依赖人工目测。

### 1. `make am-ab` —— 逐字 A/B（契约不漂移）

`make baseline` 用 `git worktree` 检出重构前提交（默认 `30ecaf8`）并原样构建，
得到参照二进制 `build/baseline/wlbench_host_base`；`make am-ab` 用它和当前的
`build/wlbench_host` 跑同一套参数网格，逐字节比较：

| 比较项 | 覆盖用例 |
|---|---|
| 退出码 | 全部用例 |
| 控制台文本（stdout+stderr 合并） | 6 preset × 2 seed × 2 scenario |
| `--result` 文件（244 行） | default / nr-full / overload，各带 `--heavy on` |
| `--json` 文件 | 同上 |
| `--heavy-result` 文件（32 行） | 同上 |
| `--repeat 2/3` 逐值一致性 | 2 例 |
| 用法与错误路径（`--help` / 未知参数 / 缺值） | 3 例 |
| `--bench-rx` | 只断言字段齐全（耗时不可跨进程比较） |

任一字节不同即 FAIL 并打印首个差异行。实现见 `tools/am_ab_diff.sh`。

> 控制台合并 stdout/stderr 比较的原因：AM 化后程序只有一条 putch 流，诊断信息
> 从 stderr 移到这条流（`docs/prd-am.md` Q3），host 侧再把 `wlbench: ` 前缀行
> 镜像回 stderr。文本本身必须逐字不变，流归属按新契约变化。

### 2. `make am-audit` —— 分层静态审计（A1 / A8）

`tools/am_audit.sh` 逐条断言并打印证据：

1. `nm build/libwlbench.a` 无 `main` 符号（核心库只被链接）；
2. `core/` 无 `main` 定义、无 `printf`/`fopen`/`clock_gettime`、无 `exit`/`abort`；
3. `include/` 与 `core/` 无 `<stdio.h>`、无 `malloc/calloc/realloc/free`；
4. 程序层主流程（`wl_run/wl_cli/wl_report/wl_emit/wl_fmt`）无 stdio、无动态内存；
5. `am/` 允许 stdio（它就是平台层），但不得用动态内存；`clock_gettime` 只允许
   出现在 `am/host/`；
6. `core/ + programs/ + am/` 全仓无动态内存调用。

### 3. `make fmt-selftest` —— 自写格式化与 glibc 对拍

程序层禁用 stdio，因此所有数值排版由 `programs/wl_fmt.c` 自己实现。它用
**Dekker TwoProduct** 求出 `a * 10^d` 的精确残差，于是"小数部分与 0.5 比较"
化归成"两个 double 直接比大小"（无误差），平局按 glibc 的 round-half-to-even
收尾，`-0.0` 另判符号位。

`make fmt-selftest` 用 `snprintf` 当裁判，对 32 万余例逐字节比对，覆盖：

* `%.Nf`（N=0..6）× 经典陷阱值（`2.675` / `1.005` / `0.145` / `4096.455` /
  `999999.995` / `±0.0` / `±0.5` 平局）；
* `ppm/10000` 与 `mdb/1000` 这两类契约里最常见的定点来源 **全量遍历**
  （含 `k×500` 会命中精确 0.5 平局的点）；
* `%.Ne`（BER 的 `ppm/1e6` 口径）× 100 万点抽样；
* `%g`（`--slots × --slot_ms` 口径）× 有效位 1..6；
* 整数族 `%u/%llu/%d/%lld/%08x` 的边界值（含 `INT64_MIN`、`UINT64_MAX`）。

### 4. `make am-check` —— 4 原语冒烟

`programs/selftests/am_smoke.c` 自己就是平台入口，逐项验证：`putch` 逐字符
顺序（输出与期望串比对）、`putstr` 与逐字符等价、`halt(0)/halt(7)` 退出码、
`uptime_us` 单调不减。
