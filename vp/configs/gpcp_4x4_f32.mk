# gpcp_4x4_f32 —— 4x4 fp32 阵列（芯片 B）的编译期配置宏（C-CFG@1）。
# 与 int32 的 gpcp_4x4 几何一致；关键差异是 -DVP_FP32=1 打开 float32 数据通路
# （exec_cycle 的 add/sub/mul/div/mac/max/min 走 float 位型语义，op 5-bit）。
EXTRA_DEFS = -DVP_FP32=1 -DVP_NPES=16 -DVP_NCOLS=4 -DVP_REGS=16 -DVP_IMEM_WORDS=32768 -DVP_SPAD_WORDS=2048 -DVP_SPAD_BANKS=64