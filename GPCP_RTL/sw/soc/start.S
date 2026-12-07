/* GPCP SoC - bare-metal startup (RV64) */
.section .text.start, "ax"
.global _start

_start:
    /* 用 lla 而不是 la：Ubuntu 的 riscv64-linux-gnu-gcc 默认 PIE +
     * -mcmodel=medany 时，la 全局符号会走 GOT；裸机没有动态加载器填 GOT，
     * 结果 t0/sp/t1 全读到 0，.bss 清零循环从地址 0 一直跑到 ~2^61。
     * lla 是 PC 相对，链接期解析，不依赖 GOT。 */
    lla     t0, trap
    csrw    mtvec, t0
    lla     sp, _stack_top

    /* 使能 FPU（RV64GC 的 D 扩展）：mstatus.FS = 01 (Initial)。
     * 复位后 FS=0 时任何浮点指令都会触发 illegal instruction，CVA6 默认如此。 */
    li      t0, (1 << 13)
    csrs    mstatus, t0
    csrw    fcsr, zero

    /* zero .bss —— 8 字节一行地清（300KB 的 .bss 逐字节 sb 循环在 CVA6 上
     * 要 ~2-3M 拍，是 wlbench 启动慢的主因之一）；头尾未对齐部分按字节 */
    lla     t0, _bss_start
    lla     t1, _bss_end
1:  /* head: 对齐到 8 */
    andi    t2, t0, 7
    beqz    t2, 2f
    sb      zero, 0(t0)
    addi    t0, t0, 1
    j       1b
2:  /* body: 8 字节一批 */
    addi    t2, t1, -8
    bgeu    t0, t2, 3f
    sd      zero, 0(t0)
    addi    t0, t0, 8
    j       2b
3:  /* tail: 剩余 <8 字节 */
    bgeu    t0, t1, 4f
    sb      zero, 0(t0)
    addi    t0, t0, 1
    j       3b
4:
    call    main

    /* normal completion */
    li      t0, 0x40010000
    li      t1, 0x600D
    sw      t1, 0(t0)
3:
    j       3b

trap:
    li      t0, 0x40010000
    li      t1, 0xDEAD
    sw      t1, 0(t0)
4:
    j       4b
