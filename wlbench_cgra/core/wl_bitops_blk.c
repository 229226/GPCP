/* wl_bitops_blk.c —— 比特域/软值域算子的**下沉形态**（compact 单缓冲 ABI）
 *
 * 为什么单独一个文件：
 *   链路里的 wl_bitops.c 是「多参数 + 变长」的 host 形态，cgracc 只接受
 *   「自包含、编译期固定形状、单数组指针」的叶函数（见 README §4.2 ③）。
 *   这里按 §4.2⑦ 的命名给出固定形状实例，host 侧负责打包/解包。
 *
 * 参数布局约定（全部 32 位字，data[0] 起）：
 *   llr_clip_256_blk ：data[0]=lim，data[1..257)=llr[0..256)
 *   scr_xor_256_blk  ：data[0..256)=mask，data[256..512)=bits（原地异或）
 *
 * 说明：Gold LFSR 是「每拍 1 bit」的串行依赖，按 §4.2④ 净收益门留在 host
 * （每 TB 只生成一次 mask），下沉的是可并行的 XOR / 限幅部分。
 */
#include <stdint.h>

#if defined(__GNUC__)
#define WL_BLK __attribute__((noipa))
#else
#define WL_BLK
#endif

/* 256 点 LLR 限幅：|x| ≤ lim（512 点会超路由中转区容量，见 rule ②） */
WL_BLK void llr_clip_256_blk(int32_t *data)
{
    int32_t lim = data[0];
    int i;
    for (i = 0; i < 256; i++) {
        int32_t v = data[1 + i];
        if (v > lim)
            v = lim;
        else if (v < -lim)
            v = -lim;
        data[1 + i] = v;
    }
}

/* 256 位加扰/解扰：bits ^= mask（原地） */
WL_BLK void scr_xor_256_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 256; i++)
        data[256 + i] ^= (data[i] & 1);
}

/* 256 点软值解扰：mask 置位处翻转符号 */
WL_BLK void scr_llr_256_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 256; i++) {
        int32_t m = data[i] & 1;
        int32_t v = data[256 + i];
        data[256 + i] = m ? -v : v;
    }
}

/* ---------------- 1024 点实例（2048 字，spad 上限附近） ----------------
 * 数据布局：d[0..1023]=mask，d[1024..2047]=data
 * 目的：把 run 固定开销（~289 拍）摊薄到 1024 位；256 点实例按 §4.2④ 净亏。
 */
WL_BLK void scr_xor_1024_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 1024; i++)
        data[1024 + i] ^= (data[i] & 1);
}

WL_BLK void scr_llr_1024_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 1024; i++) {
        int32_t m = data[i] & 1;
        int32_t v = data[1024 + i];
        data[1024 + i] = m ? -v : v;
    }
}

/* ---------------- 512 点限幅（lim 编译期常量，避免标量中转占用 route_cap） ---------------- */
#define WL_LLR_CLIP_LIM 32000

WL_BLK void llr_clip_512_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 512; i++) {
        int32_t v = data[i];
        if (v > WL_LLR_CLIP_LIM)
            v = WL_LLR_CLIP_LIM;
        else if (v < -WL_LLR_CLIP_LIM)
            v = -WL_LLR_CLIP_LIM;
        data[i] = v;
    }
}

/* ---------------- 位打包版（让 1024 点也能装进 spad） ----------------
 * 掩码按位打包：32 bit / 32 位字 ⇒ 1024 位只占 32 字。
 * 布局：d[0..31]=mask（位打包），d[32..1055]=data[0..1023] ⇒ 1056 字 ≤ 2048。
 */
WL_BLK void scr_xor_p1024_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 1024; i++) {
        int32_t m = (data[i >> 5] >> (i & 31)) & 1;
        data[32 + i] ^= m;
    }
}

WL_BLK void scr_llr_p1024_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 1024; i++) {
        int32_t m = (data[i >> 5] >> (i & 31)) & 1;
        int32_t v = data[32 + i];
        data[32 + i] = m ? -v : v;
    }
}

/* 1024 点限幅（纯数据面，无标量中转） */
WL_BLK void llr_clip_1024_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 1024; i++) {
        int32_t v = data[i];
        if (v > WL_LLR_CLIP_LIM)
            v = WL_LLR_CLIP_LIM;
        else if (v < -WL_LLR_CLIP_LIM)
            v = -WL_LLR_CLIP_LIM;
        data[i] = v;
    }
}
