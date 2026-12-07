/* am_sink.c —— 行缓冲 + `# am-block` 标签路由 + 落点文件管理
 *
 * 状态机（见 docs/am.md）：
 *
 *   putch ──> 行缓冲(512B)
 *                │ 遇 '\n'
 *                ▼
 *        行首是 "# am-block " ?
 *          ├── 是，name = result/heavy/json  -> 切到该落点（未打开 -> DISCARD）
 *          ├── 是，name = "end"              -> 切回 CONSOLE
 *          ├── 是，name 不认识               -> 当普通行（透明）
 *          └── 否                            -> 写当前落点
 *        标签行永不写出。
 *
 * 超长行（>= 511 字节）不再参与标签判定，直接按普通文本落当前 sink，
 * 因此本模块对任意长行是"透传"的，不会截断内容。
 *
 * 约束：只在 am/ 内部使用；不引入动态内存、不依赖 locale。
 */
#include "am_sink.h"

#include <stdlib.h>
#include <string.h>

#define WL_SINK_LINE_CAP   512          /* 单行缓冲上限（含结尾 '\0' 位） */
#define WL_SINK_DIAG_TAG   "wlbench: "  /* 诊断行前缀（P2-3 镜像到 stderr） */

static struct {
    FILE       *f;
    const char *path;
    int         write_error;
} g_sinks[WL_SINK_COUNT];

static char g_line[WL_SINK_LINE_CAP];
static int  g_len;              /* 已缓冲字节数 */
static int  g_overflow;         /* 本行已因超长按普通文本写过一次 */
static int  g_cur;              /* 当前 sink 编号，WL_SINK_DISCARD = 丢弃 */
static int  g_mirror;           /* 诊断镜像到 stderr */

/* ---------------------------------------------------------------- 底层写 */
static void raw_write(int which, const char *p, int n)
{
    if (which == WL_SINK_DISCARD || n <= 0) return;
    if (which == WL_SINK_CONSOLE) {
        (void)fwrite(p, 1u, (size_t)n, stdout);
        return;
    }
    if (which < 0 || which >= WL_SINK_COUNT) return;
    if (g_sinks[which].f == 0) return;
    if (fwrite(p, 1u, (size_t)n, g_sinks[which].f) != (size_t)n)
        g_sinks[which].write_error = 1;
}

/* ---------------------------------------------------------------- 标签判定 */

/* 把块名翻译成落点编号；不认识返回 WL_SINK_DISCARD 之外的 -2 表示"不是块名"。 */
static int lookup_block(const char *name)
{
    if (strcmp(name, WL_AM_DOC_RESULT) == 0) return WL_SINK_RESULT;
    if (strcmp(name, WL_AM_DOC_HEAVY) == 0)  return WL_SINK_HEAVY;
    if (strcmp(name, WL_AM_DOC_JSON) == 0)   return WL_SINK_JSON;
    return -2;
}

/* 尝试把当前行当作标签行处理。返回 1 = 已处理（整行剥离），0 = 不是标签行。 */
static int try_block_tag(void)
{
    const size_t plen = sizeof(WL_AM_BLOCK_PREFIX) - 1u;
    const char *name;
    int which;

    if (g_len <= 0 || g_line[0] != '#') return 0;
    g_line[g_len] = '\0';                       /* g_len <= CAP-1，安全 */
    if (strncmp(g_line, WL_AM_BLOCK_PREFIX, plen) != 0) return 0;

    name = g_line + plen;
    if (strcmp(name, "end") == 0) {             /* "# am-block end" */
        g_cur = WL_SINK_CONSOLE;
        return 1;
    }
    which = lookup_block(name);
    if (which < 0) return 0;                    /* 不认识：按普通行透传 */
    /* 落点未注册（用户没给这个文件）-> 整块丢弃，且不污染其它落点。 */
    g_cur = wl_sink_is_open(which) ? which : WL_SINK_DISCARD;
    return 1;
}

static void emit_line(void)
{
    if (!g_overflow && try_block_tag()) {       /* 标签行：剥离 */
        g_len = 0;
        g_overflow = 0;
        return;
    }
    raw_write(g_cur, g_line, g_len);
    raw_write(g_cur, "\n", 1);
    if (g_mirror && g_cur == WL_SINK_CONSOLE && g_len > 0) {
        size_t tlen = sizeof(WL_SINK_DIAG_TAG) - 1u;
        if ((size_t)g_len >= tlen &&
            strncmp(g_line, WL_SINK_DIAG_TAG, tlen) == 0) {
            g_line[g_len] = '\0';
            (void)fwrite(g_line, 1u, (size_t)g_len, stderr);
            (void)fwrite("\n", 1u, 1u, stderr);
        }
    }
    g_len = 0;
    g_overflow = 0;
}

/* ---------------------------------------------------------------- 4 原语落地 */
void wl_sink_putch(char c)
{
    if (c == '\n') {
        emit_line();
        return;
    }
    if (g_len < WL_SINK_LINE_CAP - 1) {
        g_line[g_len++] = c;
        return;
    }
    /* 超长行：先把手上的部分当普通文本落出去，后续继续攒块 */
    g_overflow = 1;
    raw_write(g_cur, g_line, g_len);
    g_line[0] = c;
    g_len = 1;
}

void wl_sink_putstr(const char *s)
{
    int i = 0;
    if (s == 0) return;
    while (s[i] != '\0') {
        wl_sink_putch(s[i]);
        i++;
    }
}

void wl_sink_flush_all(void)
{
    int i;
    if (g_len > 0) {
        raw_write(g_cur, g_line, g_len);
        g_len = 0;
        g_overflow = 0;
    }
    (void)fflush(stdout);
    for (i = 0; i < WL_SINK_COUNT; i++)
        if (g_sinks[i].f != 0) (void)fflush(g_sinks[i].f);
    (void)fflush(stderr);
}

void wl_sink_set_stderr_mirror(int on)
{
    g_mirror = on ? 1 : 0;
}

/* ---------------------------------------------------------------- 落点管理 */
static int open_sink(int which, const char *path)
{
    FILE *f;
    if (which <= WL_SINK_CONSOLE || which >= WL_SINK_COUNT) return -1;
    if (g_sinks[which].f != 0) {                /* 同一落点重复给：后者覆盖 */
        (void)fclose(g_sinks[which].f);
        g_sinks[which].f = 0;
    }
    f = fopen(path, "w");
    if (f == 0) return -1;
    g_sinks[which].f = f;
    g_sinks[which].path = path;
    g_sinks[which].write_error = 0;
    return 0;
}

int wl_sink_is_open(int which)
{
    if (which < 0 || which >= WL_SINK_COUNT) return 0;
    return g_sinks[which].f != 0;
}

const char *wl_sink_path(int which)
{
    if (which < 0 || which >= WL_SINK_COUNT) return 0;
    return g_sinks[which].path;
}

int wl_sink_close_all(void)
{
    int i, bad = 0;
    wl_sink_flush_all();
    for (i = 0; i < WL_SINK_COUNT; i++) {
        if (g_sinks[i].f == 0) continue;
        if (g_sinks[i].write_error) bad = 1;
        if (fclose(g_sinks[i].f) != 0) bad = 1;
        g_sinks[i].f = 0;
    }
    return bad;
}

/* ---------------------------------------------------------------- 参数摘除 */

/* 依次尝试匹配三个落点参数。返回消耗的 token 数（0/2），1 表示"已就地改写并保留 1 个"。 */
static int take_sink_arg(char **argv, int argc, int i)
{
    const char *k = argv[i];

    if (strcmp(k, "--result") == 0) {
        if (i + 1 >= argc) return 0;            /* 缺值：留给程序报错 */
        if (open_sink(WL_SINK_RESULT, argv[i + 1]) != 0) {
            wl_sink_putstr("wlbench: 无法写入 ");
            wl_sink_putstr(argv[i + 1]);
            wl_sink_putstr("\n");
            return -1;
        }
        return 2;
    }
    if (strcmp(k, "--heavy-result") == 0) {
        if (i + 1 >= argc) return 0;
        if (open_sink(WL_SINK_HEAVY, argv[i + 1]) != 0) {
            wl_sink_putstr("wlbench: 无法写重负载结果: ");
            wl_sink_putstr(argv[i + 1]);
            wl_sink_putstr("\n");
            return -1;
        }
        return 1;                                /* 见下：改写成 `--heavy on` */
    }
    if (strcmp(k, "--json") == 0) {
        if (i + 1 >= argc) return 0;
        if (open_sink(WL_SINK_JSON, argv[i + 1]) != 0) {
            wl_sink_putstr("wlbench: 无法写入 JSON: ");
            wl_sink_putstr(argv[i + 1]);
            wl_sink_putstr("\n");
            return -1;
        }
        return 2;
    }
    return 0;
}

int wl_sink_init_args(int *argc, char ***argv)
{
    char **a;
    int n, i, keep = 1;

    g_len = 0;
    g_overflow = 0;
    g_cur = WL_SINK_CONSOLE;

    if (argc == 0 || argv == 0 || *argv == 0) return 0;
    n = *argc;
    a = *argv;

    for (i = 1; i < n; ) {
        int used = take_sink_arg(a, n, i);
        if (used < 0) return 1;                 /* 落点打不开 */
        if (used == 0) {                        /* 普通参数：保留 */
            a[keep++] = a[i];
            i++;
        } else if (used == 1) {
            /* `--heavy-result F`：保留"给重负载落点即跑重负载"的旧语义，
             * 又不让程序认识落点名。做法是把这一对改写成 `--heavy on`：
             * 选项 token 就地覆写（"--heavy" 比 "--heavy-result" 短，安全），
             * 值位置放一个只读字面量（程序只读 argv，不写）。 */
            (void)memcpy(a[i], "--heavy", 8u);
            a[keep++] = a[i];
            a[keep++] = (char *)"on";
            i += 2;
        } else {
            i += used;                          /* 摘除选项与其值 */
        }
    }
    a[keep] = 0;
    *argc = keep;
    return 0;
}
