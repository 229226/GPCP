# AM（Abstract Machine）层：4 个原语、落点归属与新增平台指南

> 权威声明在 `include/wl_am.h`（4 原语 + `WL_AM_BLOCK_*` 标签协议）与
> `include/wl_program.h`（程序入口）。本文解释**为什么这样切**、**换平台要做什么**、
> **哪些语义由平台决定**。设计过程见 [`architecture-am.md`](architecture-am.md)，
> 需求见 [`prd-am.md`](prd-am.md)。

---

## 1. 三层与一条依赖方向

```
am/<platform>/     4 原语 + wl_am_init/cleanup + main      ← 唯一允许 I/O 的地方
      │  调用
programs/          wl_program_main：解析 → 跑 → 打印        ← 跨平台一字不改
      │  调用
core/              纯计算（无 main / 无 I/O / 无 libc）      ← 数值唯一来源
```

依赖严格单向：`am → programs → core`，`core` 不反向依赖任何人。
`build/libwlbench.a`（core）与 `build/libwlbench_prog.a`（programs）**都不含 `main`**，
外部 testbench 可以直接把这两个库 + 自己的 `am` 实现链接起来，不会撞 `main`
（`make am-audit` 用 `nm` 证明这一点）。

---

## 2. 4 个原语

| 原语 | 语义要点 | 平台实现时最容易踩的坑 |
|---|---|---|
| `wl_am_putch(char)` | 输出单字符；**顺序必须与调用顺序一致**；平台可内部缓冲，但 `cleanup` 必须刷净 | 缓冲了却在 `halt` 前不 flush → 末行丢失 |
| `wl_am_putstr(const char*)` | 等价于逐字符 `putch`（不含结尾 `'\0'`）；可整体优化 | 用块写优化时改了口径（比如顺手加 `\n`） |
| `wl_am_halt(int code) WL_NORETURN` | 终止本程序，不返回；`code` 同进程退出码 | 在 `halt` 里忘了刷缓冲 |
| `wl_am_uptime_us(void)` | 单调不减的**微秒**；不建模时间时返回 **0** | 用墙钟（会被 NTP 拉回）或用可回绕的 32 位计数 |

**只有 4 个**。特别是**没有** `wl_am_emit_result` 这类"把数组交给平台"的接口：
程序自己把 `索引 值` 排版成文本，平台只负责"这段字节写到哪"。

### 2.1 各平台的 `uptime_us` 语义（必须显式声明）

| 平台 | `uptime_us` | 说明 |
|---|---|---|
| `am/host` | `clock_gettime(CLOCK_MONOTONIC)` 换算，分辨率 1 µs | 真实墙钟（单调），`--bench-rx` / `perf_probe` 数值有意义 |
| `am/vp` | `gpcp_vp_cycles() * 1e6 / 500` | VP 只有阵列周期一个时间源；**纯 C 执行不推进周期 ⇒ 恒为 0**。`--host-cpr>0` 后随阵列 run 推进。**`--bench-rx` 的耗时在 VP 上无意义**（PRD N7：周期精度不作为验收项） |
| `am/baremetal`（P2，未排期） | 读 `mtime` CSR | 无时间源时返回 0 并在此表登记 |

结论：**跨平台只承诺"309 字一致"，不承诺"耗时数值一致"**。

---

## 3. 落点归属：`--result` / `--heavy-result` / `--json`

这三个参数是**平台 I/O 配置**，不是程序语义：

| 关注点 | 归属 | 理由 |
|---|---|---|
| 打开文件、写入、关闭 | **平台** | 程序一旦 `fopen` 就自带文件系统假设，裸机/仿真器无法复用 |
| 结果文本的**内容与排版** | **程序** | 格式是契约（`testbench/`、`eval/` 的 Python 直接解析），不能因平台而异 |
| `clock_gettime` | **平台** | 裸机/VP 拿不到该符号 |
| `exit(code)` | **平台** | "进程"是否存在由平台决定 |
| argv 里 benchmark 参数的语义 | **程序** | 契约，必须跨平台一致 |

判据一句话：**"这段字节长什么样"是程序；"这段字节能写到哪、什么时候退出"是平台。**

### 3.1 文档块标签协议（可选）

程序要在"可落盘文档"前后各打印一行标签：

```
# am-block result
# wlbench result v5: index value
0 1464615491
...
# am-block end
```

* 标签行是**平台协议**，由平台在行缓冲中识别并**剥离**，永不写进任何落点；
* 平台据块名选择落点（`result`/`heavy`/`json`）；**未注册的落点整块丢弃**；
* 因此落点文件的内容与改造前**逐字节相同**（`make am-ab` 证明）；
* 标签是**可选**的：最简程序（只有一条输出流）完全可以不打标签，
  那时全部输出都进默认 sink，行为等同于"没有本协议"。

**参数摘除的细节**（`am/common/am_sink.c`）：

* `--result F` / `--json F`：摘除并 `fopen(F, "w")`；
* `--heavy-result F`：摘除后**就地改写为 `--heavy on`** —— 这样"只给重负载落点也会跑
  重负载"的旧语义保持不变，而程序仍然不认识落点名；
* 平台只摘自己认识的参数，未知参数一律留给程序报错（否则 `--result` 被吞掉这类
  回归不会暴露）。

### 3.2 `--quiet` 与三个落点的相互作用（与改造前一致）

| 命令 | 控制台 | `--result` 文件 | `--json` 文件 |
|---|---|---|---|
| `--quiet --result F` | 无输出 | 309 行结果字块 | 未给出 → JSON 块丢弃 |
| 默认（无 `--quiet`） | 人类摘要 | — | — |
| `--heavy on --heavy-result F --quiet` | 无输出 | — | heavy 32 行块 |
| `--json F` | 摘要 + 其它 | JSON 落 `F` | — |

一个顺带修掉的隐患：`--heavy-result` 不再把 309 行主块写进 heavy 文件
（旧实现两条落点混流，`heavy_check.parse_words` 靠"后写覆盖"侥幸工作）。

---

## 4. 程序层为什么仍然用 `atoi` / `atof` / `strcmp`

`programs/` 严禁任何 **I/O**（`stdio`、文件、时间、`exit`），但保留少数"纯计算"
型 libc 函数：

* `strcmp` / `memcmp` / `memcpy`：参数解析与缓冲拷贝，语义无歧义；
* `atoi` / `atof`：**必须**用宿主 libc。若自己写十进制解析，`--phy-rate-cap 0.19`
  这类参数可能解析成不同 double，结果字随之漂移 —— 而"逐字一致"是硬约束。

这是有意接受的最小依赖，写进 `make am-audit` 的判据里（审计只禁 I/O，不禁这四类）。
真正的裸机平台只需提供这 4 个函数（newlib 自带）。

---

## 5. 新增一个平台：checklist

以 `am/<name>/` 为例，共 6 步，`programs/` 与 `core/` **零改动**：

1. **建目录** `am/<name>/am_<name>.c`，`#include "wl_am.h"` 与 `"wl_program.h"`；
2. **实现 4 原语**（`putch`/`putstr`/`halt`/`uptime_us`）；宿主类平台可直接复用
   `am/common/am_sink.{h,c}` 拿到行缓冲 + 落点路由（`wl_sink_putch` / `wl_sink_putstr`）；
3. **实现 `wl_am_init(int*, char***, int*)`**：先调 `wl_sink_init_args()` 摘落点参数，
   再摘自己的平台参数（帮助类用 `--am-help`，别占 `--help`）；返回 1 表示"已处理完毕，
   请 `wl_am_halt(*exit_code)`"；
4. **实现 `wl_am_cleanup()`**：刷净缓冲、关闭落点、dump 平台统计；返回 0 = 正常；
5. **写 `main`**（模板见下），并用 `-DWL_AM_NO_MAIN` 提供一个"无 main"变体对象，
   供自检程序复用同一套原语实现；
6. **接进 Makefile**：`make PLATFORM=<name>` 时 `AM_SRC := am/<name>/am_<name>.c`
   （现在 `AM_SRC := am/$(PLATFORM)/am_$(PLATFORM).c` 已经是通用规则，通常无需改）；
   新增 `make am-check PLATFORM=<name>` 跑原语冒烟，`make am-cross` 做逐字对账。

`main` 的标准形态（**不要**在平台里做任何 benchmark 逻辑）：

```c
int main(int argc, char **argv)
{
    int rc, code = 0;
    if (wl_am_init(&argc, &argv, &code) != 0) wl_am_halt(code);
    rc = wl_program_main(argc, argv);
    if (wl_am_cleanup() != 0 && rc == 0) rc = 1;
    wl_am_halt(rc);
    return rc;   /* 不可达 */
}
```

### 5.1 新增平台时容易漏的四件事

| 易漏点 | 后果 | 正确做法 |
|---|---|---|
| `init` 里没摘落点参数 | 程序报"未知参数: --result" | 先 `wl_sink_init_args()` |
| `halt` 前没 flush | 末行丢失、文件截断 | `wl_sink_flush_all()` 再 `exit` |
| `putstr` 与 `putch` 口径不一致 | 落点文件字节数和终端不一样 | `putstr` 必须逐字节等价于 `putch` |
| 把 libc 依赖漏进 `core/` | 裸机/仿真器链接失败 | `make am-audit` 会拦住 |

---

## 6. 门禁

| 目标 | 证明什么 |
|---|---|
| `make am-check` | 4 原语冒烟：putch 顺序 / putstr 等价 / halt(0)/halt(7) 退出码 / uptime 单调 |
| `make am-audit` | `nm` 核心库无 `main`；`core/` 零 I/O 零 `exit`；全仓无动态内存；`clock_gettime` 只在 `am/host/` |
| `make fmt-selftest` | 程序层自写的 `%.Nf`/`%.Ne`/`%g` 与 glibc 逐字节一致（32 万余例） |
| `make am-ab` | 改造前二进制 vs 当前 host：33 个用例逐字节一致（契约不漂移） |
| `make am-cross` | host vs VP：同一份程序 + 不同 am ⇒ 同一份 309 字（33 个用例） |

`make gate-am` 把上述 5 条串起来；`make gate` 仍是"轻量、无跨仓库依赖"的 CI 门禁。

---

## 7. 目录速查

```
include/wl_am.h            4 原语 + 生命周期 + 文档块标签（C11/C++17 双兼容）
include/wl_program.h       int wl_program_main(int, char**)
include/wl_compat.h        WL_STATIC_ASSERT / WL_EXTERN_C_BEGIN|END / WL_NORETURN
am/common/am_sink.{h,c}    行缓冲 + 标签路由 + 落点文件 + 参数摘除（host/vp 共用）
am/host/am_host.c          POSIX 宿主实现（clock_gettime 只在这里）
am/vp/am_vp.c              VP 实现（只依赖 VP 的 C 符号，不 include C++ 头）
programs/wl_prog_internal.h  programs 内部共享（wl_rd64 / cli / report 原型）
programs/wl_run.c          wl_program_main：主流程与打印顺序
programs/wl_cli.{h,c}      argv 解析 / preset / usage
programs/wl_report.{h,c}   结果字块 / heavy 块 / JSON / 人类摘要
programs/wl_emit.{h,c}     唯一输出通道（经 4 原语）+ 文档块标签 + 定宽
programs/wl_fmt.{h,c}      printf 等价格式化（无 libc/libm）
programs/wl_emitf.{h,c}    自检专用变参薄封装（不进主程序）
programs/selftests/        am_smoke.c（原语冒烟）、fmt_selftest.c（格式化对拍）
```
