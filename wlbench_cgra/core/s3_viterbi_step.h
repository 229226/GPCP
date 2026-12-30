/* 生成物：cgracc.socsched_gen —— SchedPlan（全 SoC 任务图调度）→ C 步骤表 + 运行器。
 * 勿手改；重生成：
 *   python3 -m cgracc.socsched_gen --spec <workload.json> --arch <target> \
 *       --target-path <dir> --out <此文件>
 * 来源：viterbi_step.json
 * workload=wifi_viterbi_step  target=-
 * caps: array_async=1 upload_async=0 download_async=1 dma_channels=1 cgra_launch=117 dma_issue=24
 * 预测：makespan=334 serial=336 overlap_saved=2
 * 校准回灌（S6 configs/calibration.json）：prep: 150 -> 2
 * 自包含：本调度不含搬运步骤（load/store），不依赖 memplan_gen 头。
 * 约定：s3_steps[] 按调度开工时间排序；S3_F_ASYNC 非阻塞发起，S3_F_WAIT_ARRAY/WAIT_DMA 为事件屏障。
 */
#ifndef CGRA_MP_S3_VITERBI_STEP_INC
#define CGRA_MP_S3_VITERBI_STEP_INC

#include <stdint.h>

#define S3_WORKLOAD "wifi_viterbi_step"
#define S3_N_STEPS 2u
#define S3_N_EVENTS 4u
#define S3_N_DEPS 0u
#define S3_PRED_MAKESPAN 334
#define S3_PRED_SERIAL 336
#define S3_PRED_SAVED 2
#define S3_CGRA_LAUNCH_CYC 117
#define S3_DMA_ISSUE_CYC 24
#define S3_TAIL_WAIT_ARRAY 1
#define S3_TAIL_WAIT_DMA 0

#define S3_KIND_LOAD 0u
#define S3_KIND_STORE 1u
#define S3_KIND_CGRA 2u
#define S3_KIND_CPU 3u
#define S3_KIND_DMA 4u

#define S3_F_ASYNC 0x01u       /* 非阻塞发起（阵列 run_async / DMA async） */
#define S3_F_WAIT_ARRAY 0x02u  /* 开工前先 wait_array() */
#define S3_F_WAIT_DMA 0x04u    /* 开工前先 dma_wait() */

#define S3_EV_COMPUTE_ACS 0u   /* compute:acs */
#define S3_EV_OP_DONE_ACS 1u   /* op_done:acs */
#define S3_EV_COMPUTE_PREP 2u   /* compute:prep */
#define S3_EV_OP_DONE_PREP 3u   /* op_done:prep */
static const char *const s3_events[] = {
    "compute:acs",
    "op_done:acs",
    "compute:prep",
    "op_done:prep",
};

#define S3_N_OPS 2u
static const char *const s3_op_names[] = {
    "acs",
    "prep",
};

typedef struct {
    uint8_t kind;      /* S3_KIND_* */
    uint8_t flags;     /* S3_F_* */
    uint8_t move;      /* load/store: mp_moves 下标；否则 0xFF */
    uint8_t chunk;     /* load/store: 块号 */
    uint8_t page;      /* 双缓冲页 0/1；0xFF = 无 */
    uint8_t op;        /* cgra/cpu/dma: s3_op_names 下标；否则 0xFF */
    uint16_t pad;
    uint32_t start;    /* 调度预测开始拍 */
    uint32_t end;      /* 调度预测结束拍 */
} s3_step_t;

static const s3_step_t s3_steps[2] = {
    { 2u, 0x01u, 255u, 0u, 255u, 0u, 0u, 0u, 334u },
    { 3u, 0x00u, 255u, 0u, 255u, 1u, 0u, 117u, 119u },
};

typedef struct { uint16_t step; uint16_t dep; uint16_t ev; } s3_dep_t;
static const s3_dep_t s3_deps[1] = { { 0u, 0u, 0u } };

/* 目标侧内核钩子（整合方实现；测试可 mock）：
 *   run_cgra(base, op, page, async)：async=1 非阻塞启动（如 run_row_async），async=0 同步跑完；
 *   run_cpu(base, op) / run_dma(base, op)：CPU / DMA 算子（engine=dma）；
 *   wait_array(base)：收敛异步阵列（array_wait）。 */
typedef struct {
    int (*run_cgra)(uintptr_t base, unsigned op, int page, int async);
    int (*run_cpu)(uintptr_t base, unsigned op);
    int (*run_dma)(uintptr_t base, unsigned op);
    int (*wait_array)(uintptr_t base);
} s3_ops_t;

int s3_run(uintptr_t base, const uint32_t *arena, const s3_ops_t *ops)
{
    unsigned i;
    (void)arena;
    (void)ops;
    for (i = 0; i < S3_N_STEPS; i++) {
        const s3_step_t *s = &s3_steps[i];
        if (s->flags & S3_F_WAIT_ARRAY) {
            if (!ops || !ops->wait_array || ops->wait_array(base))
                return -1;
        }
        switch (s->kind) {
        case S3_KIND_CGRA:
            if (!ops || !ops->run_cgra
                || ops->run_cgra(base, s->op, (int)s->page,
                                 (s->flags & S3_F_ASYNC) ? 1 : 0))
                return -1;
            break;
        case S3_KIND_CPU:
            if (!ops || !ops->run_cpu || ops->run_cpu(base, s->op))
                return -1;
            break;
        case S3_KIND_DMA:
            if (!ops || !ops->run_dma || ops->run_dma(base, s->op))
                return -1;
            break;
        default:
            return -1;
        }
    }
    if (S3_TAIL_WAIT_ARRAY) {
        if (!ops || !ops->wait_array || ops->wait_array(base))
            return -1;
    }

    return 0;
}

#endif /* CGRA_MP_S3_VITERBI_STEP_INC */
