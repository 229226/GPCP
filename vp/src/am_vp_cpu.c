/* am/vp/am_vp_cpu.c —— VP 平台实现（vp 侧 fork）+ CPU 指令周期折算
 *
 * FORK 基线：wlbench @ 2c696fa740516f6e203ab0ec2c9000145326b18b 的
 * am/vp/am_vp.c。A6 硬约束：vp 成仓不改 wlbench 任何文件，因此 VP 侧
 * 自持一份平台层；wlbench 自己的 `make vp && am-cross` 仍用原件。
 * 漂移检查：本文件与基线的 diff 应只含【CPU 折算】相关增量（本注释、
 * --ipc/--gate/--calib 参数、preset/seed/slots/ues 键提取、cleanup 折算），
 * 4 原语与生命周期骨架保持机械可 diff（见 tests/test_calib.py）。
 *
 * 相对基线的增量（CPU 指令周期折算，架构 docs/architecture-cpu-cycle.md §4）：
 *   --ipc F        IPC 配置（默认 1.0；仅影响折算除法，不需重标定）
 *   --gate         查表未命中硬失败 exit 3（CI；GPCP_VP_GATE=1 等效）
 *   --calib FILE   标定表路径（默认 calib/cpu_insn_table.json）
 *   初始化时按 (preset, seed, n_ue, slots) 查表（last-wins 提取，与
 *   wl_cli 语义一致），cleanup 时 gpcp_vp_account_cpu() 追加 CPU 账。
 *   未命中：--gate 硬失败；交互 WARN + calib_status=missing(...)，禁止静默 0。
 *
 * 基线原有的其余语义（4 原语、--cycles/--host-cpr、uptime、halt、main）
 * 一字不动。
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wl_am.h"
#include "wl_program.h"

#include "am_sink.h"

#include "calib_table.h"

/* ---- VP 侧 C 链接接口（gpcp_vp.h 中已 extern "C"） ---- */
extern void     gpcp_vp_reset(void);
extern uint64_t gpcp_vp_cycles(void);
extern uint32_t gpcp_vp_errors(void);
extern uint32_t gpcp_vp_run_count(void);
extern void     gpcp_vp_dump(const char *path);
extern void     gpcp_vp_set_host_cycles_per_run(double c);
/* CPU 折算新增 */
extern void     gpcp_vp_set_ipc(double ipc);
extern void     gpcp_vp_account_cpu(uint64_t insn);
extern void     gpcp_vp_set_calib_status(const char *status);
extern void     gpcp_vp_set_cpu_offload(uint64_t insn);
/* trace（C-VPTR@1）：--trace/--trace-file/--trace-from/--trace-to。 */
extern void     gpcp_vp_trace_config(const char *mask, const char *file,
                                     unsigned long long from, unsigned long long to);

/* 编译期指纹注入：Makefile 用 tools/gcda2insn.py --fingerprint 计算
 * wlbench 源清单 digest 后 -DWB_CALIB_DIGEST 传入。运行期表内 digest
 * 不匹配 = 未命中（表过期检测，P1-3 的免费实现）。 */
#ifndef WB_CALIB_DIGEST
#define WB_CALIB_DIGEST "unversioned"
#endif
#ifndef WB_CALIB_TABLE
#define WB_CALIB_TABLE "calib/cpu_insn_table.json"
#endif
/* 被 CGRA 接管（host_stubs 强符号替换）的内核名单，空格分隔。由 gen_mixed.sh
 * 按 CGRACC_WEAK 注入给混合构建的 am_vp_cpu_cgra.o；纯 C baseline 的
 * am_vp_cpu.o 不定义该宏（空串 → 不扣减），两种口径互不污染。 */
#ifndef WB_CGRA_WEAK_KERNELS
#define WB_CGRA_WEAK_KERNELS ""
#endif

/* 声明时钟：与 make CLOCK=500 一致。置 0 表示"该平台不建模时间"。 */
#ifndef WL_VP_CLOCK_MHZ
#define WL_VP_CLOCK_MHZ 500u
#endif

static const char *g_cycles_path;   /* --cycles 落点（平台自己的账本，不是文本流） */
static double      g_host_cpr;      /* --host-cpr */
static double      g_ipc;           /* --ipc（默认 1.0） */
static int         g_gate;          /* --gate / GPCP_VP_GATE=1 */
static const char *g_calib_path;    /* --calib（默认 WB_CALIB_TABLE） */

/* ---- 查表键（last-wins 提取，缺省值与 wl_config_default/wl_cli 一致） ---- */
static char g_preset[32] = "default";
static long g_seed  = 1;    /* wl_config_default: seed = 1 */
static long g_slots = 500;  /* wl_config_default: slots = 500 */
static long g_n_ue  = 8;    /* wl_config_default: n_ue = 8（preset 可能覆盖） */
static long g_repeat = 1;   /* --repeat：!=1 时按未命中处理（模型只覆盖单遍） */

static uint64_t    g_cpu_insn = 0;      /* 命中时的动态指令数 */
static uint64_t    g_offload_insn = 0;  /* 被 CGRA 下沉内核的 CPU self 指令（扣减量） */
static uint64_t    g_cpu_insn_eff = 0;  /* 计入 CPU 周期账的指令数 = g_cpu_insn - g_offload_insn */
static const char *g_calib_status = "missing(no-table)";
static int         g_calib_hit = 0;

/* preset 隐含 n_ue（与 wl_cli.c apply_preset 一字不差：default 8 /
 * overload 16 / nr-full 1；其它 preset 不改 n_ue → 8） */
static long preset_n_ue(const char *name)
{
    if (strcmp(name, "overload") == 0) return 16;
    if (strcmp(name, "nr-full") == 0)  return 1;
    return 8;
}

/* ---------------------------------------------------------------- 4 原语 */
void wl_am_putch(char c)
{
    wl_sink_putch(c);
}

void wl_am_putstr(const char *s)
{
    wl_sink_putstr(s);
}

uint64_t wl_am_uptime_us(void)
{
#if WL_VP_CLOCK_MHZ
    /* 周期 -> 微秒：cycles * 1e6 / (MHz * 1e6) * 1e6 = cycles * 1e6 / MHz */
    return gpcp_vp_cycles() * 1000000ull / (uint64_t)WL_VP_CLOCK_MHZ;
#else
    return 0u;      /* 显式声明：该平台不提供时间 */
#endif
}

WL_NORETURN void wl_am_halt(int code)
{
    wl_sink_flush_all();
    exit(code);
}

/* ---------------------------------------------------------------- 平台生命周期 */
static void am_usage(void)
{
    wl_am_putstr(
        "wlbench am/vp —— GPCP 虚拟原型平台层帮助（4 原语同 host）\n"
        "用法: gpcp-vp [benchmark 选项] [平台选项]\n\n"
        "[平台选项]（由 am/vp 从 argv 摘除，程序层看不到）\n"
        "  --result FILE         结果字块落点\n"
        "  --heavy-result FILE   重负载结果块落点（同时等价于 --heavy）\n"
        "  --json FILE           JSON 摘要落点\n"
        "  --cycles FILE         周期账本落点（64 计数器 + perf_npes/perf_ext + 逐 run 周期）\n"
        "  --host-cpr F          每次阵列 run 的主机周期折算（0 = 不建模，默认）\n"
        "  --ipc F               CPU 折算 IPC（默认 1.0；0/负值 = 参数错误）\n"
        "  --trace MASK          结构化 trace：run,spad,dma（空 = 关，默认关）\n"
        "  --trace-file FILE     trace 落点文件（缺省 stderr）\n"
        "  --trace-from N        trace 起始周期（默认 0）\n"
        "  --trace-to N          trace 结束周期（默认不限）\n"
        "  --gate                查表未命中硬失败 exit 3（或环境 GPCP_VP_GATE=1）\n"
        "  --calib FILE          CPU 指令数标定表（默认 " WB_CALIB_TABLE "）\n"
        "  --am-help             打印本帮助并退出 0\n\n"
        "benchmark 选项见 --help。VP 不建模墙钟：--bench-rx 的耗时无意义。\n"
        "CPU 账本：命中时 dump 追加 cpu_insn/cpu_cycles/calib_status=ok；\n"
        "未命中时 WARN + calib_status=missing(...)，绝不静默 0。\n");
}

/* 摘除 VP 专有参数（就地压缩 argv），并 last-wins 捕获查表键。
 * 返回 0 = 正常；1 = 参数错误。 */
static int vp_args(int *argc, char ***argv)
{
    char **a;
    int n, i, keep = 1;
    const char *tr_mask = 0, *tr_file = 0;
    unsigned long long tr_from = 0, tr_to = 0;

    if (argc == 0 || argv == 0 || *argv == 0) return 0;
    n = *argc;
    a = *argv;

    for (i = 1; i < n; ) {
        const char *k = a[i];
        if (strcmp(k, "--cycles") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            g_cycles_path = a[i + 1];
            i += 2;
        } else if (strcmp(k, "--host-cpr") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            g_host_cpr = strtod(a[i + 1], 0);
            i += 2;
        } else if (strcmp(k, "--ipc") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            g_ipc = strtod(a[i + 1], 0);
            if (g_ipc <= 0.0) {
                fprintf(stderr, "gpcp-vp: --ipc 必须为正数（得到 %s）\n", a[i + 1]);
                return 1;
            }
            i += 2;
        } else if (strcmp(k, "--gate") == 0) {
            g_gate = 1;
            i += 1;
        } else if (strcmp(k, "--calib") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            g_calib_path = a[i + 1];
            i += 2;
        } else if (strcmp(k, "--trace") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            tr_mask = a[i + 1];
            i += 2;
        } else if (strcmp(k, "--trace-file") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            tr_file = a[i + 1];
            i += 2;
        } else if (strcmp(k, "--trace-from") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            tr_from = strtoull(a[i + 1], 0, 0);
            i += 2;
        } else if (strcmp(k, "--trace-to") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            tr_to = strtoull(a[i + 1], 0, 0);
            i += 2;
        } else {
            /* 查表键 peek（不摘除，程序层照常解析；last-wins 与 wl_cli 一致） */
            const char *v = (i + 1 < n) ? a[i + 1] : 0;
            if (strcmp(k, "--preset") == 0 && v != 0) {
                snprintf(g_preset, sizeof g_preset, "%s", v);
                g_n_ue = preset_n_ue(v);   /* preset 立即套用，可被后续 --ues 覆盖 */
            } else if (strcmp(k, "--seed") == 0 && v != 0) {
                g_seed = atol(v);
            } else if (strcmp(k, "--slots") == 0 && v != 0) {
                g_slots = atol(v);
            } else if (strcmp(k, "--ues") == 0 && v != 0) {
                g_n_ue = atol(v);
            } else if (strcmp(k, "--repeat") == 0 && v != 0) {
                g_repeat = atol(v);
            }
            a[keep++] = a[i];
            i++;
        }
    }
    a[keep] = 0;
    *argc = keep;
    if (tr_mask != 0) gpcp_vp_trace_config(tr_mask, tr_file, tr_from, tr_to);
    return 0;
}

/* 把 WB_CGRA_WEAK_KERNELS 的 `_compact` 名映射为标定表里的 `_cgra` 名（空格分隔）。
 * 返回 1 = 成功；0 = 拼接超过 cap-1 字节，mapped 清空（调用方按"不扣"处理）。 */
static int build_offload_names(char *mapped, size_t cap)
{
    const char *src = WB_CGRA_WEAK_KERNELS;
    size_t out = 0;

    mapped[0] = '\0';
    while (*src != '\0') {
        const char *tok, *end, *p;
        int first = (out == 0);

        while (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n') src++;
        if (*src == '\0') break;
        tok = src;
        while (*src != '\0' && *src != ' ' && *src != '\t' &&
               *src != '\r' && *src != '\n') src++;
        end = src;

        if (!first) {
            if (out + 1 > cap - 1) goto overflow;
            mapped[out++] = ' ';
        }
        p = tok;
        while (p < end) {
            if (end - p >= 8 && strncmp(p, "_compact", 8) == 0) {
                if (out + 5 > cap - 1) goto overflow;   /* "_cgra" = 5 字节 */
                memcpy(mapped + out, "_cgra", 5);
                out += 5;
                p += 8;
            } else {
                if (out + 1 > cap - 1) goto overflow;
                mapped[out++] = *p++;
            }
        }
    }
    mapped[out] = '\0';
    return 1;

overflow:
    mapped[0] = '\0';
    return 0;
}

/* 初始化时查表（fail fast）：命中则记下 insn，未命中按 Q3 双策略处理。 */
static void calib_resolve(void)
{
    calib_status st;
    const char *table = (g_calib_path != 0) ? g_calib_path : WB_CALIB_TABLE;

    st = calib_load(table, WB_CALIB_DIGEST);
    if (st != CALIB_OK) {
        g_calib_status = calib_status_str(st);
        g_calib_hit = 0;
    } else if (g_repeat != 1) {
        /* 折算模型只覆盖单遍 --repeat=1；多遍按未命中处理，禁止静默给 0 */
        fprintf(stderr, "WARN: cpu calib miss: --repeat %ld != 1 不在模型覆盖范围 "
                        "(preset=%s seed=%ld n_ue=%ld slots=%ld)\n",
                g_repeat, g_preset, g_seed, g_n_ue, g_slots);
        g_calib_status = calib_status_str(CALIB_MISS_NO_ENTRY);
        g_calib_hit = 0;
    } else {
        st = calib_lookup(g_preset, g_seed, g_n_ue, g_slots, &g_cpu_insn);
        g_calib_status = calib_status_str(st);
        g_calib_hit = (st == CALIB_OK);
    }

    if (!g_calib_hit) {
        if (g_gate) {
            fprintf(stderr, "gpcp-vp: calib gate failure: %s (table=%s digest=%s "
                            "preset=%s seed=%ld n_ue=%ld slots=%ld)\n",
                    g_calib_status, table, WB_CALIB_DIGEST,
                    g_preset, g_seed, g_n_ue, g_slots);
            wl_am_halt(3);      /* CI 硬失败（Q3） */
        }
        fprintf(stderr, "WARN: cpu calib miss: %s (table=%s preset=%s seed=%ld "
                        "n_ue=%ld slots=%ld) —— CPU 周期项将缺失，"
                        "账本 calib_status 已显式标记\n",
                g_calib_status, table, g_preset, g_seed, g_n_ue, g_slots);
        g_cpu_insn = 0;
        g_offload_insn = 0;
        g_cpu_insn_eff = 0;
    } else {
        fprintf(stderr, "cpu calib hit: insn=%llu ipc=%.3f cycles=%llu "
                        "(preset=%s seed=%ld n_ue=%ld slots=%ld)\n",
                (unsigned long long)g_cpu_insn, g_ipc,
                (unsigned long long)(g_cpu_insn / g_ipc + 0.5),
                g_preset, g_seed, g_n_ue, g_slots);

        /* offload 记账：仅当 compact 下沉启用时，把被 CGRA 接管的 kernel 的 CPU
         * self 指令从总量里扣掉；host 模式（未启 compact）不扣。阵列周期由 VP
         * 在运行中另行累加（见 gpcp_vp.array_run/array_begin）。 */
        g_offload_insn = 0;
        g_cpu_insn_eff = g_cpu_insn;
        {
            const char *compact = getenv("WL_LDPC_CGRA_COMPACT");
            if (compact != 0 && compact[0] != '\0' && strcmp(compact, "0") != 0) {
                static char mapped[4096];
                int n_matched = 0, n_total = 0;
                uint64_t off;

                if (!build_offload_names(mapped, sizeof mapped))
                    fprintf(stderr, "WARN: offload 名单映射超过 4095 字节，"
                                    "按不扣处理\n");
                if (mapped[0] != '\0') {
                    off = calib_offload_insn(g_preset, g_seed, g_n_ue, g_slots,
                                             mapped, &n_matched, &n_total);
                    if (off > g_cpu_insn) off = g_cpu_insn;   /* 下界保护：不能扣成负数 */
                    g_offload_insn = off;
                    g_cpu_insn_eff = g_cpu_insn - off;
                    fprintf(stderr, "cpu offload: kernels='%s' matched=%d/%d "
                                    "offload_insn=%llu cpu_insn_effective=%llu\n",
                            mapped, n_matched, n_total,
                            (unsigned long long)g_offload_insn,
                            (unsigned long long)g_cpu_insn_eff);
                    if (off == 0)
                        fprintf(stderr, "WARN: compact 已启用但 offload_insn=0 "
                                        "(mapped='%s' preset=%s seed=%ld n_ue=%ld "
                                        "slots=%ld)\n",
                                mapped, g_preset, g_seed, g_n_ue, g_slots);
                    if (n_total > 0 && n_matched < n_total)
                        fprintf(stderr, "WARN: offload 名单中 %d 个内核在标定表 "
                                        "per_kernel_insn 里缺失（按 0 扣减）\n",
                                n_total - n_matched);
                }
            }
        }
    }
}

int wl_am_init(int *argc, char ***argv, int *exit_code)
{
    int i, n;

    g_cycles_path = 0;
    g_host_cpr = 0.0;
    g_ipc = 1.0;
    g_gate = 0;
    g_calib_path = 0;
    g_cpu_insn = 0;
    g_calib_hit = 0;
    g_calib_status = "missing(no-table)";
    snprintf(g_preset, sizeof g_preset, "default");
    g_seed = 1;
    g_slots = 500;
    g_n_ue = 8;
    g_repeat = 1;

    gpcp_vp_reset();
    gpcp_vp_set_host_cycles_per_run(0.0);

    if (wl_sink_init_args(argc, argv) != 0) {   /* 落点参数 */
        *exit_code = 1;
        return 1;
    }
    if (vp_args(argc, argv) != 0) {             /* 平台专有参数 */
        *exit_code = 1;
        return 1;
    }
    n = *argc;
    for (i = 1; i < n; i++) {
        if (strcmp((*argv)[i], "--am-help") == 0) {
            am_usage();
            *exit_code = 0;
            return 1;
        }
    }
    {
        const char *env = getenv("GPCP_VP_GATE");
        if (env != 0 && env[0] != '\0' && strcmp(env, "0") != 0) g_gate = 1;
    }
    gpcp_vp_set_host_cycles_per_run(g_host_cpr);
    gpcp_vp_set_ipc(g_ipc);
    calib_resolve();
    return 0;
}

int wl_am_cleanup(void)
{
    int bad = wl_sink_close_all();
    /* CPU 折算在 cleanup 一次性追加：advance(insn/IPC, cpu=true)。
     * CGRA 记账（array/dma/axilite/D$）一字不动；总账 = CGRA 时间线 + CPU 单行。
     * 混合构建（有下沉内核时）记的是扣掉被接管内核 self 指令后的有效指令数。 */
    if (g_calib_hit) gpcp_vp_account_cpu(g_cpu_insn_eff);
    gpcp_vp_set_cpu_offload(g_offload_insn);
    gpcp_vp_set_calib_status(g_calib_status);
    if (g_cycles_path != 0) gpcp_vp_dump(g_cycles_path);
    return bad;
}

#ifndef WL_AM_NO_MAIN
int main(int argc, char **argv)
{
    int rc, code = 0;

    if (wl_am_init(&argc, &argv, &code) != 0) wl_am_halt(code);
    rc = wl_program_main(argc, argv);
    if (wl_am_cleanup() != 0 && rc == 0) rc = 1;
    if (gpcp_vp_errors() != 0 && rc == 0) rc = 2;   /* 保留旧语义：VP 内部错误 -> 2 */
    wl_am_halt(rc);
    return rc;      /* 不可达 */
}
#endif /* WL_AM_NO_MAIN */
