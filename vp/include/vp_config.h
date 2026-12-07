/* 编译期阵列配置宏（contract C-CFG@1）。
 *
 * 每个宏均以 #ifndef 守卫，可在编译命令行用 -D 覆盖；默认值对应 4x4
 * (16 PE) 配置，与既有固定常量逐值一致。8x8(64 PE) 配置：
 *   -D VP_NPES=64 -D VP_NCOLS=8
 */
#ifndef GPCP_VP_CONFIG_H
#define GPCP_VP_CONFIG_H

#ifndef VP_NPES
#define VP_NPES 16
#endif

#ifndef VP_NCOLS
#define VP_NCOLS 4
#endif

/* C-ISA40@1（RTL cgra_pe.sv）寄存器文件 r0..r15 共 16 个。旧配置
 * （如 tmp/imem32768.mk 的 T37 时代配置）仍传 -DVP_REGS=8，而 C-ISA40 微码
 * 实测 dst/sa/sb 会用到 r8..r15；若只保留 8 个寄存器会越界、数值错而周期
 * 不变。故此处强制下限为 16，覆盖旧的 -DVP_REGS=8。 */
#ifndef VP_REGS
#define VP_REGS 16
#elif VP_REGS < 16
#undef VP_REGS
#define VP_REGS 16
#endif

#ifndef VP_IMEM_WORDS
/* 架构真值：每 bank 2048 行 x 16 PE = 32768 PE-words（2 bank 共 65536 槽，
 * 与 rtl/cgra IMEM + model.yaml max_run_cycles=2048 一致）。
 * 旧默认 8192 仅 512 行，42 层 LDPC 微码按层偏移装载时（各层 base*PES 累加
 * 超过 8192）会触发 imem_load/run 越界失败，回落被 weaken 的阵列桩 -> 静默
 * no-op（LDPC compact L6/32/33/35 215/309 的根因）。 */
#define VP_IMEM_WORDS 32768
#endif

#ifndef VP_SPAD_WORDS
#define VP_SPAD_WORDS 4096
#endif

#ifndef VP_SPAD_BANKS
#define VP_SPAD_BANKS 128
#endif

#ifndef VP_SPAD_WORDS_PER_BANK
#define VP_SPAD_WORDS_PER_BANK (VP_SPAD_WORDS / VP_SPAD_BANKS)
#endif

#ifndef VP_MAX_RUN_CYCLES
#define VP_MAX_RUN_CYCLES (VP_IMEM_WORDS / VP_NPES)
#endif

/* 防回归：IMEM 推出的单次 run 上限必须等于架构 model.max_run_cycles(2048，
 * 见 GPCP_RTL/compiler/targets/gpcp_4x4/model.yaml)。历史 VP_IMEM_WORDS=8192
 * 与该值脱节，导致 LDPC compact 高层微码越界静默 no-op。改 IMEM 容量的同时
 * 必须同步 model.yaml，不一致在此编译期报错。 */
#if VP_MAX_RUN_CYCLES != 2048
#error "VP_MAX_RUN_CYCLES (VP_IMEM_WORDS/VP_NPES) must equal model.max_run_cycles (2048)"
#endif

/* 全量 perf 计数器个数：保留旧 64 段，并容纳随 PE 数扩展的计数器。 */
#ifndef VP_PERF_N
#define VP_PERF_N ((22 + 2 * (VP_NPES) + 3) > 64 ? (22 + 2 * (VP_NPES) + 3) : 64)
#endif

/* 派生 perf 索引，layout 与 gpcp::PerfIdx 一致（供报告层直接使用）。 */
#define VP_PERF_PE_ACTIVE(u) (22 + (u))
#define VP_PERF_PE_MAC(u) (22 + (VP_NPES) + (u))
#define VP_PERF_STATE_DMA (22 + 2 * (VP_NPES))
#define VP_PERF_STATE_DMA_WAIT (VP_PERF_STATE_DMA + 1)
#define VP_PERF_STATE_CPU (VP_PERF_STATE_DMA + 2)

#endif /* GPCP_VP_CONFIG_H */