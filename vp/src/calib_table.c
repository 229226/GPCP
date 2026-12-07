/* calib_table.c —— CPU 指令数标定表读取器（实现，见 calib_table.h）
 *
 * 极小 JSON 解析器：只支持本 schema 需要的子集——
 *   对象成员迭代 / 按名取成员 / 字符串·数字·布尔标量 / 数组迭代。
 * 不支持：注释、尾逗号（生成方 json.dump 也不产生）、超长键。
 * 设计约束：任何解析失败都收敛到"未命中"并给出原因，绝不静默给 0。
 */
#include "calib_table.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CALIB_MAX_ENTRIES 16
#define CALIB_MAX_PRESET  32
#define CALIB_MAX_ANCHORS 8
/* 42 层 LDPC compact 内核 + CRC 等，单条 entry 的下沉名单超过 32 个。 */
#define CALIB_MAX_KERNELS 64
#define CALIB_MAX_FN_NAME 64

/* 下沉内核的 self 指令数模型（per_kernel_insn，见 docs/calib-table-schema.md）。 */
typedef struct {
    char   fn[CALIB_MAX_FN_NAME];
    double c0;
    double c1;
} calib_kernel;

typedef struct {
    char preset[CALIB_MAX_PRESET];
    long seed;
    long n_ue;
    double c0;
    double c1;
    int low_confidence;
    long anchor_slots[CALIB_MAX_ANCHORS];
    uint64_t anchor_insn[CALIB_MAX_ANCHORS];   /* 锚点实测值（low_conf 回退用） */
    int n_anchors;
    int n_kernels;
    calib_kernel kernels[CALIB_MAX_KERNELS];
} calib_entry;

static char        *g_buf;              /* 整个表文件的内存副本 */
static calib_entry  g_entries[CALIB_MAX_ENTRIES];
static int          g_n_entries = 0;

const char *calib_status_str(calib_status s)
{
    switch (s) {
    case CALIB_OK:                  return "ok";
    case CALIB_MISS_NO_TABLE:       return "missing(no-table)";
    case CALIB_MISS_FINGERPRINT:    return "missing(fingerprint)";
    case CALIB_MISS_NO_ENTRY:       return "missing(no-entry)";
    case CALIB_MISS_LOW_CONFIDENCE: return "missing(low-confidence-S)";
    }
    return "missing(unknown)";
}

/* ------------------------------------------------ 极小 JSON 扫描器 */

static const char *j_skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
        p++;
    return p;
}

/* p 指向 '"'；返回串后一位置，失败 NULL。 */
static const char *j_skip_string(const char *p, const char *end)
{
    p++;
    while (p < end) {
        if (*p == '\\') { p += 2; continue; }
        if (*p == '"')  return p + 1;
        p++;
    }
    return NULL;
}

/* 读取 p 处字符串到 buf（处理转义，超出截断）。成功 1。 */
static int j_read_string(const char *p, const char *end, char *buf, size_t cap)
{
    size_t n = 0;
    if (p >= end || *p != '"') return 0;
    p++;
    while (p < end && *p != '"') {
        char c = *p;
        if (c == '\\' && p + 1 < end) { p++; c = *p; }
        if (n + 1 < cap) buf[n++] = c;
        p++;
    }
    if (p >= end) return 0;
    buf[n] = '\0';
    return 1;
}

/* 返回值结束位置（逗号/括号之前、闭合符之后），失败 NULL。 */
static const char *j_skip_value(const char *p, const char *end)
{
    p = j_skip_ws(p, end);
    if (p >= end) return NULL;
    if (*p == '"') return j_skip_string(p, end);
    if (*p == '{' || *p == '[') {
        char open = *p, close = (open == '{') ? '}' : ']';
        int depth = 0;
        while (p < end) {
            if (*p == '"') {
                p = j_skip_string(p, end);
                if (!p) return NULL;
                continue;
            }
            if (*p == open)       depth++;
            else if (*p == close) { depth--; if (depth == 0) return p + 1; }
            p++;
        }
        return NULL;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']' &&
           *p != '\n' && *p != '\r' && *p != ' ' && *p != '\t')
        p++;
    return p;
}

/* 对象/数组成员迭代：*cursor 初始指向 '{' 或 '['。
 * 返回 1 = 取到一个成员（keybuf/值区间 [vs,ve) 有效，*cursor 前移到值尾）；
 * 返回 0 = 正常结束（'}'/']'）；返回 -1 = 解析错误。数组元素 keybuf 为空串。 */
static int j_iter(const char **cursor, const char *end, char *keybuf, size_t cap,
                  const char **vs, const char **ve)
{
    const char *p = j_skip_ws(*cursor, end);
    if (p >= end) return -1;
    if (*p == '{' || *p == '[') p = j_skip_ws(p + 1, end);
    else if (*p == ',')         p = j_skip_ws(p + 1, end);
    if (p >= end) return -1;
    if (*p == '}' || *p == ']') return 0;
    keybuf[0] = '\0';
    if (*p == '"') {
        if (!j_read_string(p, end, keybuf, cap)) return -1;
        p = j_skip_string(p, end);
        if (!p) return -1;
        p = j_skip_ws(p, end);
        if (p >= end || *p != ':') return -1;
        p = j_skip_ws(p + 1, end);
    }
    *vs = p;
    *ve = j_skip_value(p, end);
    if (!*ve || *ve <= *vs) return -1;
    *cursor = *ve;
    return 1;
}

/* 在对象（obj 指向 '{'）里按名取成员。命中 1 / 不存在 0 / 解析错误 -1。 */
static int j_get_member(const char *obj, const char *end, const char *key,
                        const char **vs, const char **ve)
{
    const char *cur = obj;
    char kb[64];
    int r;
    while ((r = j_iter(&cur, end, kb, sizeof kb, vs, ve)) == 1) {
        if (strcmp(kb, key) == 0) return 1;
    }
    return r;
}

/* 标量提取（值区间首指针直接交给 strtod/strncmp）。 */
static double j_num(const char *vs) { return strtod(vs, NULL); }
static long   j_int(const char *vs) { return strtol(vs, NULL, 10); }
static int    j_is_true(const char *vs, const char *ve)
{
    size_t n = (size_t)(ve - vs);
    return n >= 4 && strncmp(vs, "true", 4) == 0;
}

/* ------------------------------------------------ 表加载 */

static void calib_reset(void)
{
    free(g_buf);
    g_buf = NULL;
    g_n_entries = 0;
}

static int parse_entry(const char *e, const char *e_end, calib_entry *out)
{
    const char *vs, *ve;
    const char *kv0, *kv1, *mv0, *mv1;
    char preset[CALIB_MAX_PRESET];
    memset(out, 0, sizeof *out);

    if (j_get_member(e, e_end, "key", &kv0, &kv1) != 1) return 0;
    if (j_get_member(kv0, kv1, "preset", &vs, &ve) != 1) return 0;
    if (!j_read_string(vs, ve, preset, sizeof preset)) return 0;
    snprintf(out->preset, sizeof out->preset, "%s", preset);
    if (j_get_member(kv0, kv1, "seed", &vs, &ve) != 1) return 0;
    out->seed = j_int(vs);
    if (j_get_member(kv0, kv1, "n_ue", &vs, &ve) != 1) return 0;
    out->n_ue = j_int(vs);

    if (j_get_member(e, e_end, "model", &mv0, &mv1) != 1) return 0;
    if (j_get_member(mv0, mv1, "c0", &vs, &ve) != 1) return 0;
    out->c0 = j_num(vs);
    if (j_get_member(mv0, mv1, "c1", &vs, &ve) != 1) return 0;
    out->c1 = j_num(vs);
    if (j_get_member(mv0, mv1, "low_confidence", &vs, &ve) == 1)
        out->low_confidence = j_is_true(vs, ve);

    if (j_get_member(e, e_end, "anchors", &vs, &ve) != 1) return 0;
    {
        const char *cur = vs;
        char kb[32];
        const char *a0, *a1;
        int r;
        while (out->n_anchors < CALIB_MAX_ANCHORS &&
               (r = j_iter(&cur, ve, kb, sizeof kb, &a0, &a1)) == 1) {
            out->anchor_slots[out->n_anchors] = strtol(kb, NULL, 10);
            out->anchor_insn[out->n_anchors] = (uint64_t)(j_num(a0) + 0.5);
            out->n_anchors++;
        }
        if (r < 0) return 0;
    }

    /* per_kernel_insn（可选）：[{fn, c0, c1, anchors}]，VP offload 扣减用。
     * 缺失视为"该表不支持 offload 扣减"（n_kernels=0），不是解析失败。 */
    if (j_get_member(e, e_end, "per_kernel_insn", &vs, &ve) == 1) {
        const char *cur = vs;
        char kb[32];
        const char *o0, *o1;
        int r = 1;
        while (out->n_kernels < CALIB_MAX_KERNELS &&
               (r = j_iter(&cur, ve, kb, sizeof kb, &o0, &o1)) == 1) {
            calib_kernel kk;
            const char *f0, *f1;
            memset(&kk, 0, sizeof kk);
            if (j_get_member(o0, o1, "fn", &f0, &f1) != 1 ||
                !j_read_string(f0, f1, kk.fn, sizeof kk.fn))
                continue;
            if (j_get_member(o0, o1, "c0", &f0, &f1) == 1) kk.c0 = j_num(f0);
            if (j_get_member(o0, o1, "c1", &f0, &f1) == 1) kk.c1 = j_num(f0);
            out->kernels[out->n_kernels++] = kk;
        }
        if (r < 0) return 0;
    }
    return 1;
}

calib_status calib_load(const char *path, const char *expected_digest)
{
    FILE *f;
    long len;
    const char *top, *top_end, *vs, *ve;
    char digest[80] = "";
    const char *cur;
    char kb[64];
    const char *e0, *e1;
    int r;

    calib_reset();
    if (path == NULL) return CALIB_MISS_NO_TABLE;
    f = fopen(path, "rb");
    if (!f) return CALIB_MISS_NO_TABLE;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > (4L << 20)) { fclose(f); return CALIB_MISS_NO_TABLE; }
    g_buf = malloc((size_t)len + 1);
    if (!g_buf) { fclose(f); return CALIB_MISS_NO_TABLE; }
    if (fread(g_buf, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        calib_reset();
        return CALIB_MISS_NO_TABLE;
    }
    fclose(f);
    g_buf[len] = '\0';
    top = g_buf;
    top_end = g_buf + len;

    /* 指纹：wlbench_fingerprint.digest 必须与编译期注入一致 */
    if (j_get_member(top, top_end, "wlbench_fingerprint", &vs, &ve) != 1) {
        calib_reset();
        return CALIB_MISS_FINGERPRINT;
    }
    if (j_get_member(vs, ve, "digest", &vs, &ve) != 1 ||
        !j_read_string(vs, ve, digest, sizeof digest)) {
        calib_reset();
        return CALIB_MISS_FINGERPRINT;
    }
    if (expected_digest != NULL && expected_digest[0] != '\0' &&
        strcmp(digest, expected_digest) != 0) {
        calib_reset();
        return CALIB_MISS_FINGERPRINT;
    }

    /* entries 数组 */
    if (j_get_member(top, top_end, "entries", &vs, &ve) != 1) {
        calib_reset();
        return CALIB_MISS_NO_TABLE;
    }
    cur = vs;
    while (g_n_entries < CALIB_MAX_ENTRIES &&
           (r = j_iter(&cur, ve, kb, sizeof kb, &e0, &e1)) == 1) {
        calib_entry ent;
        if (parse_entry(e0, e1, &ent))
            g_entries[g_n_entries++] = ent;
    }
    if (r < 0) {
        calib_reset();
        return CALIB_MISS_NO_TABLE;
    }
    return CALIB_OK;
}

static calib_entry *find_entry(const char *preset, long seed, long n_ue)
{
    int i;
    if (g_n_entries == 0 || preset == NULL) return NULL;
    for (i = 0; i < g_n_entries; i++) {
        calib_entry *e = &g_entries[i];
        if (e->seed == seed && e->n_ue == n_ue &&
            strcmp(e->preset, preset) == 0)
            return e;
    }
    return NULL;
}

calib_status calib_lookup(const char *preset, long seed, long n_ue, long slots,
                          uint64_t *insn)
{
    calib_entry *e;

    if (g_n_entries == 0) return CALIB_MISS_NO_TABLE;
    if (insn == NULL || slots < 1 || preset == NULL) return CALIB_MISS_NO_ENTRY;

    e = find_entry(preset, seed, n_ue);
    if (e == NULL) return CALIB_MISS_NO_ENTRY;
    if (e->low_confidence) {
        int j;
        for (j = 0; j < e->n_anchors; j++)
            if (e->anchor_slots[j] == slots) {
                /* 精确锚点命中：回退用实测值，不用失准的拟合线 */
                *insn = e->anchor_insn[j];
                return CALIB_OK;
            }
        return CALIB_MISS_LOW_CONFIDENCE;
    }
    *insn = (uint64_t)(e->c0 + e->c1 * (double)slots + 0.5);
    return CALIB_OK;
}

uint64_t calib_offload_insn(const char *preset, long seed, long n_ue, long slots,
                            const char *names, int *n_matched, int *n_total)
{
    calib_entry *e;
    /* 42 层 LDPC + CRC 的名单约 1.1KB，512 会截断（丢层导致少扣）。 */
    char buf[4096];
    char *p;
    uint64_t sum = 0;

    if (n_matched) *n_matched = 0;
    if (n_total)   *n_total = 0;
    if (names == NULL || names[0] == '\0' || slots < 1) return 0;
    e = find_entry(preset, seed, n_ue);
    if (e == NULL || e->n_kernels == 0) return 0;

    /* 名单拷贝后就地切分（分���符 = 空白）：不改调用方字符串；超长截断。 */
    snprintf(buf, sizeof buf, "%s", names);
    p = buf;
    while (*p != '\0') {
        char *tok;
        int i;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p == '\0') break;
        tok = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
            p++;
        if (*p != '\0') { *p = '\0'; p++; }

        if (n_total) (*n_total)++;
        for (i = 0; i < e->n_kernels; i++) {
            if (strcmp(e->kernels[i].fn, tok) != 0) continue;
            {
                double v = e->kernels[i].c0 +
                           e->kernels[i].c1 * (double)slots;
                if (v < 0.0) v = 0.0;
                sum += (uint64_t)(v + 0.5);
            }
            if (n_matched) (*n_matched)++;
            break;
        }
    }
    return sum;
}

int calib_entry_count(void) { return g_n_entries; }
