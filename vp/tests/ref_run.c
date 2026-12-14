/* ref_run —— 通用 VP 参考执行器（C-REFSCHEMA@1 / C-TRACE@1 金标）。
 *
 * 不再为每个 bench 写专用 *_ref_bm.c：执行流完全由一份 sidecar JSON（数据，
 * 非代码）描述。ref_run 只做四件事：
 *   1. 解析 sidecar（内置最小 JSON 解析器，无外部依赖）；
 *   2. 按 sidecar 装载微码 image（load_segment）、往 spad 写输入（upload）；
 *   3. 按 runs 依次用 VP HAL 跑阵列（run_row_bank），可选把结果导出（download）；
 *   4. 用 gpcp_vp_trace_config 打开 trace，输出 C-TRACE@1（C-VPSEQ@1 顺序）。
 *
 * 调用：
 *   ref_run --sidecar <json> [--trace <mask>] [--trace-file <f>]
 *           [--trace-from <cyc>] [--trace-to <cyc>]
 *
 * sidecar schema（C-REFSCHEMA@1 的实现扩展，最小集见 design.md §2.2）：
 *
 * {
 *   // 默认微码（每个 run 可覆盖）
 *   "prog_header": "<解释用路径，例如 GPCP_RTL/sw/soc/gen/fft_stage_prog.h>",
 *   "prog_sym":    "fft_stage_prog",
 *   "prog_words":  7168,                  // = 拍数 * PE 数，load_segment 的总字数
 *
 *   // 只从第 k 个（0 起）已执行 run 开始输出 trace；前序 run 照常执行、不产出
 *   "trace_from_run": 57,
 *
 *   // host 侧数组（可被 upload 取、download 回写），init 同 upload 的 src
 *   "arrays": [ {"name": "d256", "words": 512,
 *                "init": {"rng_seed": 0x1357, "rng_mod": 3000}} ],
 *
 *   "uploads":   [ ... ],                 // 可选：所有 run 之前的 upload
 *   "downloads": [ ... ],                 // 可选：所有 run 之后的 download
 *
 *   "runs": [
 *     { "page": 0, "cycles": 448,
 *       "prog_sym": "fft_block_prog",     // 可选，覆盖默认微码
 *       "prog_header": "...", "prog_words": 5376,
 *       "uploads":   [ { "spad_addr": 0, "words": 128, "src": <src> } ],
 *       "downloads": [ { "spad_addr": 0, "words": 128, "dst": <dst> } ] }
 *   ]
 * }
 *
 * <src> 四选一：
 *   {"file": "<path>", "offset": <word>}    从文件读（offset 单位为 32 bit 字）
 *   {"array": "<name>", "offset": <word>}   从 host 数组切片
 *   {"rng_seed": <n>, "rng_mod": <m>}       LCG 填充（与 fft_bm 的 rnd/m 逐位一致）
 *   {"hex_fill": "0x........"}              常量填充
 * <dst> 二选一：
 *   {"file": "<path>", "offset": <word>}    写回文件（不存在则新建）
 *   {"array": "<name>", "offset": <word>}   写回 host 数组
 *
 * 约定：
 *   - sidecar 内的相对路径一律相对 sidecar 所在目录解析，故 sidecar 可搬家；
 *   - sidecar 只能“点名”微码符号，符号到 image 的绑定在编译期完成：构建方用
 *     -DREF_PROG_LIST='REF_PROG(fft_stage_prog),REF_PROG(fft_block_prog)'
 *     并 -include 对应生成头，新增 bench 只需新的 sidecar + 这行构建参数，
 *     仍不需要新的 *_ref_bm.c；
 *   - trace_from_run 的“前序 run 不产出”由 ref_run 事后过滤实现：VP 的 run
 *     计数在前序 run 上照常递增，所以金标里的 run= 与 DUT 的绝对 run 号一致
 *     （DUT 侧因此既不预过滤也不重编号）；
 *   - 退出码：0 成功，1 运行期 HAL 失败，2 sidecar 缺字段/文件缺失/格式错误。
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NPES        16u
#define SPAD_WORDS  1024u
#define MAX_ARRAYS  16u
#define MAX_PROGS   32u

/* VP HAL（签名见 vp/include/gpcp_vp.h）。 */
extern void gpcp_vp_reset(void);
extern void gpcp_vp_trace_config(const char *mask, const char *file,
                                 unsigned long long from, unsigned long long to);
extern int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                                const uint32_t *src, uint32_t words);
extern int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                                  uint32_t *dst, uint32_t words);
extern int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                                      uint32_t words, uint32_t word_offset);
extern int cgracc_target_run_row_bank(uintptr_t base, uint32_t row,
                                      uint32_t cycles, uint32_t bank);

#if defined(__GNUC__)
__attribute__((noreturn, format(printf, 2, 3)))
#endif
static void die(int code, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("[ref_run] ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(code);
}

/* ---------------------------- 最小 JSON 解析 ---------------------------- */

typedef enum { JSON_NULL, JSON_BOOL, JSON_NUMBER, JSON_STRING,
               JSON_ARRAY, JSON_OBJECT } JsonKind;

typedef struct JsonValue JsonValue;
struct JsonValue {
    JsonKind kind;
    long long number;
    char *string;
    JsonValue **items;    /* array 元素 */
    char **keys;          /* object 键 */
    JsonValue **values;   /* object 值 */
    size_t count;         /* array 元素数 / object 成员数 */
};

typedef struct { const char *cur; } JsonParser;

static JsonValue *json_parse_value(JsonParser *p);

static void json_ws(JsonParser *p)
{
    while (*p->cur == ' ' || *p->cur == '\t' ||
           *p->cur == '\n' || *p->cur == '\r')
        p->cur++;
}

static JsonValue *json_new(JsonKind kind)
{
    JsonValue *v = calloc(1, sizeof(*v));
    if (!v) die(2, "out of memory");
    v->kind = kind;
    return v;
}

static char *json_parse_string(JsonParser *p)
{
    if (*p->cur != '"')
        die(2, "sidecar: expected string near '%.16s'", p->cur);
    p->cur++;
    size_t cap = 32, len = 0;
    char *buf = malloc(cap);
    if (!buf) die(2, "out of memory");
    while (*p->cur && *p->cur != '"') {
        char c = *p->cur++;
        if (c == '\\') {
            char esc = *p->cur++;
            switch (esc) {
            case '"':  c = '"';  break;
            case '\\': c = '\\'; break;
            case '/':  c = '/';  break;
            case 'b':  c = '\b'; break;
            case 'f':  c = '\f'; break;
            case 'n':  c = '\n'; break;
            case 'r':  c = '\r'; break;
            case 't':  c = '\t'; break;
            default:   die(2, "sidecar: unsupported escape \\%c", esc);
            }
        }
        if (len + 1 >= cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) die(2, "out of memory");
            buf = nb;
        }
        buf[len++] = c;
    }
    if (*p->cur != '"') die(2, "sidecar: unterminated string");
    p->cur++;
    buf[len] = '\0';
    return buf;
}

static JsonValue *json_parse_number(JsonParser *p)
{
    char *end = NULL;
    long long num = strtoll(p->cur, &end, 10);
    if (end == p->cur)
        die(2, "sidecar: bad number near '%.16s'", p->cur);
    if (*end == '.' || *end == 'e' || *end == 'E')
        die(2, "sidecar: non-integer number unsupported near '%.16s'", p->cur);
    p->cur = end;
    JsonValue *v = json_new(JSON_NUMBER);
    v->number = num;
    return v;
}

static void json_push(JsonValue *container, char *key, JsonValue *val)
{
    container->count++;
    if (container->kind == JSON_OBJECT) {
        container->keys = realloc(container->keys,
                                  container->count * sizeof(char *));
        container->values = realloc(container->values,
                                    container->count * sizeof(JsonValue *));
        if (!container->keys || !container->values) die(2, "out of memory");
        container->keys[container->count - 1] = key;
        container->values[container->count - 1] = val;
    } else {
        container->items = realloc(container->items,
                                   container->count * sizeof(JsonValue *));
        if (!container->items) die(2, "out of memory");
        container->items[container->count - 1] = val;
    }
}

static JsonValue *json_parse_object(JsonParser *p)
{
    JsonValue *obj = json_new(JSON_OBJECT);
    p->cur++;                                   /* '{' */
    json_ws(p);
    if (*p->cur == '}') { p->cur++; return obj; }
    while (1) {
        json_ws(p);
        char *key = json_parse_string(p);
        json_ws(p);
        if (*p->cur != ':') die(2, "sidecar: expected ':' near '%.16s'", p->cur);
        p->cur++;
        JsonValue *val = json_parse_value(p);
        json_push(obj, key, val);
        json_ws(p);
        if (*p->cur == ',') { p->cur++; continue; }
        if (*p->cur == '}') { p->cur++; break; }
        die(2, "sidecar: expected ',' or '}' near '%.16s'", p->cur);
    }
    return obj;
}

static JsonValue *json_parse_array(JsonParser *p)
{
    JsonValue *arr = json_new(JSON_ARRAY);
    p->cur++;                                   /* '[' */
    json_ws(p);
    if (*p->cur == ']') { p->cur++; return arr; }
    while (1) {
        JsonValue *val = json_parse_value(p);
        json_push(arr, NULL, val);
        json_ws(p);
        if (*p->cur == ',') { p->cur++; continue; }
        if (*p->cur == ']') { p->cur++; break; }
        die(2, "sidecar: expected ',' or ']' near '%.16s'", p->cur);
    }
    return arr;
}

static JsonValue *json_parse_value(JsonParser *p)
{
    json_ws(p);
    char c = *p->cur;
    if (c == '{') return json_parse_object(p);
    if (c == '[') return json_parse_array(p);
    if (c == '"') {
        JsonValue *v = json_new(JSON_STRING);
        v->string = json_parse_string(p);
        return v;
    }
    if (c == '-' || (c >= '0' && c <= '9')) return json_parse_number(p);
    if (strncmp(p->cur, "true", 4) == 0) {
        p->cur += 4;
        JsonValue *v = json_new(JSON_BOOL);
        v->number = 1;
        return v;
    }
    if (strncmp(p->cur, "false", 5) == 0) {
        p->cur += 5;
        JsonValue *v = json_new(JSON_BOOL);
        return v;
    }
    if (strncmp(p->cur, "null", 4) == 0) {
        p->cur += 4;
        return json_new(JSON_NULL);
    }
    die(2, "sidecar: unexpected '%.16s'", p->cur);
}

static const JsonValue *json_get(const JsonValue *obj, const char *key)
{
    if (!obj || obj->kind != JSON_OBJECT) return NULL;
    for (size_t i = 0; i < obj->count; i++)
        if (strcmp(obj->keys[i], key) == 0) return obj->values[i];
    return NULL;
}

static const char *json_str(const JsonValue *v)
{
    return (v && v->kind == JSON_STRING) ? v->string : NULL;
}

static const JsonValue *json_at(const JsonValue *v, size_t i)
{
    return (v && v->kind == JSON_ARRAY && i < v->count) ? v->items[i] : NULL;
}

static long long field_int(const JsonValue *obj, const char *key,
                           long long fallback, int required, const char *ctx)
{
    const JsonValue *v = json_get(obj, key);
    if (!v) {
        if (required) die(2, "sidecar: %s: missing '%s'", ctx, key);
        return fallback;
    }
    if (v->kind != JSON_NUMBER)
        die(2, "sidecar: %s: '%s' must be an integer", ctx, key);
    return v->number;
}

static const char *field_str(const JsonValue *obj, const char *key,
                             const char *fallback)
{
    const char *s = json_str(json_get(obj, key));
    return s ? s : fallback;
}

/* ---------------------------- 路径与文件搬运 ---------------------------- */

static char g_sidecar_dir[4096];

static void resolve_path(const char *in, char *out, size_t cap)
{
    if (!in || !in[0]) die(2, "sidecar: empty file path");
    const int n = (in[0] == '/' || !g_sidecar_dir[0])
                      ? snprintf(out, cap, "%s", in)
                      : snprintf(out, cap, "%s/%s", g_sidecar_dir, in);
    if (n < 0 || (size_t)n >= cap)
        die(2, "sidecar: path too long '%s'", in);
}

static void read_words(const char *path, long long word_offset,
                       uint32_t *dst, long long words)
{
    char full[4096];
    resolve_path(path, full, sizeof(full));
    FILE *f = fopen(full, "rb");
    if (!f) die(2, "cannot open '%s'", full);
    if (word_offset < 0 || words <= 0 || fseek(f, (long)(word_offset * 4), SEEK_SET) != 0) {
        fclose(f);
        die(2, "bad word range in '%s'", full);
    }
    const size_t got = fread(dst, sizeof(uint32_t), (size_t)words, f);
    fclose(f);
    if (got != (size_t)words) die(2, "short read on '%s'", full);
}

static void write_words(const char *path, long long word_offset,
                        const uint32_t *src, long long words)
{
    char full[4096];
    resolve_path(path, full, sizeof(full));
    FILE *f = fopen(full, "r+b");
    if (!f) f = fopen(full, "wb");
    if (!f) die(2, "cannot create '%s'", full);
    if (word_offset < 0 || words <= 0 || fseek(f, (long)(word_offset * 4), SEEK_SET) != 0) {
        fclose(f);
        die(2, "bad word range in '%s'", full);
    }
    const size_t put = fwrite(src, sizeof(uint32_t), (size_t)words, f);
    fclose(f);
    if (put != (size_t)words) die(2, "short write on '%s'", full);
}

/* 与 GPCP_RTL/sw/soc/bench/fft_bm.c 的 rnd() 逐位一致：Q15 有符号 ±mod。 */
static void rng_fill(uint32_t *dst, uint32_t words, uint32_t seed, uint32_t mod)
{
    uint32_t rng = seed;
    const uint32_t span = 2u * mod + 1u;
    for (uint32_t i = 0; i < words; i++) {
        rng = rng * 1664525u + 1013904223u;
        dst[i] = (uint32_t)((int32_t)((rng >> 16) % span) - (int32_t)mod);
    }
}

/* ---------------------------- host 数组与微码表 ---------------------------- */

struct HostArray {
    char name[64];
    uint32_t *data;
    long long words;
};

static struct HostArray g_arrays[MAX_ARRAYS];
static size_t g_narrays;

static struct HostArray *array_find(const char *name)
{
    for (size_t i = 0; i < g_narrays; i++)
        if (strcmp(g_arrays[i].name, name) == 0) return &g_arrays[i];
    die(2, "sidecar: unknown array '%s'", name ? name : "(null)");
}

struct RefProg {
    const char *sym;
    const uint64_t *words;
};

/* 编译期微码注册表：-include 各生成头 + -DREF_PROG_LIST='REF_PROG(sym),...'。
 * sidecar 里的 prog_sym 必须命中这里，ref_run 本身不认识任何具体 bench。 */
#define REF_PROG(sym) { #sym, (const uint64_t *)(sym) }

static const struct RefProg g_progs[] = {
#ifdef REF_PROG_LIST
    REF_PROG_LIST
#else
    { NULL, NULL }
#endif
};

static const struct RefProg *prog_find(const char *sym)
{
    for (size_t i = 0; i < sizeof(g_progs) / sizeof(g_progs[0]); i++)
        if (g_progs[i].sym && strcmp(g_progs[i].sym, sym) == 0)
            return &g_progs[i];
    die(2, "sidecar: prog_sym '%s' not linked into this build "
           "(add REF_PROG(%s) to REF_PROG_LIST)", sym, sym);
}

static const char *g_loaded_sym;
static uint32_t g_loaded_words;

static void ensure_prog(const char *sym, uint32_t words, const char *ctx)
{
    if (g_loaded_sym && strcmp(g_loaded_sym, sym) == 0 && g_loaded_words == words)
        return;
    const struct RefProg *prog = prog_find(sym);
    if (cgracc_target_load_segment(0, prog->words, words, 0u) != 0)
        die(1, "%s: load_segment('%s') failed", ctx, sym);
    g_loaded_sym = sym;
    g_loaded_words = words;
}

/* ---------------------------- src / dst 展开 ---------------------------- */

static void fill_from_src(const JsonValue *src, uint32_t *dst, long long words,
                          const char *ctx)
{
    if (!src || src->kind != JSON_OBJECT)
        die(2, "sidecar: %s: 'src' must be an object", ctx);
    const char *file = json_str(json_get(src, "file"));
    const char *array = json_str(json_get(src, "array"));
    const char *hex = json_str(json_get(src, "hex_fill"));
    if (file) {
        read_words(file, field_int(src, "offset", 0, 0, ctx), dst, words);
        return;
    }
    if (array) {
        struct HostArray *arr = array_find(array);
        const long long off = field_int(src, "offset", 0, 0, ctx);
        if (off < 0 || off + words > arr->words)
            die(2, "sidecar: %s: slice of array '%s' out of range", ctx, array);
        memcpy(dst, arr->data + off, (size_t)words * sizeof(uint32_t));
        return;
    }
    if (hex) {
        const unsigned long long value = strtoull(hex, NULL, 0);
        for (long long i = 0; i < words; i++) dst[i] = (uint32_t)value;
        return;
    }
    if (json_get(src, "rng_seed")) {
        const long long seed = field_int(src, "rng_seed", 0, 1, ctx);
        const long long mod = field_int(src, "rng_mod", 32767, 0, ctx);
        if (mod <= 0 || mod > 4194303)
            die(2, "sidecar: %s: rng_mod out of range", ctx);
        rng_fill(dst, (uint32_t)words, (uint32_t)seed, (uint32_t)mod);
        return;
    }
    die(2, "sidecar: %s: 'src' needs file|array|hex_fill|rng_seed", ctx);
}

static void check_spad_range(long long addr, long long words, const char *ctx)
{
    if (addr < 0 || words <= 0 || addr + words > (long long)SPAD_WORDS)
        die(2, "sidecar: %s: bad spad range addr=%lld words=%lld", ctx, addr, words);
}

static void apply_uploads(const JsonValue *list, const char *ctx)
{
    if (!list) return;
    if (list->kind != JSON_ARRAY)
        die(2, "sidecar: %s: 'uploads' must be an array", ctx);
    for (size_t i = 0; i < list->count; i++) {
        const JsonValue *up = json_at(list, i);
        char sub[160];
        snprintf(sub, sizeof(sub), "%s.uploads[%zu]", ctx, i);
        const long long addr = field_int(up, "spad_addr", -1, 1, sub);
        const long long words = field_int(up, "words", -1, 1, sub);
        check_spad_range(addr, words, sub);
        uint32_t *buf = malloc((size_t)words * sizeof(uint32_t));
        if (!buf) die(2, "out of memory");
        fill_from_src(json_get(up, "src"), buf, words, sub);
        const int rc = cgracc_target_upload(0, (uint32_t)addr, buf, (uint32_t)words);
        free(buf);
        if (rc != 0) die(1, "%s: upload failed", sub);
    }
}

static void apply_downloads(const JsonValue *list, const char *ctx)
{
    if (!list) return;
    if (list->kind != JSON_ARRAY)
        die(2, "sidecar: %s: 'downloads' must be an array", ctx);
    for (size_t i = 0; i < list->count; i++) {
        const JsonValue *dn = json_at(list, i);
        char sub[160];
        snprintf(sub, sizeof(sub), "%s.downloads[%zu]", ctx, i);
        const long long addr = field_int(dn, "spad_addr", -1, 1, sub);
        const long long words = field_int(dn, "words", -1, 1, sub);
        check_spad_range(addr, words, sub);
        const char *file = field_str(dn, "file", NULL);
        const JsonValue *dst = json_get(dn, "dst");
        const char *array = dst ? json_str(json_get(dst, "array")) : NULL;
        if (!file && !array)
            die(2, "sidecar: %s: download needs 'file' or 'dst.array'", sub);
        uint32_t *buf = malloc((size_t)words * sizeof(uint32_t));
        if (!buf) die(2, "out of memory");
        if (cgracc_target_download(0, (uint32_t)addr, buf, (uint32_t)words) != 0) {
            free(buf);
            die(1, "%s: download failed", sub);
        }
        if (file) {
            write_words(file, field_int(dn, "offset", 0, 0, sub), buf, words);
        } else {
            struct HostArray *arr = array_find(array);
            const long long off = field_int(dst, "offset", 0, 0, sub);
            if (off < 0 || off + words > arr->words)
                die(2, "sidecar: %s: slice of array '%s' out of range", sub, array);
            memcpy(arr->data + off, buf, (size_t)words * sizeof(uint32_t));
        }
        free(buf);
    }
}

/* ---------------------------- trace 后处理 ---------------------------- */

/* 只保留 run >= k 的 C-TRACE 行：前序 run 在 VP 里照常执行并耗尽 run 号，
 * 因此被保留的 run= 仍是 DUT 的绝对 run 号（DUT trace 无需过滤/重编号）。 */
static void filter_trace_from_run(const char *tmp_path, const char *out_path,
                                  unsigned long long k)
{
    FILE *in = fopen(tmp_path, "rb");
    if (!in) die(1, "cannot reopen trace temp '%s'", tmp_path);
    FILE *out = fopen(out_path, "wb");
    if (!out) {
        fclose(in);
        die(1, "cannot open trace file '%s'", out_path);
    }
    char line[1024];
    while (fgets(line, sizeof(line), in)) {
        const char *p = strstr(line, " run=");
        if (p && strtoull(p + 5, NULL, 10) < k) continue;
        fputs(line, out);
    }
    fclose(in);
    fclose(out);
    remove(tmp_path);
}

/* ---------------------------- sidecar 装载 ---------------------------- */

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) die(2, "cannot open sidecar '%s'", path);
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); die(2, "cannot seek '%s'", path); }
    const long size = ftell(f);
    if (size <= 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        die(2, "empty sidecar '%s'", path);
    }
    char *buf = malloc((size_t)size + 1u);
    if (!buf) die(2, "out of memory");
    const size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) die(2, "short read on sidecar '%s'", path);
    buf[size] = '\0';
    return buf;
}

static void init_arrays(const JsonValue *root)
{
    const JsonValue *list = json_get(root, "arrays");
    if (!list) return;
    if (list->kind != JSON_ARRAY)
        die(2, "sidecar: 'arrays' must be an array");
    if (list->count > MAX_ARRAYS)
        die(2, "sidecar: too many arrays (max %u)", MAX_ARRAYS);
    for (size_t i = 0; i < list->count; i++) {
        const JsonValue *spec = json_at(list, i);
        char ctx[64];
        snprintf(ctx, sizeof(ctx), "arrays[%zu]", i);
        const char *name = field_str(spec, "name", NULL);
        const long long words = field_int(spec, "words", -1, 1, ctx);
        if (!name || strlen(name) >= sizeof(g_arrays[0].name))
            die(2, "sidecar: %s: bad 'name'", ctx);
        if (words <= 0) die(2, "sidecar: %s: bad 'words'", ctx);
        struct HostArray *arr = &g_arrays[g_narrays];
        snprintf(arr->name, sizeof(arr->name), "%s", name);
        arr->words = words;
        arr->data = calloc((size_t)words, sizeof(uint32_t));
        if (!arr->data) die(2, "out of memory");
        const JsonValue *init = json_get(spec, "init");
        if (init) fill_from_src(init, arr->data, words, ctx);
        g_narrays++;
    }
}

static void select_prog(const JsonValue *run, const JsonValue *root,
                        const char **sym_out, uint32_t *words_out,
                        const char *ctx)
{
    const char *sym = field_str(run, "prog_sym", NULL);
    if (!sym) sym = field_str(root, "prog_sym", NULL);
    if (!sym) die(2, "sidecar: %s: no prog_sym", ctx);
    long long words = field_int(run, "prog_words", 0, 0, ctx);
    if (words == 0) words = field_int(root, "prog_words", 0, 0, ctx);
    if (words <= 0) die(2, "sidecar: %s: no prog_words", ctx);
    if ((words % (long long)NPES) != 0)
        die(2, "sidecar: %s: prog_words %lld is not a multiple of %u",
            ctx, words, NPES);
    *sym_out = sym;
    *words_out = (uint32_t)words;
}

static void run_sidecar(const JsonValue *root)
{
    const JsonValue *runs = json_get(root, "runs");
    if (!runs || runs->kind != JSON_ARRAY)
        die(2, "sidecar: 'runs' must be an array");

    init_arrays(root);

    apply_uploads(json_get(root, "uploads"), "root");

    for (size_t i = 0; i < runs->count; i++) {
        const JsonValue *run = json_at(runs, i);
        char ctx[64];
        snprintf(ctx, sizeof(ctx), "runs[%zu]", i);
        if (!run || run->kind != JSON_OBJECT)
            die(2, "sidecar: %s: must be an object", ctx);
        const char *sym = NULL;
        uint32_t prog_words = 0;
        select_prog(run, root, &sym, &prog_words, ctx);
        ensure_prog(sym, prog_words, ctx);
        apply_uploads(json_get(run, "uploads"), ctx);
        const long long cycles = field_int(run, "cycles", -1, 1, ctx);
        if (cycles <= 0) die(2, "sidecar: %s: bad 'cycles'", ctx);
        if (cgracc_target_run_row_bank(0, 0u, (uint32_t)cycles, 0u) != 0)
            die(1, "%s: array run failed", ctx);
        apply_downloads(json_get(run, "downloads"), ctx);
    }

    apply_downloads(json_get(root, "downloads"), "root");
}

int main(int argc, char **argv)
{
    const char *sidecar = NULL;
    const char *mask = "";
    const char *trace_file = NULL;
    unsigned long long trace_from = 0, trace_to = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--sidecar") == 0 && i + 1 < argc)         sidecar = argv[++i];
        else if (strcmp(a, "--trace") == 0 && i + 1 < argc)      mask = argv[++i];
        else if (strcmp(a, "--trace-file") == 0 && i + 1 < argc) trace_file = argv[++i];
        else if (strcmp(a, "--trace-from") == 0 && i + 1 < argc) trace_from = strtoull(argv[++i], NULL, 0);
        else if (strcmp(a, "--trace-to") == 0 && i + 1 < argc)   trace_to = strtoull(argv[++i], NULL, 0);
        else die(2, "unknown argument '%s'", a);
    }
    if (!sidecar) die(2, "usage: ref_run --sidecar <json> "
                         "[--trace <mask> --trace-file <f> "
                         "--trace-from <cyc> --trace-to <cyc>]");

    /* 相对路径以 sidecar 所在目录为基准。 */
    snprintf(g_sidecar_dir, sizeof(g_sidecar_dir), "%s", sidecar);
    char *slash = strrchr(g_sidecar_dir, '/');
    if (slash) *slash = '\0';
    else g_sidecar_dir[0] = '\0';

    char *text = slurp(sidecar);
    JsonParser parser = { text };
    JsonValue *root = json_parse_value(&parser);
    json_ws(&parser);
    if (*parser.cur != '\0')
        die(2, "sidecar: trailing garbage near '%.16s'", parser.cur);
    if (root->kind != JSON_OBJECT) die(2, "sidecar: root must be an object");

    const long long trace_from_run =
        field_int(root, "trace_from_run", 0, 0, "root");
    if (trace_from_run < 0) die(2, "sidecar: 'trace_from_run' must be >= 0");

    gpcp_vp_reset();

    char tmp_trace[4096];
    const int filter = trace_from_run > 0 && trace_file && mask && mask[0];
    if (filter) snprintf(tmp_trace, sizeof(tmp_trace), "%s.raw", trace_file);
    gpcp_vp_trace_config(mask, filter ? tmp_trace : trace_file,
                         trace_from, trace_to);

    run_sidecar(root);

    gpcp_vp_trace_config("", NULL, 0, 0);
    if (filter)
        filter_trace_from_run(tmp_trace, trace_file, (unsigned long long)trace_from_run);
    return 0;
}