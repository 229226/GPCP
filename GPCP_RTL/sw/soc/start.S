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

    /* zero .bss —— 64 字节一批（8×sd）地清。wlbench 的 .bss 约 12.5 MB，
     * 逐字节 sb 要 ~90M 拍、8 字节 sd 也要 ~11M 拍，都是纯启动开销；
     * 64 字节一批把这段压到 ~1/7（CVA6 上 1 拍可提交 2 条）。
     * 真正的瓶颈是 WT D-cache：每个 sd 都是一次 AXI 写，12.5MB/8B = 1.56M 次，
     * 所以仿真可以用 WL_NO_BSS_CLEAR 整段跳过（Verilator 的 RAM 初值就是 0）。 */
#ifndef WL_NO_BSS_CLEAR
    lla     t0, _bss_start
    lla     t1, _bss_end
1:  /* head: 对齐到 8 */
    andi    t2, t0, 7
    beqz    t2, 2f
    sb      zero, 0(t0)
    addi    t0, t0, 1
    j       1b
2:  /* body: 64 字节一批 */
    addi    t2, t1, -64
    bgeu    t0, t2, 3f
    sd      zero, 0(t0)
    sd      zero, 8(t0)
    sd      zero, 16(t0)
    sd      zero, 24(t0)
    sd      zero, 32(t0)
    sd      zero, 40(t0)
    sd      zero, 48(t0)
    sd      zero, 56(t0)
    addi    t0, t0, 64
    j       2b
3:  /* 剩余 <64：8 字节一批 */
    addi    t2, t1, -8
    bgeu    t0, t2, 4f
    sd      zero, 0(t0)
    addi    t0, t0, 8
    j       3b
4:  /* 剩余 <8 字节：按字节 */
    bgeu    t0, t1, 5f
    sb      zero, 0(t0)
    addi    t0, t0, 1
    j       4b
5:
#endif  /* WL_NO_BSS_CLEAR */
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
