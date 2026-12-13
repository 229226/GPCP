/* exp2_main.c —— S1 参数化精度实验的单 cell 进程入口（C-EXP2@1）
 *
 * 一个进程只跑一个 cell：参数由 driver_exp2.py 按网格生成，指标写成 JSON
 * （--out），stdout 再打一行 RESULT 供日志/人工核对。
 */
#include "exp2.h"

#include <string.h>

int main(int argc, char **argv)
{
    exp2_cfg c;
    exp2_res r;
    const char *out = NULL;
    char why[256];
    int rc, pass;

    rc = exp2_parse_args(argc, argv, &c, &out);
    if (rc != 0) return rc;
    if (strcmp(c.op, "mmse") == 0) rc = exp2_run_mmse(&c, &r);
    else if (strcmp(c.op, "demap") == 0) rc = exp2_run_demap(&c, &r);
    else if (strcmp(c.op, "fft") == 0) rc = exp2_run_fft(&c, &r);
    else if (strcmp(c.op, "ldpc") == 0) rc = exp2_run_ldpc(&c, &r);
    else rc = exp2_run_channel(&c, &r);
    if (rc != 0) {
        fprintf(stderr, "%s: run failed rc=%d\n", c.op, rc);
        return rc;
    }
    pass = exp2_judge(&c, &r, why, sizeof(why));
    if (exp2_write_json(out, &c, &r, pass, why) != 0) return 2;
    if (strcmp(c.op, "ldpc") == 0) {
        printf("result ldpc %s pass=%d mode=%d bg=%d zc=%d rate=%.3f "
               "snr=%.3f snr10=%.3f delta=%.3f bler=%.5g ber=%.3g "
               "blocks=%ld errs=%ld agree=%.6f iters=%.2f "
               "sat=%ld/%ld clip=%ld %.3fs\n",
               it_name(c.fmt.kind), pass, c.ldpc_mode, c.ldpc_bg, c.ldpc_zc,
               c.ldpc_rate, r.snr_db, r.snr10_db, r.delta_snr_db, r.bler,
               r.ber_info, r.blocks, r.block_errors, r.bit_agree_ref,
               r.iters_mean, r.msg_sat_cnt + r.llr_sat_cnt,
               r.msg_samples + r.llr_samples, r.llr_clip_cnt, r.elapsed_s);
    } else {
        printf("result %s %s pass=%d snr_db=%.4f evm=%.6g over2e3=%.6g "
               "nmse=%.6g agree=%.6f sat=%ld clip=%ld nsamp=%ld %.3fs\n",
               c.op, it_name(c.fmt.kind), pass, r.snr_db, r.evm_rms,
               r.over2e3_frac, r.nmse, r.bit_agree_ref, r.sat_cnt,
               r.clip_cnt, r.nsamp, r.elapsed_s);
    }
    return 0;
}
