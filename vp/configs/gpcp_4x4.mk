# gpcp_4x4 —— 4x4 阵列（16 PE）的编译期配置宏（C-CFG@1）。
# gen_mixed.sh 与 sweep_arch.py 从本文件提取所有 -D 宏；数值必须写死，
# 不能用 make 变量展开（脚本按字面量传给编译器）。
EXTRA_DEFS = -DVP_NPES=16 -DVP_NCOLS=4 -DVP_REGS=8 -DVP_IMEM_WORDS=8192 -DVP_SPAD_WORDS=2048 -DVP_SPAD_BANKS=64