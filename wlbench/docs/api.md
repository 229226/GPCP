# C API 契约

公开 API 的唯一权威定义是 `include/wlbench.h`。本文解释语义与生命周期，不复制声明。

## 生命周期

```
wl_config_default -> (可选修改字段) -> wl_config_validate
    -> wl_state_init -> {wl_slot_step | wl_run_to_end}* -> wl_result_pack
```

1. `wl_config_default(wl_config *c)` 填充全部协议参数的默认值。
2. `wl_config_validate(const wl_config *c, char *err, size_t cap)` 检查范围约束，
   返回 0 表示合法；非法时写出人类可读错误。主机入口必须在初始化前调用。
3. `wl_state_init(wl_state *s, const wl_config *c)` 对配置做快照并初始化 RNG、UE、
   WiFi 与 PHY 上下文。状态不持有动态内存。
4. `wl_slot_step(wl_state *s)` 恰好推进一个时隙：更新信道 → DL/UL 调度 → 随机接入
   → LTE/WiFi 计数。
5. `wl_run_to_end(wl_state *s)` 从当前 slot 一直推进到 `cfg.slots`。
6. `wl_result_pack(const wl_state *s, uint32_t *out, int out_cap)` 写满自描述结果字，
   返回实际字数；容量不足返回负值且不写越界。
7. `wl_result_capacity()` / `wl_result_version()` 返回编译期常量，避免调用方硬编码。

## AM 层（平台与程序之间唯一的通道）

`include/wl_am.h` 定义程序与平台之间的**唯一**接口，共 4 个原语加两个生命周期函数：

| 符号 | 归属 | 说明 |
|---|---|---|
| `wl_am_putch` / `wl_am_putstr` | 平台实现 | 程序输出文本的唯一出口 |
| `wl_am_halt(int)` | 平台实现 | 终止进程/平台，不返回 |
| `wl_am_uptime_us()` | 平台实现 | 单调微秒；不建模时间时返回 0 |
| `wl_am_init/cleanup` | 平台实现 | 摘平台参数、开落点、刷缓冲、关文件 |
| `wl_program_main(int, char**)` | 程序实现（`include/wl_program.h`） | 平台 `main` 调它拿返回码 |

集成方式（外部 testbench 只需三件东西）：

```c
#include "wlbench.h"      /* 契约（C11 与 C++17 双兼容，无需再包 extern "C"） */
#include "wl_am.h"        /* 要实现的原语 */
#include "wl_program.h"   /* 要调用一次的入口 */
```

链接 `build/libwlbench.a`（core）+ `build/libwlbench_prog.a`（programs）+ 自己的
`am` 实现即可：两个库都**不含 `main`**（`make am-audit` 用 `nm` 证明）。
依赖方向 `am → programs → core` 严格单向，`core/` 内无 I/O、无 `main`、无动态内存。

完整语义、落点归属与新增平台 checklist 见 [`docs/am.md`](am.md)。

## 分项 API

`wl_phy_prepare` / `wl_phy_rx` / `wl_phy_link` 是浮点链路（NR 满带宽 + LDPC BG2）的
「静态激励 / 计时区执行」两段式接口；`wl_q16_link` 是 Q16 定点等价接口（该变体暂不
支持 NR 满带宽，见 `docs/phy-variants.md`）。LDPC 编解码只有一份实现：
`wl_ldpc_build/encode/decode/syndrome_ok/channel`（`include/wl_ldpc.h`），
主链路与重负载算子都调它，禁止另写第二份。`wl_bench_prepare` / `wl_bench_run`
以及 `wl_bench_record` / `wl_bench_run_mac` / `wl_bench_run_rx` 提供 slot 级回放与
分项统计。`wl_bench_stats` 只含 ops/jobs/mismatches，周期由运行方在计时区测量。

## 确定性约束

- 所有随机性来自 PCG32（`wl_rng.c`），由 `--seed` 单一来源驱动；禁止 `rand()` 与时间源。
- 浮点运算顺序固定，Makefile 使用 `-ffp-contract=off`，不得引入 libm。
- 同一配置 + seed 的结果字逐值一致；`--repeat N` 用于主机侧逐值校验。
- 结果字保留区必须清零；分区表 offset/count 必须与 enum 派生值一致。
- **显式上限**：单 TB 信息 ≤ 62056 bits（`WL_LDPC_TB_INFO_MAX`）、码块数 ≤ 80
  （`WL_MAX_CB`）。`wl_config_validate` 与 `wl_phy_link` 双重拒绝，超限计入
  `wl_phy_stats.cb_clamp_cnt` 并返回 NACK，**禁止静默截断**。
- PHY 统计口径：`fft_ops` = 累计蝶形数，`ldpc_ops` = 累计「迭代次数 × 边数」，
  `ldpc_iters` = 累计迭代次数，`cb_cnt`/`cb_fail` = 码块数与 CRC24B 失败数。

## 扩展指引

新增配置字段：同步 `wl_config`、默认配置、校验函数与配置哈希；若新字段影响结果，
还要更新 `wl_result.c` 的元数据并运行契约生成器。新增结果字段必须改头文件 enum，
再生成 `testbench/contract.gen.py` 与 `docs/result-contract.md`，禁止直接编辑生成物。
