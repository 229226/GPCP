/* wlbench 混合构建专用链接脚本。
 *
 * 默认 link.ld 只有 512 KB；wlbench 新 core 的 wl_state 约 3.8 MB/份
 *（物理层上下文 + 每 UE 的 CQI/信道历史），WL_BENCH_SPLIT=1 时有 3 份
 *（~11.9 MB），另加 wl_mac / wl_ldpc 的数 MB 静态工作表，4 MB 远装不下。
 * 实际 RTL SoC RAM 为 RAM_BYTES/8 = 8M words = 64 MB（gpcp_soc.sv 按
 * addr[25:3] 寻址，tb_soc.cpp 用 &0x7FFFFF），故这里给 32 MB：
 *
 *   0x80000000  .text / .rodata / .data
 *   0x800xxxxx  .bss（wl_state 等，须 <= 0x81E00000）
 *   0x81E00000  wlbench_bm 结果区（v5 309 字 + 4 个尾部字 + 64 个计数器）
 *   0x81E80000  profile 区（16 个 uint64，rdcycle 分段计时）
 *   0x81EC0000  heavy 区（WL_HEAVY 统计）
 *   0x82000000  stack top（向下增长）
 *
 * 本 bench 不用描述符环，所以不需要 _ring_base。
 */
OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY {
  RAM (rwx) : ORIGIN = 0x80000000, LENGTH = 32M
}

SECTIONS {
  .text : {
    *(.text.start)
    *(.text*)
  } > RAM

  .rodata : { *(.rodata*) *(.srodata*) } > RAM
  .data   : { *(.data*)   *(.sdata*)   } > RAM

  .bss : {
    _bss_start = .;
    *(.bss*) *(.sbss*) *(COMMON)
    . = ALIGN(8);
    _bss_end = .;
  } > RAM

  ASSERT(_bss_end <= 0x81E00000,
         "wlbench .bss overlaps the result region at 0x81E00000")

  _stack_top = ORIGIN(RAM) + LENGTH(RAM);
}
