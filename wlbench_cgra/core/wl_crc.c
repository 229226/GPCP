/* wlbench —— CRC24A kernel（供 PHY 与自检共用）
 * 由原 wlbench.c 按职责拆分；纯 C11，无 libc/libm。
 */
#include "wl_internal.h"

/* ---------------------------------------------------------------- CRC24A 内核
 * 矩阵形式实现，黄金参考是位串行 LFSR。ph_crc24（wl_phy.c）逐字调用，
 * 自检程序也直接复用这两个符号。
 */
/* static inline：step/tail 叶函数内不残留外部调用。 */
static inline uint32_t crc24_parity_fold(uint32_t x)
{
    x ^= x >> 16;
    x ^= x >> 8;
    x ^= x >> 4;
    x ^= x >> 2;
    x ^= x >> 1;
    return x & 1u;
}

uint32_t crc24_parity(uint32_t x)
{
    return crc24_parity_fold(x);
}

/* A[j]: 输出位 j = parity(A[j] & crc) ^ parity(B[j] & word) */
const uint32_t crc24_A[24] = {
    0x0048ff44u, 0x00d901ccu, 0x00b20398u, 0x002cf875u,
    0x00110faeu, 0x006ae018u, 0x009d3f75u, 0x007281aeu,
    0x00e5035du, 0x00ca06bbu, 0x00dcf233u, 0x00f11b23u,
    0x00e23646u, 0x00c46c8cu, 0x00c0265cu, 0x00804cb9u,
    0x00009972u, 0x0049cda1u, 0x00db6407u, 0x00b6c80eu,
    0x006d901cu, 0x00db2039u, 0x00b64073u, 0x00247fa2u,
};
const uint32_t crc24_B[24] = {
    0xfc22ff12u, 0x8233809bu, 0x4119c04du, 0xdcae1f34u,
    0x9275f088u, 0xb5180756u, 0xa6aefcb9u, 0xaf75814eu,
    0x57bac0a7u, 0x2bdd6053u, 0xe9cc4f3bu, 0x88c4d88fu,
    0x44626c47u, 0x22313623u, 0xed3a6403u, 0x769d3201u,
    0x3b4e9900u, 0xe185b392u, 0x8ce026dbu, 0x4670136du,
    0x233809b6u, 0x119c04dbu, 0x08ce026du, 0xf845fe24u,
};
/* 尾部 24 个 0 位的独立映射（不是 32 步 A） */
const uint32_t crc24_Atail[24] = {
    0x00ff443fu, 0x0001cc41u, 0x00039882u, 0x00f8753bu,
    0x000fae49u, 0x00e018adu, 0x003f7565u, 0x0081aef5u,
    0x00035deau, 0x0006bbd4u, 0x00f23397u, 0x001b2311u,
    0x00364622u, 0x006c8c44u, 0x00265cb7u, 0x004cb96eu,
    0x009972dcu, 0x00cda187u, 0x00640731u, 0x00c80e62u,
    0x00901cc4u, 0x00203988u, 0x00407310u, 0x007fa21fu,
};

/* 单字 32 步 LFSR：crc = A·crc ⊕ B·word
 * 24 个输出位固定展开，表下标全为字面量（R3：无运行期变化的下标）。 */
#define CRC24_STEP_BIT(j) \
    nxt |= (crc24_parity_fold(crc24_A[j] & crc) ^ \
            crc24_parity_fold(crc24_B[j] & word)) << (j);

uint32_t crc24_step(uint32_t crc, uint32_t word)
{
    uint32_t nxt = 0;

    CRC24_STEP_BIT(0)  CRC24_STEP_BIT(1)  CRC24_STEP_BIT(2)  CRC24_STEP_BIT(3)
    CRC24_STEP_BIT(4)  CRC24_STEP_BIT(5)  CRC24_STEP_BIT(6)  CRC24_STEP_BIT(7)
    CRC24_STEP_BIT(8)  CRC24_STEP_BIT(9)  CRC24_STEP_BIT(10) CRC24_STEP_BIT(11)
    CRC24_STEP_BIT(12) CRC24_STEP_BIT(13) CRC24_STEP_BIT(14) CRC24_STEP_BIT(15)
    CRC24_STEP_BIT(16) CRC24_STEP_BIT(17) CRC24_STEP_BIT(18) CRC24_STEP_BIT(19)
    CRC24_STEP_BIT(20) CRC24_STEP_BIT(21) CRC24_STEP_BIT(22) CRC24_STEP_BIT(23)

    return nxt;
}

/* 尾部 24 个 0 位：crc = Atail·crc */
#define CRC24_TAIL_BIT(j) \
    nxt |= crc24_parity_fold(crc24_Atail[j] & crc) << (j);

uint32_t crc24_tail(uint32_t crc)
{
    uint32_t nxt = 0;

    CRC24_TAIL_BIT(0)  CRC24_TAIL_BIT(1)  CRC24_TAIL_BIT(2)  CRC24_TAIL_BIT(3)
    CRC24_TAIL_BIT(4)  CRC24_TAIL_BIT(5)  CRC24_TAIL_BIT(6)  CRC24_TAIL_BIT(7)
    CRC24_TAIL_BIT(8)  CRC24_TAIL_BIT(9)  CRC24_TAIL_BIT(10) CRC24_TAIL_BIT(11)
    CRC24_TAIL_BIT(12) CRC24_TAIL_BIT(13) CRC24_TAIL_BIT(14) CRC24_TAIL_BIT(15)
    CRC24_TAIL_BIT(16) CRC24_TAIL_BIT(17) CRC24_TAIL_BIT(18) CRC24_TAIL_BIT(19)
    CRC24_TAIL_BIT(20) CRC24_TAIL_BIT(21) CRC24_TAIL_BIT(22) CRC24_TAIL_BIT(23)

    return nxt;
}

/* ---------------------------------------------------------------- CRC24B
 * CB 级 CRC（TS 38.212 §5.1，gCRC24B = D^24+D^23+D^6+D^5+D+1 = 0x1800063）。
 * 位串行 LFSR：24 位寄存器里 bit23 是最高次项；反馈位 = 最高位 ^ 输入位，
 * 移出后按生成多项式低 24 位（0x800063）异或。
 *
 * 与 CRC24A 保持同样的调用口径（crc24b_step 处理 32 比特字、crc24b_tail
 * 处理尾部 24 个 0），因此 wl_phy.c 的两级校验写法与 TB 层完全对称。
 */
/* CRC24B GF(2) 矩阵常量：step(crc,word)=M·crc ⊕ N·word；tail(crc)=T·crc
 * 由位串行 LFSR(poly 0x800063) 基向量推导并验证等价。 */
static const uint32_t crc24b_M[24] = {
    0xff83ffu, 0x008400u, 0x010800u, 0x021000u,
    0x042000u, 0xf7c3ffu, 0x100400u, 0x200800u,
    0x401000u, 0x802001u, 0x004002u, 0x008004u,
    0x010008u, 0x020010u, 0x040021u, 0x080042u,
    0x100084u, 0x200108u, 0x400210u, 0x800420u,
    0x000840u, 0x001080u, 0x002100u, 0xffc1ffu,
};
static const uint32_t crc24b_N[24] = {
    0xffffc1ffu, 0x80002100u, 0x40001080u, 0x20000840u,
    0x10000420u, 0xf7ffc3efu, 0x84002008u, 0x42001004u,
    0x21000802u, 0x10800401u, 0x08400200u, 0x04200100u,
    0x02100080u, 0x01080040u, 0x00840020u, 0x00420010u,
    0x00210008u, 0x00108004u, 0x00084002u, 0x00042001u,
    0x00021000u, 0x00010800u, 0x00008400u, 0xffff83ffu,
};
static const uint32_t crc24b_T[24] = {
    0x83ffffu, 0x840001u, 0x080002u, 0x100004u,
    0x200008u, 0xc3ffefu, 0x040021u, 0x080042u,
    0x100084u, 0x200108u, 0x400210u, 0x800420u,
    0x000840u, 0x001080u, 0x002100u, 0x004200u,
    0x008400u, 0x010800u, 0x021000u, 0x042000u,
    0x084000u, 0x108000u, 0x210000u, 0xc1ffffu,
};

/* 单字 32 步 LFSR（矩阵形式）：crc = M·crc ⊕ N·word
 * 24 个输出位固定展开，表下标全为字面量（无运行期变化的下标）。 */
#define CRC24B_STEP_BIT(j) \
    nxt |= (crc24_parity_fold(crc24b_M[j] & crc) ^ \
            crc24_parity_fold(crc24b_N[j] & word)) << (j);

uint32_t crc24b_step(uint32_t crc, uint32_t word)
{
    uint32_t nxt = 0;

    CRC24B_STEP_BIT(0)  CRC24B_STEP_BIT(1)  CRC24B_STEP_BIT(2)  CRC24B_STEP_BIT(3)
    CRC24B_STEP_BIT(4)  CRC24B_STEP_BIT(5)  CRC24B_STEP_BIT(6)  CRC24B_STEP_BIT(7)
    CRC24B_STEP_BIT(8)  CRC24B_STEP_BIT(9)  CRC24B_STEP_BIT(10) CRC24B_STEP_BIT(11)
    CRC24B_STEP_BIT(12) CRC24B_STEP_BIT(13) CRC24B_STEP_BIT(14) CRC24B_STEP_BIT(15)
    CRC24B_STEP_BIT(16) CRC24B_STEP_BIT(17) CRC24B_STEP_BIT(18) CRC24B_STEP_BIT(19)
    CRC24B_STEP_BIT(20) CRC24B_STEP_BIT(21) CRC24B_STEP_BIT(22) CRC24B_STEP_BIT(23)

    return nxt;
}

/* 尾部 24 个 0 位：crc = T·crc */
#define CRC24B_TAIL_BIT(j) \
    nxt |= crc24_parity_fold(crc24b_T[j] & crc) << (j);

uint32_t crc24b_tail(uint32_t crc)
{
    uint32_t nxt = 0;

    CRC24B_TAIL_BIT(0)  CRC24B_TAIL_BIT(1)  CRC24B_TAIL_BIT(2)  CRC24B_TAIL_BIT(3)
    CRC24B_TAIL_BIT(4)  CRC24B_TAIL_BIT(5)  CRC24B_TAIL_BIT(6)  CRC24B_TAIL_BIT(7)
    CRC24B_TAIL_BIT(8)  CRC24B_TAIL_BIT(9)  CRC24B_TAIL_BIT(10) CRC24B_TAIL_BIT(11)
    CRC24B_TAIL_BIT(12) CRC24B_TAIL_BIT(13) CRC24B_TAIL_BIT(14) CRC24B_TAIL_BIT(15)
    CRC24B_TAIL_BIT(16) CRC24B_TAIL_BIT(17) CRC24B_TAIL_BIT(18) CRC24B_TAIL_BIT(19)
    CRC24B_TAIL_BIT(20) CRC24B_TAIL_BIT(21) CRC24B_TAIL_BIT(22) CRC24B_TAIL_BIT(23)

    return nxt;
}


/* ---------------------------------------------------------------- tiled 块核
 * gpcp_4x4_tiled 每 tile 只有 128 字私有 SPAD，因此把 wl_bitops 的整向量
 * 算子切成 64 元素的固定形状块核（replicate 寻址下 16 个 tile 各持一份
 * 副本、每 PE 只算自己的那 4 个元素）。元素语义与 wl_bitops.c 的同名算子
 * 逐位一致：
 *   wl_llr_clip_64_blk：data[0..63] 原地限幅，lim 走运行期标量（常量上下限
 *       会被编译器按默认参数区间折叠掉，RTL 实测不会钳位）。
 *   wl_scr_llr_64_blk ：data[0..63]=LLR，data[64..65]=64 位掩码（位打包），
 *       掩码处置位翻转符号，-32768 钳到 32767（lim 由主机传 32767）。
 *   wl_scr_xor_64_blk ：data[0..63]=比特（0/1），data[64..65]=64 位掩码，
 *       掩码置位处取反。
 */
#if defined(__GNUC__)
#define WL_TBLK __attribute__((noipa))
#else
#define WL_TBLK
#endif

WL_TBLK void wl_llr_clip_64_blk(int32_t *data, int32_t lim)
{
    int i;
    for (i = 0; i < 64; i++) {
        int32_t v = data[i];
        if (v > lim)
            v = lim;
        else if (v < -lim)
            v = -lim;
        data[i] = v;
    }
}

WL_TBLK void wl_scr_llr_64_blk(int32_t *data, int32_t lim)
{
    int i;
    for (i = 0; i < 64; i++) {
        int32_t v = data[i];
        int32_t m = (data[64 + (i >> 5)] >> (i & 31)) & 1;
        int32_t w = -v;
        if (m) {
            if (w > lim)
                w = lim;
            v = w;
        }
        data[i] = v;
    }
}

WL_TBLK void wl_scr_xor_64_blk(int32_t *data)
{
    int i;
    for (i = 0; i < 64; i++) {
        int32_t m = (data[64 + (i >> 5)] >> (i & 31)) & 1;
        data[i] ^= m;
    }
}
