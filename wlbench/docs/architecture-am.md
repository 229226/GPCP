# wlbench AM 分层重构 —— 目标架构设计与任务分解

> **文档性质**：增量。基线为 `docs/architecture.md`（当前 HEAD `30ecaf8`）+ `docs/prd-am.md`（P0-1..P0-8 / A1..A9 / Q1..Q8）。
> **本文只描述 delta**：目录分层、AM 契约、程序层拆分、Makefile 多目标、C++ 头兼容、VP 移植、任务分解。
> **已拍板决策（不重议）**：AM 单独成 `am/`；程序输出纯文本（无 `wl_am_emit_result`）；换平台只换 `am/<platform>/`；
> host 与 VP 都是 am 实现且 VP 真编真跑 244 字对账；原语固定 4 个；落点参数属平台 I/O 配置；输出逐字一致。
> 坐标系：`WB = <repo>/wlbench`，`VP = <repo>/vp`（两个独立仓库，各自提交）。

---

## 0. 一句话架构

```
core/      纯计算（无 main、无 I/O、无 libc）      ← 数值唯一来源
programs/  CLI + 主流程 + 文本打印（只用 4 原语）   ← 跨平台一字不改
am/        4 原语 + 落点路由 + 平台 main           ← 换平台只换这里
include/   唯一契约（C11 + C++17 双兼容）
```

依赖方向严格单向：`am/<platform>` → `programs` → `core`；`core` 不反向依赖任何人。

---

## 1. 目标目录树

标注：`[新]` 新增　`[移]` 移动（内容不变，`git mv`）　`[改]` 修改　`[删]` 删除　`[留]` 不动

```
WB/
├── Makefile                                  [改]  多目标：lib / host / am / 自检 / 门禁 / 跨平台对账
├── .gitattributes                            [留]  * text=auto eol=lf（新增目录同样受约束）
├── README.md                                 [改]  导航加 am/ 与「换平台」段落（T05）
│
├── include/                                  ── 契约层：唯一权威，只声明，零 I/O
│   ├── wlbench.h                             [改]  + #include "wl_compat.h"；+ extern "C" 保护
│   ├── wl_phy.h                              [改]  5 处 _Static_assert → WL_STATIC_ASSERT；+ wl_compat.h；+ extern "C"
│   ├── wl_ldpc.h                             [改]  + extern "C"（容量常量仍由 gen_contract.py 解析）
│   ├── wl_ldpc_bg2.h                         [留]  BG2 基图常量表
│   ├── wl_ldpc_golden.h                      [留]  golden FNV 常量
│   ├── wl_phy_fixed.h                        [改]  + extern "C"
│   ├── wl_heavy.h                            [改]  + extern "C"
│   ├── wl_compat.h                           [新]  WL_STATIC_ASSERT / WL_EXTERN_C 宏（C11 ↔ C++17 桥）
│   ├── wl_am.h                               [新]  ★ AM 契约：4 原语 + 平台生命周期 + 文档块标签约定
│   └── wl_program.h                          [新]  程序入口契约：int wl_program_main(int, char **)
│
├── core/                                     ── 核心库：纯计算，零 main / 零 printf / 零 fopen / 零 clock_gettime
│   ├── wl_internal.h                         [移]  自 src/wl_internal.h
│   ├── wl_math.h                             [移]  自 src/wl_math.h
│   ├── wl_config.c                           [移]  wl_config_default / wl_config_validate / hash
│   ├── wl_rng.c                              [移]  PCG32
│   ├── wl_channel.c                          [移]  TDL 信道
│   ├── wl_mac.c                              [移]  调度 / AMC / 功控 / trace
│   ├── wl_result.c                           [移]  wl_result_pack / capacity / version
│   ├── wl_bench.c                            [移]  单链路 prepare / run / record
│   ├── wl_crc.c                              [移]  CRC24A/24B kernel
│   ├── wl_ldpc.c                             [移]  LDPC 唯一内核（7 处 _Static_assert → 宏，见 §5）
│   ├── wl_phy.c                              [移]  CP-OFDM 主链路（TX/信道/RX）
│   ├── wl_phy_fixed.c                        [移]  Q16 定点变体（仅 WL_PHY_Q16=1 编入）
│   └── wl_heavy.c                            [移]  宽 FFT / LDPC / MIMO 算子
│
├── programs/                                 ── 程序层：只经 4 原语输出，跨平台不变
│   ├── wl_prog_internal.h                    [新]  programs 内部共享声明（rd64 / cli 结构 / report 原型）
│   ├── wl_run.c                              [新]  ★ 主流程：init→run→pack→repeat 校验→各块打印顺序
│   ├── wl_cli.c / wl_cli.h                   [新]  argv 解析表 + preset + usage + validate（源自 host_main.c L25-392）
│   ├── wl_report.c / wl_report.h             [新]  结果字块 / heavy 块 / JSON 文档 / 人类摘要（源自 L126-220, L459-510）
│   ├── wl_emit.c / wl_emit.h                 [新]  putstr 封装 + 文档块标签 + 十进制/定点/科学计数输出
│   ├── wl_fmt.c / wl_fmt.h                   [新]  ★ 无 libm/libc 的逐字等价格式化（Dekker TwoProduct，见 §3.4）
│   ├── wl_host_main.c                        [删]  过渡件：T01 承接 host_main.c 原样搬家，T02 拆完即删
│   ├── phy_selftest.c                        [移]  自 src/；printf → wl_emit（T02）
│   ├── heavy_selftest.c                      [移]  自 src/；printf → wl_emit（T02）
│   ├── perf_probe.c                          [移]  自 tools/；clock_gettime → wl_am_uptime_us
│   └── selftests/
│       └── am_smoke.c                        [新]  AM 原语冒烟程序（putch 顺序 / putstr / halt 码 / uptime 单调）
│
├── am/                                       ── 平台层：唯一允许 I/O 的地方
│   ├── common/
│   │   ├── am_sink.h / am_sink.c             [新]  ★ 行缓冲 + 文档块标签路由 + 落点文件管理（libc，宿主平台复用）
│   ├── host/
│   │   └── am_host.c                         [新]  ★ host 平台：4 原语 + init/cleanup + main（POSIX 宏只在此文件）
│   ├── vp/
│   │   └── am_vp.c                           [新]  ★ VP 平台：4 原语（uptime=VP 周期）+ init（--cycles/--host-cpr）+ main
│   └── baremetal/                            [P2]  仅骨架，不进默认门禁（本次不排期）
│
├── testbench/                                [留]  check.py / ref_model.py / heavy_check.py / contract.gen.py 一行不改
├── eval/                                     [留]  score.py / multiseed.py / sweep.py / heavy_report.py 一行不改
├── tools/
│   ├── gen_contract.py                       [留]  只读 include/*.h，路径未变
│   ├── gen_ldpc_bg2.py / ldpc_bg2_table.py   [留]
│   ├── ldpc_golden.c                         [改]  Makefile 内引用改 core/wl_ldpc.c（源文件不动）
│   └── am_ab_diff.sh                         [新]  ★ 逐字 A/B 对账脚本（基线二进制 vs 新 host / host vs VP）
└── docs/
    ├── architecture-am.md                    [新]  本文
    ├── am.md                                 [新]  4 原语语义 / 如何新增平台 / 落点归属（T05）
    ├── architecture.md / api.md / cli.md     [改]  分层图与导航补 am/（T05）
    └── 其余                                    [留]
```

---

## 2. `include/wl_am.h` —— AM 契约（完整接口）

### 2.1 头文件内容（权威定义）

```c
/* wl_am.h —— AM（Abstract Machine）契约：程序与平台之间唯一允许的通道。
 *
 * 设计原则（一生一芯 AM 风格）：
 *   1. 程序只调下面 4 个原语，不感知"落到终端还是文件"，不感知平台是否有 OS；
 *   2. 每个平台在 am/<platform>/ 实现这 4 个原语 + 一个 main，换平台只换目录；
 *   3. 平台不得把任何 libc/libm/OS 依赖泄漏给 programs/ 或 core/；
 *   4. 本头文件同时是纯 C11 与 C++17 头（见 wl_compat.h），不含任何实现。
 */
#ifndef WL_AM_H
#define WL_AM_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

/* ---------------------------------------------------------------- 4 个原语 */

/* 输出单个字符。语义约束：
 *   - 无返回值、无失败上报（平台侧失败由 wl_am_cleanup() 汇报）；
 *   - 允许平台内部行缓冲（宿主平台的落点路由需要行缓冲），但 wl_am_cleanup()
 *     必须把所有缓冲刷净，因此程序不必、也不得自行 flush；
 *   - 逐字符顺序必须与调用顺序一致。 */
void wl_am_putch(char c);

/* 输出以 '\0' 结尾的字符串（不含结尾 '\0'）。等价于逐字符 wl_am_putch，
 * 平台可整体优化（fputs/块写），但输出字节序列必须完全等价。 */
void wl_am_putstr(const char *s);

/* 终止本程序，不返回。code 语义与进程退出码一致：0 = 成功。
 * 只允许平台在 main 末尾调用；程序层通过 wl_program_main 的返回值表达结果
 * （唯一例外：P2 裸机骨架内部的死循环实现）。 */
void wl_am_halt(int code) WL_NORETURN;

/* 单调不减的微秒计时（用于 --bench-rx / perf_probe 的自测耗时）。
 *   - 单位固定为微秒；分辨率为 1 µs；
 *   - 平台不建模时间时返回 0（此时耗时类输出无意义，必须在 docs/am.md 声明）；
 *   - 与墙钟无关，不得回绕（uint64 可以覆盖 58 万年，不需要处理回绕）。 */
uint64_t wl_am_uptime_us(void);

/* ------------------------------------------------------- 平台生命周期（平台实现） */

/* 平台初始化：**从 argv 摘除平台自己的参数**（含三个落点参数），并完成平台侧准备。
 * 返回 0：正常，请继续调用 wl_program_main(argc, argv)（argv 已被就地压缩）；
 * 返回 1：平台已自行处理完毕（如 --am-help），调用方应立即 wl_am_halt(*exit_code)；
 * exit_code：仅当返回 1 时有意义，语义同进程退出码。
 * 约定：平台只能摘除自己认识的参数，未知参数一律留给程序去报错
 *       （否则 "--result 被吞掉" 这类回归不会暴露）。 */
int wl_am_init(int *argc, char ***argv, int *exit_code);

/* 平台清理：刷净缓冲、关闭落点文件、dump 平台统计。
 * 返回 0 = 正常；非 0 = 平台侧有错误（落点写失败 / 平台自检计数非零）。
 * 必须在 wl_program_main 返回之后、wl_am_halt 之前调用，且只调一次。 */
int wl_am_cleanup(void);

/* ------------------------------------------------- 文档块标签约定（非函数、非原语）
 *
 * 程序要在"可落盘文档"（结果字块 / heavy 块 / JSON）前后各打印一行标签：
 *     # am-block <name>\n      ... 文档内容 ...      # am-block end\n
 * 标签行是**平台协议**，由平台在行缓冲中被识别并**剥离**（不写进任何落点）；
 * 平台据 <name> 选择落点（--result / --heavy-result / --json）；未注册的落点
 * 对应的文档块整体丢弃。标签不属于任何文件内容，因此落点文件与改造前逐字一致。
 * 这样程序只表达"这段文本是什么"，平台只表达"这类文本落哪里"，
 * 二者都不需要知道对方的实现，也不需要第 5 个原语。
 */
#define WL_AM_BLOCK_PREFIX  "# am-block "
#define WL_AM_BLOCK_END     "# am-block end"

#define WL_AM_DOC_RESULT    "result"   /* → --result FILE      */
#define WL_AM_DOC_HEAVY     "heavy"    /* → --heavy-result FILE */
#define WL_AM_DOC_JSON      "json"     /* → --json FILE        */

WL_EXTERN_C_END

#endif /* WL_AM_H */
```

`include/wl_program.h`（同样 `WL_EXTERN_C_BEGIN/END`）：

```c
/* 程序入口契约。平台 main 只做：摘参数 → 调它 → 清理 → halt(返回值)。 */
int wl_program_main(int argc, char **argv);   /* 返回 0 = 成功 */
```

### 2.2 为什么"init / cleanup / halt"属于平台而不属于程序

| 关注点 | 现状（HEAD `30ecaf8`） | 归属判断 | 理由 |
|---|---|---|---|
| `--result/--heavy-result/--json` 打开文件 | `host_main.c` L126/L479/L497 `fopen` | **平台** | 程序一旦 `fopen` 就自带文件系统假设，裸机/仿真器无法复用；文件是"流去哪儿"的问题，属 I/O 配置 |
| `clock_gettime` | `host_main.c` L446 | **平台** | 裸机/VP 拿不到该符号（痛点 4）；程序只要"单调微秒"，怎么取是平台的事 |
| `exit(code)` | `main` 的 `return` | **平台** | "进程"是否存在由平台决定（裸机是死循环，VP 是 C++ 宿主进程，Verilator 是 `$finish`） |
| `stdout/stderr` 选择、stderr 诊断镜像 | `fprintf(stderr, ...)` | **平台** | 只有一条 putch 流是硬约束；"哪些文本同时镜像到 stderr"是平台策略（P2-3） |
| `argv` 解析 benchmark 参数 | `host_main.c` L242-384 | **程序** | 参数语义是契约（`docs/cli.md`），必须跨平台一致，只有程序拥有它 |
| 结果文本排版（`索引 值`、摘要、JSON） | `host_main.c` L126-220 | **程序** | 输出格式是契约（`check.py`/`heavy_check.py` 依赖），不能因平台而异 |

判据一句话：**"这段字节长什么样"是程序；"这段字节能写到哪、什么时候退出"是平台。**

---

## 3. 程序层设计

### 3.1 拆分映射（`host_main.c` 512 行 → 6 个 TU，全部 ≤ ~230 行）

| 新文件 | 承接内容（原行号） | 主要内容 |
|---|---|---|
| `programs/wl_cli.h/.c` | L25-29 `on_off`、L36-42 `heavy_mask`、L45-86 `apply_preset`、L88-124 `usage`、L242-384 参数循环、L386-392 `wl_config_validate` | `wl_cli_parse(int argc, char **argv, wl_cli *o)` + `wl_cli_usage()`；参数表是**一字不差的 if-else 链**（保语义），`--help` 直接返回 `WL_CLI_HELP` |
| `programs/wl_run.c` | L222-511 主流程骨架、L19-23 大对象、L433-457 bench-rx、L459-495 heavy | `int wl_program_main(int, char**)`：解析 → repeat 循环 → 打印顺序编排 → 返回码 |
| `programs/wl_report.c/.h` | L31-34 `rd64`、L126-154 `write_json`、L156-220 `print_summary`、L490-506 结果块/heavy 块 | `wl_report_result_block()` / `wl_report_heavy_block()` / `wl_report_json()` / `wl_report_summary()` |
| `programs/wl_emit.c/.h` | 新增（替代 `printf`） | `wl_emit_str` / `wl_emit_u32` / `wl_emit_i32` / `wl_emit_u64` / `wl_emit_hex(v,width,zero)` / `wl_emit_fixed(v,digits)` / `wl_emit_sci(v,exp10,digits)` / `wl_doc_begin(name)` / `wl_doc_end()` |
| `programs/wl_fmt.c/.h` | 新增（替代 `printf` 的数值部分） | 定容缓冲区格式化：`wl_fmt_u32/u64/i32/hex/fixed/sci`，**无 libc、无 libm、无动态内存** |
| `programs/wl_prog_internal.h` | 新增 | programs 内部共享：`rd64`、`wl_cli` 结构、report 原型 |

### 3.2 `programs/wl_run.c` 的 main 结构

```c
/* 1.53 MiB 的满带宽激励 + 4.3 MiB 的 wl_state 绝不落栈（A8）。 */
static wl_state           g_state;
static wl_bench_link_stim g_bench_link_stim;

int wl_program_main(int argc, char **argv)
{
    wl_cli cli;
    wl_heavy_cfg hc;  wl_heavy_stats hs;
    uint32_t words[WL_RESULT_WORDS], first[WL_RESULT_WORDS];
    uint32_t heavy_words[WL_HEAVY_RESULT_WORDS];
    int rc = wl_cli_parse(argc, argv, &cli);       /* ① 平台已摘过落点参数 */
    if (rc == WL_CLI_HELP)  { wl_cli_usage(); return 0; }
    if (rc != 0)            { return 1; }

    for (run = 0; run < cli.repeat; run++) {       /* ② 主跑 + repeat 逐值校验 */
        wl_state_init(&g_state, &cli.cfg);
        g_state.heavy_enabled = cli.heavy;
        wl_run_to_end(&g_state);
        if (wl_result_pack(&g_state, words, WL_RESULT_WORDS) != WL_RESULT_WORDS)
            return wl_diag_fail("wlbench: 结果打包失败");
        if (run > 0 && memcmp(first, words, sizeof words) != 0)
            return wl_diag_fail("wlbench: --repeat 逐值不一致 ...");
        if (run == 0) memcpy(first, words, sizeof words);
    }

    wl_report_result_block(words);                 /* ③ 结果字块恒定最先（文档流） */
    if (!cli.quiet) wl_report_summary(&cli.cfg, words);   /* ④ 人类摘要（控制台） */
    cb_clamp_warn(&g_state);                              /* ⑤ wlbench: 前缀诊断 */
    if (cli.bench_rx > 0) bench_rx_run(&cli);             /* ⑥ BENCH-RX 行（控制台） */
    if (cli.heavy) {                                      /* ⑦ heavy：块 + 摘要 */
        if (wl_heavy_run(&cli.hc, &hs) != 0) return wl_diag_fail("wlbench: 重负载算子运行失败");
        wl_report_heavy_block(&cli.hc, &hs, heavy_words);
        if (!cli.quiet) wl_report_heavy_summary(&cli.hc, &hs);
    }
    if (cli.json) wl_report_json(&cli.cfg, words);        /* ⑧ JSON 文档（文档流） */
    return 0;
}
```

**输出顺序不变的证明（逐条对齐改造前 `host_main.c` 的语义）**

| 现状（L 顺序） | 新实现 | 保持不变的关键点 |
|---|---|---|
| summary(!quiet) → cb_clamp → bench-rx → heavy 摘要 → heavy 文件 → result 文件 | 结果块（文档流）→ summary(!quiet) → cb_clamp → bench-rx → heavy 块（文档流）+ 摘要 → json | 控制台**相对顺序完全一致**；三个落点文件内容各自**逐字一致**；结果字块从"最后写"改为"最先打印"，符合"结果字块恒定在前"的新约束 |
| `--quiet` 只抑制 summary 与 heavy 摘要 | 同 | `--quiet` 不抑制 BENCH-RX 行（现状 L452 亦如此），不抑制结果块文档 |

### 3.3 三个落点如何逐字不变

| 落点 | 程序打印 | 落点文件内容 | 与现状是否逐字一致 |
|---|---|---|---|
| `--result F` | `wl_doc_begin("result")` + `# wlbench result v%u: index value` + 244×`%d %u` + `wl_doc_end()` | 244 行块（标签行被平台剥离） | **是**（整数格式，`wl_fmt_u32` 十进制无歧义） |
| `--heavy-result F` | `wl_doc_begin("heavy")` + `# wlbench heavy result v%u` + 32×`%d %u` + `end` | 32 行块 | **是** |
| `--json F` | `wl_doc_begin("json")` + 现状 JSON 文本（全整数/十六进制/字符串）+ `end` | 现状 `{...}` | **是**（`%llu`/`%u`/`%d`/`%08x` 全部可用 `wl_fmt_*` 精确复现） |
| 控制台 | summary / 诊断 / BENCH-RX / heavy 摘要 | — | 数值部分见 §3.4（已实测等价） |

**未给落点时的平台策略**：文档块整体丢弃（`host --quiet` 仍然零输出、`host` 仍然只打摘要 —— 与现状一致），并**顺带修掉一个隐患**：`--heavy-result` 不再把 244 行主块写进 heavy 文件（现状两条落点混流，`heavy_check.parse_words` 靠"后写覆盖"侥幸工作）。

### 3.4 无 libc 的逐字等价格式化（本次最锋利的坑）

`check.py` / `heavy_check.py` / `multiseed.py` 全走 `--quiet --result`（只含整数），因此**门禁不依赖浮点排版**；但 `--json`、人类摘要、`--bench-rx` 里有 `%.1f/%.2f/%.3f/%.2e/%g`，而程序层禁用 `printf`/`snprintf`（否则裸机平台无法提供）。方案：

* 整数类（结果块、JSON 全部字段）：`wl_fmt_u32/u64/i32/hex`，十进制/十六进制逐位生成 → 100% 等价。
* 定点类（`%.Nf`）：**Dekker TwoProduct 求精确残差，再对 0.5 边界做精确比较**，不用 `fma`（避免 `-lm`）、不用 `floor`（用 `(long long)p` 截断，p ≥ 0）。
* 科学计数（`%.2e`，只用于 BER）：来源是整数（ppm/1e6），**直接在整数的十进制数字串上移位**，天然精确。
* `%g`（`--slots×slot_ms`）：用同一套定长数字串逻辑，取有效位数后去尾零。

**已实测验证**（WSL gcc 12.3，`-O2 -std=c11`，无 `-lm`）：

```
2,000,048 例（含 12.345 / 2.675 / 1.005 / 4096.455 / 999999.995 等经典陷阱值）
与 snprintf 逐字比对：唯一不匹配是 -0.0 的负号（4 例，补 signbit 判定即可）
```

同时实测确认：`include/wl_phy.h` 现状在 `g++ -std=c++17` 下确实编译失败（`wl_phy.h:56` 报 `expected constructor...`），打上 §5 的宏包装后 **C++17 与 `c11 -Wpedantic` 双向 0 警告通过**。

---

## 4. Makefile 多目标设计

### 4.1 目标与产物

| 目标 | 产物 | 链接内容 | 现状对应 |
|---|---|---|---|
| `make` / `make host` | `build/wlbench_host` | `libwlbench.a` + `programs/*.o` + `am/common/am_sink.o` + `am/host/am_host.o` | `$(HOST)` |
| `make vp` | 委托 `VP` 仓库产出 `vp/build/gpcp-vp` | 同上 + `am/vp/am_vp.o` + VP 的 `gpcp_vp.o` | 原 `vp/Makefile` |
| `make lib` | `build/libwlbench.a` | `core/*.o`（**无 main**） | 新增（A1/`nm` 证据） |
| `make phy` / `heavy` | `build/phy_selftest` / `heavy_selftest` | lib + selftest.o + am/host | 同名 |
| `make perf` | `build/perf_probe` | lib + perf_probe.o + am/host | 同名 |
| `make ldpc-golden` | `build/ldpc_golden` | `tools/ldpc_golden.c` + `core/wl_ldpc.o` | 同名 |
| `make am-check` | 冒烟 | `programs/selftests/am_smoke.o` × {host, vp} | 新增（P0-4/P1-5） |
| `make am-cross` | 对账 | host 与 vp 各跑同一组参数，`diff` 结果文件 | 新增（A3） |

### 4.2 关键片段

```make
PLATFORM ?= host                       # host | vp(P1: verilator)
WL_PHY_Q16 ?= 0
ifeq ($(WL_PHY_Q16),1)
CFLAGS += -DWL_PHY_Q16=1
BUILD  := build/q16                    # 变体隔离必须保留（防 mtime 静默复用，见基线注释）
else
BUILD  := build
endif

CORE_SRC := core/wl_config.c core/wl_rng.c core/wl_channel.c core/wl_mac.c \
            core/wl_result.c core/wl_bench.c core/wl_crc.c core/wl_ldpc.c \
            core/wl_phy.c core/wl_heavy.c
ifeq ($(WL_PHY_Q16),1)
CORE_SRC += core/wl_phy_fixed.c
endif
LIBW     := $(BUILD)/libwlbench.a
PROG_SRC := programs/wl_run.c programs/wl_cli.c programs/wl_report.c \
            programs/wl_emit.c programs/wl_fmt.c
AM_SRC   := am/common/am_sink.c am/$(PLATFORM)/am_$(PLATFORM).c
HOST     := $(BUILD)/wlbench_$(PLATFORM)      # PLATFORM=host → build/wlbench_host（脚本零改动）

$(BUILD)/%.o: %.c $(HDR)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Iinclude -Icore -c $< -o $@

$(LIBW): $(CORE_OBJ)
	ar rcs $@ $^

$(HOST): $(LIBW) $(PROG_OBJ) $(AM_OBJ)
	$(CC) $(CFLAGS) -o $@ $(PROG_OBJ) $(AM_OBJ) $(LIBW)     # 库放最后

host: $(HOST)
vp:                                     # 单一所有者：委托 VP 仓库构建（避免两处链接规则漂移）
	$(MAKE) -C $(VP_ROOT) WB=$(CURDIR) BUILD=$(abspath $(BUILD)/vp)
```

### 4.3 现有门禁在新结构下的可用性（全部**零脚本改动**）

| 目标 | 依赖变化 | 是否仍需改脚本 |
|---|---|---|
| `contract-check` | `tools/gen_contract.py --check`，只读 `include/*.h`（路径未变） | 否（须验证 §5 的 `extern "C"` 插入不干扰其正则） |
| `test` | `$(HOST)` + `$(REF_RESULT)`（`--quiet --result`）+ `check.py/ref_model.py/heavy_check.py` | 否 |
| `gate` | `eval/multiseed.py --host $(HOST)`，走 `--quiet --result` | 否 |
| `names` / `refcheck` / `check` | 同上 | 否 |
| `phy` / `heavy` / `perf` / `ldpc-golden` / `bg2` | 目标路径改到 `core/`、`programs/` | 否 |
| 新增 `am-check` / `am-cross` | 见上表 | 新增目标，不改旧目标 |

---

## 5. C++ 头兼容方案（B5，第一硬阻塞）

### 5.1 `include/wl_compat.h`

```c
#ifndef WL_COMPAT_H
#define WL_COMPAT_H

#ifdef __cplusplus
#  define WL_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#  define WL_EXTERN_C_BEGIN           extern "C" {
#  define WL_EXTERN_C_END             }
#  define WL_NORETURN                  [[noreturn]]
#else
#  define WL_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#  define WL_EXTERN_C_BEGIN
#  define WL_EXTERN_C_END
#  define WL_NORETURN
#endif

#endif
```

### 5.2 应用点

| 文件 | 改动 |
|---|---|
| `include/wl_phy.h` | `#include "wl_compat.h"`（放在 `#include "wl_ldpc.h"` 之前）；L56-62 的 5 处 → `WL_STATIC_ASSERT` |
| `core/wl_ldpc.c` | L16-24 的 7 处 → `WL_STATIC_ASSERT`（纯 C 行为不变，为将来 C++ 化内核留门） |
| `include/wlbench.h` / `wl_phy.h` / `wl_am.h` / `wl_program.h` / `wl_ldpc.h` / `wl_heavy.h` / `wl_phy_fixed.h` | 顶部 `WL_EXTERN_C_BEGIN`、末尾 `WL_EXTERN_C_END`（在最后的 `#endif` 之前） |
| `vp/src/vp_main.cpp`（→ 删除） | 不再需要手工 `extern "C" { #include ... }`（嵌套 `extern "C"` 合法，但已无必要） |

**验收命令（A6，已实测可行）**

```bash
g++ -std=c++17 -Iinclude -Wall -Wextra -Wpedantic -x c++ -c -o /dev/null - <<<'#include "wlbench.h"'
g++ -std=c++17 -Iinclude -Wall -Wextra -Wpedantic -x c++ -c -o /dev/null - <<<'#include "wl_am.h"'
g++ -std=c++17 -Iinclude -Wall -Wextra -Wpedantic -x c++ -c -o /dev/null - <<<'#include "wl_phy.h"'
gcc -std=c11 -Iinclude -Wpedantic -Wall -Wextra -c -o /dev/null -x c - <<<'#include "wlbench.h"'
```

---

## 6. VP 移植方案

### 6.1 断点 → 处置对照（B1..B6）

| 断点 | 现状证据 | 新方案 |
|---|---|---|
| **B1** 编已删的 `$(WB)/src/wlbench.c` | `vp/Makefile:57,121` | 改为链接 `$(WB)/build/libwlbench.a`（x86 与 RV 两条路径各一份变体目录） |
| **B2** 编已删的 `$(WB)/src/wl_fft_cgra.c` | `vp/Makefile:153` | 删除该支路（CGRA-FFT 加速本次不做；`WL_PHY_FIXED` 仅保留纯 C 定点核） |
| **B3** 旧 API 名 | `vp_main.cpp:31,58-65` | 删 `vp_main.cpp`；新 API 由 `programs/wl_run.c` 使用（`wl_config_default`/`wl_state_init`/`wl_run_to_end`/`wl_result_pack`/`WL_RESULT_VERSION`），VP 侧不再直接调核心 |
| **B4** 232 字旧布局对账 | `tools/check_rv_vs_soc.py` 硬编码 `range(232)` | 改为**从结果文件自推字数**（`max(index)+1`），并按 244/16 字头校验；SoC dump（外部、232 字）需重新 dump 才能用，故 `rv-check` **降级为可选目标**，门禁只做「VP vs host」 |
| **B5** `_Static_assert` in C++17 | `wl_phy.h:56-62` | §5 宏包装（已实测） |
| **B6** 弱符号/stub 面 | `vp/Makefile:20,60-69,74,79-82,126-132` | **全删**：不再读 `partition.mk` 的 `CGRACC_WEAK`、不再 `objcopy --globalize/--weaken`、不再编 `host_stubs.c`、不再编 `kernels/viterbi_cgra.c`（`ph_viterbi` 已从主链路删除，`grep -n ph_viterbi core/wl_phy.c` 为空） |

> 结果公平性说明：删除弱符号后 VP 跑的是**纯 C 参考核**（不再由 CGRA 桩接管 `wl_exp`/`crc24_step`），这正是我们要的——**VP 本次的职责是"同一份程序 + 不同 am 是否产出同一份 244 字"**，不是周期账本（N7）。周期精度不作为验收项。

### 6.2 `am/vp/am_vp.c`（纯 C，不 include 任何 VP 私有头）

```c
/* am/vp/am_vp.c —— VP 平台实现。只依赖 wl_am.h/wl_program.h 与 VP 的 C 接口，
 * 不 include gpcp_vp.h（它是 C++），因此本文件可以被 C 编译器编译。 */
#include "wl_am.h"
#include "wl_program.h"
#include "am_sink.h"          /* am/common */

/* VP 侧 C 链接接口（gpcp_vp.h 中已 extern "C"） */
extern void     gpcp_vp_reset(void);
extern uint64_t gpcp_vp_cycles(void);
extern uint32_t gpcp_vp_errors(void);
extern uint32_t gpcp_vp_run_count(void);
extern void     gpcp_vp_dump(const char *path);
extern void     gpcp_vp_set_host_cycles_per_run(double c);   /* VP 侧新增 1 行 C 接口 */

#define WL_VP_CLOCK_MHZ 500u          /* 与 make CLOCK=500 一致；不建模时间时置 0 */

static int g_cycles_sink = -1, g_cycles_off;   /* --cycles FILE */

void wl_am_putch(char c)  { wl_sink_putch(c); }
void wl_am_putstr(const char *s) { wl_sink_putstr(s); }

uint64_t wl_am_uptime_us(void)
{
#if WL_VP_CLOCK_MHZ
    return gpcp_vp_cycles() * 1000ull / WL_VP_CLOCK_MHZ;   /* 周期 → 微秒，单调 */
#else
    return 0;                                              /* 显式声明"该平台不建模时间" */
#endif
}

void wl_am_halt(int code) { wl_sink_flush_all(); exit(code); }

int wl_am_init(int *argc, char ***argv, int *exit_code)
{
    gpcp_vp_reset();
    gpcp_vp_set_host_cycles_per_run(0.0);
    /* 摘除平台参数：--result / --heavy-result / --json（落点）＋ --cycles / --host-cpr */
    int rc = wl_sink_init_args(argc, argv);      /* 通用落点摘除，见 am/common */
    /* --cycles / --host-cpr / --am-help 在此自行处理 */
    return rc;                                    /* 0 继续；1 = 已处理（*exit_code） */
}

int wl_am_cleanup(void)
{
    if (g_cycles_sink >= 0) gpcp_vp_dump(wl_sink_path(g_cycles_sink));
    return wl_sink_close_all();
}

int main(int argc, char **argv)
{
    int rc, code = 0;
    if (wl_am_init(&argc, &argv, &code) != 0) wl_am_halt(code);
    rc = wl_program_main(argc, argv);
    if (wl_am_cleanup() != 0 && rc == 0) rc = 1;
    if (gpcp_vp_errors() != 0 && rc == 0) rc = 2;   /* 保留现状"VP 内部错误 → 2" */
    wl_am_halt(rc);
    return rc;                                       /* 不可达 */
}
```

### 6.3 `am/common/am_sink.c`（host 与 vp 共用，避免两份输出逻辑漂移）

```
状态机：line buffer(512B) ──遇 '\n'──> 判定
  行首匹配 "# am-block " → 取 name：result/heavy/json → 目标 sink（未注册 → DISCARD）
                          "end"           → 回到 DEFAULT(console)
  其它行 → 当前 sink
sink 列表：console(stdout, 不缓冲) / result(--result F) / heavy(--heavy-result F) / json(--json F) / DISCARD
标签行永不写出。超长行（>511B）按普通行进当前 sink。
```

`wl_sink_init_args()` 负责**成对摘除** `--result` / `--heavy-result` / `--json` 并打开文件（`fopen("w")`），
摘除后 `argv` 就地压缩、`*argc` 递减 —— 程序看到的 argc/argv 与"用户只写了 benchmark 参数"完全一致。

### 6.4 `vp/Makefile` 新形态（要点）

```make
WB   ?= $(ROOT)/wlbench
WBLIB := $(WB)/build/libwlbench.a
AM_VP := $(WB)/am/vp/am_vp.c
AM_COMMON := $(WB)/am/common/am_sink.c
INC  := -Iinclude -I$(WB)/include            # 不再需要 -I$(WB)/src、-I$(EMIT)
CFLAGS ?= -O2 -std=c11 -ffp-contract=off     # -fno-inline 删除（原为弱符号服务）

$(BUILD)/gpcp-vp: $(BUILD)/gpcp_vp.o $(BUILD)/am_vp.o $(BUILD)/am_sink.o $(WBLIB)
	$(CXX) $(CXXFLAGS) $^ -o $@
# 无 objcopy / 无 WEAK / 无 host_stubs.c / 无 kernels/viterbi_cgra.c
```

`kernels/viterbi_cgra.c`、`kernels/fft_cgra.c` 保留在仓库（历史记录），但**移出默认构建**；`rv-vit-ab`/`rv-novit` 目标标 `experimental`（`ph_viterbi` 已不存在，A/B 已失去意义）。

### 6.5 244 字对账链

| 环节 | 现状 | 新 |
|---|---|---|
| VP 产出 | `vp_main.cpp` 写 232 字 | `programs/wl_report.c` 写 244 字（同一份代码） |
| 对 host | `tests/test_vp.py` C 项（VP vs `build/wlbench_host`） | 保留，参数改为与 host 一致的全量 CLI（`--preset nr-full --seed 1 --slots 5 --quiet --result`） |
| 在 wlbench 侧一键 | — | `make am-cross`：两平台同参跑 + `tools/am_ab_diff.sh` `diff`，非 0 即失败（A3 证据） |
| 对 SoC dump | `rv-check`（232 字） | 降为可选；脚本改自适应字数，需重新 dump 才可用（N7 不验收） |

---

## 7. 文件变更清单

### 7.1 wlbench 侧

| # | 旧 | 新 | 动作 |
|---|---|---|---|
| 1 | `src/wl_config.c` | `core/wl_config.c` | 移动 |
| 2 | `src/wl_rng.c` | `core/wl_rng.c` | 移动 |
| 3 | `src/wl_channel.c` | `core/wl_channel.c` | 移动 |
| 4 | `src/wl_mac.c` | `core/wl_mac.c` | 移动 |
| 5 | `src/wl_result.c` | `core/wl_result.c` | 移动 |
| 6 | `src/wl_bench.c` | `core/wl_bench.c` | 移动 |
| 7 | `src/wl_crc.c` | `core/wl_crc.c` | 移动 |
| 8 | `src/wl_ldpc.c` | `core/wl_ldpc.c` | 移动 + 7 处断言改宏 |
| 9 | `src/wl_phy.c` | `core/wl_phy.c` | 移动（算法零改动） |
| 10 | `src/wl_phy_fixed.c` | `core/wl_phy_fixed.c` | 移动 |
| 11 | `src/wl_heavy.c` | `core/wl_heavy.c` | 移动 |
| 12 | `src/wl_internal.h` | `core/wl_internal.h` | 移动 |
| 13 | `src/wl_math.h` | `core/wl_math.h` | 移动 |
| 14 | `src/host_main.c` | `programs/wl_host_main.c` → 删除 | 两段式：T01 原样搬家，T02 拆成 6 文件后删除 |
| 15 | `src/phy_selftest.c` | `programs/phy_selftest.c` | 移动 + `printf`→`wl_emit` |
| 16 | `src/heavy_selftest.c` | `programs/heavy_selftest.c` | 移动 + `printf`→`wl_emit` |
| 17 | `tools/perf_probe.c` | `programs/perf_probe.c` | 移动 + `clock_gettime`→`wl_am_uptime_us` |
| 18 | — | `include/wl_compat.h` | 新增 |
| 19 | — | `include/wl_am.h` | 新增 |
| 20 | — | `include/wl_program.h` | 新增 |
| 21 | — | `programs/{wl_run.c,wl_cli.c,wl_cli.h,wl_report.c,wl_report.h,wl_emit.c,wl_emit.h,wl_fmt.c,wl_fmt.h,wl_prog_internal.h}` | 新增 |
| 22 | — | `programs/selftests/am_smoke.c` | 新增 |
| 23 | — | `am/common/am_sink.c`、`am/common/am_sink.h` | 新增 |
| 24 | — | `am/host/am_host.c` | 新增 |
| 25 | — | `am/vp/am_vp.c` | 新增 |
| 26 | — | `tools/am_ab_diff.sh` | 新增 |
| 27 | — | `docs/am.md` | 新增 |
| 28 | `include/wlbench.h` | 同 | 改：`wl_compat.h` + `extern "C"` |
| 29 | `include/wl_phy.h` | 同 | 改：5 处断言 + `extern "C"` |
| 30 | `include/wl_ldpc.h`/`wl_heavy.h`/`wl_phy_fixed.h` | 同 | 改：`extern "C"` |
| 31 | `Makefile` | 同 | 重写（多目标 + `PLATFORM`） |
| 32 | `.gitignore` | 同 | 改：`build/vp/`、`build/q16/`、`*.o` 归位 |
| 33 | `README.md`/`docs/architecture.md`/`docs/api.md`/`docs/cli.md` | 同 | 改：导航与分层图（T05） |
| 34 | `testbench/*`、`eval/*`、`tools/gen_contract.py` | 同 | **不改**（A4/N9） |

### 7.2 VP 侧

| # | 旧 | 新 | 动作 |
|---|---|---|---|
| 35 | `vp/src/vp_main.cpp` | — | 删除（由 `programs/wl_run.c` + `am/vp/am_vp.c` 取代） |
| 36 | `vp/Makefile` | 同 | 重写：删 `wlbench.c`/`wl_fft_cgra.c`/`host_stubs.c`/`objcopy`/`WEAK`/`-fno-inline`；链 `$(WB)/build/libwlbench.a` + `am/vp/*.c` |
| 37 | `vp/include/gpcp_vp.h` | 同 | 改：C 区加 `void gpcp_vp_set_host_cycles_per_run(double);` |
| 38 | `vp/src/gpcp_vp.cpp` | 同 | 改：加 3 行 C 包装实现 |
| 39 | `vp/tools/check_rv_vs_soc.py` | 同 | 改：`range(232)` → 自适应字数（244/16 字头） |
| 40 | `vp/tests/test_vp.py` | 同 | 改：C 项调用参数改为全量 CLI（断言不变） |
| 41 | `vp/run_vp.sh` | 同 | 改：VP 调用参数与新 CLI 对齐（`--quiet --result`） |
| 42 | `vp/kernels/viterbi_cgra.c`、`vp/kernels/fft_cgra.c` | 同 | 保留但移出默认构建（标注 deprecated） |
| 43 | `vp/README.md` | 同 | 改：新构建说明 + 「本仓库不再消费 cgracc/partition.mk」 |

---

## 8. 模块依赖图

### 8.1 组依赖（编译期）

```mermaid
graph TD
    subgraph 契约层["include/（C11 + C++17）"]
        H1[wlbench.h] --> H2[wl_phy.h] --> H3[wl_ldpc.h]
        H4[wl_heavy.h]
        H5[wl_am.h]
        H6[wl_program.h]
        H7[wl_compat.h]
    end
    subgraph 核心库["core/ → libwlbench.a（无 main / 无 I/O）"]
        C1[wl_config] --- C2[wl_rng] --- C3[wl_channel] --- C4[wl_mac]
        C5[wl_result] --- C6[wl_bench] --- C7[wl_crc] --- C8[wl_ldpc]
        C9[wl_phy] --- C10[wl_phy_fixed] --- C11[wl_heavy]
    end
    subgraph 程序层["programs/（只经 4 原语）"]
        P1[wl_run.c] --> P2[wl_cli.c] --> P3[wl_report.c] --> P4[wl_emit.c] --> P5[wl_fmt.c]
    end
    subgraph 平台层["am/（唯一 I/O）"]
        A0[am/common/am_sink.c]
        A1[am/host/am_host.c]
        A2[am/vp/am_vp.c]
    end
    H1 --> 核心库
    H5 --> 程序层
    H6 --> 平台层
    P5 -->|无 libc/libm| P4
    P4 -->|wl_am_putstr/putch| A0
    A1 --> A0
    A2 --> A0
    程序层 --> 核心库
    NOTE["libwlbench.a 只被链接，不含 main（A1）"]
```

### 8.2 类图（契约与服务）

```mermaid
classDiagram
    class WlProgram {
        <<program layer>>
        +wl_program_main(int argc, char** argv) int
        -wl_cli_parse() int
        -run_and_pack() int
        -emit_blocks() void
        -g_state wl_state$
        -g_bench_link_stim wl_bench_link_stim$
    }
    class WlCli {
        +wl_config cfg
        +wl_heavy_cfg hc
        +int quiet
        +int repeat
        +int bench_rx
        +int heavy
        +int json
        +parse(argc, argv) int
        +usage() void
    }
    class WlReport {
        +result_block(uint32_t* words) void
        +heavy_block(cfg, st, uint32_t*) void
        +json(cfg, uint32_t* words) void
        +summary(cfg, uint32_t* words) void
    }
    class WlEmit {
        +str(const char*) void
        +u32(uint32_t) void
        +i32(int32_t) void
        +hex(uint32_t, int width, int zero) void
        +fixed(double, int digits) void
        +sci(int64_t scaled, int exp10, int digits) void
        +doc_begin(const char* name) void
        +doc_end() void
    }
    class WlFmt {
        +u32(char* buf, int cap, uint32_t) int
        +fixed(char* buf, int cap, double, int digits) int
        +sci(char* buf, int cap, int64_t, int exp10, int digits) int
        -two_product(double a, double b, double* p, double* err) void
    }
    class WlAm {
        <<interface>>
        +wl_am_putch(char c) void
        +wl_am_putstr(const char* s) void
        +wl_am_halt(int code) void
        +wl_am_uptime_us() uint64_t
        +wl_am_init(int* argc, char*** argv, int* exit_code) int
        +wl_am_cleanup() int
    }
    class AmSink {
        +wl_sink_putch(char c) void
        +wl_sink_putstr(const char* s) void
        +wl_sink_init_args(int* argc, char*** argv) int
        +wl_sink_close_all() int
        +wl_sink_flush_all() void
        -line[512] char
        -sinks[] FILE*
        -cur_sink int
    }
    class HostAm {
        +main(int argc, char** argv) int
        +uptime_us() uint64_t
    }
    class VpAm {
        +main(int argc, char** argv) int
        +uptime_us() uint64_t
        -cycles_path const char*
        -host_cpr double
    }
    class CoreLib {
        +wl_config_default(wl_config*) void
        +wl_config_validate(cfg, char*, size_t) int
        +wl_state_init(wl_state*, const wl_config*) void
        +wl_run_to_end(wl_state*) void
        +wl_result_pack(const wl_state*, uint32_t*, int) int
        +wl_result_version() int
        +wl_heavy_run(const wl_heavy_cfg*, wl_heavy_stats*) int
        +wl_heavy_result_pack(...) int
    }
    WlProgram *-- WlCli
    WlProgram *-- WlReport
    WlProgram ..> CoreLib : 调用（零 I/O）
    WlCli ..> CoreLib
    WlReport *-- WlEmit
    WlEmit *-- WlFmt
    WlEmit ..> WlAm : putstr / putch
    HostAm ..|> WlAm : 实现
    VpAm ..|> WlAm : 实现
    HostAm *-- AmSink
    VpAm *-- AmSink
```

### 8.3 调用流程（host 一次 `--quiet --result FILE` 全链路）

```mermaid
sequenceDiagram
    participant OS as 进程/环境
    participant HM as am/host/am_host.c : main
    participant SK as am/common/am_sink.c
    participant PG as programs/wl_run.c : wl_program_main
    participant CL as programs/wl_cli.c
    participant RP as programs/wl_report.c
    participant CO as core/ : libwlbench.a

    OS->>HM: main(argc, argv)  ["--preset","nr-full","--quiet","--result","f"]
    HM->>SK: wl_sink_init_args(&argc,&argv)
    SK->>SK: 摘除 --result f → fopen("f","w")，注册 sink[result]
    SK-->>HM: argc 已压缩（剩 --preset nr-full --quiet）
    HM->>PG: wl_program_main(argc, argv)
    PG->>CL: wl_cli_parse()
    CL->>CO: wl_config_default / apply_preset / wl_config_validate
    CL-->>PG: wl_cli{cfg, quiet=1}
    loop repeat 次
        PG->>CO: wl_state_init(&g_state,&cfg); wl_run_to_end(&g_state)
        PG->>CO: wl_result_pack(&g_state, words, 244)
        CO-->>PG: 244
        PG->>PG: repeat>1 时逐值比对（不一致 → 返回 1，不写落点）
    end
    PG->>RP: wl_report_result_block(words)
    RP->>SK: wl_doc_begin("result")  ["# am-block result\n"]
    SK->>SK: 标签行 → 剥离 + 切 sink=result(FILE)
    RP->>SK: "# wlbench result v4: index value\n"
    loop i = 0..243
        RP->>SK: "i words[i]\n"（wl_fmt_u32 十进制）
        SK->>SK: 写入 FILE
    end
    RP->>SK: wl_doc_end() → 切回 console
    Note over PG,SK: quiet=1 → 无摘要；无 heavy → 无 heavy 块
    HM->>SK: wl_am_cleanup() → fflush + fclose(f)
    HM->>OS: wl_am_halt(0)
```

### 8.4 换平台（同一份程序，`am/vp`）

```mermaid
sequenceDiagram
    participant OS as QEMU/RV64 或 x86 进程
    participant VM as am/vp/am_vp.c : main
    participant SK as am/common/am_sink.c
    participant PG as programs/wl_run.c（与 host 完全同一份）
    participant VP as vp/src/gpcp_vp.cpp（C++ 模型）

    OS->>VM: main(argc, argv) ["--preset","nr-full","--slots","5","--quiet","--result","f","--cycles","c"]
    VM->>VP: gpcp_vp_reset(); set_host_cycles_per_run(0)
    VM->>SK: wl_sink_init_args() → 摘 --result / --cycles 等平台参数
    VM->>PG: wl_program_main(argc, argv)
    PG->>PG: 与 host 完全相同的流程（core 纯计算，不经 CGRA 桩）
    PG->>SK: 同样的 "# am-block result" + 244 行
    SK-->>OS: 写入同一格式的结果文件
    VM->>VP: gpcp_vp_dump("c")  ← --cycles 落点
    VM->>VM: rc = gpcp_vp_errors() ? 2 : 0
    VM->>OS: wl_am_halt(rc)
    Note over PG,SK: 判定：host 与 vp 的结果文件必须逐字相同（make am-cross）
```

---

## 9. 有序任务列表

> 原则：**每个任务结束时全部门禁必须绿**（中间态不许把 `make test` 留红）；配置文件集中在 T01；
> 任务内文件相关，不按单文件拆。共 5 个任务（硬上限）。P0 = 本次必须。

### T01 — 项目基础设施：分层目录 + 契约头 C++ 兼容 + 构建多目标（P0，依赖：无）

**做什么**
1. `git mv` 把 11 个核心 `.c` 与 `wl_internal.h`/`wl_math.h` 迁到 `core/`；`host_main.c`/`phy_selftest.c`/`heavy_selftest.c`/`perf_probe.c` 迁到 `programs/`（**内容原样，暂不改 printf**）。
2. 新增 `include/wl_compat.h`（`WL_STATIC_ASSERT` / `WL_EXTERN_C_BEGIN/END` / `WL_NORETURN`）、`include/wl_am.h`、`include/wl_program.h`。
3. `include/wl_phy.h` 5 处、`core/wl_ldpc.c` 7 处断言改宏；7 个头加 `extern "C"` 保护。
4. 重写 `Makefile`：`libwlbench.a`、`$(BUILD)/wlbench_$(PLATFORM)`、`phy/heavy/perf/ldpc-golden` 目标改到新路径；保留 `build/` 与 `build/q16/` 变体隔离与全部门禁目标。
5. `.gitignore` 收口；`README`/`docs/architecture.md` 的路径引用（最小改动，详细文档留 T05）。

**文件**：`core/*`(13)、`programs/{wl_host_main.c,phy_selftest.c,heavy_selftest.c,perf_probe.c}`、`include/{wl_compat.h,wl_am.h,wl_program.h,wlbench.h,wl_phy.h,wl_ldpc.h,wl_heavy.h,wl_phy_fixed.h}`、`core/wl_ldpc.c`、`Makefile`、`.gitignore`。

**验收**：`make test`、`make gate`、`make phy`、`make heavy`、`make contract-check`、`make names`、`make refcheck` 全 0；`WL_PHY_Q16=1` 变体同；`nm build/libwlbench.a | grep -w main` 空；`grep -E "printf|fopen|clock_gettime|<stdio" core/*.c` 空；4 条 C++17 编译命令 0 警告；`git diff --stat testbench eval` 为空。

### T02 — AM 层与程序层：4 原语 + 落点路由 + 6 TU 拆分（P0，依赖：T01）

**做什么**
1. `am/common/am_sink.{h,c}`：行缓冲 + `# am-block` 标签路由 + 落点文件管理 + 参数摘除。
2. `am/host/am_host.c`：4 原语（`fputc`/`fputs(stdout)`、`clock_gettime(CLOCK_MONOTONIC)`、`exit`）+ `wl_am_init/cleanup` + `main`；`_POSIX_C_SOURCE` 只在此文件定义。
3. `programs/wl_fmt.{h,c}`（Dekker TwoProduct）+ `wl_emit` + `wl_report` + `wl_cli` + `wl_run.c`；**删除** `programs/wl_host_main.c`。
4. selftests 与 `perf_probe` 去 `printf`/`clock_gettime`，改走 `wl_emit`/`wl_am_uptime_us`。
5. Makefile 接入 `programs/*.o` + `am/*.o`；新增 `make am-check`（host）。

**文件**：`am/common/*`、`am/host/am_host.c`、`programs/{wl_prog_internal.h,wl_run.c,wl_cli.*,wl_report.*,wl_emit.*,wl_fmt.*}`、`programs/{phy_selftest.c,heavy_selftest.c,perf_probe.c}`、`programs/selftests/am_smoke.c`、`Makefile`。

**验收**：`$(HOST) --quiet --result f` 与改造前逐字一致（preset × seed × `--heavy` × `--repeat` 网格）；非 quiet 控制台输出逐字一致；`--json` 文件逐字一致；`--bench-rx` 不崩且数值量级正确；`make am-check` 绿；全门禁绿；`grep -E "printf|fopen|<stdio" programs/*.c` 空。

### T03 — 门禁与证据收口：A/B 对账、nm/grep 证据、Q16 变体（P0，依赖：T02）

**做什么**
1. `tools/am_ab_diff.sh`：给定两个可执行 + 参数网格，逐字 diff 结果文件并回报差异行。
2. Makefile 新增 `am-ab`（新 host vs 基线 host）、`am-check`（host+vp 若可用）、`am-cross`（host vs vp）；`nm`/`grep` 证据目标 `am-audit`。
3. `programs/selftests/am_smoke.c` 完整断言（putch 顺序、putstr 等价、halt 码 0/7、uptime 单调）；`make fmt-selftest`（调 `snprintf` 对拍，仅测试程序允许链 libc）。
4. `WL_PHY_Q16=1` 变体复跑全部目标。

**文件**：`Makefile`、`tools/am_ab_diff.sh`、`programs/selftests/am_smoke.c`、`programs/selftests/fmt_selftest.c`、`docs/correctness.md`（证据清单小节）。

**验收**：A1/A4/A6/A7/A8/A9 全部证据可复现；A/B 差分为 0；Q16 变体全绿。

### T04 — VP 移植为 am 实现（P0，依赖：T01、T02；可与 T03 并行）

**做什么**
1. 新增 `am/vp/am_vp.c`（4 原语 + `--cycles`/`--host-cpr` + main，不 include VP 私有头）。
2. 重写 `vp/Makefile`：链 `$(WB)/build/libwlbench.a` + `am/vp/*.c` + `am/common/*.c`；删 `wlbench.c`、`wl_fft_cgra.c`、`host_stubs.c`、`partition.mk`、`objcopy`、`WEAK`、`-fno-inline`。
3. 删 `vp/src/vp_main.cpp`；`gpcp_vp.h` + `gpcp_vp.cpp` 加 1 个 C 接口。
4. `check_rv_vs_soc.py` 改自适应字数；`tests/test_vp.py`、`run_vp.sh` 改调用参数。

**文件**：`am/vp/am_vp.c`、`vp/Makefile`、`vp/src/vp_main.cpp`(删)、`vp/include/gpcp_vp.h`、`vp/src/gpcp_vp.cpp`、`vp/tools/check_rv_vs_soc.py`、`vp/tests/test_vp.py`、`vp/run_vp.sh`、`vp/README.md`。

**验收**：`cd vp && make` 退出码 0；构建日志与 `nm` 中无 `objcopy/--globalize-symbol/--weaken-symbol/host_stubs.c/src\/wlbench.c`（A5）；`./build/gpcp-vp --preset nr-full --seed 1 --slots 5 --quiet --result v.txt` 产出 244 字且与 host 同参**逐字相同**（A3）；`python3 tests/test_vp.py --runner ...` 通过。

### T05 — 跨平台一键对账、文档与收口（P0/P1，依赖：T03、T04）

**做什么**
1. `make am-cross` 作为最终门禁接入 `make gate` 尾部（或 `make gate-am`）；`make PLATFORM=verilator` 预留接口（P1 不排期）。
2. 写 `docs/am.md`（4 原语语义 / 落点归属 / 新增平台 checklist / 各平台 `uptime_us` 语义）；更新 `docs/api.md`、`docs/cli.md`（落点归属说明）、`docs/architecture.md`（分层图）、`README.md`。
3. 全门禁最终复跑并记录退出码表（host + Q16 + VP）。

**文件**：`Makefile`、`docs/am.md`、`docs/api.md`、`docs/cli.md`、`docs/architecture.md`、`README.md`、`docs/qa-report-am.md`（QA 用）。

**验收**：A1..A9 一表打勾；`git status` 显示 `testbench/`、`eval/` 零改动；文档导航可达。

### 9.1 任务依赖图

```mermaid
graph LR
    T01[T01 基础设施<br/>core/ + wl_am.h + Makefile] --> T02[T02 AM 层 + 程序层拆分]
    T02 --> T03[T03 门禁与证据收口]
    T02 --> T04[T04 VP 移植为 am 实现]
    T03 --> T05[T05 跨平台对账 + 文档收口]
    T04 --> T05
    T03 -.->|可并行| T04
```

---

## 10. 风险与待明确

### 10.1 风险与缓解

| # | 风险 | 影响 | 缓解（已内建到设计/任务） |
|---|---|---|---|
| R1 | 程序层自写格式化与 `printf` 不完全等价 | 摘要/JSON 文本漂移（`--json` 会被 `score.py --correct` 读） | Dekker TwoProduct + 精确 0.5 比较（**已实测 200 万例逐字一致**，仅 `-0.0` 需补 signbit）；`%.2e` 走整数数字串（精确）；`make fmt-selftest` 对 `snprintf` 随机对拍进门禁 |
| R2 | 大对象落栈 | 栈溢出（满带宽 1.53 MiB + `wl_state` 4.3 MiB） | `g_state` / `g_bench_link_stim` 保持**文件级 static**于 `programs/wl_run.c`；`am/` 只允许 ≤512 B 行缓冲；A8 复跑 |
| R3 | "逐字一致"判据太窄（只测 `--quiet`） | 非 quiet 组合漂移无感知 | `tools/am_ab_diff.sh` 覆盖 preset×seed × {quiet, 非 quiet} × {`--json`,`--heavy-result`,`--repeat`,`--bench-rx`} 网格，宿主二进制用 `git stash` 前的 HEAD 编出作基线 |
| R4 | 换行符 / 路径大小写 | WSL 下 make 报 "missing separator"；`/mnt/d` 大小写不敏感 | 新增目录名全小写（`core/` `am/`）；`.gitattributes` 已钉 `eol=lf`；新增 `.c/.h/.sh` 保存为 LF（T01/T02 提交前 `file` 校验） |
| R5 | VP 不建模时间 | `--bench-rx`/`perf` 在 VP 上数值无意义 | `wl_am_uptime_us` 语义显式声明（`WL_VP_CLOCK_MHZ` 0 表示不建模）；N7 已明确不作为验收项；`docs/am.md` 写清 |
| R6 | 移除 `-fno-inline` 后数值差异 | host 与 VP 结果不再逐字相同 | 两边保留 `-ffp-contract=off`（禁 FMA 收窄）；`-O2 -std=c11` 相同；若仍差分，逐 TU 回退 `-fno-inline` 并用 `make am-cross` 定位（`am_ab_diff.sh` 给首个差异索引 → 映射到 `contract.gen.py` 字段名） |
| R7 | `cgracc/partition.mk`、`host_stubs.c` 指向已删文件 | 任何残留引用都会让 VP 构建失败 | vp 侧彻底不消费；`vp/README.md` 声明"CGRA 加速桩路径本次废弃，需 cgracc 重新 emit 到 `core/` 路径"；`grep -rn "wlbench.c\|host_stubs" vp/Makefile` 必须为空（A5 证据） |
| R8 | SoC dump 仍是 232 字 | `rv-check` 报假失败 | `rv-check` 降级 `experimental`，不进门禁；脚本改自适应字数；门禁只认 host↔VP |
| R9 | `extern "C"` 插入干扰 `gen_contract.py` 解析 | `make contract-check` 报 diff | T01 验收项：`make contract-check` 必须 0 且 `docs/result-contract.md` 无 diff；若解析受影响，把保护宏放到文件末尾区（解析器只看 `enum {` 与 `#define`） |
| R10 | `--quiet` 且无落点时文档块被丢弃 | 语义变化（有助益：解决 heavy 文件被 244 行污染） | 显式写进 `docs/am.md`；`host --quiet` 仍零输出、`host` 仍只打摘要，与现状一致 |
| R11 | `# am-block` 标签是对"4 原语"的一次协议扩展 | 若 team-lead 不接受，需改路由实现（不动原语） | 备选 A：平台按行首 `# wlbench <name> result` 启发式路由（无新协议，但平台需认识契约行）；备选 B：`--result` 语义降级为"整条流落文件"（破坏非 quiet 现状）。见 §10.2 Q1 |

### 10.2 待明确（均给默认假设，不阻塞开工）

| # | 问题 | 默认假设（本文按此设计） |
|---|---|---|
| Q1 | `# am-block <name>` / `# am-block end` 标签行（平台协议、必被剥离、不进任何落点文件）是否批准？ | **批准**。这是"程序只表达文本是什么、平台只表达落哪去"的最小方案，且不新增原语、不改落点文件一个字节。若不批准，回退备选 A（平台按 `# wlbench ` 行头路由），代价是平台耦合契约行文本 |
| Q2 | `--json` 由程序打印（平台只落盘）是否可以？ | **可以且必须**：JSON 含 `cfg` 与 244 字的字段值，平台拿不到；"把数组交平台"已被否决，所以只能程序打印。JSON 全为整数/十六进制/字符串，逐字一致可 100% 保证 |
| Q3 | `--cycles`、`--host-cpr`、`--am-help` 是否作为 VP 平台参数（由 `am/vp` 摘除）？ | 是。`--help` 仍是程序语义（Q7）；平台帮助用 `--am-help` 以免两套帮助互相覆盖 |
| Q4 | `make vp` 采用"委托 VP 仓库构建"（`$(MAKE) -C $(VP_ROOT) WB=$(CURDIR)`）还是 wlbench 内自行链接 VP 的 C++ 模型？ | **委托**。单一所有者，避免两处链接规则漂移；`VP_ROOT ?= ../vp`，缺失时打印明确提示 |
| Q5 | `wl_am_halt` 只允许平台调用，程序通过返回值表达退出码 —— 是否接受？ | 接受（PRD Q7 允许二选一，取返回值，便于单元测试与 `--repeat` 语义统一） |
| Q6 | `am/verilator/`（P1-1）是否本次排期？ | 不排期。只留 `PLATFORM` 变量与目录约定，`make PLATFORM=verilator` 的接口说明写进 `docs/am.md` |
| Q7 | 自检程序（`phy_selftest`/`heavy_selftest`/`perf_probe`）是否需要跨平台跑？ | 只要求 host 平台全绿；VP 上只需 `am_smoke` + 主程序对账（P0-4 只要求"每个 am 实现的原语冒烟"） |
| Q8 | `docs/sequence-diagram.mermaid` / `docs/class-diagram.mermaid` 是否覆盖基线文件？ | **不覆盖**。基线两张图属于 `docs/architecture.md`，本次图内联在本文 §8，避免破坏基线文档的图文对应关系 |
