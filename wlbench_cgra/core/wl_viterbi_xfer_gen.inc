/* 生成物：cgracc.viterbi_xfer 从块布局 spec 自动生成，勿手改。
 * 重生成：
 *   python3 -m cgracc.viterbi_xfer --out wlbench_cgra/core/wl_viterbi_xfer_gen.inc
 *
 * RAM 布局（s_vwork，word；与原驱动完全一致）：
 *   [0..64)             pm state 平坦（tile t 读 8(t mod 8)..+7，无镜像半区）
 *   [128+8t)            本拍 llr 对（l0/l1 相邻；CPU 每拍写 16 个 uint64）
 *   [384+8t)            flags[t]（每帧 gather 一次，时间不变）
 *   [512+64n+4t)        step n / tile t 判决字（traceback 布局不变）
 * SPAD（kernel = wl_tslice_viterbi_acs_b1）：
 *   pm 对 → bank0/bank1 word 0..3；l0/l1 → bank0/bank1 word 4；
 *   flags → bank0 word 5；npm → bank0 word 6..9；dec → bank1 word 5。
 */

#ifndef WL_VITERBI_XFER_GEN_INC
#define WL_VITERBI_XFER_GEN_INC

#include <stdint.h>

#define VITX_BLK_WORDS   8u
#define VITX_N_BLOCKS    8u
#define VITX_GATHER_BEATS 4u
#define VITX_CTRL_TBURST 0x102000u
#define VITX_FLAGS_WORD  5u
#define VITX_DEC_WORD    69u
#define VITX_NPM_WORD0   6u

/* 每 step 预测（xfer 代价模型）：old=13352 new=4275 拍（gather tburst 383 + llr 1516 + npm 2892 + dec 828） */

/* gather lane 表：lane t 读 block (t mod 8)，5 beats（tstep 承载）；
 * tburst 下 dst_off 忽略（word=beat、tile=lane），置 0。 */
static const uint64_t vitx_gather_tab[16] = {
    0x0000000000000000ULL, 0x0000000000000008ULL, 0x0000000000000010ULL, 0x0000000000000018ULL,
    0x0000000000000020ULL, 0x0000000000000028ULL, 0x0000000000000030ULL, 0x0000000000000038ULL,
    0x0000000000000000ULL, 0x0000000000000008ULL, 0x0000000000000010ULL, 0x0000000000000018ULL,
    0x0000000000000020ULL, 0x0000000000000028ULL, 0x0000000000000030ULL, 0x0000000000000038ULL
};

/* npm scatter lane 表：4 lanes × 16 tiles 单拍，dst = bank0 word 6..9（独立槽，零 WAR）。 */
static const uint64_t vitx_npm_tab[4] = {
    0x0006000000000000ULL, 0x0007000000000001ULL, 0x0008000000000002ULL, 0x0009000000000003ULL
};

/* llr gather 旧单拍 lane 表（2 lanes × 16 tiles；WL_VIT_LLR_SP=0 回退用）。 */
static const uint64_t vitx_llr_tab[2] = {
    0x0004000000000080ULL, 0x0044000000000081ULL
};

/* llr gather spair 表（H-06）：1 lane × 16 beats 8B INCR —— RAM 128..159
 * 连续 32 字（每 tile 一对 l0/l1 相邻）；beat t 低/高 32 位写 tile t 的
 * bank0/bank1 word 4（l0/l1）。CPU 写 s_vwork[64+t]（uint64）连续 16 个。 */
static const uint64_t vitx_llr_sp_tab[1] = {
    0x0004000000000080ULL
};

/* dec scatter lane 表：1 lane，src_off 每拍 patch 到判决槽基址。 */
static const uint64_t vitx_dec_tab[1] = {
    0x0045000000000000ULL
};

/* flags gather lane 表：每帧一次，tile t 读 384+8t → bank0 word 5。 */
static const uint64_t vitx_flags_tab[1] = {
    0x0005000000000180ULL
};

/* 形状常量：gather tburst（tiles=16 lanes=16 tstep=4）、llr（spair 1 lane×16 beats；
 * 旧单拍 2/16/8 仅供回退）、npm（4/16/4）、dec（1/16/4）、flags（1/16/8，每帧一次）。 */
#define VITX_G_TILES 16u
#define VITX_G_LANES 16u
#define VITX_G_TSTEP 4u
#define VITX_LLR_TILES 16u
#define VITX_LLR_LANES 2u
#define VITX_LLR_TSTEP 8u
#define VITX_LLR_SP_TILES 16u
#define VITX_LLR_SP_LANES 1u
#define VITX_LLR_SP_TSTEP 0u
#define VITX_LLR_SP_CTRL 0x82000u
#define VITX_NPM_TILES 16u
#define VITX_NPM_LANES 4u
#define VITX_NPM_TSTEP 4u
#define VITX_DEC_TILES 16u
#define VITX_DEC_LANES 1u
#define VITX_DEC_TSTEP 4u
#define VITX_FLAGS_TILES 16u
#define VITX_FLAGS_LANES 1u
#define VITX_FLAGS_TSTEP 8u

/* pm 平坦布局 inline：state → RAM 字（= state）；tile t 读块 (t mod 8)。 */
static inline uint32_t vitx_blk_word(uint32_t state)
{
    return state;
}
#define VITX_LLR_U64(t) (64u + (t))       /* H-06 连续布局：s_vwork[128+2t] = l0/l1 */
#define VITX_LLR_U64_OLD(t) (64u + 4u * (t))

#endif /* WL_VITERBI_XFER_GEN_INC */

