// -----------------------------------------------------------------------------
// GPCP CGRA - top level: instruction memory + sequencer + host registers
//              + double-buffered scratchpad + descriptor-driven copy engine
//
// Host register map (byte offsets, see cgra_pkg):
//   0x0000  W: CTRL {start, clear_done}   R: STATUS {cycle, idle, done, busy}
//   0x0004  W: NUM_CYCLES
//   0x0008  R: CYCLE_COUNT
//   0x000C  R: ID {magic, isa_ver, n, n}
//   0x0010  W: DMA_SRC   (source byte address in SoC RAM)
//   0x0014  W: DMA_DST   (scratchpad index, page-relative bank*32+word)
//   0x0018  W: DMA_LEN   (words)
//   0x001C  W: DMA_CTRL {start, dir, clr_done}  R: {busy, done}
//   0x0020  W: BUF_PAGE  (array page select, 0/1)
//   0x0024  W: DMA_PAGE  (copy-engine page select, 0/1)
//   0x0074  R/W: IMEM_BANK (bank 0/1 targeted by host and copy-engine IMEM writes)
//   0x1000  PE register window  (pe*32 + reg*4), r0..r7
//   0x1200  PE accumulator window (pe*4)
//   0x1500  PE upper register window (pe*32 + (reg-8)*4), r8..r15
//   0x2000  instruction memory: one 64-bit slot per (cycle,pe)
//           slot index = cycle*NPES + pe, host address = 0x2000 + slot*8
//           主机 patch 窗口 0x2000..0x11FFF (8192 slots = 64 KiB/bank)；
//           每 bank 物理 2048 行（32768 槽），更大镜像经 DMA 装载
//   0xA000  scratchpad (bank*128 + word*4), 64 banks = 0xA000..0xBFFF
// -----------------------------------------------------------------------------
`ifndef CGRA_TOP_SV
`define CGRA_TOP_SV

// next scratchpad index for the 2D copy walk
function automatic logic [31:0] dma_next(
    input logic [15:0] cur, input logic [15:0] row_cnt,
    input logic [15:0] row, input logic [15:0] stride);
  logic [15:0] next_cur, next_cnt;
  if (row == 16'd0) begin
    next_cur = cur + 16'd1;
    next_cnt = 16'd0;
  end else if (row_cnt == row - 16'd1) begin
    next_cur = cur + stride - row + 16'd1;   // jump to the next row
    next_cnt = 16'd0;
  end else begin
    next_cur = cur + 16'd1;
    next_cnt = row_cnt + 16'd1;
  end
  dma_next = {next_cur, next_cnt};
endfunction

module cgra_top #(
    parameter bit DBG = 1'b0,
    // max AXI beats per burst (1..=128): data beats are streamed, so a burst of
    // N beats costs N cycles and one address handshake
    parameter int DMA_BEATS = 32,
    /* 可选域扩展：每 bank 循环访问（结构化稀疏码）。通用基线可设 0 裁掉。 */
    parameter bit CYC_EXT = 1'b1
) (
    input  logic        clk,
    input  logic        rst_n,
    // host write port (single-cycle pulse, 64-bit: IMEM slots are 8 bytes)
    input  logic        wr_en,
    input  logic [16:0] wr_addr,
    input  logic [63:0] wr_data,
    // host read port (combinational, 64-bit)
    input  logic [16:0] rd_addr,
    output logic [63:0] rd_data,
    // streaming input into PE(0,0) west boundary
    input  logic [31:0] din,
    // AXI4 master: copy engine (64-bit data, INCR bursts, 8-byte aligned)
    output logic        m_axi_awvalid,
    input  logic        m_axi_awready,
    output logic [3:0]  m_axi_awid,
    output logic [31:0] m_axi_awaddr,
    output logic [7:0]  m_axi_awlen,
    output logic [2:0]  m_axi_awsize,
    output logic [1:0]  m_axi_awburst,
    output logic        m_axi_wvalid,
    input  logic        m_axi_wready,
    output logic [63:0] m_axi_wdata,
    output logic [7:0]  m_axi_wstrb,
    output logic        m_axi_wlast,
    input  logic        m_axi_bvalid,
    output logic        m_axi_bready,
    input  logic [3:0]  m_axi_bid,
    input  logic [1:0]  m_axi_bresp,
    output logic        m_axi_arvalid,
    input  logic        m_axi_arready,
    output logic [3:0]  m_axi_arid,
    output logic [31:0] m_axi_araddr,
    output logic [7:0]  m_axi_arlen,
    output logic [2:0]  m_axi_arsize,
    output logic [1:0]  m_axi_arburst,
    input  logic        m_axi_rvalid,
    output logic        m_axi_rready,
    input  logic [63:0] m_axi_rdata,
    input  logic        m_axi_rlast,
    input  logic [3:0]  m_axi_rid,
    input  logic [1:0]  m_axi_rresp,
    output logic        busy,
    output logic        done,
    output logic [15:0] cycle_o,
    // level interrupt: array done and/or copy-engine done (masked by ENABLE)
    output logic        irq_o,
    // debug only: SoC-side slave state, readable through REG_DBG_STATE[15:12]
    input  logic [3:0]  dbg_soc_state
);

  import cgra_pkg::*;
  import cgra_desc_pkg::*;   // 64B 描述符字段访问器（tools/gen/gen_cgra_desc.py 生成）

  localparam int NPES   = CGRA_NPES;
  localparam int MAXCYC = CGRA_MAX_CYCLES;

  // 32-bit register writes travel in the low half of the 64-bit host port
  logic [31:0] wr32;
  assign wr32 = wr_data[31:0];

  // ---------------- instruction memory ----------------
  // One row of NPES 64-bit slots per cycle instead of a flat 32768x40 array: the
  // array consumes all 16 PE instruction words of a cycle at once (static
  // schedule), so a flat array needs 16 read ports -- in silicon that means 16
  // replicated macros.  A wide word needs a single read port; the host write
  // touches one 64-bit slot, which is a masked write (WR_EN bit mask) on the
  // same single write port.
  // Host slot index w = (addr - REG_IMEM_BASE) >> 3 -> row w >> 4, lane w[3:0].
  //
  // Two banks (0/1): host and copy-engine writes go to REG_IMEM_BANK, a run
  // reads the bank latched at start (descriptor bit `arr_imem`, 0 for the
  // register-start path).  With CN in bank0 and BN in bank1 the decode loop no
  // longer reloads microcode between iterations.  Cost: +2 macros per bank
  // (a 64-bit slot per PE instead of two 32-bit words per macro lane).
  //
  // 容量：每 bank 2048 行（32768 槽），总 65536 槽。主机 AXI-Lite 端口仍 17 位，
  // patch 窗口保持 64 KiB/bank（512 行，见 IMEM_HOST_BYTES）；更大常驻镜像经拷贝
  // 引擎 DMA 通道装入（dma_imem_idx 的槽索引 16 位，行号 [14:4] 覆盖 2048 行）。
  localparam int IMEM_ROWS = CGRA_IMEM_WORDS / CGRA_NPES;   // 2048 rows
  localparam int IMEM_AW   = $clog2(IMEM_ROWS);             // 11
  // 主机 patch 窗口：17 位 AXI 地址只能寻址到 64 KiB（512 行/bank），保持原值。
  localparam int IMEM_HOST_ROWS  = 512;
  localparam int IMEM_HOST_BYTES = IMEM_HOST_ROWS * CGRA_NPES * (CGRA_IMEM_SLOT_W / 8);
`ifdef IMEM_MACRO
  // 综合路径：IMEM 扩到 2048 行，宏库无 2048x64，故每个 64-bit lane 用
  // 4 个 fakeram45_512x64（512 深）拼成 2048 行：block=地址 bit10:9、块内行=bit8:0。
  // 2 bank × 16 lane × 4 block = 128 个宏。仿真路径仍是下面的行为数组，两边
  // 端口/时序一致：宏的 rd_out 已寄存，地址在时钟沿采样，读选择块同样寄存一拍。
  logic [1:0][15:0][63:0] imem_mrdata;
  logic [1:0][15:0]       imem_mwe;
  logic [1:0][15:0][10:0] imem_maddr;
  logic [1:0][15:0][63:0] imem_mwdata;
  logic [1:0][15:0][63:0] imem_mwmask;
  // L2 写端口寄存化：组合写译码仅驱动这些 flop 的 D，宏写口由 flop 驱动
  logic [1:0][15:0]       imem_mwe_q;
  logic [1:0][15:0][10:0] imem_maddr_q;
  logic [1:0][15:0][63:0] imem_mwdata_q;
  logic [1:0][15:0][63:0] imem_mwmask_q;
`else
  logic [CGRA_NPES-1:0][CGRA_IMEM_SLOT_W-1:0] imem [0:1][0:IMEM_ROWS-1];
`endif
  logic                                   imem_wbank, imem_run_bank;
  logic                                   imem_start_bank_q;   // REG_IMEM_RUN_BANK：下次寄存器启动的取指 bank
  logic [11:0]                            imem_load_rowoff;    // REG_IMEM_BANK[15:4]：主机 IMEM 装载行偏移
  logic [CGRA_NPES-1:0][CGRA_INST_W-1:0] inst_flat;

  // ---------------- L1 fetch buffer ----------------
  // 取指只从 L1 读（每 bank 512 行、9-bit 行地址、无块选择）；L2 背存保留，
  // 仅在 >512 行时旁路兜底，run 启动时经单缓冲 fill FSM 逐行换入 L1。
`ifdef IMEM_MACRO
  logic [1:0][15:0][63:0] l1_mrdata;
  logic [1:0][15:0]       l1_mwe;
  logic [1:0][15:0][8:0]  l1_maddr;
  logic [1:0][15:0][63:0] l1_mwdata;
`else
  logic [CGRA_NPES-1:0][CGRA_IMEM_SLOT_W-1:0] l1 [0:1][0:CGRA_L1_ROWS-1];
`endif
  logic [1:0][10:0] l1_win_base;
  logic [1:0]       l1_valid;

  logic             l1_fetch_use_l1;
  logic             l1_filling;
  logic [1:0][15:0] fill_lane_buf;
`ifdef SYNTHESIS
  for (genvar fbi = 0; fbi < 2; fbi++)
    for (genvar fmi = 0; fmi < 16; fmi++) begin : g_fill_lane_buf
      (* keep, dont_touch *) BUF_X16 u_fill_lane_buf (
          .A(l1_filling), .Z(fill_lane_buf[fbi][fmi]));
    end
`else
  always_comb
    for (int fbi = 0; fbi < 2; fbi++)
      for (int fmi = 0; fmi < 16; fmi++)
        fill_lane_buf[fbi][fmi] = l1_filling;
`endif
  logic [9:0]       l1_fill_row, l1_fill_nrows;
  logic             l1_fill_bank;
  logic [10:0]      l1_fill_src;
  logic             l1_filling_d;
  logic             fill_start_pulse;
  assign fill_start_pulse = l1_filling && !l1_filling_d;
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) l1_filling_d <= 1'b0;
    else        l1_filling_d <= l1_filling;
  logic [15:0]      l1_pend_cycles;
  logic [10:0]      l1_pend_base;
  logic             l1_pend_bank, l1_pend_page;
  logic [15:0]      l1_ctrl_q, l1_src_q, l1_next_q;
  assign l1_fill_done = l1_filling && (l1_fill_row == l1_fill_nrows + 10'd1);

  // ---------------- sequencer ----------------
  logic [15:0] num_cycles;
  logic [15:0] cycle_cnt;
  // 硬件循环（T53）：[loop_start_q, loop_end_q] 这段微码重复 loop_count_q 次。
  // loop_count_q 复位为 0 时行为与原实现完全一致。
  logic [IMEM_AW-1:0] loop_start_q, loop_end_q;
  logic [15:0]        loop_count_q, loop_left_q;
  // 当前迭代号（0 起）：循环体内 imm[14] 索引寻址的平移量，busy 期间有效
  logic [15:0]        loop_idx;

  assign cycle_o = cycle_cnt;
  assign loop_idx = loop_count_q - loop_left_q;

  // ---------------- performance counters ----------------
  // 软件写 REG_PERF_CTRL[0] 清一次；读 REG_PERF_BASE + 4*idx。
  logic perf_clear;
  assign perf_clear = wr_en && (wr_addr == REG_PERF_CTRL) && wr32[0];

  logic        busy_q, dma_busy_q;
  logic [31:0] perf_cycles;
  logic [31:0] perf_array_busy;
  logic [31:0] perf_array_runs;
  logic [31:0] perf_dma_busy;
  logic [31:0] perf_dma_beats;
  logic [31:0] perf_dma_ar_wait;
  logic [31:0] perf_dma_aw_wait;
  logic [31:0] perf_dma_b_wait;
  logic [31:0] perf_dma_data_wait;
  logic [31:0] perf_dma_starts;
  // 互斥状态账本：每拍只归一类（阵列 → DMA → CPU），三者之和 = perf_cycles
  logic [31:0] perf_state_dma;        // 阵列空闲、DMA busy
  logic [31:0] perf_state_dma_wait;   // 上者中 DMA 正在等 AR/AW/B/数据
  logic [31:0] perf_state_cpu;        // 阵列与 DMA 都空闲（CVA6 执行）
  logic [CGRA_NPES-1:0][31:0] perf_pe_active;
  logic [CGRA_NPES-1:0][31:0] perf_pe_mac;
  // array 侧计数器
  logic [31:0] perf_inst_issued, perf_inst_nop, perf_inst_mac, perf_inst_mul;
  logic [31:0] perf_inst_ld, perf_inst_st, perf_inst_alu;
  logic [31:0] perf_spad_read, perf_spad_write;
  logic [31:0] perf_spad_bank_conflict, perf_spad_word_conflict;

  // Synchronous SRAM read with a one-cycle lookahead: the row fetched during
  // cycle n-1 is the word executed in cycle n.  While idle the address stays
  // at the base row, so the edge that raises `busy` also pre-loads that row --
  // a run still takes exactly num_cycles cycles (no extra fetch cycle).
  //
  // IMEM base row (2026-11-23): a multi-segment kernel can keep all its
  // microcode resident in the 512-row IMEM and run each segment from its own
  // start row, instead of reloading the whole image per segment.  The base row
  // travels in NUM_CYCLES[30:17] with the start pulse.
  logic [IMEM_AW-1:0] imem_base_q;      // registered base row
  logic [IMEM_AW-1:0] imem_base_eff;    // base row seen by this cycle's fetch
  // 取指地址寄存化流水（阶段1.1）：fetch_row_q ≡ 原 imem_raddr，宏 addr_in 全部由 flop 驱动
  logic [10:0] fetch_row_q, fetch_row_next;   // L2 行（≡原 imem_raddr）
  logic [8:0]  fetch_off_q,  fetch_off_next;  // L1 偏移（≡ row - win_base）
  logic [10:0] l2_fill_addr_q;                // fill 期 L2 读地址寄存器
  logic [10:0] win_now;                       // = l1_filling ? l1_fill_src : imem_base_q

  // The start store must take effect on *this* edge's prefetch, otherwise the
  // first row of the segment would never be loaded (idle prefetches base_q,
  // which is still the previous run's value until the next clock).
  always_comb begin
    if (wr_en && (wr_addr == REG_NUM_CYCLES) && wr32[31])
      imem_base_eff = wr32[30:17];

    else
      imem_base_eff = imem_base_q;
  end

  // 硬件循环：本拍取到 LOOP_END 且还有剩余次数时，下一拍预取回 LOOP_START。
  logic loop_taken;
  assign loop_taken = busy && (loop_left_q != 16'd0) &&
                      (cycle_cnt[IMEM_AW-1:0] == loop_end_q);
  // 取指地址已寄存化：地址生成见 sequencer 前的 fetch_row_next 组合逻辑，
  // 每拍寄存进 fetch_row_q / fetch_off_q（等价于原组合 imem_raddr）。


  // ---------------- copy engine state ----------------
  // Descriptor registers (host written) are latched into the *_run copies when
  // a single-shot transfer starts, so software may program the next transfer
  // while the current one is in flight.
  logic [31:0] dma_src;
  logic [15:0] dma_dst;
  logic [15:0] dma_stride;
  logic [15:0] dma_row;
  logic [15:0] dma_len;
  logic [31:0] dma_run_src;
  logic [15:0] dma_run_len;
  logic [15:0] dma_run_stride;
  logic [15:0] dma_run_row;
  logic [15:0] dma_cur;      // current scratchpad index (2D walk)
  logic [15:0] dma_row_cnt;
  logic [15:0] dma_idx;      // word index inside the transfer
  logic        dma_busy, dma_done, dma_dir, dma_irq_evt;
  logic [1:0]  dma_tgt;      // 0 = scratchpad, 1 = IMEM, 2 = 循环旋转表
  logic        buf_page, dma_page;

  // 每 bank 的循环旋转表（由 ring 描述符或主机逐字装载）
  // {[12:8]=写旋转, [6]=keep, [5]=invalid, [4:0]=读旋转}
  logic [31:0][12:0] rot_tbl;
  logic [5:0]       rot_zc;

  // descriptor ring: descriptors live in SoC RAM (32 bytes each)
  logic [31:0] ring_base;
  logic [15:0] ring_size, ring_head, ring_tail, ring_done;
  logic        ring_en, ring_mode, desc_irq, rd_desc, wr_status;
  logic [31:0] desc_addr;
  // 复合描述符：desc_buf[3] = {en<<31, page<<16, cycles}，传输完成后可选跑一次阵列
  logic        arr_en_q, arr_req;
  logic        arr_imem_q;      // 描述符选择的 IMEM bank
  logic [1:0]  arr_phase;      // 0=发启动 1=等 busy 2=等 done
  logic        arr_page_q;
  logic [15:0] arr_cycles_q;
  // RING_TAIL may be programmed as "one past the last entry" == ring_size; that
  // is the same slot as 0, so comparisons must be made modulo the ring depth.
  // Without this, a head that wraps back to 0 never matches a tail of ring_size
  // and the engine re-executes the first descriptors of the batch.
  logic [15:0] ring_tail_n;
  assign ring_tail_n = (ring_size != 16'd0 && ring_tail >= ring_size) ? 16'd0 : ring_tail;

  // 取指 bank：阵列运行时用启动时锁存的 bank；空闲时预取"下一次运行"的 bank。
  // 下一次运行可能来自描述符（arr_imem），也可能来自寄存器启动（REG_IMEM_RUN_BANK），
  // 优先级与下面启动分支一致，保证 busy 拉高的那一拍预取的已经是正确 bank 的
  // 第 0 行（否则会先执行旧 bank 的微码再切过去）。
  logic imem_sel_bank;
  logic imem_sel_bank_lane [0:1][0:15];
  (* keep *) logic [10:0] l2_addr_lane_q [0:1][0:15];
  always_comb begin
    imem_sel_bank = imem_run_bank;
    if (!busy) begin
      if (wr_en && ((wr_addr == REG_CTRL) || (wr_addr == REG_NUM_CYCLES)))
        imem_sel_bank = imem_start_bank_q;
      else if (arr_req)
        imem_sel_bank = arr_imem_q;
    end
  end

  // 取指源选择（offset 由 fetch_off_q 寄存，见 sequencer 前的 fetch 地址生成）
  logic [CGRA_NPES-1:0] l1_fetch_use_l1_lane;
  (* keep *) logic [CGRA_NPES-1:0] l1_fetch_use_l1_q;
  assign l1_fetch_use_l1 = (num_cycles <= 16'(CGRA_L1_ROWS)) &&
                           l1_valid[imem_sel_bank] && !l1_filling;
  always_comb
    for (int p = 0; p < NPES; p++)
      l1_fetch_use_l1_lane[p] = (num_cycles <= 16'(CGRA_L1_ROWS)) &&
                                l1_valid[imem_sel_bank_lane[0][p]] && !l1_filling;
`ifdef SYNTHESIS
  for (genvar gp = 0; gp < NPES; gp++) begin : g_fetch_dff
    (* keep, dont_touch *) DFFR_X1 u_fetch_dff (
        .CK(clk), .D(l1_fetch_use_l1_lane[gp]),
        .Q(l1_fetch_use_l1_q[gp]), .RN(rst_n));
  end
`else
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) l1_fetch_use_l1_q <= '0;
    else        l1_fetch_use_l1_q <= l1_fetch_use_l1_lane;
`endif
`ifdef IMEM_MACRO
  // 宏输出已经寄存（地址在上一时钟沿采样）；每条 lane 承载一个 PE 的 64-bit 槽
  always_comb
    for (int p = 0; p < NPES; p++)
      inst_flat[p] = l1_fetch_use_l1_q[p]
         ? (imem_sel_bank_lane[0][p] ? l1_mrdata[1][p][CGRA_INST_W-1:0]
                                     : l1_mrdata[0][p][CGRA_INST_W-1:0])
         : (imem_sel_bank_lane[0][p] ? imem_mrdata[1][p][CGRA_INST_W-1:0]
                                     : imem_mrdata[0][p][CGRA_INST_W-1:0]);
`else
  always_ff @(posedge clk)
    for (int p = 0; p < NPES; p++)
      inst_flat[p] <= l1_fetch_use_l1_q[p]
                    ? l1[imem_sel_bank_lane[0][p]][fetch_off_q][p][CGRA_INST_W-1:0]
                    : imem[imem_sel_bank_lane[0][p]][fetch_row_q][p][CGRA_INST_W-1:0];
`endif

  // 逻辑 spad 地址的 bit10 是页选择。微码 imm 是「页相对」地址（生成器只会
  // 产出 0..1023），物理页由运行时 buf_page 决定：双缓冲时同一镜像交替读写
  // page0/page1。
  logic [CGRA_NPES-1:0][CGRA_INST_W-1:0] inst_flat_pg;
  always_comb
    for (int p = 0; p < NPES; p++)
      // spad 逻辑地址 bit10 = 页选择。这里有**两种**微码约定，必须同时成立：
      //
      //   ① 页相对（旧约定，双缓冲用）：生成器只产出 0..1023（imm[10]=0），
      //      物理页由运行时 buf_page 决定 —— 双缓冲时同一镜像交替读写 page0/1。
      //   ② 绝对 11 位（compact42 LDPC 用）：工作集 >1024 字，生成器直接发射
      //      page 位到 imm[10]（实测 L9 的 `prog[218]`：imm=1066 = page1/off42）。
      //
      // 旧实现无条件用 buf_page **覆盖** bit10，于是 ② 的 page1 操作数全被别名回
      // page0：imm 1066 变成地址 42，和 page0 的数据撞同一物理 bank —— 表现为
      // spad 读写口冲突 + 结果全错（DEG≤4 的层工作集 <1024，碰不到这条，所以
      // 一直"看起来正常"；16 个跨 1024 的层全挂）。
      //
      // 改成按位 OR：imm[10]=1 时保留绝对页（②），imm[10]=0 时仍注入 buf_page（①）。
      // 两种约定各自成立，小层/双缓冲逐位不变。
      inst_flat_pg[p] = {inst_flat[p][CGRA_INST_W-1:11],
                         inst_flat[p][10] | buf_page,
                         inst_flat[p][9:0]};

  // descriptor buffer: 4 beats = 32 bytes (the only buffering in the engine -
  // data beats are streamed straight into / out of the scratchpad)
  localparam int DESC_BEATS = 8;
  logic [63:0] desc_buf [0:DESC_BEATS-1];
  // 常用描述符字段（组合；字段定义只来自 cgra_desc_pkg，RTL 里不再出现裸切片）
  logic [31:0] d0_src, d0_out_dst;
  logic [15:0] d1_in_len, d1_len_clamped, d4_out_len, d4_out_spad;
  logic        d0_dir, d0_tgt_rot, d4_out_en;
  assign d0_src         = d64_src(desc_buf[0]);
  assign d0_dir         = d64_dir(desc_buf[0]);
  assign d0_tgt_rot     = d64_tgt_rot(desc_buf[0]);
  assign d1_in_len      = d64_in_len(desc_buf[1]);
  assign d1_len_clamped = (d1_in_len > 16'd1024) ? 16'd1024 : d1_in_len;
  assign d4_out_en      = d64_out_en(desc_buf[4]);
  assign d4_out_len     = d64_out_len(desc_buf[4]);
  assign d4_out_spad    = d64_out_spad(desc_buf[4]);
  assign d0_out_dst     = d64_out_dst(desc_buf[5]);
  logic [2:0]  dma_beat;      // descriptor beat during the fetch
  logic        desc64;        // REG_DESC_MODE[0]：64 字节复合描述符
  logic        out_en_q, arr_run_q, out_run_q, arr_en_desc_q;
  logic [15:0] out_len_q, out_spad_q, out_step_q, in_step_q, rep_left, in_len_q;
  logic        in_dir_q;
  logic [31:0] out_dst_q, in_src_q;
  logic [7:0]  dma_nb;        // beats in the current data burst
  logic [7:0]  dma_bcnt;      // beat counter inside a data burst

  // 2D walk: two scratchpad indices per beat (low / high word of the beat)
  logic [15:0] dma_nxt_cur, dma_nxt_cnt, dma_nxt2_cur, dma_nxt2_cnt;
  always_comb begin
    {dma_nxt_cur,  dma_nxt_cnt}  = dma_next(dma_cur, dma_row_cnt, dma_run_row, dma_run_stride);
    {dma_nxt2_cur, dma_nxt2_cnt} = dma_next(dma_nxt_cur, dma_nxt_cnt, dma_run_row, dma_run_stride);
  end

  // burst sizing for the words that are left (clamped to the 4 KiB page so the
  // INCR burst never crosses an AXI 4 KiB boundary, and to DMA_BEATS)
  // 规划只在 cgra_pkg::dma_plan_burst 里实现一次（长度 / 奇偶 / 4 KiB 裁剪）。
  logic [15:0] dma_bw, dma_nidx;
  // registered burst plan: the burst length used to be derived combinationally
  // from (run_len - idx) and (src + idx*4), which was the critical path in
  // synthesis (idx -> subtract -> <=32 -> mux -> 4 KiB edge -> mux -> nb).
  // The two operands are now updated only when idx changes (burst start or
  // burst end), so the same arithmetic sits on a register-to-register path and
  // the burst path itself is just a compare + mux.
  logic [15:0] dma_wleft_q;
  logic [11:0] dma_baddr_lo_q;
  // "this burst is the last one of the transfer" was the next critical path
  // (idx + bw >= run_len feeding the FSM).  It is now evaluated during the
  // address phase (D_AR/D_AW, at least one cycle before the first data beat).
  logic        dma_last_q;
  logic [31:0] dma_baddr;
  // IMEM 槽是 64-bit：一个 AXI beat 就是一个槽（元素 8B）；spad 字是 4B，一拍两个
  logic [2:0]  dma_esz_shift;     // 2 = 4B, 3 = 8B
  logic [1:0]  dma_per_beat;      // 每 beat 的元素数
  logic [15:0] dma_step;          // 一个突发的字节步长（低 12 位用于 4 KiB 回卷）
  assign dma_esz_shift = (dma_tgt == 2'd1) ? 3'd3 : 3'd2;
  assign dma_per_beat  = (dma_tgt == 2'd1) ? 2'd1 : 2'd2;
  assign dma_step      = {6'b0, dma_bw} << dma_esz_shift;
  logic        dma_odd, dma_last_odd;
  // 突发规划的单一出口
  dma_burst_t  dma_bp;

  // ---------------- prefetch engine（阵列运行时预取下一块） ----------------
  // 一条描述符可以声明「跑阵列的同时，把下一个块的搬入流到另一个 spad page」。
  // 下一条复合描述符把 pf_in 置 1，跳过自己的搬入直接跑阵列。两级流水因此
  // 只多占一个 page，不需要双缓冲的整块 RAM 拷贝。
  //
  // 描述符里的 pf_* 只是「下一条要预取什么」的锁存值；引擎真正用的是一组
  // 工作寄存器（PF_IDLE 时整组拷贝）。这样下一条描述符的 D_DESC_SET 即使
  // 在预取还在飞的时候到达，也不会改到在飞的源地址 / page / 走位。
  typedef enum logic [1:0] {
    PF_IDLE = 2'd0,
    PF_AR   = 2'd1,   // 发预取突发的 AR
    PF_R    = 2'd2    // 收 R 拍，直接写 spad 的目标 page
  } pf_state_e;
  pf_state_e   pf_state;
  logic        pf_en_q, pf_busy, pf_req;
  logic [31:0] pf_src_q;
  logic [15:0] pf_len_q, pf_spad_q, pf_stride_q, pf_row_q;
  logic        pf_page_q;
  // 工作寄存器（在飞期间的唯一事实来源）
  logic [31:0] pf_wsrc;
  logic [15:0] pf_wleft, pf_baddr_lo, pf_idx;
  logic [15:0] pf_wstride, pf_wrow;
  logic        pf_wpage;
  logic [15:0] pf_cur, pf_row_cnt;
  logic [7:0]  pf_bcnt;
  dma_burst_t  pf_bp;
  logic [7:0]  pf_nb;
  logic [15:0] pf_bw;
  logic        pf_odd, pf_last_odd;
  logic [31:0] pf_baddr;
  logic [15:0] pf_nxt_cur, pf_nxt_cnt, pf_nxt2_cur, pf_nxt2_cnt;
  // 预取拍的 spad 写（读通道握手的那一拍写两个 32-bit 字）
  logic        pf_we;
  assign pf_bp       = dma_plan_burst(pf_wleft, pf_baddr_lo, DMA_BEATS, 2);
  assign pf_nb       = pf_bp.nb;
  assign pf_bw       = pf_bp.bw;
  assign pf_odd      = pf_bp.odd;
  assign pf_last_odd = pf_odd && (pf_bcnt == pf_nb - 8'd1);
  assign pf_baddr    = pf_wsrc + ({16'b0, pf_idx} << 2);
  assign pf_we       = (pf_state == PF_R) && m_axi_rvalid && m_axi_rready;
  always_comb begin
    {pf_nxt_cur,  pf_nxt_cnt}  = dma_next(pf_cur, pf_row_cnt, pf_wrow, pf_wstride);
    {pf_nxt2_cur, pf_nxt2_cnt} = dma_next(pf_nxt_cur, pf_nxt_cnt, pf_wrow, pf_wstride);
  end
  // copy-engine FSM state (declared before dstate_q: strict SV frontends
  // reject the forward reference that Verilator tolerated)
  typedef enum logic [3:0] {
    D_IDLE     = 4'd0,
    D_AR       = 4'd1,   // issue the read address (AR) for a burst
    D_RDESC    = 4'd2,   // collect the 4-beat descriptor
    D_DESC_SET = 4'd3,   // ring: latch the fetched descriptor
    D_SIN      = 4'd4,   // streaming in: each R beat goes straight into the spad
    D_AW       = 4'd5,   // issue the write address (AW)
    D_SOUT     = 4'd6,   // streaming out: each W beat comes straight from the spad
    D_BRESP    = 4'd7,   // wait for the write response
    D_ARR      = 4'd8,   // 复合描述符：传输完成后跑一次阵列
    D_RETIRE   = 4'd9,   // 描述符退休（ring_done / ring_head 记账）
    D_NEXT     = 4'd10,  // 复合描述符：决定下一步跑阵列、搬出还是收尾
    D_OUT      = 4'd11   // 复合描述符：启动搬出
  } dstate_e;
  dstate_e dstate;
  logic [3:0]  dstate_q;
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) dstate_q <= D_IDLE; else dstate_q <= dstate;
  assign dma_baddr     = dma_run_src + ({16'b0, dma_idx} << dma_esz_shift);
  // nb / odd / bw 全部来自同一个规划函数（读、写通道共用）
  assign dma_bp        = dma_plan_burst(dma_wleft_q, dma_baddr_lo_q, DMA_BEATS, dma_per_beat);
  assign dma_nb        = dma_bp.nb;
  assign dma_odd       = dma_bp.odd;
  assign dma_bw        = dma_bp.bw;
  assign dma_nidx      = dma_idx + dma_bw;
  assign dma_last_odd  = dma_odd && (dma_bcnt == dma_nb - 8'd1);

  // ---------------- interrupt status / enable ----------------
  // sticky status bits, cleared by writing 1 to REG_IRQ_STATUS; the line is
  // level sensitive so the PLIC sees it until software acknowledges
  logic [1:0]  irq_status, irq_enable;
  logic        done_q, dma_done_q;
  logic [1:0]  irq_evts;

  assign irq_o  = |(irq_status & irq_enable);
  assign irq_evts = {dma_irq_evt, done & ~done_q};

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      irq_status  <= 2'b0;
      irq_enable  <= 2'b0;
      done_q      <= 1'b0;
      dma_done_q  <= 1'b0;
    end else begin
      done_q     <= done;
      dma_done_q <= dma_done;
      if (wr_en && (wr_addr == REG_IRQ_ENABLE)) irq_enable <= wr32[1:0];
      // W1C clear must not swallow an event raised in the same cycle
      irq_status <= ((wr_en && (wr_addr == REG_IRQ_STATUS)) ? (irq_status & ~wr32[1:0])
                                                            : irq_status) | irq_evts;
    end
  end

  // scratchpad side of the copy engine: a beat carries two words, so one write
  // port per word (the transposed bank map puts them in different banks) and
  // two read ports
  logic        spad_dma_we0, spad_dma_we1;
  logic [9:0]  spad_dma_addr0, spad_dma_addr1;
  logic [31:0] spad_dma_wdata0, spad_dma_wdata1;
  logic [9:0]  spad_rd_addr0, spad_rd_addr1;
  logic [31:0] spad_rd_data0, spad_rd_data1;
  logic        spad_dma_re;

  // the beat is consumed only on the handshake (valid && ready), never on valid alone
  // dma_tgt = IMEM: the same beat stream feeds the instruction memory instead of
  // the scratchpad (bulk program load; see docs/architecture/cgra.md).
  // 预取引擎共用这条 spad 写口：主 DMA 与预取不会同时占用（预取只在 D_ARR 里跑，
  // 且 D_NEXT 在 pf_busy 清零前不往下走），所以两个写使能互斥。
  assign spad_dma_we0    = ((dstate == D_SIN) && m_axi_rvalid && m_axi_rready &&
                            (dma_tgt == 2'd0)) || pf_we;
  assign spad_dma_addr0  = pf_we ? pf_cur[9:0] : dma_cur[9:0];
  assign spad_dma_wdata0 = m_axi_rdata[31:0];
  assign spad_dma_we1    = (((dstate == D_SIN) && m_axi_rvalid && m_axi_rready &&
                             (dma_tgt == 2'd0) && !dma_last_odd) ||
                            (pf_we && !pf_last_odd));
  assign spad_dma_addr1  = pf_we ? pf_nxt_cur[9:0] : dma_nxt_cur[9:0];
  assign spad_dma_wdata1 = m_axi_rdata[63:32];
  assign spad_rd_addr0   = dma_cur[9:0];
  assign spad_rd_addr1   = dma_nxt_cur[9:0];
  assign spad_dma_re     = (dstate == D_SOUT);

  // IMEM side of the copy engine: one 8-byte beat carries two instruction words
  logic        dma_imem_we;
  logic [15:0] dma_imem_idx;
  assign dma_imem_we   = (dstate == D_SIN) && m_axi_rvalid && m_axi_rready && (dma_tgt == 2'd1);
  assign dma_imem_idx  = dma_cur;       // slot index 0..8191 (row = idx>>4, lane = idx[3:0])

  // 旋转表 side：一个 64-bit beat 装两个 7-bit 条目（低字在前）
  logic        dma_tbl_we;
  assign dma_tbl_we = (dstate == D_SIN) && m_axi_rvalid && m_axi_rready && (dma_tgt == 2'd2);

  // ---------------- 输出写窗口（DMA 的“地址空间保护”） ----------------
  // 描述符只允许写自己声明的窗口 [win_lo, win_hi)。任何越过窗口的写拍被丢弃
  // （wstrb=0）并置 sticky 错误位——即使描述符/突发规划算错，也写不坏相邻缓冲区。
  logic [31:0] win_lo, win_hi;
  logic        win_err, win_bad;
  logic [31:0] beat_addr;
  assign beat_addr = dma_baddr + {23'b0, dma_bcnt} * 32'd8;
  // 奇数字数的末拍只写低 4 字节（wstrb=0x0F），窗口判定要按 4 字节算，
  // 否则会把合法的“奇尾”判成越界、丢掉最后一个字。
  assign win_bad   = (dstate == D_SOUT) && !wr_status &&
                     ((beat_addr < win_lo) ||
                      ((beat_addr + (dma_last_odd ? 32'd4 : 32'd8)) > win_hi));

  // 突发字节数（给下面的断言用）
  logic [31:0] aw_bytes, ar_bytes;
  assign aw_bytes = 32'd8 * ({24'b0, m_axi_awlen} + 32'd1);
  assign ar_bytes = 32'd8 * ({24'b0, m_axi_arlen} + 32'd1);

  // ---------------- AXI4 master ----------------
  always_comb begin
    // read channel: one INCR burst per descriptor chunk (data beats are streamed)
    // AXI rule: once asserted, a valid (and its payload) is held until the
    // partner's ready is seen - here every strobe is a function of the state
    // register only, and the state advances exclusively on valid && ready, so
    // the hold requirement is structural.  Ready may come and go freely; the
    // payload never changes while a valid is waiting.
    m_axi_arvalid = ((dstate == D_AR) && (pf_state == PF_IDLE)) || (pf_state == PF_AR);
    m_axi_arid    = 4'd0;
    // 预取的 AR 优先：它只在阵列运行时在飞，越早拿到越能藏住延迟。
    m_axi_araddr  = (pf_state == PF_AR) ? pf_baddr
                  : rd_desc ? (ring_base + (desc64 ? {ring_head, 6'b0}
                                                        : {ring_head, 5'b0}))
                                    : dma_baddr;
    m_axi_arlen   = (pf_state == PF_AR) ? (pf_nb - 8'd1)
                  : rd_desc ? (desc64 ? 8'd7 : 8'd3) : (dma_nb - 8'd1);
    m_axi_arsize  = 3'b011;      // 8 bytes per beat
    m_axi_arburst = 2'b01;       // INCR
    m_axi_rready  = (dstate == D_RDESC) || (dstate == D_SIN) || (pf_state == PF_R);

    // write channel
    m_axi_awvalid = (dstate == D_AW);
    m_axi_awid    = 4'd0;
    m_axi_awaddr  = wr_status ? (desc_addr + 32'd16) : dma_baddr;
    m_axi_awlen   = wr_status ? 8'd0 : (dma_nb - 8'd1);
    m_axi_awsize  = 3'b011;
    m_axi_awburst = 2'b01;

    m_axi_wvalid  = (dstate == D_SOUT);
    m_axi_wdata   = wr_status ? {32'b0, DESC_STATUS_MAGIC[31:16], dma_run_len}
                              : {spad_rd_data1, spad_rd_data0};
    // 越窗的整拍丢弃（wstrb 全 0 = 不写任何字节）
    m_axi_wstrb   = win_bad ? 8'h00
                            : ((wr_status || dma_last_odd) ? 8'h0F : 8'hFF);
    m_axi_wlast   = wr_status ? 1'b1 : (dma_bcnt == dma_nb - 8'd1);
    m_axi_bready  = (dstate == D_BRESP);
  end

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      dstate      <= D_IDLE;
      dma_busy    <= 1'b0;
      dma_done    <= 1'b0;
      dma_irq_evt <= 1'b0;
      dma_tgt     <= 2'd0;
      dma_idx     <= 16'd0;
      dma_src     <= 32'b0;
      dma_dst     <= 16'b0;
      dma_cur     <= 16'b0;
      dma_row_cnt <= 16'b0;
      dma_stride  <= 16'd1;
      dma_row     <= 16'd0;
      dma_len     <= 16'd0;
      dma_run_src    <= 32'b0;
      dma_run_len    <= 16'd0;
      dma_wleft_q    <= 16'd0;
      dma_baddr_lo_q <= 12'd0;
      dma_last_q     <= 1'b0;
      dma_run_stride <= 16'd1;
      dma_run_row    <= 16'd0;
      dma_dir     <= 1'b0;
      dma_beat    <= 2'd0;
      dma_bcnt    <= 8'd0;
      dma_page    <= 1'b0;
      dma_tgt     <= 2'd0;
      rot_zc      <= 6'd32;
      win_lo      <= 32'b0;
      win_hi      <= 32'hFFFF_FFFF;
      win_err     <= 1'b0;
      ring_base   <= 32'b0;
      ring_size   <= 16'd0;
      ring_head   <= 16'd0;
      ring_tail   <= 16'd0;
      ring_done   <= 16'd0;
      ring_en     <= 1'b0;
      ring_mode   <= 1'b0;
      desc_irq    <= 1'b0;
      desc_addr   <= 32'b0;
      rd_desc     <= 1'b0;
      wr_status   <= 1'b0;
      for (int i = 0; i < DESC_BEATS; i++) desc_buf[i] <= 64'b0;
      /* 这几个状态由本块（描述符 FSM）推进，但复位值原先写在阵列序列器块里：
       * 同一个变量被两个 always_ff 驱动，Verilator 能过，slang（综合入口）
       * 直接报错。复位统一收到这里，序列器只复位它自己的计数器。 */
      arr_en_q      <= 1'b0;
      arr_en_desc_q <= 1'b0;
      arr_req       <= 1'b0;
      arr_phase     <= 2'd0;
      arr_imem_q    <= 1'b0;
      desc64        <= 1'b0;
      out_en_q      <= 1'b0;
      arr_run_q     <= 1'b0;
      out_run_q     <= 1'b0;
      rep_left      <= 16'd1;
      // prefetch descriptor latches（工作寄存器在预取引擎自己的 always_ff 里复位）
      pf_req      <= 1'b0;
      pf_en_q     <= 1'b0;
      pf_src_q    <= 32'b0;
      pf_len_q    <= 16'd0;
      pf_spad_q   <= 16'd0;
      pf_page_q   <= 1'b0;
      pf_stride_q <= 16'd1;
      pf_row_q    <= 16'd0;
    end else begin
      dma_irq_evt <= 1'b0;
      if (win_bad) win_err <= 1'b1;

      if (DBG && m_axi_arvalid && m_axi_arready)
        $display("[cg-dma] AR addr=%h len=%0d rd_desc=%b", m_axi_araddr, m_axi_arlen, rd_desc);
      if (DBG && (dstate != dstate_q))
        $display("[cg-fsm] %0d->%0d wr_st=%b bcnt=%0d nb=%0d idx=%0d",
                 dstate_q, dstate, wr_status, dma_bcnt, dma_nb, dma_idx);
      if (DBG && m_axi_awvalid && m_axi_awready)
        $display("[cg-dma] AW addr=%h len=%0d status=%b", m_axi_awaddr, m_axi_awlen, wr_status);

      unique case (dstate)
        D_IDLE: begin
          // ring mode: fetch the next descriptor as soon as there is work
          if (ring_en && !dma_busy && !pf_busy &&
              (ring_size != 16'd0) && (ring_head != ring_tail_n)) begin
            dma_busy  <= 1'b1;
            dma_done  <= 1'b0;
            dma_beat  <= 3'd0;
            dma_bcnt  <= 8'd0;
            ring_mode <= 1'b1;
            rd_desc   <= 1'b1;
            dstate    <= D_AR;
          end
        end
        D_AR: begin
          dma_last_q <= !rd_desc && (dma_wleft_q <= dma_bw);
          if (m_axi_arvalid && m_axi_arready) begin
            dma_beat <= 3'd0;
            dma_bcnt <= 8'd0;
            dstate   <= rd_desc ? D_RDESC : D_SIN;
          end
        end
        D_RDESC: begin
          if (m_axi_rvalid && m_axi_rready) begin
            desc_buf[dma_beat] <= m_axi_rdata;
            if (m_axi_rlast) dstate <= D_DESC_SET;
            else             dma_beat <= dma_beat + 3'd1;
          end
        end
        D_DESC_SET: begin
          dma_run_src    <= d0_src;
          dma_run_len    <= d1_len_clamped;
          dma_wleft_q    <= d1_len_clamped;
          dma_baddr_lo_q <= d0_src[11:0];
          dma_run_stride <= d64_stride(desc_buf[1]);
          dma_run_row    <= d64_row(desc_buf[1]);
          dma_cur        <= d64_spad(desc_buf[0]);
          dma_page       <= d64_page(desc_buf[0]);
          dma_dir        <= d0_dir;
          desc_irq       <= d64_irq(desc_buf[0]);
          /* 描述符发起的传输默认写 scratchpad；tgt_rot 置位时改为装旋转表。
           * dma_tgt 只由寄存器 START 的 CTRL[3] 置位，若不清，前面跑过
           * gpcp_cgra_imem_load（IMEM 目标）的程序会把之后所有 DMA 静默改道
           * 去写 IMEM，阵列只看到旧 spad 数据。 */
          dma_tgt        <= d0_tgt_rot ? 2'd2 : 2'd0;
          /* 方向 = spad→RAM 的描述符：窗口就是 [src, src+len*4)，写拍只允许落在里面。
           * 复合描述符的搬出段会在 D_OUT 里重新装载。 */
          if (d0_dir) begin
            win_lo <= d0_src;
            win_hi <= d0_src + ({16'b0, d1_len_clamped} << 2);
          end
          desc_addr      <= ring_base + (desc64 ? {ring_head, 6'b0}
                                                 : {ring_head, 5'b0});
          in_len_q       <= d1_in_len;
          in_src_q       <= d0_src;
          in_dir_q       <= d0_dir;
          out_en_q       <= desc64 ? d4_out_en   : 1'b0;
          out_len_q      <= desc64 ? d4_out_len  : 16'd0;
          out_spad_q     <= desc64 ? d4_out_spad : 16'd0;
          out_dst_q      <= desc64 ? d0_out_dst : 32'd0;
          rep_left       <= (desc64 && (d64_rep(desc_buf[6]) != 16'd0))
                          ? d64_rep(desc_buf[6]) : 16'd1;
          in_step_q      <= desc64 ? d64_in_step(desc_buf[6])  : 16'd0;
          out_step_q     <= desc64 ? d64_out_step(desc_buf[6]) : 16'd0;
          arr_run_q      <= 1'b0;
          out_run_q      <= 1'b0;
          arr_en_q       <= d64_arr_en(desc_buf[3]);
          arr_en_desc_q  <= d64_arr_en(desc_buf[3]);
          arr_page_q     <= d64_arr_page(desc_buf[3]);
          arr_imem_q     <= d64_arr_imem(desc_buf[3]);
          arr_cycles_q   <= (d64_cycles(desc_buf[3]) > 16'(MAXCYC))
                          ? 16'(MAXCYC) : d64_cycles(desc_buf[3]);
          // 预取声明（只在本条描述符里有效；老描述符/非 64B 模式一律清零）。
          // 注意：引擎退休时把状态字写回 desc_addr+16（word 4/5），所以
          // pf_src/pf_len/pf_spad 必须放在状态字之外（word 14/15）。
          pf_en_q        <= desc64 ? d64_pf_en(desc_buf[5])     : 1'b0;
          pf_src_q       <= desc64 ? d64_pf_src(desc_buf[7])    : 32'd0;
          pf_len_q       <= desc64 ? d64_pf_len(desc_buf[7])    : 16'd0;
          pf_spad_q      <= desc64 ? d64_pf_spad(desc_buf[7])   : 16'd0;
          pf_page_q      <= desc64 ? d64_pf_page(desc_buf[3])   : 1'b0;
          pf_stride_q    <= desc64 ? d64_pf_stride(desc_buf[3]) : 16'd1;
          pf_row_q       <= desc64 ? d64_pf_row(desc_buf[5])    : 16'd0;
          dma_idx        <= 16'd0;
          dma_row_cnt    <= 16'd0;
          dma_bcnt       <= 8'd0;
          rd_desc        <= 1'b0;
          /* pf_in：这一块的搬入已经由上一条描述符的预取完成，直接走
           * 阵列 → 搬出；不能先搬一遍，否则会覆盖同一个 page 上的预取结果。 */
          dstate         <= d0_dir ? D_AW
                          : ((desc64 && d64_pf_in(desc_buf[5])) ? D_NEXT : D_AR);
        end
        D_SIN: begin
          // streaming in: the beat that arrives is written to the scratchpad
          // in the same cycle (two words per beat)
          if (m_axi_rvalid && m_axi_rready) begin
            if (DBG) $display("[cg-walk] cur=%0d cnt=%0d row=%0d stride=%0d odd=%b we0=%b a0=%0d d0=%h a1=%0d d1=%h",
                              dma_cur, dma_row_cnt, dma_run_row, dma_run_stride, dma_last_odd,
                              spad_dma_we0, spad_dma_addr0, spad_dma_wdata0[15:0],
                              spad_dma_addr1, spad_dma_wdata1[15:0]);
            if (m_axi_rlast) begin
              dma_bcnt <= 8'd0;
              dma_idx  <= dma_nidx;
              dma_wleft_q    <= dma_wleft_q - dma_bw;
              dma_baddr_lo_q <= (dma_baddr_lo_q + dma_step[11:0]) & 12'hFFF;
              if (dma_last_q) begin
                if (ring_mode) begin
                  if (arr_en_q || out_en_q) dstate <= D_NEXT;
                  else begin wr_status <= 1'b1; dstate <= D_AW; end
                end else begin
                  dma_busy    <= 1'b0;
                  dma_done    <= 1'b1;
                  dstate      <= D_IDLE;
                  dma_irq_evt <= 1'b1;
                end
              end else begin
                dstate <= D_AR;
              end
            end else begin
              dma_bcnt <= dma_bcnt + 8'd1;
            end
            if ((dma_per_beat == 2'd1) || dma_last_odd)
              {dma_cur, dma_row_cnt} <= {dma_nxt_cur,  dma_nxt_cnt};
            else
              {dma_cur, dma_row_cnt} <= {dma_nxt2_cur, dma_nxt2_cnt};
          end
        end
        D_AW: begin
          dma_last_q <= dma_wleft_q <= dma_bw;
          if (m_axi_awvalid && m_axi_awready) begin
            dma_bcnt <= 8'd0;
            dstate   <= D_SOUT;
          end
        end
        D_SOUT: begin
          // streaming out: each accepted W beat is read from the scratchpad
          if (m_axi_wvalid && m_axi_wready) begin
            dma_bcnt <= dma_bcnt + 8'd1;
            if ((dma_per_beat == 2'd1) || dma_last_odd)
              {dma_cur, dma_row_cnt} <= {dma_nxt_cur,  dma_nxt_cnt};
            else
              {dma_cur, dma_row_cnt} <= {dma_nxt2_cur, dma_nxt2_cnt};
            if (m_axi_wlast) dstate <= D_BRESP;
          end
        end
        D_BRESP: begin
          if (m_axi_bvalid && m_axi_bready) begin
            if (wr_status) begin
              // completion status of a ring descriptor
              wr_status <= 1'b0;
              if (desc_irq) dma_irq_evt <= 1'b1;
              /* 复合描述符的「搬入 → 阵列 → 搬出」已经在 D_NEXT/D_ARR 里走完，
               * 这里状态字也写完了，直接退休。
               * 以前这里还会看 arr_en_q 再进一次 D_ARR：D_NEXT 进阵列时并不清
               * arr_en_q，于是同一条描述符会把阵列跑第二遍（PERF_ARRAY_BUSY
               * 恰好是软件预期的 2 倍，白烧一半阵列周期）。 */
              arr_en_q <= 1'b0;
              dstate   <= D_RETIRE;
            end else begin
              dma_idx <= dma_nidx;
              dma_wleft_q    <= dma_wleft_q - dma_bw;
              dma_baddr_lo_q <= (dma_baddr_lo_q + dma_step[11:0]) & 12'hFFF;
              if (dma_last_q) begin
                if (ring_mode) begin
                  if (arr_en_q || out_en_q) dstate <= D_NEXT;
                  else begin wr_status <= 1'b1; dstate <= D_AW; end
                end else begin
                  dma_busy    <= 1'b0;
                  dma_done    <= 1'b1;
                  dstate      <= D_IDLE;
                  dma_irq_evt <= 1'b1;
                end
              end else begin
                dstate <= D_AW;
              end
            end
          end
        end
        D_ARR: begin
          // 三段式：发启动 → 等 busy 起来（启动真的生效）→ 等 done。
          // 不能直接看 done：上一次运行的 done 还是 1，会立刻误判完成。
          case (arr_phase)
            2'd0: begin
              /* pf_in 描述符的阵列数据来自上一条描述符的预取：必须等预取
               * 真正把最后一拍写进 spad 才启动阵列，否则会读到半块数据。 */
              if (!pf_busy) begin
                arr_req   <= 1'b1;
                pf_req    <= pf_en_q;
                arr_phase <= 2'd1;
              end
            end
            2'd1: begin
              arr_req <= 1'b0;
              pf_req  <= 1'b0;
              if (busy) arr_phase <= 2'd2;
            end
            default: begin
              if (done && !busy) begin
                arr_phase <= 2'd0;
                arr_run_q <= 1'b1;
                dstate    <= D_NEXT;
              end
            end
          endcase
        end
        D_NEXT: begin
          // 复合描述符：搬入 → 阵列 → 搬出 → 写状态 → 退休/重复。
          // 预取还在飞时原地等：搬出要读当前 page，而预取正在写另一个 page，
          // 两个方向共用同一个 dma_page，不能重叠。
          if (!pf_busy) begin
            if (arr_en_q && !arr_run_q)        dstate <= D_ARR;
            else if (out_en_q && !out_run_q)   dstate <= D_OUT;
            else if (rep_left > 16'd1)         dstate <= D_RETIRE;  // 中间轮次不写状态
            else begin wr_status <= 1'b1; dstate <= D_AW; end
          end
        end
        D_OUT: begin
          // 启动搬出：spad 起点/长度来自 w4，RAM 目标来自 w5
          dma_run_src    <= out_dst_q;
          dma_cur        <= out_spad_q;
          dma_run_len    <= out_len_q;
          dma_wleft_q    <= out_len_q;
          dma_baddr_lo_q <= out_dst_q[11:0];
          win_lo         <= out_dst_q;
          win_hi         <= out_dst_q + ({16'b0, out_len_q} << 2);
          dma_dir        <= 1'b1;
          dma_idx        <= 16'd0;
          dma_row_cnt    <= 16'd0;
          dma_bcnt       <= 8'd0;
          out_run_q      <= 1'b1;
          dstate         <= D_AW;
        end
        D_RETIRE: begin
          // 预取在飞时不取指、不推进环（预取的源/page 锁存在 pf_* 里，
          // 下一条描述符的 D_DESC_SET 会覆盖它们）。
          if (!pf_busy) begin
          if (rep_left > 16'd1) begin
            rep_left       <= rep_left - 16'd1;
            /* D_OUT 会把 dma_run_src 改成搬出目标，所以搬入基址单独记在
             * in_src_q；这里从它推进，不能从 dma_run_src 推。 */
            in_src_q       <= in_src_q + {14'b0, in_step_q, 2'b00};
            dma_run_src    <= in_src_q + {14'b0, in_step_q, 2'b00};
            out_dst_q      <= out_dst_q + {14'b0, out_step_q, 2'b00};
            dma_cur        <= desc_buf[0][47:32];
            dma_row_cnt    <= 16'd0;
            dma_idx        <= 16'd0;
            dma_run_len    <= in_len_q;
            dma_wleft_q    <= in_len_q;
            dma_dir        <= in_dir_q;
            dma_baddr_lo_q <= (in_src_q + {14'b0, in_step_q, 2'b00}) & 12'hFFF;
            arr_run_q      <= 1'b0;
            out_run_q      <= 1'b0;
            /* D_BRESP 进阵列前会把 arr_en_q 清掉，repeat 必须重新武装，
             * 否则第 2..N 轮只搬数据、阵列根本不跑。 */
            arr_en_q       <= arr_en_desc_q;
            dstate         <= in_dir_q ? D_AW : D_AR;
          end else begin
          ring_done <= ring_done + 16'd1;
          ring_head <= (ring_head + 16'd1 >= ring_size) ? 16'd0 : ring_head + 16'd1;
          if (ring_en && (((ring_head + 16'd1 >= ring_size) ? 16'd0
                                                         : ring_head + 16'd1) != ring_tail_n)) begin
            dma_beat <= 3'd0;
            rd_desc  <= 1'b1;
            dstate   <= D_AR;
          end else begin
            dma_busy <= 1'b0;
            dstate   <= D_IDLE;
          end
          end
          end
        end
        default: dstate <= D_IDLE;
      endcase
    if (wr_en) begin
      // REG_ROT_BASE 的逐 bank 旋转表写在阵列序列器块里（rot_tbl 单一驱动）
      case (wr_addr)
        REG_ROT_ZC:     rot_zc     <= (wr32[5:0] > 6'd32) ? 6'd32 : wr32[5:0];
        REG_DESC_MODE:  desc64     <= wr32[0];
        REG_WIN_STATUS: win_err    <= wr32[0] ? 1'b0 : win_err;
        REG_DMA_SRC:    dma_src    <= wr32;
        REG_DMA_DST:    dma_dst    <= wr32[15:0];
        REG_DMA_LEN:    dma_len    <= (wr32[15:0] > 16'd1024) ? 16'd1024 : wr32[15:0];
        REG_DMA_STRIDE: dma_stride <= wr32[15:0];
        REG_DMA_ROW:    dma_row    <= wr32[15:0];
        REG_DMA_PAGE:   dma_page   <= wr32[0];
        REG_BUF_PAGE:   ;   // handled by the sequencer block (single driver)
        REG_RING_BASE:  ring_base  <= wr32;
        REG_RING_SIZE:  ring_size  <= wr32[15:0];
        REG_RING_HEAD:  ring_head  <= wr32[15:0];
        REG_RING_TAIL:  ring_tail  <= wr32[15:0];
        REG_RING_CTRL:  ring_en    <= wr32[0];
        REG_DMA_CTRL: begin
          if (wr32[2]) dma_done <= 1'b0;
          if (wr32[0] && !dma_busy && (dma_len != 16'd0)) begin
            dma_busy   <= 1'b1;
            dma_done   <= 1'b0;
            dma_idx    <= 16'd0;
            dma_cur    <= dma_dst;
            dma_row_cnt<= 16'd0;
            dma_beat   <= 2'd0;
            dma_bcnt   <= 8'd0;
            dma_dir    <= wr32[1];
            dma_tgt    <= wr32[3] ? 2'd1 : 2'd0;   // [3] = 1: 目标是 IMEM（批量装程序）
            ring_mode  <= 1'b0;
            rd_desc    <= 1'b0;
            wr_status  <= 1'b0;
            // snapshot the descriptor for this transfer
            dma_run_src    <= dma_src;
            dma_run_len    <= dma_len;
            dma_run_stride <= dma_stride;
            dma_run_row    <= dma_row;
            dma_wleft_q    <= dma_len;          // idx = 0 after this edge
            dma_baddr_lo_q <= dma_src[11:0];
            if (wr32[1]) begin               // spad→RAM：窗口 = [src, src+len*4)
              win_lo <= dma_src;
              win_hi <= dma_src + ({16'b0, dma_len} << 2);
            end
            dstate <= wr32[1] ? D_AW : D_AR;
          end
        end
        default: ;
      endcase
    end
    end
  end

  // ---------------- prefetch engine ----------------
  // 独立的小 FSM：只在 D_ARR 期间被 pf_req 启动，按和主引擎相同的突发规划
  // （dma_plan_burst）把下一块搬进另一个 page。工作寄存器在 PF_IDLE 整组拷贝，
  // 在飞期间完全不受描述符锁存值影响。
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      pf_state    <= PF_IDLE;
      pf_busy     <= 1'b0;
      pf_wsrc     <= 32'b0;
      pf_wleft    <= 16'd0;
      pf_baddr_lo <= 12'd0;
      pf_idx      <= 16'd0;
      pf_wstride  <= 16'd1;
      pf_wrow     <= 16'd0;
      pf_wpage    <= 1'b0;
      pf_cur      <= 16'd0;
      pf_row_cnt  <= 16'd0;
      pf_bcnt     <= 8'd0;
    end else begin
      unique case (pf_state)
        PF_IDLE: begin
          if (pf_req && pf_en_q && (pf_len_q != 16'd0)) begin
            pf_wsrc     <= pf_src_q;
            pf_wleft    <= pf_len_q;
            pf_baddr_lo <= pf_src_q[11:0];
            pf_idx      <= 16'd0;
            pf_bcnt     <= 8'd0;
            pf_cur      <= pf_spad_q;
            pf_row_cnt  <= 16'd0;
            pf_wpage    <= pf_page_q;
            pf_wstride  <= pf_stride_q;
            pf_wrow     <= pf_row_q;
            pf_busy     <= 1'b1;
            pf_state    <= PF_AR;
          end
        end
        PF_AR: begin
          if (m_axi_arvalid && m_axi_arready) begin
            pf_bcnt  <= 8'd0;
            pf_state <= PF_R;
          end
        end
        default: begin   // PF_R
          if (m_axi_rvalid && m_axi_rready) begin
            if (pf_last_odd) {pf_cur, pf_row_cnt} <= {pf_nxt_cur,  pf_nxt_cnt};
            else             {pf_cur, pf_row_cnt} <= {pf_nxt2_cur, pf_nxt2_cnt};
            if (m_axi_rlast) begin
              pf_bcnt     <= 8'd0;
              pf_idx      <= pf_idx + pf_bw;
              pf_wleft    <= pf_wleft - pf_bw;
              pf_baddr_lo <= (pf_baddr_lo + {4'b0, pf_bw[9:0], 2'b00}) & 12'hFFF;
              // 完成条件只在最后一拍的握手上判：busy 必须覆盖到最后一次写 spad
              if (pf_wleft <= pf_bw) begin
                pf_busy  <= 1'b0;
                pf_state <= PF_IDLE;
              end else begin
                pf_state <= PF_AR;
              end
            end else begin
              pf_bcnt <= pf_bcnt + 8'd1;
            end
          end
        end
      endcase
    end
  end

  // ---------------- 事务级断言：长度 / 窗口 / 4 KiB 的可执行契约 ----------------
  // 只在仿真里生效（综合忽略）。任何一条触发都说明突发规划或描述符越界，
  // 不要等到下游数据算错才发现。
`ifndef SYNTHESIS
  always_ff @(posedge clk) begin
    if (rst_n) begin
      if (m_axi_awvalid && m_axi_awready && !wr_status) begin
        if (m_axi_awaddr[2:0] != 3'b0)
          $error("[cgra] 写地址未 8 字节对齐: addr=%h", m_axi_awaddr);
        if ({20'b0, m_axi_awaddr[11:0]} + aw_bytes > 32'd4096)
          $error("[cgra] 写突发跨 4 KiB: addr=%h beats=%0d", m_axi_awaddr,
                 {24'b0, m_axi_awlen} + 32'd1);
        // 字数口径（不是字节）：奇数字数的末拍会覆盖 8 字节但只有 4 字节有效，
        // 用字节比较会把合法的“奇尾”误判成越界。
        if (dma_idx + dma_bw > dma_run_len)
          $error("[cgra] 写突发越过 run_len: idx=%0d bw=%0d len=%0d",
                 dma_idx, dma_bw, dma_run_len);
      end
      if (m_axi_arvalid && m_axi_arready && !rd_desc) begin
        if (m_axi_araddr[2:0] != 3'b0)
          $error("[cgra] 读地址未 8 字节对齐: addr=%h", m_axi_araddr);
        if ({20'b0, m_axi_araddr[11:0]} + ar_bytes > 32'd4096)
          $error("[cgra] 读突发跨 4 KiB: addr=%h beats=%0d", m_axi_araddr,
                 {24'b0, m_axi_arlen} + 32'd1);
        if (dma_idx + dma_bw > dma_run_len)
          $error("[cgra] 读突发越过 run_len: idx=%0d bw=%0d len=%0d",
                 dma_idx, dma_bw, dma_run_len);
      end
      if ((dstate == D_SIN) && m_axi_rvalid && m_axi_rready && m_axi_rlast && dma_last_q)
        if (dma_idx + dma_bw != dma_run_len)
          $error("[cgra] 搬入长度不符: idx=%0d bw=%0d len=%0d",
                 dma_idx, dma_bw, dma_run_len);
      if ((dstate == D_BRESP) && m_axi_bvalid && m_axi_bready && dma_last_q && !wr_status)
        if (dma_idx + dma_bw != dma_run_len)
          $error("[cgra] 搬出长度不符: idx=%0d bw=%0d len=%0d",
                 dma_idx, dma_bw, dma_run_len);
      if ((dstate == D_SOUT) && m_axi_wvalid && m_axi_wready && !wr_status && !win_bad)
        if ((m_axi_wstrb != 8'hFF) && !dma_last_odd)
          $error("[cgra] 非末拍出现部分 wstrb: bcnt=%0d nb=%0d", dma_bcnt, dma_nb);
      // 预取引擎的协议不变量（见 D_ARR / D_NEXT / D_RETIRE 的门控）
      if (pf_we && ((dstate == D_SIN) || (dstate == D_SOUT)))
        $error("[cgra] 预取与主 DMA 同时使用 spad 口: dstate=%0d", dstate);
      if (pf_we && busy && (buf_page == pf_wpage))
        $error("[cgra] 预取写到了阵列正在读的 page %0d", pf_wpage);
      if ((pf_state != PF_IDLE) && !((dstate == D_ARR) || (dstate == D_NEXT)))
        $error("[cgra] 预取在飞但主 FSM 已经离开 D_ARR/D_NEXT: dstate=%0d", dstate);
      // 启动拍被吞会让 D_ARR 误以为阵列跑完了（done 还是上一次的 1）
      if (arr_req && (busy || (arr_cycles_q == 16'd0)))
        $error("[cgra] 阵列启动被吞: busy=%b cycles=%0d dstate=%0d",
               busy, arr_cycles_q, dstate);
    end
  end
`endif

  // ---------------- L1 run-request prepare (组合) ----------------
  // 三处启动（REG_CTRL / REG_NUM_CYCLES start / arr_req）统一在这里求出请求参数，
  // 由 sequencer 判断是否需要先换入 L1。
  logic [15:0] l1_rq_cycles;
  logic [10:0] l1_rq_base;
  logic        l1_rq_bank, l1_rq_page;
  logic        l1_req_ctrl, l1_req_nc, l1_req_desc, l1_req_prep, l1_need_fill;
  logic [15:0] l1_cyc_clamped;
  always_comb begin
    l1_cyc_clamped = (wr32[15:0] > MAXCYC) ? 16'(MAXCYC) : wr32[15:0];
    l1_req_ctrl = wr_en && (wr_addr == REG_CTRL) && wr32[0] && !busy &&
                  (num_cycles != 16'd0);
    l1_req_nc   = wr_en && (wr_addr == REG_NUM_CYCLES) && wr32[31] && !busy &&
                  (l1_cyc_clamped != 16'd0);
    l1_req_desc = arr_req && !busy && (arr_cycles_q != 16'd0);
    l1_req_prep = l1_req_ctrl || l1_req_nc || l1_req_desc;
    if (l1_req_nc) begin
      l1_rq_cycles = l1_cyc_clamped;
      l1_rq_base   = wr32[30:17];
      l1_rq_bank   = imem_start_bank_q;
      l1_rq_page   = wr32[16];
    end else if (l1_req_ctrl) begin
      l1_rq_cycles = num_cycles;
      l1_rq_base   = imem_base_q;
      l1_rq_bank   = imem_start_bank_q;
      l1_rq_page   = buf_page;
    end else begin
      l1_rq_cycles = arr_cycles_q;
      l1_rq_base   = imem_base_q;
      l1_rq_bank   = arr_imem_q;
      l1_rq_page   = arr_page_q;
    end
    l1_need_fill = (l1_rq_cycles <= 16'(CGRA_L1_ROWS)) &&
                   !(l1_valid[l1_rq_bank] && (l1_win_base[l1_rq_bank] == l1_rq_base));
  end

  // ---------------- 取指地址生成（组合，作为 fetch_row_q/fetch_off_q 的 D） ----------------
  // fetch_row_q ≡ 原 imem_raddr：D 输入须填 «下一拍原组合地址»，使 inst_flat_c = mem[imem_raddr_{c-1}]。
  always_comb begin
    if (l1_filling)
      fetch_row_next = l1_fill_done ? (l1_pend_base + 11'd1) : l1_fill_src;  // fill 锁 base，末拍→base+1
    else if (l1_req_prep && !l1_need_fill)                                   // 直接启动边沿
      fetch_row_next = fetch_row_q + 11'd1;
    else if (busy) begin
      if ((cycle_cnt[IMEM_AW-1:0] == (loop_end_q - 9'd1)) && (loop_left_q != 16'd0))
        fetch_row_next = imem_base_q + {2'b0, loop_start_q[8:0]};            // 回跳前一拍：预置 loop_start
      else if (loop_taken && (loop_start_q == loop_end_q) && (loop_left_q > 16'd1))
        fetch_row_next = imem_base_q + {2'b0, loop_start_q[8:0]};            // start==end 连续重复：保持
      else
        fetch_row_next = fetch_row_q + 11'd1;                                // 常规递增
    end else
      fetch_row_next = imem_base_eff;                                        // idle：锁 base
  end
  assign win_now        = l1_filling ? l1_fill_src : imem_base_q;
  assign fetch_off_next = fetch_row_next[8:0] - win_now[8:0];                // 9-bit

  // DBG_FETCH（errata S2 诊断）：+DBG_FETCH=1 时每个阵列执行拍打一行取指观测。
  // 关键对应关系：inst_flat(c) 是「本拍正在执行」的指令，它来自上一拍的
  // fetch_row_q；cycle_cnt 是本拍在 run 内的拍号。离线对拍时，执行拍 c 的
  // inst_flat 必须等于静态调度 mem[imem_base_q + c]——不等即取指错位。
  // 只在有 plusarg 时才打印，其它门禁零影响。
  bit dbg_fetch_en;
  initial begin
    if (!$value$plusargs("DBG_FETCH=%d", dbg_fetch_en)) dbg_fetch_en = 1'b0;
  end
  always_ff @(posedge clk) begin
    if (dbg_fetch_en && (busy || l1_filling)) begin
      $write("[FETCH] cyc=%0d row=%0d off=%0d bank=%b l1=%b fill=%b busy=%b base=%0d",
             cycle_cnt, fetch_row_q, fetch_off_q, imem_sel_bank,
             l1_fetch_use_l1, l1_filling, busy, imem_base_q);
      for (int p = 0; p < NPES; p++) $write(" %h", inst_flat[p][CGRA_INST_W-1:0]);
      $write("\n");
    end
  end

  // ---------------- array sequencer ----------------
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      num_cycles <= 16'd0;
      cycle_cnt  <= 16'd0;
      busy       <= 1'b0;
      done       <= 1'b0;
      buf_page   <= 1'b0;   // single driver: the copy engine never touches it
      imem_wbank <= 1'b0;
      imem_load_rowoff <= 12'd0;
      imem_run_bank <= 1'b0;
      imem_start_bank_q <= 1'b0;
      loop_start_q <= '0;
      loop_end_q   <= '0;
      loop_count_q <= 16'd0;
      loop_left_q  <= 16'd0;
      l1_filling     <= 1'b0;
      l1_fill_row    <= 10'd0;
      l1_fill_nrows  <= 10'd0;
      l1_fill_bank   <= 1'b0;
      l1_fill_src    <= 11'd0;
      l1_valid       <= 2'b00;
      l1_win_base    <= '0;
      l1_ctrl_q      <= 16'd0;
      l1_src_q       <= 16'd0;
      l1_next_q      <= 16'd0;
      l1_pend_cycles <= 16'd0;
      l1_pend_base   <= 11'd0;
      l1_pend_bank   <= 1'b0;
      l1_pend_page   <= 1'b0;
      fetch_row_q    <= 11'd0;
      fetch_off_q    <= 9'd0;
      l2_fill_addr_q <= 11'd0;
      for (int i = 0; i < ROT_ENTRIES; i++) rot_tbl[i] <= 13'd0;
    end else if (l1_filling) begin
      fetch_row_q    <= fetch_row_next;
      fetch_off_q    <= fetch_off_next;
      l2_fill_addr_q <= l1_fill_src + {1'b0, l1_fill_row};
      // 单缓冲换入 FSM（最高优先级）：阵列 idle 期间逐行 L2→L1
`ifndef IMEM_MACRO
      if (l1_fill_row < l1_fill_nrows)
        l1[l1_fill_bank][l1_fill_row[8:0]]
            <= imem[l1_fill_bank][(l1_fill_src + {1'b0, l1_fill_row})];
`endif
      if (l1_fill_done) begin
        l1_win_base[l1_fill_bank] <= l1_fill_src;
        l1_valid[l1_fill_bank]    <= 1'b1;
        l1_filling                <= 1'b0;
        busy                      <= 1'b1;
        done                      <= 1'b0;
        cycle_cnt                 <= 16'd0;
        num_cycles                <= l1_pend_cycles;
        imem_base_q               <= l1_pend_base;
        buf_page                  <= l1_pend_page;
        imem_run_bank             <= l1_pend_bank;
        loop_left_q               <= loop_count_q;
      end else begin
        l1_fill_row <= l1_fill_row + 10'd1;
      end
    end else begin
      fetch_row_q <= fetch_row_next;
      fetch_off_q <= fetch_off_next;
      // 三处启动统一走 prepare：需换入则先 fill（期间对外 busy=1、阵列 idle），否则直接启动
      if (l1_req_prep) begin
        if (l1_need_fill) begin
          // fill 期间对外 busy=1（run 已被接受、换入中），阵列由 en 门控保持 idle
          l1_filling     <= 1'b1;
          l1_fill_src    <= l1_rq_base;
          l1_fill_bank   <= l1_rq_bank;
          l1_fill_nrows  <= l1_rq_cycles[9:0];
          l1_fill_row    <= 10'd0;
          l1_pend_cycles <= l1_rq_cycles;
          l1_pend_base   <= l1_rq_base;
          l1_pend_bank   <= l1_rq_bank;
          l1_pend_page   <= l1_rq_page;
          busy           <= 1'b1;
          done           <= 1'b0;
          cycle_cnt      <= 16'd0;
        end else begin
          busy          <= 1'b1;
          done          <= 1'b0;
          cycle_cnt     <= 16'd0;
          num_cycles    <= l1_rq_cycles;
          imem_base_q   <= l1_rq_base;
          buf_page      <= l1_rq_page;
          imem_run_bank <= l1_rq_bank;
          loop_left_q   <= loop_count_q;
        end
      end
      if (wr_en) begin
        if (wr_addr == REG_CTRL) begin
          if (wr32[1]) done <= 1'b0;
          // start 由 l1_req_ctrl 统一 prepare
        end else if (wr_addr == REG_NUM_CYCLES) begin
          // "run" register: NUM_CYCLES | page<<16 | start<<31.  Doing all three
          // in one store keeps the ABI safe against the CPU merging adjacent
          // 32-bit stores into a single 64-bit AXI write (see docs/architecture/cgra.md).
          if (DBG)
            $display("[cgra-run] data=%h start=%b busy=%b cyc=%0d", wr32,
                     wr32[31], busy, l1_cyc_clamped);
          num_cycles <= l1_cyc_clamped;
          // start 由 l1_req_nc 统一 prepare
        end else if (wr_addr == REG_BUF_PAGE) begin
          buf_page <= wr32[0];
        end else if (wr_addr == REG_IMEM_BANK) begin
          imem_wbank <= wr32[0];
          imem_load_rowoff <= wr32[15:4];   // 主机装载行偏移（窗口每块 256 行，避免与 SPAD 重叠）
        end else if (wr_addr == REG_IMEM_RUN_BANK) begin
          imem_start_bank_q <= wr32[0];
        end else if (wr_addr == REG_LOOP_CTRL) begin
          loop_start_q <= wr32[8:0];
          loop_end_q   <= wr32[17:9];
          loop_count_q <= wr32[31:18];
        end else if ((wr_addr >= REG_ROT_BASE) &&
                     (wr_addr < (REG_ROT_BASE + 16'(ROT_ENTRIES * 4)))) begin
          // 每 bank 旋转表：dma_tbl_we 也写这里，必须和它同一个 always_ff
          if (wr_addr[1:0] == 2'b00)
            rot_tbl[(wr_addr - REG_ROT_BASE) >> 2] <= wr32[12:0];
        end else if (wr_addr == REG_L1_CTRL) begin
          l1_ctrl_q <= wr32;
          if (wr32[1]) l1_valid <= 2'b00;    // 清双 bank valid
        end else if (wr_addr == REG_L1_SRC) begin
          l1_src_q <= wr32;
        end else if (wr_addr == REG_L1_NEXT) begin
          l1_next_q <= wr32;
        end else if ((wr_addr >= REG_IMEM_BASE) &&
                     ((wr_addr - REG_IMEM_BASE) < 17'(IMEM_HOST_BYTES)) &&
                     // spad 主机窗口（REG_SPAD_BASE..+SPAD_BYTES）几何上落在
                     // 64 KiB 的 IMEM patch 窗口内。不排除的话，CPU 写 spad
                     // （如桩的 2 字输入上传）会同时把 {2{wdata[31:0]}} 写进
                     // IMEM 的 (row = rowoff + 256, lane 0)：DMA 预装在该行
                     // 上的微码被输入数据覆盖，下一次不重装 IMEM 的 run 就
                     // 执行错指令（errata-cgra-run-boundary.md 的真实机制）。
                     !((wr_addr >= REG_SPAD_BASE) &&
                       ((wr_addr - REG_SPAD_BASE) < 17'(SPAD_BYTES)))) begin
          // slot index w = (wr_addr - base) >> 3 -> row w >> 4, lane w[3:0]
`ifndef IMEM_MACRO
          imem[imem_wbank][imem_load_rowoff + ((wr_addr - REG_IMEM_BASE) >> 7)]
                           [((wr_addr - REG_IMEM_BASE) >> 3) & 17'hF] <= wr_data;
`endif
          l1_valid[imem_wbank] <= 1'b0;   // L2 patch 使窗口失效
        end
      end else if (dma_imem_we) begin
        // 拷贝引擎直接写 IMEM：一个 8B beat 就是一个 64-bit 指令槽
        if (DBG) $display("[cgra-imem] dma slot=%0d data=%h", dma_imem_idx,
                          m_axi_rdata);
`ifndef IMEM_MACRO
          imem[imem_wbank][dma_imem_idx[14:4]][dma_imem_idx[3:0]] <= m_axi_rdata;
`endif
        l1_valid[imem_wbank] <= 1'b0;   // DMA 装 L2 使窗口失效
      end else if (dma_tbl_we) begin
        // 一个 8B beat 装两个 13-bit 旋转条目（低字 = 偶数下标）
        rot_tbl[dma_cur[4:0]]     <= m_axi_rdata[12:0];
        rot_tbl[dma_nxt_cur[4:0]] <= m_axi_rdata[44:32];

      end else if (busy) begin
        // 回跳优先于结束判断：命中 loop_end 且仍有剩余次数时，下一拍从
        // loop_start 继续取指，总拍数 num_cycles 不变。
        if (loop_taken) begin
          cycle_cnt   <= {cycle_cnt[15:IMEM_AW], loop_start_q};
          loop_left_q <= loop_left_q - 16'd1;
        end else if (cycle_cnt == num_cycles - 16'd1) begin
          busy <= 1'b0;
          done <= 1'b1;
        end else begin
          cycle_cnt <= cycle_cnt + 16'd1;
        end
      end
    end
  end

  // ---------------- IMEM macro lanes (synthesis only) ----------------
`ifdef IMEM_MACRO
  // 一条 64-bit lane = 一个 PE 的 64-bit 指令槽（整槽写，无需半字掩码）。
  always_comb begin
    for (int b = 0; b < 2; b++)
      for (int m = 0; m < 16; m++) begin
        imem_mwe[b][m]    = 1'b0;
        imem_maddr[b][m]  = 11'd0;
        imem_mwdata[b][m] = 64'd0;
        imem_mwmask[b][m] = 64'd0;
      end

    if (wr_en && (wr_addr >= REG_IMEM_BASE) &&
        ((wr_addr - REG_IMEM_BASE) < 17'(IMEM_HOST_BYTES)) &&
        // 与行为级路径同一处窗口重叠缺陷：spad 主机窗口必须排除（见
        // array sequencer 内 IMEM 写分支的注释）
        !((wr_addr >= REG_SPAD_BASE) &&
          ((wr_addr - REG_SPAD_BASE) < 17'(SPAD_BYTES)))) begin
      automatic logic [14:0] w = (wr_addr - REG_IMEM_BASE) >> 3;
      automatic int m = w[3:0];
      imem_mwe[imem_wbank][m]    = 1'b1;
      imem_maddr[imem_wbank][m]  = w[14:4] + imem_load_rowoff;
      imem_mwdata[imem_wbank][m] = wr_data;
      imem_mwmask[imem_wbank][m] = 64'hFFFF_FFFF_FFFF_FFFF;
    end else if (dma_imem_we) begin
      automatic logic [14:0] wa = dma_imem_idx[14:0];
      automatic int ma = wa[3:0];
      imem_mwe[imem_wbank][ma]    = 1'b1;
      imem_maddr[imem_wbank][ma]  = wa[14:4];
      imem_mwdata[imem_wbank][ma] = m_axi_rdata;
      imem_mwmask[imem_wbank][ma] = 64'hFFFF_FFFF_FFFF_FFFF;
    end
  end

  // L2 写端口寄存化：写端口整体晚 1 拍落地（主机 patch / DMA 装载均 fire-and-forget，
  // 不读回；run 起始在其后多拍，fill 读 L2 时写已落定）。
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      for (int b = 0; b < 2; b++)
        for (int m = 0; m < 16; m++) begin
          imem_mwe_q[b][m]    <= 1'b0;
          imem_maddr_q[b][m]  <= 11'd0;
          imem_mwdata_q[b][m] <= 64'd0;
          imem_mwmask_q[b][m] <= 64'd0;
        end
    end else begin
      imem_mwe_q    <= imem_mwe;
      imem_maddr_q  <= imem_maddr;
      imem_mwdata_q <= imem_mwdata;
      imem_mwmask_q <= imem_mwmask;
    end
  end

  genvar gb, gm, gk;
  // 读选择块（addr[10:9]）寄存一拍，与宏已寄存的 rd_out 对齐。
  // 用 per-lane 的 4-bit one-hot 选择，而不是共享 2-bit 选择位：后者在综合后
  // 是单根 4097 扇出的网络（pre-layout 上 ~18 ns），one-hot 每位只驱动一个
  // 64-bit 块的 AND 门，扇出降到 64，且各 lane 的位不同、不会被 opt_merge 合并。
  (* keep *) logic [3:0] imem_rd_sel_q [0:1][0:15];
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) begin
      for (int b = 0; b < 2; b++)
        for (int m = 0; m < 16; m++)
          imem_rd_sel_q[b][m] <= 4'b0001;
    end else begin
      for (int b = 0; b < 2; b++)
        for (int m = 0; m < 16; m++)
          imem_rd_sel_q[b][m] <= 4'b0001 << l2_addr_lane_q[b][m][10:9];
    end
  generate
    for (gb = 0; gb < 2; gb++) begin : g_imem_bank
      for (gm = 0; gm < 16; gm++) begin : g_imem_lane
        logic        lane_we;
        logic [1:0]  wr_blk;
        logic [63:0] blk_rd [0:3];
        // 4 one-hot bits x 4 groups of 16 bits: each flop drives 4 BUF_X4,
        // each buffer drives 16 AND inputs (was 64 -> ~4.9 pF on the flop).
        logic [3:0][3:0] sel_b;
        for (genvar sb = 0; sb < 4; sb++) begin : g_sel_buf_bit
          for (genvar sg = 0; sg < 4; sg++) begin : g_sel_buf_group
            cgra_buf u_sel_buf (.A(imem_rd_sel_q[gb][gm][sb]),
                                .Z(sel_b[sb][sg]));
          end
        end
        logic       fill_active_lane;
        assign fill_active_lane = fill_lane_buf[gb][gm];
        logic [10:0] l2_addr_lane;
        logic        imem_bank_lane;
        assign l2_addr_lane   = fill_active_lane ? (l1_fill_src + l1_fill_row)
                                           : fetch_row_q;
`ifdef SYNTHESIS
        for (genvar gd = 0; gd < 11; gd++) begin : g_addr_dff
          (* keep, dont_touch *) DFFR_X1 u_addr_dff (
              .CK(clk), .D(l2_addr_lane[gd]), .Q(l2_addr_lane_q[gb][gm][gd]),
              .RN(rst_n));
        end
`else
        always_ff @(posedge clk or negedge rst_n)
          if (!rst_n) l2_addr_lane_q[gb][gm] <= 11'd0;
          else        l2_addr_lane_q[gb][gm] <= l2_addr_lane;
`endif
        assign imem_bank_lane = fill_active_lane ? l1_fill_bank : imem_run_bank;
        assign imem_sel_bank_lane[gb][gm] = imem_bank_lane;
        assign lane_we = imem_mwe_q[gb][gm];
        assign wr_blk  = imem_maddr_q[gb][gm][10:9];
        for (gk = 0; gk < 4; gk++) begin : g_imem_blk
          logic blk_we, blk_ce;
          assign blk_we = lane_we && (wr_blk == 2'(gk));
          assign blk_ce = blk_we || (fill_active_lane ? (gb == l1_fill_bank)
                                                      : ((gb == 0) ? ~imem_bank_lane : imem_bank_lane));
          fakeram45_512x64 u_imem (
              .clk       (clk),
              .ce_in     (blk_ce),
              .we_in     (blk_we),
              .addr_in   (lane_we ? imem_maddr_q[gb][gm][8:0] : l2_addr_lane_q[gb][gm][8:0]),
              .wd_in     (imem_mwdata_q[gb][gm]),
              .w_mask_in (64'hFFFF_FFFF_FFFF_FFFF),   // 整槽写：掩码恒全 1，we 门控
              .rd_out    (blk_rd[gk])
          );
        end
        for (genvar sg = 0; sg < 4; sg++) begin : g_rd_group
          assign imem_mrdata[gb][gm][16*sg +: 16] =
              ({16{sel_b[0][sg]}} & blk_rd[0][16*sg +: 16]) |
              ({16{sel_b[1][sg]}} & blk_rd[1][16*sg +: 16]) |
              ({16{sel_b[2][sg]}} & blk_rd[2][16*sg +: 16]) |
              ({16{sel_b[3][sg]}} & blk_rd[3][16*sg +: 16]);
        end
      end
    end
  endgenerate

  // L1 fetch buffer 宏阵列：2 bank × 16 lane = 32 个 512x64 宏（无块选择/4 选 1）。
  // 写地址按 rd_out 的 1 拍流水对齐：fill 第 k 行写 L1[k-2]，数据来自上一拍采样的
  // L2 读结果（l2_fill_addr_q 驱动）；读地址由 fetch_off_q（flop）驱动。
  genvar lb, lm;
  generate
    for (lb = 0; lb < 2; lb++) begin : g_l1_bank
      for (lm = 0; lm < 16; lm++) begin : g_l1_lane
        logic       fill_active_lane;
        assign fill_active_lane = fill_lane_buf[lb][lm];
        assign l1_mwe[lb][lm]   = fill_active_lane && (l1_fill_bank == 1'(lb)) &&
                                  (l1_fill_row >= 10'd2) &&
                                  (l1_fill_row <= l1_fill_nrows + 10'd1);
        assign l1_maddr[lb][lm] = l1_fill_row[8:0] - 9'd2;
        assign l1_mwdata[lb][lm] = imem_mrdata[lb][lm];
        fakeram45_512x64 u_l1 (
            .clk       (clk),
            .ce_in     (1'b1),
            .we_in     (l1_mwe[lb][lm]),
            .addr_in   (l1_mwe[lb][lm] ? l1_maddr[lb][lm] : fetch_off_q),
            .wd_in     (l1_mwdata[lb][lm]),
            .w_mask_in (64'hFFFF_FFFF_FFFF_FFFF),
            .rd_out    (l1_mrdata[lb][lm])
        );
      end
    end
  endgenerate
`endif

  // ---------------- PE array ----------------
  logic [31:0] pe_rd;

  cgra_array #(.CYC_EXT(CYC_EXT)) u_array (
      .clk    (clk),
      .rst_n  (rst_n),
      .en     (busy && !l1_filling),
      .loop_idx(loop_idx),
      .inst   (inst_flat_pg),
      .wr_en  (wr_en),
      .wr_addr(wr_addr[15:0]),
      .wr_data(wr32),
      .rd_addr(rd_addr[15:0]),
      .rd_data(pe_rd),
      .din    (din),
      .rot_tbl(rot_tbl),
      .rot_zc (rot_zc),
      .buf_page (buf_page),
      // 预取写 spad 的那一拍把 DMA 写口切到预取的目标 page；其余时候仍是
      // 拷贝引擎的 page。主 DMA 与预取不会同时占这条口（见 D_NEXT 的门控）。
      .dma_page (pf_we ? pf_wpage : dma_page),
      .dma_we0   (spad_dma_we0),
      .dma_addr0 (spad_dma_addr0),
      .dma_wdata0(spad_dma_wdata0),
      .dma_we1   (spad_dma_we1),
      .dma_addr1 (spad_dma_addr1),
      .dma_wdata1(spad_dma_wdata1),
      .dma_rd_addr0(spad_rd_addr0),
      .dma_rd_data0(spad_rd_data0),
      .dma_rd_addr1(spad_rd_addr1),
      .dma_rd_data1(spad_rd_data1),
      .dma_re    (spad_dma_re),
      .perf_clear(perf_clear),
      .perf_inst_issued(perf_inst_issued),
      .perf_inst_nop(perf_inst_nop),
      .perf_inst_mac(perf_inst_mac),
      .perf_inst_mul(perf_inst_mul),
      .perf_inst_ld(perf_inst_ld),
      .perf_inst_st(perf_inst_st),
      .perf_inst_alu(perf_inst_alu),
      .perf_spad_read(perf_spad_read),
      .perf_spad_write(perf_spad_write),
      .perf_spad_bank_conflict(perf_spad_bank_conflict),
      .perf_spad_word_conflict(perf_spad_word_conflict),
      .perf_pe_active(perf_pe_active),
      .perf_pe_mac(perf_pe_mac)
  );

  // ---------------- performance counter registers ----------------
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      perf_cycles <= 32'd0;
      perf_array_busy <= 32'd0;
      perf_array_runs <= 32'd0;
      perf_dma_busy <= 32'd0;
      perf_dma_beats <= 32'd0;
      perf_dma_ar_wait <= 32'd0;
      perf_dma_aw_wait <= 32'd0;
      perf_dma_b_wait <= 32'd0;
      perf_dma_data_wait <= 32'd0;
      perf_dma_starts <= 32'd0;
      perf_state_dma <= 32'd0;
      perf_state_dma_wait <= 32'd0;
      perf_state_cpu <= 32'd0;
      busy_q <= 1'b0;
      dma_busy_q <= 1'b0;
    end else if (perf_clear) begin
      perf_cycles <= 32'd0;
      perf_array_busy <= 32'd0;
      perf_array_runs <= 32'd0;
      perf_dma_busy <= 32'd0;
      perf_dma_beats <= 32'd0;
      perf_dma_ar_wait <= 32'd0;
      perf_dma_aw_wait <= 32'd0;
      perf_dma_b_wait <= 32'd0;
      perf_dma_data_wait <= 32'd0;
      perf_dma_starts <= 32'd0;
      perf_state_dma <= 32'd0;
      perf_state_dma_wait <= 32'd0;
      perf_state_cpu <= 32'd0;
      busy_q <= busy;
      dma_busy_q <= dma_busy;
    end else begin
      perf_cycles <= perf_cycles + 32'd1;
      if (busy) perf_array_busy <= perf_array_busy + 32'd1;
      if (busy && !busy_q) begin
        perf_array_runs <= perf_array_runs + 32'd1;
      end
      if (dma_busy) perf_dma_busy <= perf_dma_busy + 32'd1;
      if (dma_busy && !dma_busy_q)
        perf_dma_starts <= perf_dma_starts + 32'd1;
      // 互斥状态（优先级：阵列 > DMA > CPU）
      if (!busy && dma_busy) begin
        perf_state_dma <= perf_state_dma + 32'd1;
        if (((dstate == D_AR) && !m_axi_arready) ||
            ((dstate == D_AW) && !m_axi_awready) ||
            ((dstate == D_BRESP) && !m_axi_bvalid) ||
            ((dstate == D_SIN) && !m_axi_rvalid) ||
            ((dstate == D_SOUT) && !m_axi_wready) ||
            /* 描述符取指也走同一个 AXI 主口：CPU 正在抢总线时这里会长时间
             * 等 rvalid，以前没计入等待，账本上表现为「DMA 传输」变慢。 */
            ((dstate == D_RDESC) && !m_axi_rvalid))
          perf_state_dma_wait <= perf_state_dma_wait + 32'd1;
      end else if (!busy && !dma_busy) begin
        perf_state_cpu <= perf_state_cpu + 32'd1;
      end
      perf_dma_beats <= perf_dma_beats
          + ((m_axi_rvalid && m_axi_rready) ? 32'd1 : 32'd0)
          + ((m_axi_wvalid && m_axi_wready) ? 32'd1 : 32'd0);
      if ((dstate == D_AR) && !m_axi_arready)
        perf_dma_ar_wait <= perf_dma_ar_wait + 32'd1;
      if ((dstate == D_AW) && !m_axi_awready)
        perf_dma_aw_wait <= perf_dma_aw_wait + 32'd1;
      if ((dstate == D_BRESP) && !m_axi_bvalid)
        perf_dma_b_wait <= perf_dma_b_wait + 32'd1;
      if (((dstate == D_SIN) && !m_axi_rvalid) ||
          ((dstate == D_RDESC) && !m_axi_rvalid) ||
          ((dstate == D_SOUT) && !m_axi_wready))
        perf_dma_data_wait <= perf_dma_data_wait + 32'd1;
      busy_q <= busy;
      dma_busy_q <= dma_busy;
    end
  end

  // 统一编址：0..21 为全局/array 计数，22..37 为每 PE 活跃周期，
  // 38..53 为每 PE MAC 周期，54..56 为互斥状态（DMA / DMA 等待 / CPU）。
  logic [31:0] perf_counters [0:PERF_N-1];
  always_comb begin
    for (int i = 0; i < PERF_N; i++) perf_counters[i] = 32'd0;
    perf_counters[0]  = perf_cycles;
    perf_counters[1]  = perf_array_busy;
    perf_counters[2]  = perf_array_runs;
    perf_counters[3]  = perf_inst_issued;
    perf_counters[4]  = perf_inst_nop;
    perf_counters[5]  = perf_inst_mac;
    perf_counters[6]  = perf_inst_mul;
    perf_counters[7]  = perf_inst_ld;
    perf_counters[8]  = perf_inst_st;
    perf_counters[9]  = perf_inst_alu;
    perf_counters[10] = perf_spad_read;
    perf_counters[11] = perf_spad_write;
    perf_counters[12] = perf_spad_bank_conflict;
    perf_counters[13] = perf_spad_word_conflict;
    perf_counters[14] = perf_dma_busy;
    perf_counters[15] = perf_dma_beats;
    perf_counters[16] = perf_dma_ar_wait;
    perf_counters[17] = perf_dma_aw_wait;
    perf_counters[18] = perf_dma_b_wait;
    perf_counters[19] = perf_dma_data_wait;
    perf_counters[20] = perf_dma_starts;
    perf_counters[21] = {16'b0, ring_done};
    perf_counters[54] = perf_state_dma;
    perf_counters[55] = perf_state_dma_wait;
    perf_counters[56] = perf_state_cpu;
    for (int p = 0; p < CGRA_NPES; p++) begin
      perf_counters[22 + p] = perf_pe_active[p];
      perf_counters[38 + p] = perf_pe_mac[p];
    end
  end

  // ---------------- host read mux ----------------
  always_comb begin
    rd_data = 32'b0;
    if ((rd_addr >= REG_ROT_BASE) &&
        (rd_addr < (REG_ROT_BASE + 16'(ROT_ENTRIES * 4)))) begin
      rd_data = {19'b0, rot_tbl[(rd_addr - REG_ROT_BASE) >> 2]};
    end else if (rd_addr == REG_ROT_ZC) begin
      rd_data = {26'b0, rot_zc};
    end else if (rd_addr < 17'h00100) begin
      case (rd_addr[7:0])
        6'h00: rd_data = {cycle_cnt, 13'b0, 1'b0, done, busy};
        6'h04: rd_data = {16'b0, num_cycles};
        6'h08: rd_data = {16'b0, cycle_cnt};
        6'h0C: rd_data = {CGRA_MAGIC, CGRA_ISA_VER, 8'(CGRA_N), 8'(CGRA_N)};
        6'h10: rd_data = dma_src;
        6'h14: rd_data = {16'b0, dma_dst};
        6'h18: rd_data = {16'b0, dma_len};
        6'h1C: rd_data = {30'b0, dma_done, dma_busy};
        6'h20: rd_data = {31'b0, buf_page};
        6'h24: rd_data = {31'b0, dma_page};
        6'h28: rd_data = {16'b0, dma_stride};
        6'h2C: rd_data = {16'b0, dma_row};
        6'h30: rd_data = {16'b0, l1_ctrl_q};        // L1 control
        6'h34: rd_data = {16'b0, l1_src_q};         // L1 source base/nrows
        6'h38: rd_data = {28'b0, 1'b0, l1_valid[1], l1_valid[0], l1_filling};
        6'h3C: rd_data = {16'b0, l1_next_q};        // L1 next
        7'h40: rd_data = {30'b0, irq_status};
        7'h44: rd_data = {30'b0, irq_enable};
        7'h48: rd_data = ring_base;
        7'h4C: rd_data = {16'b0, ring_size};
        7'h50: rd_data = {16'b0, ring_head};
        7'h54: rd_data = {16'b0, ring_tail};
        7'h58: rd_data = {29'b0, dma_busy, (ring_head == ring_tail_n), ring_en};
        7'h5C: rd_data = {16'b0, ring_done};
        7'h60: rd_data = {16'b0, dbg_soc_state, wr_status, rd_desc, 2'b0, 4'(dstate),
                          dma_bcnt[3:0]};
        7'h68: rd_data = 32'b0;
        7'h70: rd_data = {31'b0, win_err};
        7'h74: rd_data = {31'b0, imem_wbank};
        default: rd_data = 32'b0;
      endcase
    end else if ((rd_addr >= REG_PERF_BASE) &&
                 (rd_addr < (REG_PERF_BASE + PERF_N * 4))) begin
      rd_data = perf_counters[(rd_addr - REG_PERF_BASE) >> 2];
    end else if ((rd_addr >= REG_PE_BASE && rd_addr < REG_PE_ACC) ||
               (rd_addr >= REG_PE_HI_BASE &&
                rd_addr < (REG_PE_HI_BASE + 16'h200)) ||
               (rd_addr >= REG_PE_ACC && rd_addr < REG_PE_ACC_END)) begin
      rd_data = pe_rd;
    end else if ((rd_addr >= REG_SPAD_BASE) &&
                 (rd_addr < (REG_SPAD_BASE + SPAD_BYTES))) begin
      rd_data = pe_rd;
    end else if ((rd_addr >= REG_IMEM_BASE) &&
                 ((rd_addr - REG_IMEM_BASE) < 17'(IMEM_HOST_BYTES))) begin
      // IMEM is write-only for the host: a readback port would make the SRAM
      // 2R1W instead of 1R1W (~1.5x area), and no software reads microcode
      // back (see docs/performance/README.md).  The write port still lets a loader verify by run.
      rd_data = 32'b0;
    end
  end

endmodule

`endif
