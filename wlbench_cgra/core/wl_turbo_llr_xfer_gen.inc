/* 由 cgracc.turbo_llr_xfer 生成，勿手改。
 * LTE Turbo LLR 批处理核的 AGU 搬运表（C13）。
 * 单位：DSTB/TSTEP/lane_off 均为 8B word（每 tile 64 word = 128 字）；
 * tburst 单笔 beat <=16（RTL g_dp_beat_q[3:0]）、DSTB <=63。
 * 布局对应 tburst 8B beat 低字->bank0 / 高字->bank1（逻辑 +64），
 * kernel 侧见 gen_turbo_tslice.py 的 pair 索引。
 */
#ifndef WL_TURBO_LLR_XFER_GEN_H
#define WL_TURBO_LLR_XFER_GEN_H

#include <stdint.h>

#define WL_LLR_NTILES       16u
#define WL_LLR_K_PER_TILE   2u
#define WL_LLR_K_BASE       3u
#define WL_LLR_POST_SLOTS   104u
#define WL_LLR_SPAN_WORDS   87u
#define WL_LLR_ALPHA_W      0u
#define WL_LLR_BETA_W       8u
#define WL_LLR_SYS_W        16u
#define WL_LLR_APR_W        18u
#define WL_LLR_PAR_W        20u
#define WL_LLR_POST_W       22u
#define WL_LLR_CTRL_TBURST  0x102000u
#define WL_LLR_SCAL_TSTEP   2u
#define WL_LLR_POST_TSTEP   1u

typedef struct {
    uint32_t tiles;
    const uint64_t *alpha, *beta, *scal, *post;
    uint32_t alpha_n, beta_n, scal_n, post_n;
    uint32_t alpha_tstep, beta_tstep, scal_tstep, post_tstep;
    uint32_t post_base;   /* s_llr_post 槽基址 */
} wl_llr_batch_t;

/* batch1 alpha tburst（16 lane x 8 beat，DSTB=0 word）*/
static const uint64_t wl_llr_alpha_B1[16] = {
    24ull, 40ull, 56ull, 72ull, 88ull, 104ull, 120ull, 136ull, 152ull, 168ull, 184ull, 200ull, 216ull, 232ull, 248ull, 264ull,
};

/* batch1 beta tburst（16 lane x 8 beat，DSTB=8 word）*/
static const uint64_t wl_llr_beta_B1[16] = {
    816ull, 800ull, 784ull, 768ull, 752ull, 736ull, 720ull, 704ull, 688ull, 672ull, 656ull, 640ull, 624ull, 608ull, 592ull, 576ull,
};

/* batch1 scalar（sys/apr/par 共用表 x 2 beat）*/
static const uint64_t wl_llr_scal_B1[16] = {
    2ull, 4ull, 6ull, 8ull, 10ull, 12ull, 14ull, 16ull, 18ull, 20ull, 22ull, 24ull, 26ull, 28ull, 30ull, 32ull,
};

/* batch1 post tburst scatter（DSTB=POST_W；RAM=SRC+beat）*/
static const uint64_t wl_llr_post_B1[16] = {
    0ull, 2ull, 4ull, 6ull, 8ull, 10ull, 12ull, 14ull, 16ull, 18ull, 20ull, 22ull, 24ull, 26ull, 28ull, 30ull,
};

/* batch2 alpha tburst（16 lane x 8 beat，DSTB=0 word）*/
static const uint64_t wl_llr_alpha_B2[16] = {
    280ull, 296ull, 312ull, 328ull, 344ull, 360ull, 376ull, 392ull, 408ull, 424ull, 440ull, 456ull, 472ull, 488ull, 504ull, 520ull,
};

/* batch2 beta tburst（16 lane x 8 beat，DSTB=8 word）*/
static const uint64_t wl_llr_beta_B2[16] = {
    560ull, 544ull, 528ull, 512ull, 496ull, 480ull, 464ull, 448ull, 432ull, 416ull, 400ull, 384ull, 368ull, 352ull, 336ull, 320ull,
};

/* batch2 scalar（sys/apr/par 共用表 x 2 beat）*/
static const uint64_t wl_llr_scal_B2[16] = {
    34ull, 36ull, 38ull, 40ull, 42ull, 44ull, 46ull, 48ull, 50ull, 52ull, 54ull, 56ull, 58ull, 60ull, 62ull, 64ull,
};

/* batch2 post tburst scatter（DSTB=POST_W；RAM=SRC+beat）*/
static const uint64_t wl_llr_post_B2[16] = {
    0ull, 2ull, 4ull, 6ull, 8ull, 10ull, 12ull, 14ull, 16ull, 18ull, 20ull, 22ull, 24ull, 26ull, 28ull, 30ull,
};

/* batch3 alpha tburst（16 lane x 8 beat，DSTB=0 word）*/
static const uint64_t wl_llr_alpha_B3[16] = {
    536ull, 552ull, 568ull, 584ull, 600ull, 616ull, 632ull, 648ull, 664ull, 680ull, 696ull, 712ull, 728ull, 744ull, 760ull, 776ull,
};

/* batch3 beta tburst（16 lane x 8 beat，DSTB=8 word）*/
static const uint64_t wl_llr_beta_B3[16] = {
    304ull, 288ull, 272ull, 256ull, 240ull, 224ull, 208ull, 192ull, 176ull, 160ull, 144ull, 128ull, 112ull, 96ull, 80ull, 64ull,
};

/* batch3 scalar（sys/apr/par 共用表 x 2 beat）*/
static const uint64_t wl_llr_scal_B3[16] = {
    66ull, 68ull, 70ull, 72ull, 74ull, 76ull, 78ull, 80ull, 82ull, 84ull, 86ull, 88ull, 90ull, 92ull, 94ull, 96ull,
};

/* batch3 post tburst scatter（DSTB=POST_W；RAM=SRC+beat）*/
static const uint64_t wl_llr_post_B3[16] = {
    0ull, 2ull, 4ull, 6ull, 8ull, 10ull, 12ull, 14ull, 16ull, 18ull, 20ull, 22ull, 24ull, 26ull, 28ull, 30ull,
};

/* batch4 alpha tburst（4 lane x 8 beat，DSTB=0 word）*/
static const uint64_t wl_llr_alpha_B4[4] = {
    792ull, 808ull, 824ull, 840ull,
};

/* batch4 beta tburst（4 lane x 8 beat，DSTB=8 word）*/
static const uint64_t wl_llr_beta_B4[4] = {
    48ull, 32ull, 16ull, 0ull,
};

/* batch4 scalar（sys/apr/par 共用表 x 2 beat）*/
static const uint64_t wl_llr_scal_B4[4] = {
    98ull, 100ull, 102ull, 104ull,
};

/* batch4 post tburst scatter（DSTB=POST_W；RAM=SRC+beat）*/
static const uint64_t wl_llr_post_B4[4] = {
    0ull, 2ull, 4ull, 6ull,
};

#define WL_LLR_NBATCH 4u
static const wl_llr_batch_t wl_llr_batches[4] = {
    {16u, wl_llr_alpha_B1, wl_llr_beta_B1, wl_llr_scal_B1, wl_llr_post_B1, 16u, 16u, 16u, 16u, 8u, 8u, 2u, 1u, 0u},
    {16u, wl_llr_alpha_B2, wl_llr_beta_B2, wl_llr_scal_B2, wl_llr_post_B2, 16u, 16u, 16u, 16u, 8u, 8u, 2u, 1u, 32u},
    {16u, wl_llr_alpha_B3, wl_llr_beta_B3, wl_llr_scal_B3, wl_llr_post_B3, 16u, 16u, 16u, 16u, 8u, 8u, 2u, 1u, 64u},
    {4u, wl_llr_alpha_B4, wl_llr_beta_B4, wl_llr_scal_B4, wl_llr_post_B4, 4u, 4u, 4u, 4u, 8u, 8u, 2u, 1u, 96u},
};

/* CPU 兜底 k（k<3 DEAD 路径 + 批次余量）*/
#define WL_LLR_CPU_N 3u
static const uint8_t wl_llr_cpu_ks[3] = {
    0u, 1u, 2u,
};

#endif /* WL_TURBO_LLR_XFER_GEN_H */
