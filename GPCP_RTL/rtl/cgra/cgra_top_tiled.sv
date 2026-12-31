// Route-B experimental top: 4x4 tiled CGRA with private tile scratchpads
// (no global PE x bank crossbar), local instruction macros, and registered
// neighbor links.  This is intentionally a PPA/synthesis experiment; the
// original cgra_top remains the functional path.
`ifndef CGRA_TOP_TILED_SV
`define CGRA_TOP_TILED_SV

// PERF_EN=1: keep the perf_* debug counters (simulation / bench default).
// PERF_DISABLE: synthesize without them (PPA area excludes debug infrastructure).
`ifndef PERF_DISABLE
  `define PERF_EN 1
`endif

module cgra_top_tiled (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        wr_en,
    input  logic [16:0] wr_addr,
    input  logic [63:0] wr_data,
    input  logic [16:0] rd_addr,
    output logic [63:0] rd_data,
    input  logic [31:0] din,
    output logic        busy,
    output logic        done,
    output logic [15:0] cycle_o,
    output logic        irq_o,
    output logic [31:0] dbg_o,
    // Microcode load port: tile index + 9-bit row, one 64-bit slot per write.
    input  logic        host_imem_we,
    input  logic        host_imem_bcast,   /* 1=同一槽写入 16 个 tile（微码完全相同时用） */
    input  logic [3:0]  host_imem_tile,
    input  logic [8:0]  host_imem_addr,
    input  logic [63:0] host_imem_data,
    // Per-tile PE debug window: preload RF/acc and read it back.
    input  logic [3:0]  host_dbg_tile,
    input  logic        host_dbg_we,
    input  logic [4:0]  host_dbg_waddr,
    input  logic [31:0] host_dbg_wdata,
    input  logic [4:0]  host_dbg_raddr,
    output logic [31:0] host_dbg_rdata,
    // Host SPAD window: tile/bank/word addressed, one 32-bit word per access.
    input  logic        host_spad_we,
    input  logic [3:0]  host_spad_tile,
    input  logic        host_spad_bank,
    input  logic [5:0]  host_spad_word,
    input  logic [31:0] host_spad_wdata,
    input  logic        host_spad_bcast,   // 1 = 同一字广播写到 16 个 tile
    input  logic        host_spad_re,
    output logic [31:0] host_spad_rdata,
    // AXI4 master: linear copy engine, 64-bit data, INCR bursts.
    // Every signal AXI4 marks mandatory is present even where the SoC slave
    // ignores it, so the port can be attached to a real interconnect.
    output logic        m_axi_awvalid,
    input  logic        m_axi_awready,
    output logic [3:0]  m_axi_awid,
    output logic [31:0] m_axi_awaddr,
    output logic [7:0]  m_axi_awlen,
    output logic [2:0]  m_axi_awsize,
    output logic [1:0]  m_axi_awburst,
    output logic [3:0]  m_axi_awcache,
    output logic [2:0]  m_axi_awprot,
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
    output logic [3:0]  m_axi_arcache,
    output logic [2:0]  m_axi_arprot,
    input  logic        m_axi_rvalid,
    output logic        m_axi_rready,
    input  logic [63:0] m_axi_rdata,
    input  logic        m_axi_rlast,
    input  logic [3:0]  m_axi_rid,
    input  logic [1:0]  m_axi_rresp,
    // Copy engine descriptor (level-sensitive start; busy/done handshake).
    input  logic        dma_start,
    input  logic        dma_dir,        // 0 = RAM->SPAD, 1 = SPAD->RAM
    input  logic        dma_tgt,        // 0 = SPAD, 1 = IMEM (RAM->IMEM program load)
    input  logic        dma_imem_bcast, // dma_tgt=1 时 1 个 beat 写 16 个 tile 的同一行
    input  logic [31:0] dma_ram_addr,   // byte address in SoC RAM
    input  logic [11:0] dma_word,       // flat SPAD word index (或 IMEM 起始行 when dma_tgt=1)
    input  logic [15:0] dma_words,      // number of 32-bit words (IMEM: 64-bit slots)
    output logic        dma_busy,
    output logic        dma_done
);
  localparam int N = 4;

  logic [15:0] cycle_cnt;
  logic [15:0] num_cycles;
  logic        run_q;
  logic [31:0] link_out [0:N-1][0:N-1];
  logic [31:0] in_n [0:N-1][0:N-1];
  logic [31:0] in_e [0:N-1][0:N-1];
  logic [31:0] in_s [0:N-1][0:N-1];
  logic [31:0] in_w [0:N-1][0:N-1];
  logic [N-1:0][N-1:0] tile_jmp;
  logic [31:0] tile_dbg_rd [0:N-1][0:N-1];
  logic [31:0] tile_host_rd [0:N-1][0:N-1];
  logic [31:0] tile_dma_rd  [0:15];   // flat by tile number
  logic [31:0] tile_dma_rd_b0 [0:15]; // per-tile bank0 read (shuffle dual_bank)
  logic [31:0] tile_dma_rd_b1 [0:15]; // per-tile bank1 read (shuffle dual_bank)
  // Write strobes resolved at the top level: comparing a 4-bit tile index
  // against a generate-loop expression is fragile across frontends, so the
  // one-hot vectors are built here and each tile only reads its own bit.
  logic [15:0] dma_we_oh, mmio_we_oh, imem_we_oh, dbg_we_oh, dma_imem_we_oh;
  logic [N-1:0][N-1:0] tile_run;
  logic        jump_any;
  logic        step_en;
  logic        run_any;
  logic        start_pulse;

  /* ---- 小层 AGU 硬件序列器（0x0540）------------------------------------
   * 小层（DEG<=6、iter0 无 msg 输出）的调度是完全固定的：
   *   G0,K0 / G1,wait K0,K1 / S0,G2,wait K1,K2 / S1,G3,wait K2,K3 /
   *   S2,G4,wait K3,K4 / S3,wait K4 / S4
   * 软件每层要写 10 次 AGU run、5 次内核 start 并轮询 10 次；这里用一段
   * 硬件微序列把同样的动作全部自动发出，主机只写一笔描述符并轮询一次。
   *
   * 描述符（64 位写 0x0540，读回 {62'b0, done, busy}，同地址 store→load
   * 保证轮询不会越过启动写）：
   *   [15:0]  kcyc       内核拍数
   *   [24:16] krow       内核 IMEM 起始行
   *   [30:25] lanes      本层 deg（2..6）
   *   [31]    buf        0: lane 表 6/12，1: 18/24
   *   [61:32] post_src[31:2]（字节地址低 2 位恒 0）
   *   [62]    start
   */
  logic [15:0] seq_kcyc_q;
  logic [8:0]  seq_krow_q;
  logic [5:0]  seq_lanes_q;
  logic        seq_buf_q;      /* 表槽选择：0/1 → seq_lane_off[0/1]（0/12） */
  logic [31:0] seq_src_q;
  logic        seq_busy_q, seq_done_q;
  logic [4:0]  seq_pc_q;
  logic [2:0]  seq_phase_q;
  logic        seq_agu_start, seq_row_start, seq_cfg_en;
  logic        seq_shuf_start;   /* R2.1：阶段表 AGU uop → G_SHUF */
  logic        seq_bfp_start;    /* R2.2：阶段表 AGU uop bit3 → G_BFP（per-tile BFP） */
  logic [31:0] seq_row_data;
  logic        seq_run_bank_q, seq_run_dir_q;
  logic [5:0]  seq_run_base_q;
  logic [1:0]  seq_op;
  logic        seq_op_bank, seq_op_dir;
  logic [5:0]  seq_op_base;
  /* 可编程微任务 RAM：32 槽 x 16 bit（一份程序，两个表槽共用）。每条 uop：
   *   [1:0] op（0=END 1=AGU 2=KROW 3=WAIT_ROW）
   *   [2] bank  [3] dir  [9:4] lane_base  [10] step  [11] flip32
   * 顺序/bank/lane 基址由软件下载；表槽的公共基址偏移由配置寄存器给，
   * RTL 不认识具体负载的调度。 */
  logic [15:0] seq_uprog [0:31];
  logic [15:0] seq_uop;
  /* 每个表槽的 AGU 参数：tstep、mod（0=不取模）、lane 基址偏移。 */
  logic [15:0] seq_tstep_cfg [0:1];
  logic [15:0] seq_mod_cfg   [0:1];
  logic [5:0]  seq_lane_off  [0:1];
  /* R2.1 阶段表（0x0560..0x05DF，16 项 x 32-bit，8 字节步进）：
   *   ROW uop（[15:13] 选表）：[15:0]=cycles、[24:16]=IMEM row；
   *   AGU uop（[12]=1）：[10:0]=src_word、[21:11]=dst_base、
   *     [25:22]=tiles-1、[29:26]=lanes-1、[30]=dual_bank、[31]=tstep128。 */
  logic        seq_stg_en_q;
  logic [31:0] seq_stage [0:15];
  logic [31:0] seq_stage_e;
  logic [15:0] seq_stg_cyc;
  logic [8:0]  seq_stg_row;
  logic [3:0]  seq_stg_tiles_m1;
  logic [3:0]  seq_stg_lanes_m1;
  logic        seq_stg_dual, seq_stg_t128;

  // Host control: start on a write to 0x0000, length on 0x0004.
  // Compatibility with the shared-SPAD top: a write of NUM_CYCLES with bit31
  // set is a single-store packed start ([31] start, [30:17] start row,
  // [15:0] cycles).  This avoids the CVA6 write-buffer folding hazard of two
  // 32-bit stores to the same 8-byte control word (NUM_CYCLES + CTRL) in the
  // host HAL, and lets a multi-segment kernel run each segment from its own
  // start row (same contract as cgra_top's imem_base_q).
  wire packed_start = wr_en && (wr_addr == 17'h0004) && wr_data[31];
  // 序列器发出的内核 start 与主机 packed start 共用同一执行体。
  wire row_start_any = packed_start || seq_row_start;
  wire [31:0] row_start_data = seq_row_start ? seq_row_data : wr_data;
  // Start row presented on this edge (0 for the legacy 0x0000 start write).
  wire [10:0] start_row_w = row_start_any ? row_start_data[30:17] : 11'd0;
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      run_q     <= 1'b0;
      num_cycles <= 16'd64;
      cycle_cnt <= 16'd0;
      done      <= 1'b0;
      busy      <= 1'b0;
    end else begin
      if (wr_en) begin
        if (wr_addr == 17'h0000) begin
          run_q     <= wr_data[0];
          cycle_cnt <= 16'd0;
          done      <= 1'b0;
          busy      <= wr_data[0];
        end else if (wr_addr == 17'h0004) begin
          num_cycles <= wr_data[15:0];
          if (wr_data[31]) begin
            run_q     <= 1'b1;
            cycle_cnt <= 16'd0;
            done      <= 1'b0;
            busy      <= 1'b1;
          end
        end
      end
      if (seq_row_start) begin
        num_cycles <= seq_row_data[15:0];
        run_q      <= 1'b1;
        cycle_cnt  <= 16'd0;
        done       <= 1'b0;
        busy       <= 1'b1;
      end
      if (busy) begin
        if (cycle_cnt >= num_cycles) begin
          busy <= 1'b0;
          done <= 1'b1;
          run_q <= 1'b0;
        end else begin
          cycle_cnt <= cycle_cnt + 16'd1;
        end
      end
    end
  end

  // Performance counters (same register contract as cgra_top):
  //   write 0x0068 bit0 clears; read 0x0100 + 4*idx.
  // Implements the same indices as cgra_top so cgra_util.py can compute
  // utilisation on the tiled array: 0..15 global/instruction counters,
  // 22..37 per-PE active cycles, 38..53 per-PE MAC cycles, 54..56 state ledger.
  // Tiled extensions live in 12/13/16..21/57..64; idx 64 (agu_busy) sits past
  // the 64-entry 0x0100..0x01FC window at 0x0200 (= 0x0100 + 4*64, P4.28).
  logic [31:0] perf_cycles, perf_array_busy, perf_array_runs, perf_inst_issued;
  logic [31:0] perf_dma_busy, perf_dma_beats;
  logic [31:0] perf_inst_nop, perf_inst_mac, perf_inst_mul, perf_inst_ld;
  logic [31:0] perf_inst_st, perf_inst_alu;
  logic [31:0] perf_spad_read, perf_spad_write;
  logic [31:0] perf_state_dma, perf_state_cpu;
  logic [31:0] perf_state_dma_wait;
  logic [31:0] perf_spad_bank_conflict, perf_spad_word_conflict;
  logic [31:0] perf_dma_ar_wait, perf_dma_aw_wait, perf_dma_b_wait;
  logic [31:0] perf_dma_data_wait, perf_dma_starts, perf_dma_words;
  logic [31:0] perf_dma_bursts;
  logic [31:0] perf_imem_writes, perf_mmio_spad_wr, perf_mmio_spad_rd;
  logic [31:0] perf_pe_divergence;
  logic [31:0] perf_agu_ar;    /* AGU 发起的 AXI AR 握手次数（burst 观测） */
  logic [31:0] perf_agu_busy;  /* AGU 引擎忙（g_busy）拍数：索引 64，读 0x0200（P4.28） */
  logic [31:0] perf_bus_busy;  /* AXI 主口在途事务拍数（地址相位+等待+响应全程）：索引 65，读 0x0204（P4.72） */
  logic [31:0] perf_shuf_cycles; /* AGU SPAD shuffle 占用拍数（R1d） */
  logic [15:0][31:0] perf_pe_active, perf_pe_mac;
  // per-tile op / run visibility exported from the tile generate block
  logic [4:0]  tile_op  [0:15];
  logic        tile_run_f [0:15];
  logic [15:0] tile_bank_conf;
  logic [15:0] tile_word_conf;
  /* tile0 的 PE 写脉冲/物理 bank：16 tile 同构，用 tile0 代表全阵列，
   * 给 burst gather 的 R 拍做同 bank 冲突节流（见 g_burst_beat_ok）。 */
  logic        tile0_spad_we, tile0_pe_wbank;
  wire perf_clear = wr_en && (wr_addr == 17'h0068) && wr_data[0];
  /* P4.72 总线事务占用：AXI 主口上存在在途事务（含地址相位等待 arready/awready、
   * 读数据等待、写响应等待）的拍数。读：AR 握手→末拍 R（rlast）握手；
   * 写：AW 握手→B 握手。允许读/写多笔在途（AR 预取队列），用计数跟踪。 */
  wire  bus_ar_hs    = m_axi_arvalid && m_axi_arready;
  wire  bus_rlast_hs = m_axi_rvalid  && m_axi_rready && m_axi_rlast;
  wire  bus_aw_hs    = m_axi_awvalid && m_axi_awready;
  wire  bus_b_hs     = m_axi_bvalid  && m_axi_bready;
  logic [3:0] bus_rd_out_q, bus_wr_out_q;
  wire  bus_active   = (bus_rd_out_q != 4'd0) || (bus_wr_out_q != 4'd0) ||
                       m_axi_arvalid || m_axi_awvalid;
`ifdef PERF_EN
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      bus_rd_out_q <= 4'd0;
      bus_wr_out_q <= 4'd0;
    end else begin
      case ({bus_ar_hs, bus_rlast_hs})
        2'b10:   bus_rd_out_q <= bus_rd_out_q + 4'd1;
        2'b01:   bus_rd_out_q <= bus_rd_out_q - 4'd1;
        default: ;
      endcase
      case ({bus_aw_hs, bus_b_hs})
        2'b10:   bus_wr_out_q <= bus_wr_out_q + 4'd1;
        2'b01:   bus_wr_out_q <= bus_wr_out_q - 4'd1;
        default: ;
      endcase
    end
  end
`endif
  // 16 个 tile 的 op 是否不一致（切片核恒 0 = 真广播同构；非 0 说明有分支/分叉）
  logic pe_div_c;
  always_comb begin
    logic [4:0] ref_op;
    logic have_ref;
    ref_op = 5'h0; have_ref = 1'b0; pe_div_c = 1'b0;
    for (int p = 0; p < 16; p++) begin
      if (tile_run_f[p]) begin
        if (!have_ref) begin ref_op = tile_op[p]; have_ref = 1'b1; end
        else if (tile_op[p] != ref_op) pe_div_c = 1'b1;
      end
    end
  end
`ifdef PERF_EN
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      perf_cycles       <= 32'd0;
      perf_array_busy   <= 32'd0;
      perf_array_runs   <= 32'd0;
      perf_inst_issued  <= 32'd0;
      perf_dma_busy     <= 32'd0;
      perf_dma_beats    <= 32'd0;
      perf_inst_nop     <= 32'd0;
      perf_inst_mac     <= 32'd0;
      perf_inst_mul     <= 32'd0;
      perf_inst_ld      <= 32'd0;
      perf_inst_st      <= 32'd0;
      perf_inst_alu     <= 32'd0;
      perf_spad_read    <= 32'd0;
      perf_spad_write   <= 32'd0;
      perf_state_dma    <= 32'd0;
      perf_state_cpu    <= 32'd0;
      perf_state_dma_wait <= 32'd0;
      perf_spad_bank_conflict <= 32'd0;
      perf_spad_word_conflict <= 32'd0;
      perf_dma_ar_wait  <= 32'd0;
      perf_dma_aw_wait  <= 32'd0;
      perf_dma_b_wait   <= 32'd0;
      perf_dma_data_wait <= 32'd0;
      perf_dma_starts   <= 32'd0;
      perf_dma_words    <= 32'd0;
      perf_dma_bursts   <= 32'd0;
      perf_imem_writes  <= 32'd0;
      perf_mmio_spad_wr <= 32'd0;
      perf_mmio_spad_rd <= 32'd0;
      perf_pe_divergence <= 32'd0;
      perf_agu_ar       <= 32'd0;
      perf_agu_busy     <= 32'd0;
      perf_bus_busy     <= 32'd0;
      perf_shuf_cycles  <= 32'd0;
      for (int p = 0; p < 16; p++) begin
        perf_pe_active[p] <= 32'd0;
        perf_pe_mac[p]    <= 32'd0;
      end
    end else if (perf_clear) begin
      perf_cycles       <= 32'd0;
      perf_array_busy   <= 32'd0;
      perf_array_runs   <= 32'd0;
      perf_inst_issued  <= 32'd0;
      perf_dma_busy     <= 32'd0;
      perf_dma_beats    <= 32'd0;
      perf_inst_nop     <= 32'd0;
      perf_inst_mac     <= 32'd0;
      perf_inst_mul     <= 32'd0;
      perf_inst_ld      <= 32'd0;
      perf_inst_st      <= 32'd0;
      perf_inst_alu     <= 32'd0;
      perf_spad_read    <= 32'd0;
      perf_spad_write   <= 32'd0;
      perf_state_dma    <= 32'd0;
      perf_state_cpu    <= 32'd0;
      perf_state_dma_wait <= 32'd0;
      perf_spad_bank_conflict <= 32'd0;
      perf_spad_word_conflict <= 32'd0;
      perf_dma_ar_wait  <= 32'd0;
      perf_dma_aw_wait  <= 32'd0;
      perf_dma_b_wait   <= 32'd0;
      perf_dma_data_wait <= 32'd0;
      perf_dma_starts   <= 32'd0;
      perf_dma_words    <= 32'd0;
      perf_dma_bursts   <= 32'd0;
      perf_imem_writes  <= 32'd0;
      perf_mmio_spad_wr <= 32'd0;
      perf_mmio_spad_rd <= 32'd0;
      perf_pe_divergence <= 32'd0;
      perf_agu_ar       <= 32'd0;
      perf_agu_busy     <= 32'd0;
      perf_bus_busy     <= 32'd0;
      perf_shuf_cycles  <= 32'd0;
      for (int p = 0; p < 16; p++) begin
        perf_pe_active[p] <= 32'd0;
        perf_pe_mac[p]    <= 32'd0;
      end
    end else begin
      logic [4:0] n_nop, n_mac, n_mul, n_ld, n_st, n_alu;
      if (g_state == G_SHUF) perf_shuf_cycles <= perf_shuf_cycles + 32'd1;
      if (g_busy)            perf_agu_busy   <= perf_agu_busy + 32'd1;
      if (bus_active)        perf_bus_busy   <= perf_bus_busy + 32'd1;
      n_nop = 5'd0; n_mac = 5'd0; n_mul = 5'd0;
      n_ld  = 5'd0; n_st  = 5'd0; n_alu = 5'd0;
      for (int p = 0; p < 16; p++) begin
        if (tile_run_f[p]) begin
          unique case (tile_op[p])
            5'h00:   n_nop = n_nop + 5'd1;
            5'h05, 5'h0D: n_mac = n_mac + 5'd1;
            5'h04:   n_mul = n_mul + 5'd1;
            5'h0E:   n_ld  = n_ld  + 5'd1;
            5'h0F:   n_st  = n_st  + 5'd1;
            default: n_alu = n_alu + 5'd1;
          endcase
          if (tile_op[p] != 5'h00)
            perf_pe_active[p] <= perf_pe_active[p] + 32'd1;
          if (tile_op[p] == 5'h05 || tile_op[p] == 5'h0D)
            perf_pe_mac[p] <= perf_pe_mac[p] + 32'd1;
        end
      end
      perf_cycles <= perf_cycles + 32'd1;
      if (busy)
        perf_array_busy <= perf_array_busy + 32'd1;
      if (start_pulse)
        perf_array_runs <= perf_array_runs + 32'd1;
      if (busy)
        perf_inst_issued <= perf_inst_issued + 32'd16;   // 16 tile fetches/cycle
      if (dma_busy)
        perf_dma_busy <= perf_dma_busy + 32'd1;
      if ((m_axi_rvalid && m_axi_rready) || (m_axi_wvalid && m_axi_wready))
        perf_dma_beats <= perf_dma_beats + 32'd1;
      perf_inst_nop <= perf_inst_nop + {27'd0, n_nop};
      perf_inst_mac <= perf_inst_mac + {27'd0, n_mac};
      perf_inst_mul <= perf_inst_mul + {27'd0, n_mul};
      perf_inst_ld  <= perf_inst_ld  + {27'd0, n_ld};
      perf_inst_st  <= perf_inst_st  + {27'd0, n_st};
      perf_inst_alu <= perf_inst_alu + {27'd0, n_alu};
      perf_spad_read  <= perf_spad_read  + {27'd0, n_ld};
      perf_spad_write <= perf_spad_write + {27'd0, n_st};
      // 互斥状态账本：阵列 > DMA > CPU（与共享 top 同口径）
      if (!busy && dma_busy)
        perf_state_dma <= perf_state_dma + 32'd1;
      else if (!busy && !dma_busy)
        perf_state_cpu <= perf_state_cpu + 32'd1;

      // ---- tiled 补齐的计数（12/13/16..20/55 + 57..63 扩展）----
      if (|tile_bank_conf)
        perf_spad_bank_conflict <= perf_spad_bank_conflict + 32'd1;
      if (|tile_word_conf)
        perf_spad_word_conflict <= perf_spad_word_conflict + 32'd1;
      if (dma_start && (dma_state == DMA_IDLE)) begin
        perf_dma_starts <= perf_dma_starts + 32'd1;
        perf_dma_words  <= perf_dma_words + {16'd0, dma_words};
      end
      if ((m_axi_arvalid && m_axi_arready) || (m_axi_awvalid && m_axi_awready))
        perf_dma_bursts <= perf_dma_bursts + 32'd1;
      if (dma_state == DMA_RD_REQ && !m_axi_arready)
        perf_dma_ar_wait <= perf_dma_ar_wait + 32'd1;
      if (dma_state == DMA_WR_REQ && !m_axi_awready)
        perf_dma_aw_wait <= perf_dma_aw_wait + 32'd1;
      if (dma_state == DMA_WR_RSP && !m_axi_bvalid)
        perf_dma_b_wait <= perf_dma_b_wait + 32'd1;
      if ((dma_state == DMA_RD_DATA && !m_axi_rvalid) ||
          (dma_state == DMA_WR_DATA && m_axi_wvalid && !m_axi_wready))
        perf_dma_data_wait <= perf_dma_data_wait + 32'd1;
      if (!busy && dma_busy &&
          ((dma_state == DMA_RD_REQ && !m_axi_arready) ||
           (dma_state == DMA_WR_REQ && !m_axi_awready) ||
           (dma_state == DMA_WR_RSP && !m_axi_bvalid) ||
           (dma_state == DMA_RD_DATA && !m_axi_rvalid) ||
           (dma_state == DMA_WR_DATA && m_axi_wvalid && !m_axi_wready)))
        perf_state_dma_wait <= perf_state_dma_wait + 32'd1;
      if (host_imem_we || dma_imem_we)
        perf_imem_writes <= perf_imem_writes + 32'd1;
      if (host_spad_we)
        perf_mmio_spad_wr <= perf_mmio_spad_wr + 32'd1;
      if (host_spad_re)
        perf_mmio_spad_rd <= perf_mmio_spad_rd + 32'd1;
      if (busy && pe_div_c)
        perf_pe_divergence <= perf_pe_divergence + 32'd1;
      if (g_busy && m_axi_arvalid && m_axi_arready)
        perf_agu_ar <= perf_agu_ar + 32'd1;
    end
  end
`else
  // PERF_EN=0: keep the register contract readable (all zero) without any
  // counter flops or increment logic in the synthesized netlist.
  always_comb begin
    perf_cycles = 32'd0;
    perf_array_busy = 32'd0;
    perf_array_runs = 32'd0;
    perf_inst_issued = 32'd0;
    perf_dma_busy = 32'd0;
    perf_dma_beats = 32'd0;
    perf_inst_nop = 32'd0;
    perf_inst_mac = 32'd0;
    perf_inst_mul = 32'd0;
    perf_inst_ld = 32'd0;
    perf_inst_st = 32'd0;
    perf_inst_alu = 32'd0;
    perf_spad_read = 32'd0;
    perf_spad_write = 32'd0;
    perf_state_dma = 32'd0;
    perf_state_cpu = 32'd0;
    perf_state_dma_wait = 32'd0;
    perf_spad_bank_conflict = 32'd0;
    perf_spad_word_conflict = 32'd0;
    perf_dma_ar_wait = 32'd0;
    perf_dma_aw_wait = 32'd0;
    perf_dma_b_wait = 32'd0;
    perf_dma_data_wait = 32'd0;
    perf_dma_starts = 32'd0;
    perf_dma_words = 32'd0;
    perf_dma_bursts = 32'd0;
    perf_imem_writes = 32'd0;
    perf_mmio_spad_wr = 32'd0;
    perf_mmio_spad_rd = 32'd0;
    perf_pe_divergence = 32'd0;
    perf_agu_ar = 32'd0;
    perf_agu_busy = 32'd0;
    perf_bus_busy = 32'd0;
    for (int p = 0; p < 16; p++) begin
      perf_pe_active[p] = 32'd0;
      perf_pe_mac[p] = 32'd0;
    end
  end
`endif
  assign cycle_o = cycle_cnt;
  assign irq_o   = done;
  // DMA write port into the private SPAD arrays (one tile/bank/word per beat).
  logic        host_dma_we;
  logic [3:0]  host_dma_tile;
  logic        host_dma_bank;
  logic [5:0]  host_dma_word;
  logic [31:0] host_dma_data;
  logic        g_dpair_we;      // burst gather dpair：一拍写同一 tile 的双 bank
  logic [5:0]  g_dpair_word;
  wire         g_const_bcast;   // AGU const gather：同一 (bank,word) 写全部 16 tile
  /* AGU SPAD shuffle（addr_mode=2，R1d）：读 SPAD → 一级寄存 → 写 SPAD。
   * 声明放在 host_dma_* 之前，避免 Verilator 5.05 的先引用后声明错误。 */
  logic        g_shuf_we, g_shuf_pair_we;
  logic [31:0] shuf_data_q, shuf_data_hi_q;
  logic [11:0] shuf_dst_q;
  /* R2.2 BFP（per-tile 动态归一化移位）：cmul 后对每 tile 的 word 0..15 求
   * max|v|、算 sh = (bl>0) ? 13-bl : 0、按 ph_fx_lshift 语义原地回写，
   * 移位量经 0x05E0..0x05EF 回读（每字节一个 tile，signed 8-bit）。 */
  logic        bfp_we;
  logic [31:0] bfp_wdata_q;
  logic [3:0]  bfp_wt_q;
  logic [5:0]  bfp_ww_q;
  logic signed [7:0] bfp_sh_q [0:15];

  // DMA write port into the per-tile IMEMs (RAM -> IMEM program load).
  // 一个 64-bit beat 写一个 IMEM 槽：beat k 落在 tile k%16、row base+k/16。
  logic        dma_imem_we;
  logic [3:0]  dma_imem_tile;
  logic [8:0]  dma_imem_addr;
  logic [63:0] dma_imem_data;

  // DMA read port into the private SPAD arrays (SPAD -> RAM direction).
  logic [11:0] dma_rd_word;    // flat word the engine wants to read
  logic [31:0] dma_rd_data;

  assign host_dbg_rdata  = tile_dbg_rd[host_dbg_tile[3:2]][host_dbg_tile[1:0]];
  assign host_spad_rdata = tile_host_rd[host_spad_tile[3:2]][host_spad_tile[1:0]];
  // dma_rd_word is a flat index: [10:7] tile, [6] bank, [5:0] word.
  // tile_dma_rd is [row][col] with tile = row*4 + col, so row = tile[3:2]
  // (bits 9:8 of the flat index) and col = tile[1:0] (bits 8:7).

  // One-hot write strobes per tile (bit i = tile i).
  always_comb begin
    dma_we_oh  = 16'd0;
    mmio_we_oh = 16'd0;
    imem_we_oh = 16'd0;
    dbg_we_oh  = 16'd0;
    dma_imem_we_oh = 16'd0;
    if (g_const_bcast) dma_we_oh = 16'hFFFF;   // AGU 常量 gather：16 tile 同写
    else if (g_dpair_we) dma_we_oh[g_dp_tile_sel] = 1'b1;
    else if (g_burst_pair) begin
      if (g_tl_valid) dma_we_oh[g_tl_q[3:0]] = 1'b1;
      if (g_th_valid) dma_we_oh[g_th_q[3:0]] = 1'b1;
    end else if (host_dma_we) dma_we_oh[host_dma_tile] = 1'b1;
    if (host_spad_we) begin
      if (host_spad_bcast) mmio_we_oh = 16'hFFFF;   // 常量广播：16 个 tile 同写
      else                 mmio_we_oh[host_spad_tile] = 1'b1;
    end
    if (host_imem_we) begin
      if (host_imem_bcast) imem_we_oh = 16'hFFFF;   /* IMEM 广播装载：16 tile 同写 */
      else                 imem_we_oh[host_imem_tile] = 1'b1;
    end
    if (host_dbg_we)   dbg_we_oh[host_dbg_tile]   = 1'b1;
    if (dma_imem_we) begin
      if (dma_imem_bcast) dma_imem_we_oh = 16'hFFFF;
      else                dma_imem_we_oh[dma_imem_tile] = 1'b1;
    end
  end
  // Simulation observability: pack the copy-engine state so the SoC testbench
  // can print it without reaching into hierarchy.
  // [31:29] state, [28:24] beat, [23:19] len, [18:11] left,
  // [10:7] skid, [6] rready, [5] rvalid, [4] rlast, [3] done
  // [31:16] host_spad_rdata low half, [15] re, [14:11] tile, [10] bank, [9:4] word
  // [31] we, [30:27] tile, [26] bank, [25:20] word, [19:0] unused,
  // data is not packed (it would not fit); watch it in the trace instead.
  // [31] dma_we, [30:27] dma_tile, [26:23] dma_bank_word[5:2]... keep it simple:
  // expose the resolved write strobes so the testbench can confirm routing.
  typedef enum logic [2:0] {
    DMA_IDLE   = 3'd0,
    DMA_RD_REQ = 3'd1,   // drive AR until accepted
    DMA_RD_DATA= 3'd2,   // accept R beats until RLAST
    DMA_WR_REQ = 3'd3,   // drive AW until accepted
    DMA_WR_DATA= 3'd4,   // drive W beats, WLAST on the final one
    DMA_WR_RSP = 3'd5,   // wait for B
    DMA_RD_DRAIN = 3'd6  // let the skid buffer empty before reporting done
  } dma_state_e;

  dma_state_e  dma_state;
  logic        dma_done_q;
  logic [3:0]  skid_cnt;

  // Simulation observability: copy-engine status.
  // [8:6] state, [5] wvalid, [4] rvalid, [3] done, [2:0] skid count
  assign dbg_o = {23'b0, dma_state, m_axi_wvalid, m_axi_rvalid, dma_done_q, skid_cnt[2:0]};

  // Simple host readback: control/status + perf window (0x100 + 4*idx).
  always_comb begin
    if (rd_addr == 17'h0000)
      rd_data = {32'b0, cycle_cnt, 13'b0, 1'b0, done, busy};
    else if (rd_addr == 17'h0004)
      /* 与 start 写同地址的状态读回：t_run_row_impl 写 0x0004 后轮询这里，
       * 同地址 store→load 保序，不再需要 fence（CVA6 NR_NI 规则为空，
       * 不同地址的 load 可越过 pending store）。 */
      rd_data = {62'b0, done, busy};
    else if (rd_addr == 17'h0008)
      rd_data = {48'b0, cycle_cnt};
    else if (rd_addr == 17'h0400)
      rd_data = {62'b0, g_done_q, g_busy};
    else if (rd_addr == 17'h0540)
      /* 小层序列器：同地址 store→load 保序，主机写描述符后直接读这里轮询。 */
      rd_data = {62'b0, seq_done_q, seq_busy_q};
    else if ((rd_addr >= 17'h0600) && (rd_addr < 17'h0700))
      rd_data = {48'b0, seq_uprog[(rd_addr - 17'h0600) >> 3]};
    else if (rd_addr == 17'h0704)
      rd_data = {16'b0, fft_errcode_q[7:0], fft_state_q, 1'b0,
                 fft_error_q, fft_done_q, fft_busy_q};
    else if (rd_addr == 17'h0708) rd_data = fft_src_q;
    else if (rd_addr == 17'h070C) rd_data = fft_dst_q;
    else if (rd_addr == 17'h0710) rd_data = {fft_symstride_q, fft_nsym_q};
    else if (rd_addr == 17'h0714)
      rd_data = {4'b0, fft_tilebase_q, fft_uopcnt_q, fft_outstride_q};
    else if (rd_addr == 17'h0718) rd_data = fft_errcode_q;
    else if (rd_addr == 17'h071C) rd_data = fft_cyclecnt_q;
    else if (rd_addr == 17'h0548)
      rd_data = {16'b0, {10'b0, seq_lane_off[0]}, seq_mod_cfg[0],
                 seq_tstep_cfg[0]};
    else if (rd_addr == 17'h0550)
      rd_data = {16'b0, {10'b0, seq_lane_off[1]}, seq_mod_cfg[1],
                 seq_tstep_cfg[1]};
    else if (rd_addr == 17'h055C)
      rd_data = {31'b0, seq_stg_en_q};
    else if (rd_addr == 17'h05E0)
      rd_data = {32'b0, bfp_sh_q[3], bfp_sh_q[2], bfp_sh_q[1], bfp_sh_q[0]};
    else if (rd_addr == 17'h05E4)
      rd_data = {32'b0, bfp_sh_q[7], bfp_sh_q[6], bfp_sh_q[5], bfp_sh_q[4]};
    else if (rd_addr == 17'h05E8)
      rd_data = {32'b0, bfp_sh_q[11], bfp_sh_q[10], bfp_sh_q[9], bfp_sh_q[8]};
    else if (rd_addr == 17'h05EC)
      rd_data = {32'b0, bfp_sh_q[15], bfp_sh_q[14], bfp_sh_q[13], bfp_sh_q[12]};
    else if ((rd_addr >= 17'h0560) && (rd_addr < 17'h05E0))
      /* 16 项 x 8 字节：addr[7:3] 在本窗口恰为 12..27，纯位选索引。 */
      rd_data = seq_stage[rd_addr[7:3] - 5'd12];
    else if (rd_addr == 17'h0520 || rd_addr == 17'h0530)
      /* 0x0520/0x0530 的读回：与对应写同地址，保证 store→load 同地址保序，
       * 主机不需要 fence 也能确知 start/预挂命令已被本引擎接收。busy 含
       * 0x0530 预挂队列，保证“最后一笔完成”之前 done 不会误脉冲。 */
      rd_data = {62'b0, g_done_q && !g_cmd_q_valid,
                 g_busy || g_cmd_q_valid};
    else if (rd_addr >= 17'h0100 && rd_addr < 17'h0200) begin
      unique case (rd_addr[7:2])
        6'd0:    rd_data = {32'b0, perf_cycles};
        6'd1:    rd_data = {32'b0, perf_array_busy};
        6'd2:    rd_data = {32'b0, perf_array_runs};
        6'd3:    rd_data = {32'b0, perf_inst_issued};
        6'd4:    rd_data = {32'b0, perf_inst_nop};
        6'd5:    rd_data = {32'b0, perf_inst_mac};
        6'd6:    rd_data = {32'b0, perf_inst_mul};
        6'd7:    rd_data = {32'b0, perf_inst_ld};
        6'd8:    rd_data = {32'b0, perf_inst_st};
        6'd9:    rd_data = {32'b0, perf_inst_alu};
        6'd10:   rd_data = {32'b0, perf_spad_read};
        6'd11:   rd_data = {32'b0, perf_spad_write};
        6'd12:   rd_data = {32'b0, perf_spad_bank_conflict};
        6'd13:   rd_data = {32'b0, perf_spad_word_conflict};
        6'd14:   rd_data = {32'b0, perf_dma_busy};
        6'd15:   rd_data = {32'b0, perf_dma_beats};
        6'd16:   rd_data = {32'b0, perf_dma_ar_wait};
        6'd17:   rd_data = {32'b0, perf_dma_aw_wait};
        6'd18:   rd_data = {32'b0, perf_dma_b_wait};
        6'd19:   rd_data = {32'b0, perf_dma_data_wait};
        6'd20:   rd_data = {32'b0, perf_dma_starts};
        6'd21:   rd_data = {32'b0, perf_shuf_cycles};
        6'd54:   rd_data = {32'b0, perf_state_dma};
        6'd55:   rd_data = {32'b0, perf_state_dma_wait};
        6'd56:   rd_data = {32'b0, perf_state_cpu};
        6'd57:   rd_data = {32'b0, perf_imem_writes};
        6'd58:   rd_data = {32'b0, perf_mmio_spad_wr};
        6'd59:   rd_data = {32'b0, perf_mmio_spad_rd};
        6'd60:   rd_data = {32'b0, perf_dma_words};
        6'd61:   rd_data = {32'b0, perf_dma_bursts};
        6'd62:   rd_data = {32'b0, perf_agu_ar};
        6'd63:   rd_data = {32'b0, perf_pe_divergence};
        default: begin
          if (rd_addr[7:2] >= 6'd22 && rd_addr[7:2] < 6'd38)
            rd_data = {32'b0, perf_pe_active[rd_addr[7:2] - 6'd22]};
          else if (rd_addr[7:2] >= 6'd38 && rd_addr[7:2] < 6'd54)
            rd_data = {32'b0, perf_pe_mac[rd_addr[7:2] - 6'd38]};
          else
            rd_data = 64'b0;
        end
      endcase
    end else if (rd_addr == 17'h0200)
      /* 索引 64：AGU 引擎忙拍数（0x0100 + 4*64；P4.28） */
      rd_data = {32'b0, perf_agu_busy};
    else if (rd_addr == 17'h0204)
      /* 索引 65：AXI 总线事务占用拍数（含地址/等待；0x0100 + 4*65；P4.72） */
      rd_data = {32'b0, perf_bus_busy};
    else
      rd_data = 64'b0;
  end

  // 2D nearest-neighbor links; PE link_out is already registered.
  generate
    for (genvar r = 0; r < N; r++) begin : g_row
      for (genvar c = 0; c < N; c++) begin : g_col
        if (c == 0)
          assign in_w[r][c] = (r == 0) ? din : 32'b0;
        else
          assign in_w[r][c] = link_out[r][c-1];

        if (c == N-1)
          assign in_e[r][c] = 32'b0;
        else
          assign in_e[r][c] = link_out[r][c+1];

        if (r == 0)
          assign in_n[r][c] = 32'b0;
        else
          assign in_n[r][c] = link_out[r-1][c];

        if (r == N-1)
          assign in_s[r][c] = 32'b0;
        else
          assign in_s[r][c] = link_out[r+1][c];
      end
    end
  endgenerate


  // ---------------- AXI4 copy engine (RAM <-> private SPAD) ----------------
  //
  // Protocol obligations this engine satisfies (ARM IHI 0022):
  //   A3.2.1  VALID is asserted without waiting for READY and is held until the
  //           handshake; the payload stays stable while VALID is asserted.
  //   A3.3.1  No VALID depends on the peer READY (no combinational path from
  //           an input to an output).
  //   A3.2.2  The burst runs to completion: the read side accepts beats until
  //           RLAST, the write side drives WLAST on the final beat.  A burst is
  //           never truncated (no early termination).
  //   A5.4    Write data is issued in order, one burst at a time (no
  //           interleaving), so WID is unnecessary.
  //
  // Rate matching: one 64-bit beat carries two 32-bit words while the SPAD has
  // a single write port, so the read path uses a 2-entry skid buffer instead of
  // stalling RREADY (stalling would violate the "accept every beat" rule).
  localparam int SKID_DEPTH = 8;   // four beats in flight, one draining

  // AXI4 constant attributes: INCR bursts of 8-byte beats.
  localparam logic [2:0] AX_SIZE  = 3'b011;   // 2^3 = 8 bytes per beat
  localparam logic [1:0] AX_BURST = 2'b01;    // INCR
  localparam logic [3:0] AX_CACHE = 4'b0010;  // normal, non-cacheable, bufferable
  localparam logic [2:0] AX_PROT  = 3'b000;   // data, secure, unprivileged

  assign m_axi_awid    = 4'd0;
  // m_axi_awsize 由下方 AGU/DMA mux 驱动（burst scatter 用 32-bit beat）
  assign m_axi_awburst = AX_BURST;
  assign m_axi_awcache = AX_CACHE;
  assign m_axi_awprot  = AX_PROT;
  assign m_axi_arid    = 4'd0;
  // m_axi_arsize 由下方 AGU/DMA mux 驱动（burst gather 用 32-bit beat）
  assign m_axi_arburst = AX_BURST;
  assign m_axi_arcache = AX_CACHE;
  assign m_axi_arprot  = AX_PROT;

  logic [31:0] dma_ram_q;      // next RAM byte address
  logic [11:0] dma_word_q;     // next flat SPAD word（dma_tgt=1 时保持为 IMEM 起始行）
  logic [15:0] dma_left_q;     // words still to move（IMEM: 64-bit 槽数）
  logic        dma_dir_q;      // 0 = RAM->SPAD, 1 = SPAD->RAM
  logic        dma_tgt_q;      // 0 = SPAD, 1 = IMEM
  logic [8:0]  dma_len_q;      // beats in the current burst
  logic [8:0]  dma_beat_q;     // beats already handshaked in this burst
  logic [15:0] dma_slot_q;     // IMEM: 已写的槽序号（跨 burst 连续，不随 burst 清零）

  assign dma_busy = (dma_state != DMA_IDLE);
  assign dma_done = dma_done_q;

  // 线性 DMA 的 AXI 驱动（与地址生成引擎在端口处 mux）
  logic        dma_arvalid, dma_awvalid, dma_wvalid, dma_bready, dma_rready;
  logic [31:0] dma_araddr, dma_awaddr;
  logic [7:0]  dma_arlen, dma_awlen, dma_wstrb;
  logic [63:0] dma_wdata;
  logic        dma_wlast;

  // ---------------- read path skid buffer ----------------
  // Two 32-bit word slots fed by the 64-bit R channel.  `skid_cnt` is the number
  // of valid words queued; the SPAD drains one per cycle.
  logic [31:0] skid_mem [0:SKID_DEPTH-1];
  logic [3:0]  skid_wr, skid_rd;
  logic [11:0] dma_wr_word_q;   // SPAD word the drained data lands in
  logic [11:0] dma_rd_addr_q;   // SPAD address presented to the registered bank
  logic        skid_drain;

  // RREADY is high whenever the buffer can take a full beat (two words).  It is
  // derived from local state only, never from the peer's RVALID.
  logic skid_room;
  assign skid_room    = (skid_cnt <= 4'd4);
  // IMEM 目标按 64-bit 槽直写，不经过 skid（每 beat 就是一个槽）。
  assign dma_rready = (dma_state == DMA_RD_DATA) && (dma_tgt_q || skid_room);

  // ---------------- write path pack buffer ----------------
  // SPAD is read one word per cycle; two words are packed into each 64-bit beat.
  logic [63:0] pack_q;
  logic        pack_half_q;    // low word captured, waiting for the high word
  logic        pack_full_q;    // both halves captured, beat ready to offer
  // Write-direction micro-phases.  The SPAD bank registers its output, and the
  // address itself is registered too, so a word takes two cycles from address
  // to data.  The phases make that latency explicit instead of guessing:
  //   0 wait for W0, 1 capture W0 + present W1, 2 wait for W1,
  //   3 capture W1, 4 offer the beat, 5 wait for WREADY.
  logic [2:0]  wr_ph_q;

  // Burst beats for the next request: 2 words per beat, at most 32 beats, and
  // never across a 4 KiB boundary (AXI4 rule).
  logic [8:0] dma_len_c;
  always_comb begin
    logic [15:0] to4k, words, beats;
    to4k  = (16'd4096 - {4'b0, dma_ram_q[11:0]}) >> 3;
    words = dma_left_q;
    if (dma_tgt_q)
      beats = words;                    // IMEM: 每个 beat 搬一个 64-bit 槽
    else
      beats = (words + 16'd1) >> 1;     // SPAD: 每 beat 两个字
    if (beats > 16'd32) beats = 16'd32;
    if (beats > to4k)   beats = to4k;
    if (beats == 16'd0) beats = 16'd1;
    dma_len_c = beats[8:0];
  end

  // SPAD write port driven by the skid buffer drain (RAM -> SPAD direction).
  assign skid_drain    = (skid_cnt != 4'd0);
  logic [31:0] g_wdata;   // 地址生成引擎的写数据（组合，见下文引擎段）
  // 写口两个来源：线性 DMA 的 skid 排空、地址生成引擎的单字写。
  // 两者同一时刻只会有一个在跑（HAL 侧串行；RTL 侧由 g_busy 优先）。
  assign host_dma_we   = bfp_we | g_wr_en | skid_drain | g_shuf_we;
  // The skid buffer holds DATA only; the destination index advances separately
  // in dma_wr_word_q so each drained word lands in the next SPAD slot.
  assign host_dma_tile = bfp_we ? bfp_wt_q
                       : g_wr_en ? g_dword[10:7]
                       : (g_shuf_we ? shuf_dst_q[10:7] : dma_wr_word_q[10:7]);
  assign host_dma_bank = bfp_we ? 1'b0
                       : g_wr_en ? ((g_dpair_q || g_dp_new) ? 1'b0 : g_dword[6])
                       : (g_shuf_we ? shuf_dst_q[6] : dma_wr_word_q[6]);
  assign host_dma_word = bfp_we ? bfp_ww_q
                       : g_wr_en ? ((g_dpair_q || g_dp_new) ? g_dpair_word
                                                            : g_dword[5:0])
                       : (g_shuf_we ? shuf_dst_q[5:0] : dma_wr_word_q[5:0]);
  assign host_dma_data = bfp_we ? bfp_wdata_q
                       : g_wr_en ? g_wdata
                       : (g_shuf_we ? shuf_data_q : skid_mem[skid_rd[2:0]]);
  /* 64-bit beat 的高 32 位（pair 模式下写到 th tile / 或 shuffle 的 bank1）。 */
  wire [31:0] host_dma_data_hi = g_burst_pair ? m_axi_rdata[63:32]
                                : (g_shuf_pair_we ? shuf_data_hi_q : 32'd0);

  // The write direction reads one word per cycle; the bank output is registered,
  // so the engine presents the address one cycle before consuming the data.
  // The bank output is registered, so the address must lead the data by one
  // cycle: dma_rd_addr_q is what the bank sees now, dma_word_q is the word whose
  // data is available this cycle.  Both advance once per packed word.
  // dma_rd_word is driven in the AGU section (g_rd_word_c mux).

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      dma_state    <= DMA_IDLE;
      dma_ram_q    <= 32'd0;
      dma_word_q   <= 12'd0;
      dma_left_q   <= 16'd0;
      dma_dir_q    <= 1'b0;
      dma_tgt_q    <= 1'b0;
      dma_len_q    <= 9'd0;
      dma_beat_q   <= 9'd0;
      dma_slot_q   <= 16'd0;
      dma_done_q   <= 1'b0;
      dma_imem_we  <= 1'b0;
      dma_imem_tile<= 4'd0;
      dma_imem_addr<= 9'd0;
      dma_imem_data<= 64'd0;
      dma_wr_word_q<= 12'd0;
      dma_rd_addr_q<= 12'd0;
      skid_wr      <= 4'd0;
      skid_rd      <= 4'd0;
      skid_cnt     <= 4'd0;
      pack_q       <= 64'd0;
      pack_half_q  <= 1'b0;
      pack_full_q  <= 1'b0;
      wr_ph_q      <= 3'd0;
      dma_awvalid<= 1'b0;
      dma_wvalid <= 1'b0;
      dma_arvalid<= 1'b0;
      dma_bready <= 1'b0;
      dma_awaddr <= 32'd0;
      dma_awlen  <= 8'd0;
      dma_wdata  <= 64'd0;
      dma_wlast  <= 1'b0;
      dma_wstrb  <= 8'hFF;
      dma_araddr <= 32'd0;
      dma_arlen  <= 8'd0;
    end else begin
      dma_imem_we <= 1'b0;
      // ---- skid buffer drain (one word per cycle into the SPAD) ----
      // Skipped on the start cycle so the load below is not overwritten.
      if (skid_drain && !(dma_start && (dma_state == DMA_IDLE))) begin
        skid_rd       <= skid_rd + 4'd1;
        skid_cnt      <= skid_cnt - 4'd1;
        dma_wr_word_q <= dma_wr_word_q + 12'd1;
      end

      if (dma_start && (dma_state == DMA_IDLE)) begin
        dma_ram_q   <= dma_ram_addr;
        dma_word_q  <= dma_word;
        dma_wr_word_q <= dma_word;   // load here, next to dma_word_q
        dma_left_q  <= dma_words;
        dma_dir_q   <= dma_dir;
        dma_tgt_q   <= dma_tgt;
        dma_done_q  <= 1'b0;
        dma_beat_q  <= 9'd0;
        dma_slot_q  <= 16'd0;
        skid_wr     <= 4'd0;
        skid_rd     <= 4'd0;
        skid_cnt    <= 4'd0;
        pack_half_q <= 1'b0;
        pack_full_q <= 1'b0;
        wr_ph_q     <= 3'd0;
        if (dma_words == 16'd0) begin
          dma_state  <= DMA_IDLE;
          dma_done_q <= 1'b1;
        end else begin
          dma_state <= dma_dir ? DMA_WR_REQ : DMA_RD_REQ;
        end
      end else begin
        unique case (dma_state)
          // ---------------- AR ----------------
          DMA_RD_REQ: begin
            // VALID is driven from the state alone; it does not look at ARREADY.
            dma_arvalid <= 1'b1;
            dma_araddr  <= dma_ram_q;
            dma_arlen   <= dma_len_c[7:0] - 8'd1;
            if (dma_arvalid && m_axi_arready) begin
              dma_arvalid <= 1'b0;
              dma_len_q     <= dma_len_c;
              dma_beat_q    <= 9'd0;
              dma_state     <= DMA_RD_DATA;
            end
          end
          // ---------------- R ----------------
          DMA_RD_DATA: begin
            if (m_axi_rvalid && dma_rready) begin
              dma_beat_q <= dma_beat_q + 9'd1;
              if (m_axi_rlast) begin
                logic [15:0] moved;
                moved = dma_tgt_q ? {7'd0, dma_len_q}
                                  : ({7'd0, dma_len_q} << 1);
                dma_ram_q <= dma_ram_q + ({23'd0, dma_len_q} << 3);
                if (dma_left_q <= moved) begin
                  dma_left_q <= 16'd0;
                  if (dma_tgt_q) begin
                    // IMEM 直写没有 skid 缓冲，最后一拍写完即可报完成。
                    dma_state  <= DMA_IDLE;
                    dma_done_q <= 1'b1;
                  end else begin
                    // the skid buffer may still hold the last beat's words: drain
                    // them before the host is told the transfer is complete
                    dma_state  <= DMA_RD_DRAIN;
                  end
                end else begin
                  dma_left_q <= dma_left_q - moved;
                  dma_state  <= DMA_RD_REQ;
                end
              end
              if (dma_tgt_q) begin
                // 一个 64-bit beat 直接写一个 IMEM 槽：槽 k -> tile k%16,
                // row = 起始行 + k/16（与 MMIO 自动推进的槽序一致）。
                // 槽序号必须跨 burst 连续（dma_beat_q 每个 burst 会清零）。
                // bcast：一个 beat 是一整行（16 tile 同数据），只推进 row。
                dma_imem_we   <= 1'b1;
                dma_imem_tile <= dma_slot_q[3:0];
                if (dma_imem_bcast)
                  dma_imem_addr <= dma_word_q[8:0] + dma_slot_q[8:0];
                else
                  dma_imem_addr <= dma_word_q[8:0] + dma_slot_q[15:4];
                dma_imem_data <= m_axi_rdata;
                dma_slot_q    <= dma_slot_q + 16'd1;
              end else begin
                // Both halves of the beat enter the skid buffer in one cycle; the
                // drain logic above removes one per cycle, so the buffer absorbs
                // the 2:1 rate difference.
                // wrap the second slot explicitly: skid_wr=7 must fold to 0
                skid_mem[skid_wr[2:0]]                    <= m_axi_rdata[31:0];
                skid_mem[(skid_wr[2:0] + 3'd1) & 3'd7]    <= m_axi_rdata[63:32];
                skid_wr   <= skid_wr + 4'd2;
                // push adds two words; if the drain also fired this cycle, its
                // decrement must be folded in because this assignment wins.
                skid_cnt  <= skid_cnt + 4'd2 - (skid_drain ? 4'd1 : 4'd0);
              end
            end
          end
          // ---------------- AW ----------------
          DMA_WR_REQ: begin
            dma_awvalid <= 1'b1;
            dma_awaddr  <= dma_ram_q;
            dma_awlen   <= dma_len_c[7:0] - 8'd1;
            if (dma_awvalid && m_axi_awready) begin
              dma_awvalid <= 1'b0;
              dma_wvalid  <= 1'b0;
              dma_len_q     <= dma_len_c;
              dma_beat_q    <= 9'd0;
              pack_half_q   <= 1'b0;
              pack_full_q   <= 1'b0;
              // present W0 now; its data arrives two cycles later (phase 1)
              dma_rd_addr_q <= dma_word_q;
              dma_word_q    <= dma_word_q + 12'd1;
              wr_ph_q       <= 3'd0;
              dma_state     <= DMA_WR_DATA;
            end
          end
          // ---------------- W ----------------
          // A 64-bit beat needs words W0 and W1.  Each word costs two cycles
          // because both the address and the bank output are registered, so the
          // beat is assembled over four phases before it is offered.
          DMA_WR_DATA: begin
            unique case (wr_ph_q)
              3'd0: begin
                // address W0 was presented at the AW handshake; the bank is
                // registering it during this cycle
                wr_ph_q <= 3'd1;
              end
              3'd1: begin
                // dma_rd_data now carries W0
                pack_q[31:0]  <= dma_rd_data;
                dma_rd_addr_q <= dma_word_q;          // present W1
                dma_word_q    <= dma_word_q + 12'd1;
                wr_ph_q       <= 3'd2;
              end
              3'd2: begin
                // waiting for the registered output of W1
                wr_ph_q <= 3'd3;
              end
              3'd3: begin
                // dma_rd_data now carries W1: the beat is complete
                pack_q[63:32] <= dma_rd_data;
                wr_ph_q       <= 3'd4;
              end
              3'd4: begin
                dma_wdata  <= pack_q;
                dma_wlast  <= (dma_beat_q + 9'd1 >= dma_len_q);
                // 最后一个 beat 若只剩单数字（dma_left_q 为奇数），高半字是
                // SPAD 里的无效数据，用 WSTRB 屏蔽，避免多写一个字。
                dma_wstrb  <= (dma_left_q[0] && (dma_beat_q + 9'd1 >= dma_len_q))
                                ? 8'h0F : 8'hFF;
                dma_wvalid <= 1'b1;
                wr_ph_q      <= 3'd5;
              end
              default: begin
                // phase 5: hold WVALID until the beat is accepted
                if (dma_wvalid && m_axi_wready) begin
                  dma_wvalid <= 1'b0;
                  dma_beat_q   <= dma_beat_q + 9'd1;
                  if (dma_beat_q + 9'd1 >= dma_len_q) begin
                    dma_bready <= 1'b1;
                    dma_state    <= DMA_WR_RSP;
                  end else begin
                    // start the next beat: present its first word
                    dma_rd_addr_q <= dma_word_q;
                    dma_word_q    <= dma_word_q + 12'd1;
                    wr_ph_q       <= 3'd0;
                  end
                end
              end
            endcase
          end
          // ---------------- drain ----------------
          DMA_RD_DRAIN: begin
            // one word leaves the skid buffer per cycle; done only when empty
            if (skid_cnt == 4'd0) begin
              dma_state  <= DMA_IDLE;
              dma_done_q <= 1'b1;
            end
          end
          // ---------------- B ----------------
          DMA_WR_RSP: begin
            if (m_axi_bvalid && dma_bready) begin
              logic [15:0] moved;
              moved = {7'd0, dma_len_q} << 1;   // words in this burst
              dma_bready <= 1'b0;
              dma_ram_q    <= dma_ram_q + ({23'd0, dma_len_q} << 3);
              if (dma_left_q <= moved) begin
                dma_left_q <= 16'd0;
                dma_state  <= DMA_IDLE;
                dma_done_q <= 1'b1;
              end else begin
                dma_left_q <= dma_left_q - moved;
                dma_state  <= DMA_WR_REQ;
              end
            end
          end
          default: dma_state <= DMA_IDLE;
        endcase
      end
    end
  end

  // ================================================================
  // 地址生成拷贝引擎（CGRA 自己整理数据）
  //
  // 线性 DMA 只能把 RAM 连续段搬到 SPAD 连续段；LDPC 一层的数据在 RAM 里
  // 是“按列存、每列再循环移位”的散点（post[col*80 + (r+sh)%80]、
  // msg[lbase + r*deg + k]），过去只能由 CPU 逐字装配（pack/unpack）。
  // 本引擎把地址计算搬进 CGRA：主机只给一张 lane 表 + 几个步进参数，
  // 硬件自己算出每个字的源地址，直接写进对应 tile 的私有 SPAD（gather），
  // 或反向搬回（scatter）。CPU 不再碰数据。
  //
  // 寄存器（CGRA 窗口，0x0400 起，避开 perf 的 0x100..0x1FF）：
  //   0x0400 G_CTRL  W[0]=start [1]=dir(0 gather,1 scatter)  R[0]=busy [1]=done
  //   0x0404 G_SRC   RAM 字节地址（数组基址，4 字节对齐；32 位单写）
  //   0x0408 G_TILES+G_LANES 64 位：lo=G_TILES tile 数（1..16）
  //                                hi=G_LANES 每 tile lane 数（1..32）
  //   0x0410 G_TSTEP+G_MOD   64 位：lo=G_TSTEP tile 递增量（字）
  //                                hi=G_MOD 取模值（0=不取模；LDPC post 用 80）
  //   0x0418 G_TDST+G_DSTB   64 位：lo=G_TDST SPAD 侧每 tile 步进（字，通常 128）
  //                                hi=G_DSTB SPAD 侧基址偏移（字）
  //   0x0420+8l     64 位 lane 项：
  //                 lo e0: [31]=const 标志 [30:16]=const 值 [15:0]=源偏移（字）
  //                 hi e1: [15:0]=移位 [31:16]=目标偏移（字）
  //   （成对寄存器必须一次 64 位写：CVA6 写缓冲会把同一 8 字节字上的两次
  //     32 位写折叠成一个 64 位写，若按单寄存器解码会丢掉高半边的寄存器。）
  // 每个 (tile t, lane l) 一个字：
  //   x   = t*G_TSTEP + shift[l];  x = G_MOD ? x % G_MOD : x
  //   src = G_SRC/4 + src_off[l] + x
  //   dst = t*G_TDST + G_DSTB + dst_off[l]
  // gather：读 RAM[src] → 写 SPAD[dst]；const lane 直接写常数、不读内存。
  // scatter：读 SPAD[dst] → 写 RAM[src]（单字 beat，wstrb 选高低半）。
  // ================================================================
  logic [31:0] g_src_q;
  logic [15:0] g_tiles_q, g_lanes_q, g_tstep_q, g_mod_q, g_tdst_q, g_dstbase_q;
  // 本次 run 实际使用的 TSTEP/MOD：0x0438 的“一次写启动”把 TSTEP/MOD 与
  // start 放在同一个 64 位字里（见下），start 当拍从这里锁存；走旧的
  // 0x0400 启动时才取 0x0410 的常驻值。这样 TSTEP→start 不再需要主机
  // 侧的 fence 保序（两次 MMIO 写换成一次）。
  logic [15:0] g_tstep_r, g_mod_r;
  // lane 表按 64-bit 打包（host 写入格式不变）：
  //   [15:0] src_off, [31] const, [30:16] cval, [47:32] shift, [63:48] dst_off
  // 读口只做一次 64-bit 索引，避免 g_li_q 同时驱动 5 个大 mux。
  logic [63:0] g_lane [0:31];

  // ---------------- FFT 描述符（0x0700 段，P2-RTL-SPEC §4） ----------------
  // R1b 骨架：寄存器 + 32x32-bit uop RAM 可读写；FSM 先只支持 END（其余 op 置
  // error=3 not-implemented）。执行路径在 R1c 接入 AGU/阵列，不改变现有逻辑。
  wire         fft_start_pulse = wr_en && (wr_addr == 17'h0700) && wr_data[0];
  wire         fft_abort_pulse = wr_en && (wr_addr == 17'h0700) && wr_data[1];
  logic        fft_busy_q, fft_done_q, fft_error_q;
  logic [2:0]  fft_state_q;
  logic [31:0] fft_src_q, fft_dst_q, fft_cyclecnt_q, fft_errcode_q;
  logic [15:0] fft_nsym_q, fft_symstride_q, fft_outstride_q;
  logic [7:0]  fft_uopcnt_q;
  logic [3:0]  fft_tilebase_q;
  logic [31:0] fft_uop [0:15];

  // 主机侧一律按 64 位字写（见 runtime HAL）：CVA6 写缓冲会把同一 8 字节字
  // 上的两个相邻 32 位写折叠成一次 64 位写（wt_dcache_wbuffer 的 toSize64），
  // 只认低 32 位的单寄存器解码会丢掉高半边的那个寄存器（实测：MOD/DSTB 丢失，
  // scatter 用了上一次 post 配置的 residue）。所以成对参数走 64 位打包字：
  //   0x0404  G_SRC   （单独 32 位写）
  //   0x0408  {G_LANES[47:32], G_TILES[15:0]}
  //   0x0410  {G_MOD  [47:32], G_TSTEP[15:0]}
  //   0x0418  {G_DSTB [47:32], G_TDST [15:0]}
  //   0x0420+8l {e1[63:32], e0[31:0]}  e0=[31]const [30:16]cval [15:0]src_off
  //                                    e1=[31:16]dst_off [15:0]shift
  integer gwi;
  logic g_run_finish;   /* 本拍结束当前 run（下面 assign，用于 lane 自动步进） */
  logic [5:0]  g_lbase_q;/* lane 基址：start 时由 CTRL[11:6] 装入，run 从它起取 lanes_q 条 */
  logic [5:0]  g_lend_q; /* 最后一个 lane 的索引（lbase + lanes - 1） */
  logic        g_step_q; /* CTRL[14]：run 完成后所用 lane 的 shift +16 mod 80 */
  /* 0x0530 预挂命令队列（深度 1）：主机可以把同 bank 的 S(c-1) 与
   * G(c+1) 连续下发，第二笔写入 0x0530，当前 run 完成当拍硬件自动接续，
   * 主机只在两笔都完成后轮询一次 0x0520。队列项捕获启动所需的全部配置
   * （SRC/TSTEP/MOD/bank/tiles/lanes/tdst），避免写 0x0530 时改动正在
   * 运行的第一笔的全局配置寄存器。声明放在 config always_ff 之前：
   * Verilator 5.05 按 IEEE 1800-2023 6.5 拒绝先引用后声明。 */
  logic        g_cmd_q_valid;
  logic [63:0] g_cmd_q_word;
  logic [31:0] g_cmd_q_src;
  logic [15:0] g_cmd_q_tstep, g_cmd_q_mod, g_cmd_q_tdst;
  logic [15:0] g_cmd_q_dstbase, g_cmd_q_tiles, g_cmd_q_lanes;
  always_ff @(posedge clk or negedge rst_n) begin
      if (!rst_n) begin
        g_src_q <= 32'd0; g_tiles_q <= 16'd1; g_lanes_q <= 16'd1;
        g_tstep_q <= 16'd1; g_mod_q <= 16'd0; g_tdst_q <= 16'd128;
        g_tstep_r <= 16'd1; g_mod_r <= 16'd0;
        g_dstbase_q <= 16'd0;
        pe_bank_flip <= 1'b0;
        pe_flip32 <= 1'b0;
        for (gwi = 0; gwi < 32; gwi++)
          g_lane[gwi] <= 64'd0;
        /* FFT 描述符配置寄存器（与写译码同一 always_ff，避免多驱动）。
         * busy/done/error/state/cycle_cnt 由独立 FSM 驱动。 */
        fft_src_q <= 32'd0; fft_dst_q <= 32'd0;
        fft_nsym_q <= 16'd0; fft_symstride_q <= 16'd0; fft_outstride_q <= 16'd0;
        fft_uopcnt_q <= 8'd0; fft_tilebase_q <= 4'd0;
        for (int fi = 0; fi < 16; fi++) fft_uop[fi] <= 32'd0;
      end else begin
      if (wr_en) begin
        if (wr_addr == 17'h0528) begin
          pe_bank_flip <= wr_data[0];
          pe_flip32    <= wr_data[1];
        end else if ((wr_addr == 17'h0004) && wr_data[27]) begin
          /* packed row start 的可选 bank 控制：bit27=apply、bit16=bank、
           * bit26=flip32。启动内核同拍切 PE bank/mode，省掉每 c 一次 0x0528
           * 写；bit27=0 的旧启动（stub/run_row）保持 0x0528 原语义不变。 */
          pe_bank_flip <= wr_data[16];
          pe_flip32    <= wr_data[26];
        end
        if (wr_addr == 17'h0404) g_src_q <= wr_data[31:0];
        else if (wr_addr == 17'h0400 || wr_addr == 17'h0520) begin
          /* 64 位 start（gather_run_lb）：高 32 位携带本次 SRC 与低半不同才
           * 更新；相同的半字是旧 32 位 CTRL 写被 SoC 复制的结果，不更新。
           * 0x0438 是“配置+启动”合并字：高半同样是 SRC。 */
          if (wr_data[63:32] != wr_data[31:0])
            g_src_q <= wr_data[63:32];
          /* CTRL[4]=bank apply：启动同拍按 CTRL[3] 更新 DSTB bit6（存在
           * g_dstbase_q 里，地址路径无额外组合门）。旧主机不置 bit4，仍用
           * 0x0418 写 DSTB 的旧语义。 */
          if (wr_data[0] && wr_data[4])
            g_dstbase_q <= {g_dstbase_q[15:7], wr_data[3], g_dstbase_q[5:0]};
          if (wr_addr == 17'h0520) begin
            g_tstep_r <= wr_data[31:16];
            g_mod_r   <= wr_data[15] ? 16'd80 : 16'd0;
          end
        end else if (wr_addr == 17'h0408) begin
          g_tiles_q <= wr_data[15:0];
          g_lanes_q <= wr_data[47:32];
        end else if (wr_addr == 17'h0410) begin
          g_tstep_q <= wr_data[15:0];
          g_mod_q   <= wr_data[47:32];
          g_tstep_r <= wr_data[15:0];
          g_mod_r   <= wr_data[47:32];
        end else if (wr_addr == 17'h0418) begin
          g_tdst_q  <= wr_data[15:0];
          g_dstbase_q <= wr_data[47:32];
        end else if ((wr_addr >= 17'h0420) && (wr_addr < 17'h0420 + 17'd256)) begin
          logic [4:0] li;
          /* 0x420 + 8*l：先减去基址再右移 3 位。 */
          li = (wr_addr[7:0] - 8'h20) >> 3;   /* 0..31 */
          g_lane[li] <= wr_data;
        end
        /* 0x0600..0x06FF：32 条微任务 uop（每条一个 64-bit 槽，低 16 位有效）。
         * 0x0548 / 0x0550：表槽 0/1 的 {lane_off[55:48], mod[47:32], tstep[15:0]}。 */
        if ((wr_addr >= 17'h0600) && (wr_addr < 17'h0700))
          seq_uprog[(wr_addr - 17'h0600) >> 3] <= wr_data[15:0];
        if (wr_addr == 17'h0548) begin
          seq_tstep_cfg[0] <= wr_data[15:0];
          seq_mod_cfg[0]   <= wr_data[47:32];
          seq_lane_off[0]  <= wr_data[53:48];
        end else if (wr_addr == 17'h0550) begin
          seq_tstep_cfg[1] <= wr_data[15:0];
          seq_mod_cfg[1]   <= wr_data[47:32];
          seq_lane_off[1]  <= wr_data[53:48];
        end
        /* R2.1 阶段表：0x055C 使能（bit0），0x0560..0x05DF 16 项 x 8 字节。 */
        if (wr_addr == 17'h055C) seq_stg_en_q <= wr_data[0];
        if ((wr_addr >= 17'h0560) && (wr_addr < 17'h05E0))
          seq_stage[wr_addr[7:3] - 5'd12] <= wr_data[31:0];
        /* 0x0708..0x071F：FFT 描述符配置；0x0800..0x08FF：32 条 uop
         * （每项 8 字节，低 32 位有效；用 wr_addr[7:3] 纯位选，避免
         * 17 位减法在 Verilator 里被错误扩展成 rotate）。 */
        if ((wr_addr >= 17'h0708) && (wr_addr < 17'h0720)) begin
          if (wr_addr == 17'h0708) fft_src_q <= wr_data[31:0];
          else if (wr_addr == 17'h070C) fft_dst_q <= wr_data[31:0];
          else if (wr_addr == 17'h0710) begin
            fft_nsym_q <= wr_data[15:0];
            fft_symstride_q <= wr_data[47:32];
          end else if (wr_addr == 17'h0714) begin
            fft_outstride_q <= wr_data[15:0];
            fft_uopcnt_q <= wr_data[23:16];
            fft_tilebase_q <= wr_data[27:24];
          end
        end else if ((wr_addr >= 17'h0800) && (wr_addr < 17'h0880))
          fft_uop[wr_addr[6:3]] <= wr_data[31:0];
      end
      /* 序列器发出的内核 start 也要同步 PE 侧 bank/mode（正常路径由
       * 0x0004 写译码处理；内部 start 不经过 wr_en，必须单独接）。 */
      if (seq_row_start) begin
        pe_bank_flip <= seq_row_data[16];
        pe_flip32    <= seq_row_data[26];
      end
      /* 序列器每个 AGU run 的 bank 在 start 同拍写进 DSTB bit6；这样地址
       * 路径只读 g_dstbase_q，不需要额外的运行期 2:1 mux（fmax 关键）。 */
      if (seq_agu_start)
        g_dstbase_q <= {g_dstbase_q[15:7], seq_op_bank, g_dstbase_q[5:0]};
      /* 序列器启动前的一次性配置：tstep/mod 来自程序槽配置寄存器，
       * shape 用描述符里的 lanes（不依赖主机 0x0408 是否命中缓存）。 */
      if (seq_cfg_en) begin
        g_src_q    <= seq_src_q;
        g_tstep_q  <= seq_tstep_cfg[seq_buf_q];
        g_mod_q    <= seq_mod_cfg[seq_buf_q];
        g_tstep_r  <= seq_tstep_cfg[seq_buf_q];
        g_mod_r    <= seq_mod_cfg[seq_buf_q];
        g_tiles_q  <= 16'd16;
        g_lanes_q  <= seq_lanes_q;
      end
      /* R2.1：阶段表 AGU uop（shuffle/copy）的一次性地址配置。放在
       * seq_cfg_en 之后，同一拍内优先级更高。 */
      if (seq_shuf_start) begin
        g_src_q     <= {21'b0, seq_stage_e[10:0]};
        g_tstep_q   <= seq_stg_t128 ? 16'd128 : 16'd1;
        g_tstep_r   <= seq_stg_t128 ? 16'd128 : 16'd1;
        g_mod_q     <= 16'd0;
        g_mod_r     <= 16'd0;
        g_tdst_q    <= 16'd128;
        g_dstbase_q <= {5'b0, seq_stage_e[21:11]};
        g_tiles_q   <= {12'b0, seq_stg_tiles_m1} + 16'd1;
        g_lanes_q   <= {12'b0, seq_stg_lanes_m1} + 16'd1;
      end
      /* CTRL[14]（start 的 lane_base bit8）：本次 run 完成后把所用
       * lane 的 shift 自动步进 +16 mod 80。shift 恒为 0..79，模 80 下
       * +16 只改高 3 位（shift[6:4] = 16 的商）：低 4 位不变、商 +1 mod 5，
       * 因此只需每 lane 一个 3-bit mod5 递增，不进地址乘法关键路径。 */
      if (g_run_finish && g_step_q) begin
        for (gwi = 0; gwi < 32; gwi = gwi + 1) begin
          if ((gwi >= g_lbase_q) && (gwi <= g_lend_q))
            g_lane[gwi][38:36] <= (g_lane[gwi][38:36] == 3'd4) ? 3'd0
                                                               : (g_lane[gwi][38:36] + 3'd1);
        end
      end
      /* 0x0530 预挂命令接续：这里只恢复“活动配置寄存器”（和本 always_ff
       * 的写译码同一驱动者，避免多 always_ff 驱动同一变量）。状态机在
       * state always_ff 里负责清队列并装载 lane/状态字段。 */
      if (g_cmd_q_valid && (g_run_finish || (g_state == G_IDLE))) begin
        g_src_q     <= g_cmd_q_src;
        g_tstep_r   <= g_cmd_q_tstep;
        g_mod_r     <= g_cmd_q_mod;
        g_tdst_q    <= g_cmd_q_tdst;
        g_tiles_q   <= g_cmd_q_tiles;
        g_lanes_q   <= g_cmd_q_lanes;
        g_dstbase_q <= g_cmd_q_dstbase;
      end
    end
  end

  logic [4:0]  g_ti_q;   /* 5 位：16 个 tile 时 15+1 不能溢出 */
  logic [5:0]  g_li_q;   /* 6 位：最多 32 个 lane，31+1 不能溢出 */
  logic [4:0]  g_tend_q; /* 最后一个 tile 的索引（tiles - 1） */
  logic [63:0] g_lane_q; /* 当前 lane 表项（寄存输出，避免索引 mux 进入关键路径） */
  logic [63:0] g_lane_n; /* 下一 lane 表项（寄存预取） */
  logic        g_dir_q, g_done_q, g_gphase;
  /* PE-side SPAD bank flip: 写 0x0528 bit0。仅作用于 PE 的 ld/st 地址 bit6
   *（bank 选择），host/AGU/DMA 端口仍用物理地址（dstbase bit6）。用于小层
   * c 迭代 SPAD 双缓冲：kernel 逻辑地址 0..63 交替映射到 bank0/bank1。 */
  logic        pe_bank_flip;
  /* 0x0528 bit1：flip32 模式——pe_bank_flip 只作用于地址 0..31（大层双 bank
   * 数据区），>=32 的常量池地址不随 bank 翻转。0 保持旧的全范围（小层）。 */
  logic        pe_flip32;
  logic        g_bcast_q;  /* CTRL[12]：const gather 16-tile 广播写 */
  logic        g_burst_q;  /* CTRL[13]：post gather 按 lane 做 16-beat AXI burst */
  logic        g_dpair_q;  /* CTRL[2]：burst gather 64-bit beat 写同 tile 双 bank */
  logic [5:0]  g_dp_beat_q;/* dpair beat 计数（0..31；tile=beat[4:1], word+beat[0]） */
  /* P4.70 spair（CTRL[19]，same-tile PAIR）：lane-major dpair 的定字变体——
   * 64-bit beat 的低/高 32 位写同一 tile 的 bank0/bank1 **同一 word**（不随 beat
   * 变），beat 推进 tile +1（不是 +2）。用于 FFT256 stage2：lane j 源 words
   * 16j+2t / 16j+2t+1 相邻，一笔 8-beat burst 读完 8 tiles 的 (re,im)。 */
  logic        g_spair_q;  /* CTRL[19]：burst 同 tile 双 bank 定字模式 */
  /* P4.70 tburst（CTRL[20]，tile-major burst）：lane = tile（lane 表 off[l] 是
   * 该 tile 的 RAM 字基址），每 lane 一笔 8-beat burst；beat j 的低/高 32 位写
   * 本 tile 的 bank0/bank1 word j（scatter 对称读）。用于 FFT256 stage3：
   * tile t 源 = word 2j+16t，j 是 beat 维（8B INCR ✓），t 是 lane 维。 */
  logic        g_tburst_q; /* CTRL[20]：tile-major burst 模式 */
  logic [5:0]  g_dp_end_q; /* 新三模式的 beat 终止计数（spair=tiles-1，tburst=每tile beat 数-1） */
  logic [5:0]  g_bend_q;   /* burst 当前段最后一个 tile 索引（跨 mod 分段时 <15；H-07 起还受 tiles-1 截断） */
  logic        g_seg2_q;   /* burst 当前 lane 还有第二段（跨 mod 回绕段） */
  logic [5:0]  g_tl_q;     /* 当前 64-bit beat 低字所属 tile（16=无效） */
  logic [5:0]  g_th_q;     /* 当前 64-bit beat 高字所属 tile（16=无效） */
  logic [4:0]  g_t1_q;     /* 当前 segment 的最后一个 tile */

  // ---- 地址生成（组合）：一个 (tile, lane) 的源/目标 ----
  wire [31:0] g_mval  = {16'd0, g_mod_r};
  wire [31:0] g_row0  = {{28{1'b0}}, g_ti_q} * {{16'd0, g_tstep_r}}
                        + {16'd0, g_lane_q[47:32]};
  wire [31:0] g_row1  = (g_mod_r == 16'd0 || g_row0 < g_mval) ? g_row0 :
                        ((g_row0 - g_mval) < g_mval) ? (g_row0 - g_mval)
                                                     : (g_row0 - 2 * g_mval);
  wire [31:0] g_sword = (g_src_q >> 2) + {16'd0, g_lane_q[15:0]} + g_row1;
  wire [31:0] g_saddr = {g_sword[29:0], 2'b00};   // 字节地址
  wire [31:0] g_dword32 = {{28{1'b0}}, g_ti_q} * {{16'd0, g_tdst_q}}
                          + {{16'd0, g_dstbase_q}} + {16'd0, g_lane_q[63:48]};
  wire [15:0] g_dword   = g_dword32[15:0];
  /* shuffle（addr_mode=2）：G_SRC[10:0] 解释为扁平 SPAD 字地址；
   * src_word = G_SRC[10:0] + src_off[l] + t*G_TSTEP（G_MOD 必须 0）。 */
  wire [31:0] g_sword_shuf = {21'd0, g_src_q[10:0]}
                             + {16'd0, g_lane_q[15:0]} + g_row0;

  // burst 按 lane 动态分段：post 表 tstep=1 / mod=80 下 16 个 tile 的源地址
  // 最多跨一次 mod 边界。shift+16<=mod 时整段；否则拆成 [shift..mod-1]
  // （tile 0..bend）与 [0..]（tile bend+1..15）两段。
  // 64-bit beat 打包：段内 L 个连续源字按 8 字节对齐成 beat，首字地址奇偶
  // p=shift&1（由 g_sword[0] 给出）决定第一拍是否有低字。第 b 拍覆盖相对
  // 偏移 2b-p 与 2b-p+1 两个字（对应 tile 索引 tl/th，16=该半无效）；总拍数
  // = (L+p+1)/2，arlen/awlen = (t1-t0+p)>>1。
  // 约束：tdst 低 7 位为 0（LDPC 固定 tdst=128），这样各 tile 的 SPAD
  // 局部字地址相同（g_dword[6:0]），一个读地址可并行读出 tl/th 两个 tile。
  wire [16:0] g_bshift17 = {1'b0, g_lane_q[47:32]};
  /* H-07：burst 分段按 TILES——每 lane 的 burst 只覆盖 tiles 个 tile，段末
   * tile = min(mod 回绕边界, tiles-1)。tiles=16 时与旧常数 15/16 逐字一致
   * （旧行为：段末固定 15、回绕判定固定 +16）。tiles>16 时 clamp 到 15
   * （lane-major burst 硬件前提 tiles<=16）。 */
  wire [4:0]  g_tlast     = (g_tiles_q > 16'd16) ? 5'd15
                            : (g_tiles_q[4:0] - 5'd1);
  wire [16:0] g_bbound_w = {1'b0, g_mod_r} - g_bshift17;
  wire        g_bwrap    = (g_mod_r >= 16'd16) &&
                           (g_bshift17 + {12'd0, g_tiles_q[4:0]}
                            > {1'b0, g_mod_r});
  wire [4:0]  g_bend_init = g_bwrap ? (g_bbound_w[4:0] - 5'd1) : 5'd15;
  wire [4:0]  g_bend0     = (g_bend_init > g_tlast) ? g_tlast : g_bend_init;
  wire        g_p0        = g_sword[0];
  wire [4:0]  g_t1c       = (g_ti_q == 5'd0) ? g_bend0 : g_tlast;
  wire [5:0]  g_lenc      = ({1'b0, g_t1c} - {1'b0, g_ti_q} + {5'd0, g_p0}) >> 1;
  wire [7:0]  g_barlen    = {4'd0, g_lenc[3:0]};
  wire        g_tl_valid  = (g_tl_q <= {1'b0, g_t1_q});
  wire        g_th_valid  = (g_th_q <= {1'b0, g_t1_q});
  wire [5:0]  g_next_low  = g_tl_valid ? (g_tl_q + 6'd2) : (g_th_q + 6'd1);
  wire        g_lastbeat  = (g_next_low > {1'b0, g_t1_q});

  // 最后一拍判断：tile 与 lane 都到末尾。起点/终点在 start 时锁存成
  // “最后一个 lane / tile 的索引”，运行期只做等值比较，避免 7 位减法和
  // 16 位比较器进入关键路径。
  wire g_li_end = (g_li_q == g_lend_q);
  wire g_is_const = g_lane_q[31];
  wire g_bcast_run = g_bcast_q && g_is_const;
  wire g_last   = (g_bcast_q || (g_ti_q == g_tend_q)) && g_li_end;
  wire [5:0] g_li_next  = g_li_end ? g_lbase_q : (g_li_q + 6'd1);
  wire [5:0] g_li_next2 = (g_li_next == g_lend_q) ? g_lbase_q
                                                   : (g_li_next + 6'd1);

  // 下一个 (tile,lane) 的源地址：gather 在等待当前 R 的同时给下一元素发 AR，
  // 把每元素 2 拍（AR→R 串行）压到 1 拍；仅非 const 且不是最后一个元素时预取。
  // 地址按相对当前的差值算（而不是再乘一次 ti*tstep），避免复制乘法器。
  wire [5:0]  g_nli = g_li_next;
  wire [31:0] g_dsrc = {16'd0, g_lane_n[15:0]} - {16'd0, g_lane_q[15:0]};
  wire [31:0] g_dshift = {16'd0, g_lane_n[47:32]} - {16'd0, g_lane_q[47:32]};
  wire [31:0] g_dtile = g_li_end ? {16'd0, g_tstep_r} : 32'd0;
  wire [31:0] g_nrow0 = g_row0 + g_dshift + g_dtile;
  wire [31:0] g_nrow1 = (g_mod_r == 16'd0 || g_nrow0 < g_mval) ? g_nrow0 :
                        ((g_nrow0 - g_mval) < g_mval) ? (g_nrow0 - g_mval)
                                                      : (g_nrow0 - 2 * g_mval);
  wire [31:0] g_nsword = g_sword + g_dsrc + (g_nrow1 - g_row1);
  wire [31:0] g_nsaddr = {g_nsword[29:0], 2'b00};
  wire [31:0] g_nsword_shuf = g_sword_shuf + g_dsrc + (g_nrow1 - g_row1);
  wire        g_nconst = g_lane_n[31];

  // ---- burst scatter B 响应与下一 AW 重叠 ----
  // B_B 等 B 的同一拍提前给下一笔 AW（同 lane 第二段，或下一非 const lane）；
  // SoC slave 在 B 握手同拍接受并锁存该 AW（直接 A_B->A_WR），AGU 同步进 B_W，
  // 省掉 lane/段之间的一拍 AW 空转。地址/拍数全部用组合 next 信号算：
  //   seg2：同一 lane，ti'=bend+1（第二段无 wrap、bend=15）；
  //   lane：下一 lane 取自 g_lane_n，ti'=0。
  wire        g_ovl_seg2 = g_seg2_q;
  wire        g_ovl_lane = !g_seg2_q && !g_li_end && !g_nconst;
  wire        g_ovl_ok   = g_ovl_seg2 || g_ovl_lane;
  wire [4:0]  g_ovl_ti   = g_ovl_seg2 ? (g_bend_q + 5'd1) : 5'd0;
  wire [15:0] g_ovl_shift = g_ovl_lane ? g_lane_n[47:32] : g_lane_q[47:32];
  wire [15:0] g_ovl_soff  = g_ovl_lane ? g_lane_n[15:0]  : g_lane_q[15:0];
  wire [31:0] g_ovl_row0 = {{28{1'b0}}, g_ovl_ti} * {{16'd0, g_tstep_r}}
                         + {16'd0, g_ovl_shift};
  wire [31:0] g_ovl_row1 = (g_mod_r == 16'd0 || g_ovl_row0 < g_mval) ? g_ovl_row0 :
                           ((g_ovl_row0 - g_mval) < g_mval) ? (g_ovl_row0 - g_mval)
                                                             : (g_ovl_row0 - 2 * g_mval);
  wire [31:0] g_ovl_sword = (g_src_q >> 2) + {16'd0, g_ovl_soff} + g_ovl_row1;
  wire        g_ovl_p0   = g_ovl_sword[0];
  wire [16:0] g_ovl_bshift = {1'b0, g_ovl_shift};
  wire [16:0] g_ovl_bbound_w = {1'b0, g_mod_r} - g_ovl_bshift;
  wire        g_ovl_bwrap = (g_mod_r >= 16'd16) &&
                            (g_ovl_bshift + {12'd0, g_tiles_q[4:0]}
                             > {1'b0, g_mod_r});
  wire [4:0]  g_ovl_bend_init = g_ovl_bwrap ? (g_ovl_bbound_w[4:0] - 5'd1)
                                            : 5'd15;
  wire [4:0]  g_ovl_bend0 = (g_ovl_bend_init > g_tlast) ? g_tlast
                          : g_ovl_bend_init;
  wire [4:0]  g_ovl_t1c  = (g_ovl_ti == 5'd0) ? g_ovl_bend0 : g_tlast;
  wire [5:0]  g_ovl_lenc = ({1'b0, g_ovl_t1c} - {1'b0, g_ovl_ti}
                           + {5'd0, g_ovl_p0}) >> 1;
  wire [7:0]  g_ovl_barlen = {4'd0, g_ovl_lenc[3:0]};
  wire [15:0] g_ovl_dword0 = {16'd0, g_dstbase_q} +
                             {16'd0, g_lane_n[63:48]};
  wire [5:0]  g_ovl_tl_next = g_ovl_p0 ? 6'd16 : {1'b0, g_ovl_ti};
  wire [5:0]  g_ovl_th_next = g_ovl_p0 ? {1'b0, g_ovl_ti}
                                       : ({1'b0, g_ovl_ti} + 6'd1);

  // 流水化搬运引擎：
  //   gather：非 const 元素 1 拍/元素（当前 R 与下一元素 AR 重叠，AR 预取在
  //           SoC AXI slave 的 1 项读地址队列里）；const 1 拍；
  //   scatter：SPAD 读（SET/WAIT 2 拍/元素）与 AXI 写（AW/W/B 3 拍/元素）
  //            用 4 深 FIFO 解耦并行，const lane 1 拍跳过。
  // 旧状态机每个元素串行走 5~11 拍（SETUP/NEXT 与 AXI 往返逐拍等待），是
  // 译码开销里最大的一块（85,600 个单 beat 元素 ≈ 74 万拍）。
  typedef enum logic [2:0] {
    G_IDLE = 3'd0, G_GATH = 3'd1, G_SCAT = 3'd2, G_BURST = 3'd3, G_SHUF = 3'd4,
    G_BFP = 3'd5
  } g_state_e;
  typedef enum logic [1:0] {
    SHUF_SETUP = 2'd0, SHUF_RUN = 2'd1, SHUF_DRAIN = 2'd2
  } g_shuf_phase_e;
  typedef enum logic [1:0] {
    BFP_RD = 2'd0, BFP_SH = 2'd1, BFP_WR = 2'd2
  } g_bfp_phase_e;
  typedef enum logic [1:0] {
    B_AR = 2'd0,   /* gather: AR 发射；scatter: AW 发射（16-beat 写 burst） */
    B_R  = 2'd1,   /* gather: 接收 16 个 R beat 并写 SPAD */
    B_W  = 2'd2,   /* scatter: 发送 16 个 W beat（每拍读下一 tile 的 SPAD） */
    B_B  = 2'd3    /* scatter: 等 B 响应 */
  } g_bstate_e;
  typedef enum logic [1:0] {
    SC_R_SET = 2'd0, SC_R_WAIT = 2'd1, SC_R_CAP = 2'd2, SC_R_DONE = 2'd3
  } sc_rstate_e;
  typedef enum logic [1:0] {
    SC_W_IDLE = 2'd0, SC_W_AW = 2'd1, SC_W_W = 2'd2, SC_W_B = 2'd3
  } sc_wstate_e;

  g_state_e    g_state;
  g_shuf_phase_e g_shuf_phase_q;
  g_bfp_phase_e  bfp_phase_q;
  logic        g_shuf_pair_q;   /* CTRL[18]: 1 = 双 bank 复点搬运 */
  logic        g_shuf_valid_q;  /* shuffle 流水内已有上一拍数据 */
  /* R2.2 BFP 状态与流水寄存器（读 word 0..15 → 求 max/sh → 逐字移位回写） */
  logic [8:0]  bfp_cnt_q;
  logic [15:0] bfp_max_q [0:15];
  logic        bfp_p1_v_q, bfp_p2_v_q, bfp_p3_v_q;
  logic [3:0]  bfp_p1_tile_q, bfp_p2_tile_q, bfp_p3_tile_q;
  logic [5:0]  bfp_p1_word_q, bfp_p2_word_q, bfp_p3_word_q;
  logic [31:0] bfp_p2_data_q, bfp_p3_data_q;
  logic signed [7:0] bfp_p2_sh_q;
  /* ph_fx_lshift 语义：sh>=0 左移；sh<0 加半 LSB 后算术右移。 */
  function automatic logic [31:0] bfp_shift_f(input logic [31:0] v,
                                              input logic signed [7:0] sh);
    logic [4:0] mag;
    begin
      if (!sh[7]) begin
        bfp_shift_f = v << sh[4:0];
      end else begin
        mag = (~sh[4:0]) + 5'd1;
        bfp_shift_f = $signed(v + (32'd1 << (mag - 5'd1))) >>> mag;
      end
    end
  endfunction
  wire [5:0] bfp_rd_word_c = (bfp_phase_q == BFP_RD)
        ? ((bfp_cnt_q < 9'd16) ? bfp_cnt_q[5:0] : 6'd15)
        : ((bfp_cnt_q < 9'd256) ? {2'b0, bfp_cnt_q[3:0]} : 6'd15);
  assign bfp_we = (g_state == G_BFP) && (bfp_phase_q == BFP_WR) && bfp_p3_v_q;
  assign bfp_wdata_q = bfp_p3_data_q;
  assign bfp_wt_q = bfp_p3_tile_q;
  assign bfp_ww_q = bfp_p3_word_q;
  g_bstate_e   g_bstate;
  sc_rstate_e  g_rstate;
  sc_wstate_e  g_wstate;
  logic [11:0] g_rd_word_q;
  logic [31:0] g_wdata_q;      // scatter 待写数据
  logic [31:0] g_awaddr_q;     // scatter 待写字节地址（读侧推进后仍取本笔元素）
  logic [31:0] g_r_saddr_q;    // scatter 读侧锁存的写回地址
  logic [31:0] g_fifo_data [0:3];
  logic [31:0] g_fifo_addr [0:3];
  logic [1:0]  g_fifo_wp, g_fifo_rp;
  logic [2:0]  g_fifo_cnt;
  logic        g_wr_en;        // SPAD 写使能（一个 (t,l) 一拍）
  logic        g_arvalid, g_awvalid, g_wvalid, g_bready, g_rready;
  logic        g_pf_valid;      // 下一元素的 AR 已被 AXI 接受（预取在途）
  logic        g_busy;

  assign g_busy = (g_state != G_IDLE);
  wire        g_sb_early = (g_state == G_BURST) && g_dir_q &&
                           (g_bstate == B_B) && g_ovl_ok && !g_dp_new;
  /* burst gather：最后一个 R beat 同拍把下一段/lane 的 AR 发给 SoC 的
   * 1 项读地址队列，下一拍直接继续收 R，省掉每段一次 B_AR 往返。
   * 地址/长度复用 scatter 已算好的 g_ovl_*（同一套 lane/段选择）。 */
  /* 预取 AR 必须与“当前最后 R beat 真的被本拍接收”同拍：若 g_burst_beat_ok
   * 因 PE 同 bank 写冲突为 0，RREADY 被拉低，此时若仍发出下一 lane 的 AR，
   * SoC 队列会接受它并在当前 burst 结束后自动开跑，而 AGU 下一拍才消费当前
   * beat，随后发现 arready 已被占用又回 B_AR 重发同一 AR → 两个同地址读
   * burst，第二个无人接收，SoC 卡在 A_RD，scatter 的 AW 永远等不到 ready。 */
  wire        g_gp_arvalid = (g_state == G_BURST) && !g_dir_q &&
                             (g_bstate == B_R) && m_axi_rvalid &&
                             g_burst_beat_ok &&
                             g_lastbeat && g_ovl_ok && !g_dpair_q && !g_dp_new;
  wire [31:0] g_gp_sword = g_gp_arvalid ? g_ovl_sword : g_sword;
  /* 新三模式共用 dpair 写通路（lo→bank0、hi→bank1）：
   *   dpair: tile=beat[4:1]，word=dword+beat[0]（原语义）
   *   spair: tile=beat[3:0]，word=dword（固定，beat 推进 tile）
   *   tburst: tile=lane（g_li_q），word=beat[3:0]（beat 推进 word，tile 由 lane 承载） */
  wire g_dp_new = g_spair_q || g_tburst_q;
  /* tburst 的 tile = lane 序（相对 lane_base）、word = beat；
   * spair 的 tile = beat 序、word = lane 表 dst_off（g_dword[5:0]，ti=0 恒定）。 */
  wire [5:0]  g_tb_tile = g_li_q - g_lbase_q;
  wire [3:0] g_dp_tile_new = g_tburst_q ? g_tb_tile[3:0] : g_dp_beat_q[3:0];
  /* H-06：tburst 的 SPAD word 增加 dstbase[5:0] 起始偏移（beat + dstbase；
   * spair 已由 g_dword（含 dstbase+lane_dst）提供定字基址）；dstbase=0 时逐字不变。 */
  wire [5:0] g_dp_word_new = g_tburst_q
                             ? ({2'b0, g_dp_beat_q[3:0]} + g_dstbase_q[5:0])
                             : g_dword[5:0];
  assign g_dpair_we = (g_state == G_BURST) && !g_dir_q &&
                      (g_bstate == B_R) && m_axi_rvalid &&
                      (g_dpair_q || g_dp_new);
  assign g_dpair_word = g_dpair_q ? (g_dword[5:0] + {5'd0, g_dp_beat_q[0]})
                                  : g_dp_word_new;
  /* dma_we_oh 的 tile 选择：dpair 走老路径（[4:1]），spair/tburst 走新 4 位。 */
  wire [4:0] g_dp_tile_sel = g_dpair_q ? {1'b0, g_dp_beat_q[4:1]}
                                        : {1'b0, g_dp_tile_new};
  /* beat 终止：dpair=31（32 beats，原语义）；spair=tiles-1（g_tend_q）；
   * tburst=每 tile beat 数-1（TSTEP 低 6 位承载，host 写 tstep=8 → 8 beats）。
   * B_AR 时装载。 */
  wire [5:0] g_dp_end_next = g_dpair_q ? 6'd31
                           : g_tburst_q ? ({2'b00, g_tstep_r[5:0]} - 6'd1)
                                        : {1'b0, g_tend_q};

  /* 当前 run 在本拍结束（与状态机里所有 g_done_q<=1 的分支一一对应）。
   * 与 g_step_q 相与后作为 lane 表 shift 自动步进的写使能。 */
  assign g_run_finish =
      ((g_state == G_GATH) && g_gphase && m_axi_rvalid && g_last) ||
      ((g_state == G_GATH) && !g_gphase && g_is_const && g_last) ||
      ((g_state == G_BURST) && !g_dir_q && (g_bstate == B_AR) &&
       g_is_const && g_li_end) ||
      ((g_state == G_BURST) && !g_dir_q && (g_bstate == B_R) &&
       m_axi_rvalid && g_burst_beat_ok && g_lastbeat && !g_seg2_q && g_li_end) ||
      ((g_state == G_BURST) && !g_dir_q && (g_bstate == B_R) &&
       m_axi_rvalid && g_burst_beat_ok && (g_dpair_q || g_dp_new) &&
       (g_dp_beat_q == g_dp_end_q) && g_li_end) ||
      ((g_state == G_BURST) && g_dir_q && (g_bstate == B_AR) &&
       g_is_const && g_li_end) ||
      ((g_state == G_BURST) && g_dir_q && (g_bstate == B_B) &&
       m_axi_bvalid && !g_seg2_q && g_li_end) ||
      ((g_state == G_SCAT) && (g_rstate == SC_R_DONE) &&
       (g_wstate == SC_W_IDLE) && (g_fifo_cnt == 3'd0)) ||
      ((g_state == G_SHUF) && (g_shuf_phase_q == SHUF_DRAIN)) ||
      ((g_state == G_BFP) && (bfp_phase_q == BFP_WR) && (bfp_cnt_q == 9'd259));

  /* shuffle 写拍：RUN 阶段从第 2 个元素起写上一拍数据；DRAIN 写最后一个元素。 */
  assign g_shuf_we      = (g_state == G_SHUF) &&
                          (((g_shuf_phase_q == SHUF_RUN) && g_shuf_valid_q) ||
                           (g_shuf_phase_q == SHUF_DRAIN));
  assign g_shuf_pair_we = g_shuf_we && g_shuf_pair_q;

`ifndef SYNTHESIS
  /* ---- 仿真断言：三类静默数据损坏的早期拦截 ----
   * ① AGU 忙时再次 start：CVA6 写缓冲/同地址轮询漏写会让“上一笔未完成就
   *    发下一笔”，表现为 lane 表/地址错位；RTL 里 start 在忙时被忽略，
   *    主机侧却以为已启动（旧基线 190 次里 129 次提前返回的根源）。
   * ② 阵列忙时再次 start：内核未等完就切 bank/重装 SPAD。
   * ③ PE 与 host/DMA 同拍写同一 bank/字：SPAD 写口 PE 优先，host 写被
   *    静默丢弃（LDPC 路径应为 0；非 0 说明调度没有错开 bank）。 */
  always_ff @(posedge clk) begin
    if (rst_n) begin
      if (wr_en && (wr_addr == 17'h0520 || wr_addr == 17'h0400) &&
          wr_data[0] && g_busy)
        $error("[cgra_top_tiled] AGU start while busy: addr=%h", wr_addr);
      if (packed_start && busy)
        $error("[cgra_top_tiled] array start while busy: row=%0d cycles=%0d",
               start_row_w, wr_data[15:0]);
      if (|tile_bank_conf)
        $error("[cgra_top_tiled] SPAD bank conflict: mask=%h", tile_bank_conf);
    end
  end
`endif

  // scatter 读地址：SC_R_SET 拍组合给出当前元素的 SPAD word（比原来的
  // “先寄存、下一拍读、再下一拍推 FIFO”少一拍）；其余状态用锁存值。
  // burst scatter：B_AR 拍读 tile 0（AW 同拍），B_W 每拍读下一个 tile 的同一
  // dst word（g_dword_n = g_dword + tdst），下一拍 W beat 用 dma_rd_data。
  /* burst scatter 的 SPAD 读地址不走 ti*tdst 乘法器：B_AR 拍 tile=0，
   * 地址就是 dstbase + lane_dst；B_W 拍在当前地址上累加 tdst（锁存值
   * g_rd_word_q），避免乘法链进入寄存器 D 端关键路径。 */
  wire [15:0] g_dword0 = {16'd0, g_dstbase_q} + {16'd0, g_lane_q[63:48]};
  wire        g_sburst_rd = (g_state == G_BURST) && g_dir_q;
  /* B_W 拍：当前 W beat 数据是 dma_rd_data（上一拍地址的寄存输出）。
   * 只有本拍 W 握手才把读地址推进到下一 tile；wready=0 时保持当前 tile
   * 地址，保证下一拍 dma_rd_data 仍是当前 beat 的数据。 */
  wire [11:0] g_rd_word_c = (((g_state == G_SCAT) && (g_rstate == SC_R_SET)))
                            ? g_dword[11:0]
                            : (g_sburst_rd && (g_bstate == B_AR) &&
                               (g_ti_q == 5'd0))
                              ? g_dword0[11:0]
                              : (g_sb_early && !g_ovl_seg2)
                                ? g_ovl_dword0[11:0]
                                : g_rd_word_q;
  wire [11:0] g_shuf_rd_word = (g_shuf_phase_q == SHUF_RUN)
                               ? g_nsword_shuf[11:0] : g_sword_shuf[11:0];
  assign dma_rd_word = (g_state == G_BFP) ? {6'b0, bfp_rd_word_c}
                     : (g_state == G_SHUF) ? g_shuf_rd_word
                     : (g_busy ? g_rd_word_c : dma_rd_addr_q);
  // burst scatter 的 SPAD 读数据是 bank 寄存输出：本拍的数据属于上一拍给出的
  // 地址（g_rd_word_q），而 dma_rd_word 已推进到下一个 tile。用锁存字做 tile/
  // bank 选择，其余路径两者相同。
  wire [11:0] dma_rd_sel = (g_state == G_SHUF)
                           ? g_sword_shuf[11:0]
                           : (g_busy && (g_state == G_BURST) && g_dir_q)
                             ? g_rd_word_q : dma_rd_word;
  assign dma_rd_data     = tile_dma_rd[dma_rd_sel[10:7]];
  wire [31:0] dma_rd_b0_sel = tile_dma_rd_b0[dma_rd_sel[10:7]];
  wire [31:0] dma_rd_b1_sel = tile_dma_rd_b1[dma_rd_sel[10:7]];


  // gather：普通路径按字节地址 bit2 取高低半；const lane 用表里的常数。
  // burst gather：每个非 const lane 一次 16-beat AR（arsize=2），R beat 依次
  // 写 tile 0..15 的同一 dst word；const lane 直接在 B_AR 拍 16-tile 广播写。
  wire g_burst_const = (g_state == G_BURST) && !g_dir_q &&
                       (g_bstate == B_AR) && g_is_const;
  assign g_wdata = (g_state == G_BURST)
                   ? ((g_bstate == B_R) ? m_axi_rdata[31:0]
                                        : {1'b0, g_lane_q[30:16]})
                   : g_is_const
                     ? {1'b0, g_lane_q[30:16]}
                     : (g_saddr[2] ? m_axi_rdata[63:32] : m_axi_rdata[31:0]);
  assign g_wr_en   = ((g_state == G_GATH) &&
                      (g_is_const || (g_gphase && m_axi_rvalid))) ||
                     g_burst_const ||
                     ((g_state == G_BURST) && (g_bstate == B_R) &&
                      m_axi_rvalid && g_burst_beat_ok);
  /* burst gather 的 64-bit R beat：一次写两个相邻 tile（tl 低字、th 高字）。
   * dpair 模式（signpack 上传）：低/高字写到同一 tile 的 bank0/bank1 同 word。 */
  /* burst gather 的 R beat 要写 SPAD bank g_dword[6]；若该拍 PE 正在写同一
   * 物理 bank（小层核的 spill 区固定在 bank0，会与另一 bank 的 gather 在
   * 时间上重叠），拉低 RREADY 让 AXI 保持这一拍，下一拍再写，避免 host
   * 写口被 PE 优先级吞掉。dpair 只在阵列空闲时用，tile0_spad_we=0。 */
  wire g_burst_beat_ok = !(tile0_spad_we && (tile0_pe_wbank == g_dword[6]));
  wire g_burst_pair = (g_state == G_BURST) && !g_dir_q &&
                      (g_bstate == B_R) && m_axi_rvalid && g_burst_beat_ok &&
                      !g_dpair_q && !g_dp_new;
  assign g_const_bcast = (g_state == G_BURST) ? g_burst_const
                                              : (g_wr_en && g_bcast_run);
  assign g_arvalid = (g_state == G_GATH) && !g_gphase && !g_is_const;
  assign g_rready  = (g_state == G_GATH) && g_gphase;
  wire g_burst_arvalid = (g_state == G_BURST) && !g_dir_q &&
                         (g_bstate == B_AR) && !g_is_const;
  wire g_burst_rready  = (g_state == G_BURST) && !g_dir_q &&
                         (g_bstate == B_R) && g_burst_beat_ok;
  // burst scatter：每 lane 一次 16-beat AW（awsize=2），W beat 数据来自 SPAD
  // 读侧流水（B_W 每拍发一拍、同时读下一 tile），最后等 B。
  wire g_sburst_awvalid = (g_state == G_BURST) && g_dir_q &&
                          (((g_bstate == B_AR) && !g_is_const) ||
                           ((g_bstate == B_B) && g_ovl_ok && !g_dp_new));
  wire g_sburst_wvalid  = (g_state == G_BURST) && g_dir_q && (g_bstate == B_W);
  wire g_sburst_bready  = (g_state == G_BURST) && g_dir_q && (g_bstate == B_B);
  // 当前元素在等 R 时，提前给下一个非 const 元素发 AR（1 项读地址队列在
  // SoC AXI slave 里，允许在 A_RD 期间接收下一笔读地址）。
  wire g_pf_arvalid = (g_state == G_GATH) && g_gphase && !g_pf_valid &&
                      !g_last && !g_nconst;
  wire g_pf_hs      = g_pf_arvalid && m_axi_arready;
  /* P4.14：G_SCAT 单字写本来每元素串行 AW→W→B（3 拍/元素）。B 握手同拍
   * 若 FIFO 已有下一元素，把它的 AW 提前给出：SoC slave 在 B 握手同拍接受
   * 新 AW 并直接进 A_WR（cg_aw_early_ok），下一拍即可发 W → 2 拍/元素。
   * 若该拍 slave 因 CPU 占用未收下，退回 SC_W_AW 下拍再发（地址寄存器已
   * 在 B 拍从 FIFO 头装入，保持 payload 稳定）。 */
  wire g_scat_aw_early = (g_state == G_SCAT) && g_dir_q &&
                         (g_wstate == SC_W_B) && m_axi_bvalid &&
                         (g_fifo_cnt != 3'd0);
  assign g_awvalid = (g_state == G_SCAT) && g_dir_q &&
                     ((g_wstate == SC_W_AW) || g_scat_aw_early);
  assign g_wvalid  = (g_state == G_SCAT) && g_dir_q && (g_wstate == SC_W_W);
  assign g_bready  = (g_state == G_SCAT) && (g_wstate == SC_W_B);

  // scatter FIFO 推/弹：读侧 WAIT 推（SPAD 地址在 SET 拍组合给出，
  // 下一拍数据有效），写侧 IDLE（有货）或 B 握手（还有货）弹。
  wire g_push = (g_state == G_SCAT) && (g_rstate == SC_R_WAIT);
  wire g_pop  = (g_state == G_SCAT) && (g_fifo_cnt != 3'd0) &&
                ((g_wstate == SC_W_IDLE) ||
                 ((g_wstate == SC_W_B) && m_axi_bvalid));

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      g_state <= G_IDLE; g_rstate <= SC_R_SET; g_wstate <= SC_W_IDLE;
      g_bstate <= B_AR;
      g_shuf_phase_q <= SHUF_SETUP; g_shuf_pair_q <= 1'b0; g_shuf_valid_q <= 1'b0;
      shuf_data_q <= 32'd0; shuf_data_hi_q <= 32'd0; shuf_dst_q <= 12'd0;
      bfp_phase_q <= BFP_RD; bfp_cnt_q <= 9'd0;
      bfp_p1_v_q <= 1'b0; bfp_p2_v_q <= 1'b0; bfp_p3_v_q <= 1'b0;
      bfp_p1_tile_q <= 4'd0; bfp_p2_tile_q <= 4'd0; bfp_p3_tile_q <= 4'd0;
      bfp_p1_word_q <= 6'd0; bfp_p2_word_q <= 6'd0; bfp_p3_word_q <= 6'd0;
      bfp_p2_data_q <= 32'd0; bfp_p3_data_q <= 32'd0; bfp_p2_sh_q <= 8'sd0;
      for (int bj = 0; bj < 16; bj++) begin
        bfp_max_q[bj] <= 16'd0;
        bfp_sh_q[bj]  <= 8'sd0;
      end
      g_ti_q <= 5'd0; g_li_q <= 6'd0; g_lbase_q <= 6'd0;
      g_lend_q <= 6'd0; g_tend_q <= 5'd0;
      g_lane_q <= 64'd0; g_lane_n <= 64'd0;
      g_dir_q <= 1'b0; g_bcast_q <= 1'b0; g_burst_q <= 1'b0;
      g_step_q <= 1'b0; g_dpair_q <= 1'b0; g_dp_beat_q <= 6'd0;
      g_spair_q <= 1'b0; g_tburst_q <= 1'b0; g_dp_end_q <= 6'd31;
      g_cmd_q_valid <= 1'b0; g_cmd_q_word <= 64'd0;
      g_cmd_q_src <= 32'd0; g_cmd_q_tstep <= 16'd1; g_cmd_q_mod <= 16'd0;
      g_cmd_q_tdst <= 16'd128; g_cmd_q_dstbase <= 16'd0;
      g_cmd_q_tiles <= 16'd1; g_cmd_q_lanes <= 16'd1;
      g_bend_q <= 5'd15; g_seg2_q <= 1'b0;
      g_tl_q <= 6'd16; g_th_q <= 6'd16; g_t1_q <= 5'd15;
      g_done_q <= 1'b0; g_rd_word_q <= 12'd0;
      g_gphase <= 1'b0; g_pf_valid <= 1'b0;
      g_wdata_q <= 32'd0; g_awaddr_q <= 32'd0;
      g_r_saddr_q <= 32'd0;
      g_fifo_wp <= 2'd0; g_fifo_rp <= 2'd0; g_fifo_cnt <= 3'd0;
      for (int fi = 0; fi < 4; fi++) begin
        g_fifo_data[fi] <= 32'd0;
        g_fifo_addr[fi] <= 32'd0;
      end
    end else begin
      /* 0x0530：预挂下一笔 AGU 命令（不启动当前状态机）。捕获时冻结
       * SRC/TSTEP/MOD/bank 与 shape，后续主机写其它配置不会影响它。 */
      if (wr_en && (wr_addr == 17'h0530) && wr_data[0] &&
          !g_cmd_q_valid) begin
        g_cmd_q_valid  <= 1'b1;
        g_cmd_q_word   <= wr_data;
        g_cmd_q_src    <= (wr_data[63:32] != wr_data[31:0])
                          ? wr_data[63:32] : g_src_q;
        g_cmd_q_tstep  <= wr_data[31:16];
        g_cmd_q_mod    <= wr_data[15] ? 16'd80 : 16'd0;
        g_cmd_q_tdst   <= g_tdst_q;
        g_cmd_q_tiles  <= g_tiles_q;
        g_cmd_q_lanes  <= g_lanes_q;
        g_cmd_q_dstbase<= (wr_data[4] ? {g_dstbase_q[15:7], wr_data[3],
                                         g_dstbase_q[5:0]} : g_dstbase_q);
      end
      if (wr_en && (wr_addr == 17'h0400) && !wr_data[0]) begin
        g_done_q <= 1'b0;       /* 显式清 done（兼容旧主机） */
      end else if (wr_en && (wr_addr == 17'h0400 || wr_addr == 17'h0520)
          && wr_data[0] && (dma_state == DMA_IDLE) && !g_busy) begin
        g_done_q  <= 1'b0;       /* start 当拍清旧 done */
        g_ti_q    <= 5'd0;
        g_li_q    <= wr_data[11:6];
        g_lbase_q <= wr_data[11:6];
        g_lend_q  <= wr_data[11:6] + g_lanes_q[5:0] - 6'd1;
        g_tend_q  <= g_tiles_q[4:0] - 5'd1;
        g_lane_q  <= g_lane[wr_data[11:6]];
        g_lane_n  <= g_lane[wr_data[11:6] + 6'd1];
        /* SRC 由上面的寄存器解码块统一更新（64 位 start 的高半），这里只读。 */
        g_dir_q  <= wr_data[1];
        g_bcast_q <= wr_data[12];
        g_burst_q <= wr_data[13];
        g_step_q  <= wr_data[14];
        g_dpair_q <= wr_data[2];
        g_spair_q <= wr_data[19] && wr_data[13];
        g_tburst_q <= wr_data[20] && wr_data[13];
        g_dp_beat_q <= 6'd0;
        g_gphase <= 1'b0;
        g_pf_valid <= 1'b0;
        if ((wr_addr == 17'h0400) && (wr_data[16:15] == 2'd2)) begin
          /* addr_mode=2：SPAD shuffle（只允许 0x0400 单寄存器启动；0x0520
           * 的 bit[16:15] 属于 TSTEP，不能当模式位）。 */
          g_state        <= G_SHUF;
          g_shuf_phase_q <= SHUF_SETUP;
          g_shuf_pair_q  <= wr_data[18];
          g_shuf_valid_q <= 1'b0;
          shuf_data_q    <= 32'd0;
          shuf_data_hi_q <= 32'd0;
          shuf_dst_q     <= 12'd0;
          g_dir_q        <= 1'b0;
          g_bcast_q      <= 1'b0;
          g_burst_q      <= 1'b0;
          g_step_q       <= 1'b0;
          g_dpair_q      <= 1'b0;
        end else if (wr_data[1] && !wr_data[13]) begin
          g_state    <= G_SCAT;
          g_rstate   <= SC_R_SET;
          g_wstate   <= SC_W_IDLE;
          g_fifo_wp  <= 2'd0;
          g_fifo_rp  <= 2'd0;
          g_fifo_cnt <= 3'd0;
        end else if (wr_data[13]) begin
          g_state  <= G_BURST;
          g_bstate <= B_AR;
        end else begin
          g_state <= G_GATH;
        end
      end else if (seq_shuf_start && (dma_state == DMA_IDLE) && !g_busy) begin
        /* R2.1：阶段表驱动的 SPAD shuffle / tile 内 copy。参数全部来自
         * 阶段表项，lane 表由主机预装（copy 用 0..15，shuffle 用 16..23）。 */
        g_done_q  <= 1'b0;
        g_ti_q    <= 5'd0;
        g_li_q    <= seq_op_base;
        g_lbase_q <= seq_op_base;
        g_lend_q  <= seq_op_base + {1'b0, seq_stg_lanes_m1};
        g_tend_q  <= {1'b0, seq_stg_tiles_m1};
        g_lane_q  <= g_lane[seq_op_base];
        g_lane_n  <= g_lane[seq_op_base + 6'd1];
        g_dir_q   <= 1'b0;
        g_bcast_q <= 1'b0;
        g_burst_q <= 1'b0;
        g_step_q  <= 1'b0;
        g_dpair_q <= 1'b0;
        g_dp_beat_q <= 6'd0;
        g_shuf_phase_q <= SHUF_SETUP;
        g_shuf_pair_q  <= seq_stg_dual;
        g_shuf_valid_q <= 1'b0;
        shuf_data_q    <= 32'd0;
        shuf_data_hi_q <= 32'd0;
        shuf_dst_q     <= 12'd0;
        g_gphase  <= 1'b0;
        g_pf_valid <= 1'b0;
        g_state   <= G_SHUF;
      end else if (seq_bfp_start && (dma_state == DMA_IDLE) && !g_busy) begin
        /* R2.2：per-tile BFP（cmul 后的 2^k 归一化移位 + 回读移位量）。 */
        g_done_q  <= 1'b0;
        g_dir_q   <= 1'b0;
        g_bcast_q <= 1'b0;
        g_burst_q <= 1'b0;
        g_step_q  <= 1'b0;
        g_dpair_q <= 1'b0;
        bfp_phase_q <= BFP_RD;
        bfp_cnt_q   <= 9'd0;
        bfp_p1_v_q  <= 1'b0;
        bfp_p2_v_q  <= 1'b0;
        bfp_p3_v_q  <= 1'b0;
        for (int bk = 0; bk < 16; bk++) bfp_max_q[bk] <= 16'd0;
        g_gphase  <= 1'b0;
        g_pf_valid <= 1'b0;
        g_state   <= G_BFP;
      end else if (seq_agu_start && (dma_state == DMA_IDLE) && !g_busy) begin
        /* 序列器发出的 post 搬运：burst 固定，step 由 uop 的 bit10 决定；
         * 表基址/方向/bank 由当前微码字给出。 */
        g_done_q  <= 1'b0;
        g_ti_q    <= 5'd0;
        g_li_q    <= seq_op_base;
        g_lbase_q <= seq_op_base;
        g_lend_q  <= seq_op_base + seq_lanes_q - 6'd1;
        g_tend_q  <= 5'd15;
        g_lane_q  <= g_lane[seq_op_base];
        g_lane_n  <= g_lane[seq_op_base + 6'd1];
        g_dir_q   <= seq_op_dir;
        g_bcast_q <= 1'b0;
        g_burst_q <= 1'b1;
        g_step_q  <= seq_uop[10];
        g_dpair_q <= 1'b0;
        g_dp_beat_q <= 6'd0;
        seq_run_dir_q  <= seq_op_dir;
        seq_run_base_q <= seq_op_base;
        g_gphase  <= 1'b0;
        g_pf_valid <= 1'b0;
        g_state   <= G_BURST;
        g_bstate  <= B_AR;
      end else if (g_state == G_GATH) begin
        if (g_gphase) begin
          if (m_axi_rvalid) begin
            if (g_last) begin
              g_state  <= G_IDLE;
              g_done_q <= 1'b1;
              g_pf_valid <= 1'b0;
            end else begin
              /* 下一个元素若已有预取 AR 在途（含本拍刚握手），直接进入等 R；
               * 否则回到 AR 阶段。 */
              g_gphase <= (!g_nconst && (g_pf_valid || g_pf_hs)) ? 1'b1 : 1'b0;
              g_pf_valid <= 1'b0;
              g_lane_q <= g_lane_n;
              g_lane_n <= g_lane[g_li_next2];
              if (g_li_end) begin
                g_li_q <= g_lbase_q;
                g_ti_q <= g_ti_q + 5'd1;
              end else begin
                g_li_q <= g_li_q + 6'd1;
              end
            end
          end else if (g_pf_hs) begin
            g_pf_valid <= 1'b1;
          end
        end else if (g_is_const) begin
          if (g_last) begin
            g_state  <= G_IDLE;
            g_done_q <= 1'b1;
          end else begin
            g_lane_q <= g_lane_n;
            g_lane_n <= g_lane[g_li_next2];
            if (g_li_end) begin
              g_li_q <= g_lbase_q;
              g_ti_q <= g_ti_q + 5'd1;
            end else begin
              g_li_q <= g_li_q + 6'd1;
            end
          end
        end else if (m_axi_arready) begin
          g_gphase <= 1'b1;
        end
      end else if (g_state == G_BURST) begin
        // burst 每次进入 B_AR 时按当前 (lane, ti) 预载段边界：
        //   ti==0：新 lane 的第一段（不跨 mod 则 bend=15、无第二段）；
        //   ti!=0：跨 mod 回绕后的第二段（bend=15、无第三段）。
        if (!g_dir_q) begin
        // lane-major burst gather：每段一次 AR（arsize=2；arlen=段末-ti），R beat
        // 依次写对应 tile 的同一 dst word（tdst=128）；const lane 在 B_AR 拍广播写。
        case (g_bstate)
          B_AR: begin
            if (g_dpair_q || g_dp_new) begin
              g_dp_beat_q <= 6'd0;
              g_dp_end_q  <= g_dp_end_next;
              if (g_is_const) begin
                if (g_li_end) begin
                  g_state  <= G_IDLE;
                  g_done_q <= 1'b1;
                end else begin
                  g_lane_q <= g_lane_n;
                  g_lane_n <= g_lane[g_li_next2];
                  g_li_q   <= g_li_q + 6'd1;
                  g_ti_q   <= 5'd0;
                end
              end else if (m_axi_arready) begin
                g_bstate <= B_R;
              end
            end else begin
              if (g_ti_q == 5'd0) begin
                g_bend_q <= g_bend_init;
                g_seg2_q <= g_bwrap;
              end else begin
                g_bend_q <= g_tlast;
                g_seg2_q <= 1'b0;
              end
              g_t1_q <= g_t1c;
              if (g_p0) begin
                g_tl_q <= 6'd16;
                g_th_q <= {1'b0, g_ti_q};
              end else begin
                g_tl_q <= {1'b0, g_ti_q};
                g_th_q <= {1'b0, g_ti_q} + 6'd1;
              end
              if (g_is_const) begin
                if (g_li_end) begin
                  g_state  <= G_IDLE;
                  g_done_q <= 1'b1;
                end else begin
                  g_lane_q <= g_lane_n;
                  g_lane_n <= g_lane[g_li_next2];
                  g_li_q   <= g_li_q + 6'd1;
                  g_ti_q   <= 5'd0;
                end
              end else if (m_axi_arready) begin
                g_bstate <= B_R;
              end
            end
          end
          B_R: begin
            if (g_dpair_q || g_dp_new) begin
              if (m_axi_rvalid) begin
                if (g_dp_beat_q == g_dp_end_q) begin
                  if (g_li_end) begin
                    g_state  <= G_IDLE;
                    g_done_q <= 1'b1;
                  end else begin
                    g_lane_q <= g_lane_n;
                    g_lane_n <= g_lane[g_li_next2];
                    g_li_q   <= g_li_q + 6'd1;
                    g_ti_q   <= 5'd0;
                    g_dp_beat_q <= 6'd0;
                    g_bstate <= B_AR;
                  end
                end else begin
                  g_dp_beat_q <= g_dp_beat_q + 6'd1;
                end
              end
            end else if (m_axi_rvalid && g_burst_beat_ok) begin
              if (g_lastbeat) begin
                if (g_gp_arvalid && m_axi_arready) begin
                  /* 下一段/下一 lane 的 AR 已在最后 R beat 同拍握手，直接
                   * 留在 B_R 收新 burst 的 R；参数按预取目标装载。 */
                  if (g_ovl_seg2) begin
                    g_ti_q   <= g_ovl_ti;
                    g_bend_q <= g_tlast;
                    g_seg2_q <= 1'b0;
                  end else begin
                    g_lane_q <= g_lane_n;
                    g_lane_n <= g_lane[g_li_next2];
                    g_li_q   <= g_li_q + 6'd1;
                    g_ti_q   <= 5'd0;
                    g_bend_q <= g_ovl_bend_init;
                    g_seg2_q <= g_ovl_bwrap;
                  end
                  g_t1_q   <= g_ovl_t1c;
                  g_tl_q   <= g_ovl_tl_next;
                  g_th_q   <= g_ovl_th_next;
                  g_bstate <= B_R;
                end else if (g_seg2_q) begin
                  g_ti_q   <= g_bend_q + 5'd1;
                  g_bstate <= B_AR;
                end else if (g_li_end) begin
                  g_state  <= G_IDLE;
                  g_done_q <= 1'b1;
                end else begin
                  g_lane_q <= g_lane_n;
                  g_lane_n <= g_lane[g_li_next2];
                  g_li_q   <= g_li_q + 6'd1;
                  g_ti_q   <= 5'd0;
                  g_bstate <= B_AR;
                end
              end else if (g_tl_valid) begin
                g_tl_q <= g_tl_q + 6'd2;
                g_th_q <= g_th_q + 6'd2;
              end else begin
                g_tl_q <= g_th_q + 6'd1;
                g_th_q <= g_th_q + 6'd2;
              end
            end
          end
          default: g_bstate <= B_AR;
        endcase
        end else begin
        // lane-major burst scatter：每段一次 AW（awsize=2；awlen=段末-ti），W beat
        // 依次写对应 tile 的同一 dst word（SPAD 读侧 1 字/拍流水）；跨 mod lane
        // 拆两段发两笔写（第二段地址回绕到行首，SPAD 读地址继续累加）。
        case (g_bstate)
          B_AR: begin
            if (g_dp_new) begin
              /* spair：读地址 = tile 0 的 dst word（lane off 是 word，beat 推 tile）；
               * tburst：读地址 = 本 lane（tile）的 word 0（beat 推 word）。
               * tile 位：spair 从 0 起（beat 推进），tburst 用 lane 索引。 */
              g_dp_beat_q <= 6'd0;
              g_dp_end_q  <= g_dp_end_next;
              /* SPAD 读数据是同步寄存输出：B_AR 拍 bank 以 g_dword0 的 word
               * 预读，首个 B_W 拍的输出即 word 基址。tburst 每拍 word+1，因此
               * 读地址必须领先数据一拍：初始给 dstbase+1（H-06 起始偏移；dstbase=0
               * 时与旧 word 1 逐字一致），B_W 第 j 拍给出 dstbase+j+1，输出 dstbase+j。 */
              g_rd_word_q <= g_tburst_q
                             ? {1'b0, g_tb_tile[3:0], 1'b0,
                                (6'd1 + g_dstbase_q[5:0])}
                             : {1'b0, 4'b0000, 1'b0, g_dword0[5:0]};
            end else if (g_ti_q == 5'd0) begin
              g_rd_word_q <= g_dword0[11:0];
              g_bend_q <= g_bend_init;
              g_seg2_q <= g_bwrap;
            end else begin
              g_bend_q <= g_tlast;
              g_seg2_q <= 1'b0;
            end
            if (!g_dp_new) begin
              g_t1_q <= g_t1c;
              if (g_p0) begin
                g_tl_q <= 6'd16;
                g_th_q <= {1'b0, g_ti_q};
              end else begin
                g_tl_q <= {1'b0, g_ti_q};
                g_th_q <= {1'b0, g_ti_q} + 6'd1;
              end
            end else begin
              /* 新模式：tl 用作 beat 索引（wstrb 已强制 FF，不依赖 tl/th）。 */
              g_tl_q <= 6'd0;
              g_th_q <= 6'd0;
            end
            if (g_is_const) begin
              if (g_li_end) begin
                g_state  <= G_IDLE;
                g_done_q <= 1'b1;
              end else begin
                g_lane_q <= g_lane_n;
                g_lane_n <= g_lane[g_li_next2];
                g_li_q   <= g_li_q + 6'd1;
                g_ti_q   <= 5'd0;
              end
            end else if (m_axi_awready) begin
              g_bstate <= B_W;
            end
          end
          B_W: begin
            if (m_axi_wready) begin
              if (g_dp_new ? g_dp_lastbeat : g_lastbeat) begin
                g_bstate <= B_B;
              end else if (g_dp_new) begin
                g_dp_beat_q <= g_dp_beat_q + 6'd1;
                g_rd_word_q <= g_dp_rd_next;
              end else if (g_tl_valid) begin
                g_tl_q <= g_tl_q + 6'd2;
                g_th_q <= g_th_q + 6'd2;
              end else begin
                g_tl_q <= g_th_q + 6'd1;
                g_th_q <= g_th_q + 6'd2;
              end
            end
          end
          B_B: begin
            if (m_axi_bvalid) begin
              if (g_dp_new) begin
                /* 新模式：无段拆分/预取，B 后直接下一 lane 或结束。 */
                if (g_li_end) begin
                  g_state  <= G_IDLE;
                  g_done_q <= 1'b1;
                end else begin
                  g_lane_q <= g_lane_n;
                  g_lane_n <= g_lane[g_li_next2];
                  g_li_q   <= g_li_q + 6'd1;
                  g_ti_q   <= 5'd0;
                  g_bstate <= B_AR;
                end
              end else if (g_sb_early && m_axi_awready) begin
                /* B 握手同拍提前 AW 也握手：直接进下一笔的 B_W */
                if (g_ovl_seg2) begin
                  g_ti_q   <= g_ovl_ti;
                  g_bend_q <= g_tlast;
                  g_seg2_q <= 1'b0;
                  g_t1_q   <= g_tlast;
                  g_tl_q   <= g_ovl_tl_next;
                  g_th_q   <= g_ovl_th_next;
                  g_bstate <= B_W;
                end else begin
                  g_lane_q <= g_lane_n;
                  g_lane_n <= g_lane[g_li_next2];
                  g_li_q   <= g_li_q + 6'd1;
                  g_ti_q   <= 5'd0;
                  g_bend_q <= g_ovl_bend_init;
                  g_seg2_q <= g_ovl_bwrap;
                  g_t1_q   <= g_ovl_t1c;
                  g_tl_q   <= g_ovl_tl_next;
                  g_th_q   <= g_ovl_th_next;
                  g_rd_word_q <= g_ovl_dword0[11:0];
                  g_bstate <= B_W;
                end
              end else if (g_seg2_q) begin
                g_ti_q   <= g_bend_q + 5'd1;
                g_bstate <= B_AR;
              end else if (g_li_end) begin
                g_state  <= G_IDLE;
                g_done_q <= 1'b1;
              end else begin
                g_lane_q <= g_lane_n;
                g_lane_n <= g_lane[g_li_next2];
                g_li_q   <= g_li_q + 6'd1;
                g_ti_q   <= 5'd0;
                g_bstate <= B_AR;
              end
            end
          end
          default: g_bstate <= B_AR;
        endcase
        end
      end else if (g_state == G_SCAT) begin
        // ---- FIFO 推/弹 ----
        if (g_push) begin
          g_fifo_data[g_fifo_wp] <= dma_rd_data;
          g_fifo_addr[g_fifo_wp] <= g_r_saddr_q;
          g_fifo_wp <= g_fifo_wp + 2'd1;
        end
        if (g_pop)
          g_fifo_rp <= g_fifo_rp + 2'd1;
        case ({g_push, g_pop})
          2'b10:   g_fifo_cnt <= g_fifo_cnt + 3'd1;
          2'b01:   g_fifo_cnt <= g_fifo_cnt - 3'd1;
          default: ;
        endcase

        // ---- 读侧（SPAD → FIFO）----
        case (g_rstate)
          SC_R_SET: begin
            if (g_is_const) begin
              if (g_last) g_rstate <= SC_R_DONE;
              else begin
                g_lane_q <= g_lane_n;
                g_lane_n <= g_lane[g_li_next2];
                if (g_li_end) begin
                  g_li_q <= g_lbase_q;
                  g_ti_q <= g_ti_q + 5'd1;
                end else begin
                  g_li_q <= g_li_q + 6'd1;
                end
              end
            end else if (g_fifo_cnt < 3'd4) begin
              g_rd_word_q <= g_dword;
              g_r_saddr_q <= g_saddr;
              g_rstate    <= SC_R_WAIT;
            end
          end
          SC_R_WAIT: begin
            /* SET 拍已组合给出读地址，本拍 SPAD 数据有效：直接推 FIFO。 */
            if (g_last) begin
              g_rstate <= SC_R_DONE;
            end else begin
              g_rstate <= SC_R_SET;
              g_lane_q <= g_lane_n;
              g_lane_n <= g_lane[g_li_next2];
              if (g_li_end) begin
                g_li_q <= g_lbase_q;
                g_ti_q <= g_ti_q + 5'd1;
              end else begin
                g_li_q <= g_li_q + 6'd1;
              end
            end
          end
          SC_R_CAP: begin
            if (g_last) begin
              g_rstate <= SC_R_DONE;
            end else begin
              g_rstate <= SC_R_SET;
              g_lane_q <= g_lane_n;
              g_lane_n <= g_lane[g_li_next2];
              if (g_li_end) begin
                g_li_q <= g_lbase_q;
                g_ti_q <= g_ti_q + 5'd1;
              end else begin
                g_li_q <= g_li_q + 6'd1;
              end
            end
          end
          SC_R_DONE: ;
          default: g_rstate <= SC_R_DONE;
        endcase

        // ---- 写侧（FIFO → AXI AW/W/B）----
        if (g_pop) begin
          g_wdata_q  <= g_fifo_data[g_fifo_rp];
          g_awaddr_q <= g_fifo_addr[g_fifo_rp];
        end
        case (g_wstate)
          SC_W_IDLE: if (g_fifo_cnt != 3'd0) g_wstate <= SC_W_AW;
          SC_W_AW:   if (m_axi_awready) g_wstate <= SC_W_W;
          SC_W_W:    if (m_axi_wready)  g_wstate <= SC_W_B;
          SC_W_B:    if (m_axi_bvalid) begin
            if (g_fifo_cnt != 3'd0) begin
              /* 早发 AW 已在 B 拍成交（slave 已进 A_WR）→ 直接发 W */
              if (g_awvalid && m_axi_awready) g_wstate <= SC_W_W;
              else                            g_wstate <= SC_W_AW;
            end else begin
              g_wstate <= SC_W_IDLE;
            end
          end
        endcase

        // ---- 读完、FIFO 空、最后一个写响应也完成 ----
        if ((g_rstate == SC_R_DONE) && (g_wstate == SC_W_IDLE) &&
            (g_fifo_cnt == 3'd0)) begin
          g_state  <= G_IDLE;
          g_done_q <= 1'b1;
        end
      end else if (g_state == G_SHUF) begin
        /* SPAD shuffle（addr_mode=2）：SETUP 给出首个读地址；RUN 每拍锁存
         * 当前元素并写上一拍元素；DRAIN 写最后一个元素后 done。
         * 读口在 RUN 拍用当前元素地址（上一拍已给出），写口用 shuf_dst_q
         * 延迟一拍的目的字，避免读写同一拍混叠。 */
        case (g_shuf_phase_q)
          SHUF_SETUP: begin
            g_shuf_phase_q <= SHUF_RUN;
            g_shuf_valid_q <= 1'b0;
          end
          SHUF_RUN: begin
            if (g_shuf_pair_q) begin
              shuf_data_q    <= dma_rd_b0_sel;   // bank0 = 实部
              shuf_data_hi_q <= dma_rd_b1_sel;   // bank1 = 虚部
            end else begin
              shuf_data_q    <= dma_rd_data;     // 单字：bank 由 src_word[6] 选
              shuf_data_hi_q <= 32'd0;
            end
            shuf_dst_q     <= g_dword[11:0];
            g_shuf_valid_q <= 1'b1;
            if (g_last) begin
              g_shuf_phase_q <= SHUF_DRAIN;
            end else begin
              g_lane_q <= g_lane_n;
              g_lane_n <= g_lane[g_li_next2];
              if (g_li_end) begin
                g_li_q <= g_lbase_q;
                g_ti_q <= g_ti_q + 5'd1;
              end else begin
                g_li_q <= g_li_q + 6'd1;
              end
            end
          end
          SHUF_DRAIN: begin
            g_state        <= G_IDLE;
            g_done_q       <= 1'b1;
            g_shuf_valid_q <= 1'b0;
            g_shuf_phase_q <= SHUF_SETUP;
          end
          default: g_shuf_phase_q <= SHUF_SETUP;
        endcase
      end else if (g_state == G_BFP) begin
        /* R2.2 BFP：RD 拍并行读各 tile 的 word 0..15 累积 max|v|；SH 拍按
         * sh=(bl>0)?13-bl:0 存移位量；WR 拍按 element=(tile,word) 串行
         * 流水读→移位→回写（1 元素/拍，单移位器；bank0 原地）。 */
        case (bfp_phase_q)
          BFP_RD: begin
            if (bfp_cnt_q != 9'd0) begin
              for (int bt = 0; bt < 16; bt++) begin
                logic [31:0] bv, ba;
                logic [15:0] b16;
                bv = tile_dma_rd_b0[bt];
                ba = bv[31] ? (~bv + 32'd1) : bv;
                b16 = (ba[31:15] != 17'd0) ? 16'hFFFF : ba[15:0];
                if (b16 > bfp_max_q[bt]) bfp_max_q[bt] <= b16;
              end
            end
            if (bfp_cnt_q == 9'd16) begin
              bfp_phase_q <= BFP_SH;
              bfp_cnt_q   <= 9'd0;
            end else begin
              bfp_cnt_q <= bfp_cnt_q + 9'd1;
            end
          end
          BFP_SH: begin
            for (int bt = 0; bt < 16; bt++) begin
              logic [4:0] bl;
              logic [15:0] mv;
              mv = bfp_max_q[bt];
              bl = 5'd0;
              for (int bi = 0; bi < 16; bi++)
                if (mv[bi]) bl = bi + 1;
              bfp_sh_q[bt] <= (bl != 5'd0) ? (8'sd13 - $signed({3'b0, bl}))
                                           : 8'sd0;
            end
            bfp_phase_q <= BFP_WR;
            bfp_cnt_q   <= 9'd0;
            bfp_p1_v_q  <= 1'b0;
            bfp_p2_v_q  <= 1'b0;
            bfp_p3_v_q  <= 1'b0;
          end
          BFP_WR: begin
            bfp_p1_v_q    <= (bfp_cnt_q < 9'd256);
            bfp_p1_tile_q <= bfp_cnt_q[7:4];
            bfp_p1_word_q <= {2'b0, bfp_cnt_q[3:0]};
            /* stage1：锁存上一拍读地址对应的 tile 数据与移位量 */
            bfp_p2_v_q <= bfp_p1_v_q;
            if (bfp_p1_v_q) begin
              bfp_p2_data_q <= tile_dma_rd_b0[bfp_p1_tile_q];
              bfp_p2_sh_q   <= bfp_sh_q[bfp_p1_tile_q];
              bfp_p2_tile_q <= bfp_p1_tile_q;
              bfp_p2_word_q <= bfp_p1_word_q;
            end
            /* stage2：按 ph_fx_lshift 语义移位（含右移舍入） */
            bfp_p3_v_q <= bfp_p2_v_q;
            if (bfp_p2_v_q) begin
              bfp_p3_data_q <= bfp_shift_f(bfp_p2_data_q, bfp_p2_sh_q);
              bfp_p3_tile_q <= bfp_p2_tile_q;
              bfp_p3_word_q <= bfp_p2_word_q;
            end
            if (bfp_cnt_q == 9'd259) begin
              g_state    <= G_IDLE;
              g_done_q   <= 1'b1;
              bfp_p1_v_q <= 1'b0;
              bfp_p2_v_q <= 1'b0;
              bfp_p3_v_q <= 1'b0;
            end else begin
              bfp_cnt_q <= bfp_cnt_q + 9'd1;
            end
          end
          default: bfp_phase_q <= BFP_RD;
        endcase
      end

      /* 预挂命令接续：当前 run 完成当拍（或状态机已在 IDLE 时）自动
       * 启动 0x0530 队列项；done 保持 0，直到队列真正清空。 */
      if (g_cmd_q_valid && (g_run_finish || (g_state == G_IDLE))) begin
        g_cmd_q_valid <= 1'b0;
        g_done_q      <= 1'b0;
        g_ti_q        <= 5'd0;
        g_li_q        <= g_cmd_q_word[11:6];
        g_lbase_q     <= g_cmd_q_word[11:6];
        g_lend_q      <= g_cmd_q_word[11:6] + g_cmd_q_lanes[5:0] - 6'd1;
        g_tend_q      <= g_cmd_q_tiles[4:0] - 5'd1;
        g_lane_q      <= g_lane[g_cmd_q_word[11:6]];
        g_lane_n      <= g_lane[g_cmd_q_word[11:6] + 6'd1];
        g_dir_q       <= g_cmd_q_word[1];
        g_bcast_q     <= g_cmd_q_word[12];
        g_burst_q     <= g_cmd_q_word[13];
        g_step_q      <= g_cmd_q_word[14];
        g_dpair_q     <= g_cmd_q_word[2];
        g_spair_q     <= g_cmd_q_word[19] && g_cmd_q_word[13];
        g_tburst_q    <= g_cmd_q_word[20] && g_cmd_q_word[13];
        g_dp_beat_q   <= 6'd0;
        g_gphase      <= 1'b0;
        g_pf_valid    <= 1'b0;
        g_bend_q      <= 5'd15;
        g_seg2_q      <= 1'b0;
        g_tl_q        <= 6'd16;
        g_th_q        <= 6'd16;
        g_t1_q        <= 5'd15;
        g_rd_word_q   <= 12'd0;
        if (g_cmd_q_word[1] && !g_cmd_q_word[13]) begin
          g_state    <= G_SCAT;
          g_rstate   <= SC_R_SET;
          g_wstate   <= SC_W_IDLE;
          g_fifo_wp  <= 2'd0;
          g_fifo_rp  <= 2'd0;
          g_fifo_cnt <= 3'd0;
        end else if (g_cmd_q_word[13]) begin
          g_state  <= G_BURST;
          g_bstate <= B_AR;
        end else begin
          g_state <= G_GATH;
        end
      end
    end
  end

  // ------------------------------------------------------------------
  // FFT 描述符 FSM（0x0700，P2-RTL-SPEC §4.3；R1b 骨架只支持 END）
  // ------------------------------------------------------------------
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      fft_busy_q <= 1'b0; fft_done_q <= 1'b0; fft_error_q <= 1'b0;
      fft_state_q <= 3'd0; fft_cyclecnt_q <= 32'd0; fft_errcode_q <= 32'd0;
    end else begin
      if (fft_busy_q) fft_cyclecnt_q <= fft_cyclecnt_q + 32'd1;
      if (fft_abort_pulse) begin
        fft_busy_q <= 1'b0; fft_done_q <= 1'b0;
        fft_error_q <= 1'b1; fft_errcode_q <= 32'h1;
        fft_state_q <= 3'd0;
      end else case (fft_state_q)
        3'd0: begin
          if (fft_start_pulse && !fft_busy_q &&
              (fft_uopcnt_q != 8'd0) && (fft_uopcnt_q <= 8'd16)) begin
            fft_busy_q <= 1'b1; fft_done_q <= 1'b0; fft_error_q <= 1'b0;
            fft_cyclecnt_q <= 32'd0; fft_errcode_q <= 32'd0;
            fft_state_q <= 3'd1;
          end
        end
        3'd1: fft_state_q <= 3'd2;      /* SETUP: 锁存视图（当前直接在寄存器里） */
        3'd2: begin                     /* RUN: 骨架只执行 END */
          if (fft_uop[0][3:0] == 4'd0) begin
            fft_busy_q <= 1'b0; fft_done_q <= 1'b1; fft_state_q <= 3'd0;
          end else begin
            fft_busy_q <= 1'b0; fft_done_q <= 1'b1; fft_error_q <= 1'b1;
            fft_errcode_q <= 32'h3;     /* op not implemented (R1c) */
            fft_state_q <= 3'd0;
          end
        end
        default: fft_state_q <= 3'd0;
      endcase
    end
  end

  // ------------------------------------------------------------------
  // 小层 AGU 序列器：微码表 + FSM
  // ------------------------------------------------------------------
  localparam logic [1:0] SEQ_OP_END = 2'd0, SEQ_OP_AGU = 2'd1,
                         SEQ_OP_ROW = 2'd2, SEQ_OP_WAIT_ROW = 2'd3;
  always_comb begin
    seq_uop      = seq_uprog[seq_pc_q];
    seq_op       = seq_uop[1:0];
    seq_op_bank  = seq_uop[2];
    seq_op_dir   = seq_uop[3];
    seq_op_base  = seq_uop[9:4] + seq_lane_off[seq_buf_q];
    seq_stage_e  = seq_stage[seq_uop[15:13]];
    seq_stg_cyc  = seq_stage_e[15:0];
    seq_stg_row  = seq_stage_e[24:16];
    seq_stg_tiles_m1 = seq_stage_e[25:22];
    seq_stg_lanes_m1 = seq_stage_e[29:26];
    seq_stg_dual = seq_stage_e[30];
    seq_stg_t128 = seq_stage_e[31];
    seq_cfg_en    = (seq_phase_q == 3'd1);
    seq_agu_start = (seq_phase_q == 3'd2) && (seq_op == SEQ_OP_AGU) &&
                    !(seq_stg_en_q && seq_uop[12]);
    seq_shuf_start = seq_stg_en_q && (seq_phase_q == 3'd2) &&
                     (seq_op == SEQ_OP_AGU) && seq_uop[12] && !seq_uop[3];
    seq_bfp_start  = seq_stg_en_q && (seq_phase_q == 3'd2) &&
                     (seq_op == SEQ_OP_AGU) && seq_uop[12] && seq_uop[3];
    seq_row_start = (seq_phase_q == 3'd2) && (seq_op == SEQ_OP_ROW);
    seq_row_data  = 32'd0;
    seq_row_data[15:0]  = seq_stg_en_q ? seq_stg_cyc : seq_kcyc_q;
    seq_row_data[25:17] = seq_stg_en_q ? seq_stg_row : seq_krow_q;
    seq_row_data[16]    = seq_op_bank;
    seq_row_data[26]    = seq_uop[11];  /* flip32：由微码给出 */
    seq_row_data[27]    = 1'b1;         /* apply bank */
    seq_row_data[31]    = 1'b1;         /* packed start */
  end

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      seq_kcyc_q <= 16'd0; seq_krow_q <= 9'd0; seq_lanes_q <= 6'd0;
      seq_buf_q <= 1'b0; seq_src_q <= 32'd0;
      seq_busy_q <= 1'b0; seq_done_q <= 1'b0;
      seq_pc_q <= 5'd0; seq_phase_q <= 3'd0;
      for (int si = 0; si < 32; si++) seq_uprog[si] <= 16'd0;
      seq_tstep_cfg[0] <= 16'd1; seq_tstep_cfg[1] <= 16'd1;
      seq_mod_cfg[0]   <= 16'd0; seq_mod_cfg[1]   <= 16'd0;
      seq_lane_off[0]  <= 6'd0;  seq_lane_off[1]  <= 6'd0;
      seq_stg_en_q     <= 1'b0;
      for (int sj = 0; sj < 16; sj++) seq_stage[sj] <= 32'd0;
    end else begin
      if (wr_en && (wr_addr == 17'h0540) && wr_data[62] && !seq_busy_q) begin
        seq_kcyc_q  <= wr_data[15:0];
        seq_krow_q  <= wr_data[24:16];
        seq_lanes_q <= wr_data[30:25];
        seq_buf_q   <= wr_data[31];
        seq_src_q   <= {wr_data[61:32], 2'b00};
        seq_busy_q  <= 1'b1;
        seq_done_q  <= 1'b0;
        seq_pc_q    <= 5'd0;
        seq_phase_q <= 3'd1;   /* 下一拍执行 CFG */
      end else begin
        case (seq_phase_q)
          3'd0: ;
          3'd1: seq_phase_q <= 3'd2;   /* CFG 已在本拍写入配置寄存器 */
          3'd2: begin
            case (seq_op)
              SEQ_OP_AGU: begin
                seq_pc_q    <= seq_pc_q + 5'd1;
                seq_phase_q <= 3'd3;   /* 等 AGU done */
              end
              SEQ_OP_ROW: begin
                seq_pc_q    <= seq_pc_q + 5'd1;
              end
              SEQ_OP_WAIT_ROW: begin
                seq_pc_q    <= seq_pc_q + 5'd1;
                seq_phase_q <= 3'd4;   /* 等内核 done */
              end
              default: begin           /* SEQ_OP_END */
                seq_busy_q  <= 1'b0;
                seq_done_q  <= 1'b1;
                seq_phase_q <= 3'd0;
              end
            endcase
          end
          3'd3: if (g_done_q && !g_busy) seq_phase_q <= 3'd2;
          3'd4: if (done && !busy)       seq_phase_q <= 3'd2;
          default: seq_phase_q <= 3'd0;
        endcase
      end
    end
  end

  // 引擎状态观测（tb 可直接读）：[7:4] state, [3] dir, [2:0] li
  // 写入 dbg_o 的低位在下面 mux 后不可得，这里单开一个端口由 top 输出。
  // ---- AXI 主口 mux：地址生成引擎优先，线性 DMA 其余时间 ----
  assign m_axi_arvalid = g_busy ? (g_arvalid || g_pf_arvalid ||
                                    g_burst_arvalid || g_gp_arvalid)
                                : dma_arvalid;
  /* burst scatter 的 64-bit W beat：低/高字直接取相邻两个 tile 的 SPAD
   * 读出字（所有 tile 共享同一 bank/word 读地址，16 个 tile 并行输出）。 */
  wire [31:0] g_pair_lo = tile_dma_rd[g_tl_q[3:0]];
  wire [31:0] g_pair_hi = tile_dma_rd[g_th_q[3:0]];
  assign m_axi_araddr  = g_busy ? ((g_state == G_GATH)
                                   ? (g_arvalid ? g_saddr : g_nsaddr)
                                   : (g_state == G_BURST)
                                     ? {g_gp_sword[29:1], 3'b000}
                                     : g_saddr)
                                : dma_araddr;
  assign m_axi_arsize  = (g_busy && (g_state == G_BURST)) ? 3'b011 : AX_SIZE;
  assign m_axi_arlen   = g_busy ? ((g_state == G_BURST)
                                    ? ((g_dpair_q || g_dp_new)
                                       ? {2'd0, g_dp_end_q}
                                       : (g_gp_arvalid ? g_ovl_barlen : g_barlen))
                                    : 8'd0)
                                : dma_arlen;
  wire g_sb = g_busy && (g_state == G_BURST) && g_dir_q;   /* burst scatter */
  assign m_axi_awvalid = g_busy ? (g_sb ? g_sburst_awvalid : g_awvalid) : dma_awvalid;
  wire [31:0] g_scat_awaddr_w = g_scat_aw_early ? g_fifo_addr[g_fifo_rp]
                                                : g_awaddr_q;
  assign m_axi_awaddr  = g_busy ? (g_sb
                                    ? (g_sb_early ? {g_ovl_sword[29:1], 3'b000}
                                                  : {g_sword[29:1], 3'b000})
                                    : {g_scat_awaddr_w[31:3], 3'b000})
                                : dma_awaddr;
  assign m_axi_awsize  = g_sb ? 3'b011 : AX_SIZE;
  assign m_axi_awlen   = g_busy ? (g_sb
                                    ? ((g_spair_q || g_tburst_q)
                                       ? {2'd0, g_dp_end_q}
                                       : (g_sb_early ? g_ovl_barlen : g_barlen))
                                    : 8'd0)
                                : dma_awlen;
  assign m_axi_wvalid  = g_busy ? (g_sb ? g_sburst_wvalid : g_wvalid) : dma_wvalid;
  /* 新模式 lastbeat：beat 计数到 dp_end_q。 */
  wire g_dp_lastbeat = (g_dp_beat_q == g_dp_end_q);
  /* 新模式 W beat 推进：beat+1，同时读地址 +1 tile（spair）或 +1 word（tburst）。
   * g_rd_word_q 布局 {1'b0, tile[3:0], bank, word[5:0]}：tile LSB 在 bit7
   * （+12'h080），word 在 bit0（+1）。 */
  wire [11:0] g_dp_rd_next = g_tburst_q ? (g_rd_word_q + 12'd1)
                                        : (g_rd_word_q + 12'h080);
  assign m_axi_wdata   = g_busy ? (g_sb
                                        ? ((g_spair_q || g_tburst_q)
                                           ? {dma_rd_b1_sel, dma_rd_b0_sel}
                                           : {g_pair_hi, g_pair_lo})
                                        : {2{g_wdata_q}})
                                : dma_wdata;
  assign m_axi_wstrb   = g_busy ? (g_sb
                                  ? ((g_spair_q || g_tburst_q)
                                     ? 8'hFF
                                     : { {4{g_th_valid}}, {4{g_tl_valid}} })
                                  : (g_awaddr_q[2] ? 8'hF0 : 8'h0F))
                                : dma_wstrb;
  assign m_axi_wlast   = g_busy ? (g_sb ? (g_dp_new ? g_dp_lastbeat : g_lastbeat) : 1'b1)
                                : dma_wlast;
  assign m_axi_bready  = g_busy ? (g_sb ? g_sburst_bready : g_bready) : dma_bready;
  assign m_axi_rready  = g_busy ? (g_rready || g_burst_rready) : dma_rready;


  // Global control is action-only: every tile decodes its own microcode
  // `jmp` bit, and the array jumps in lockstep when any tile asks for it.
  // No target value and no target index crosses the array: each tile jumps
  // to the `jtgt` field of its own instruction.
  assign jump_any = |tile_jmp;
  // A run start resets every tile's PC so back-to-back runs are independent.
  assign start_pulse = (wr_en && (wr_addr == 17'h0000) && wr_data[0])
                       || packed_start || seq_row_start;
  assign run_any  = |tile_run;
  assign step_en  = 1'b1;

  // 16 tiles: one PE + private 2-bank x 64-word local scratchpad + local IMEM.
  genvar ti, tj;
  generate
    for (ti = 0; ti < N; ti++) begin : g_tile_row
      for (tj = 0; tj < N; tj++) begin : g_tile_col
        logic [4:0]  op;
        logic [4:0]  src_a, src_b;
        logic [3:0]  dst;
        logic [15:0] imm;
        logic        spad_we;
        logic [10:0] spad_raddr, spad_waddr;
        logic [31:0] spad_wdata, spad_rdata;
        logic [31:0] bank0_rdata, bank1_rdata;
        logic        bank0_we, bank1_we;

        // Per-tile program counter and fetched instruction.  The jump target
        // lives in the instruction word, so nothing about control flow is
        // broadcast: the only global signal is the 1-bit `jump_any` action.
        logic [10:0] pc_q;
        logic [63:0] inst_q;
        logic        jmp_q;
        logic [10:0] jtgt_q;
        (* keep *) logic tile_run_q;
        (* keep *) logic tile_en_q;
        (* keep *) logic tile_en_d;
        logic        tile_clk;
        logic        tile_gate_en;

        // Local run/enable: each tile owns its execute flag, so the global
        // start is a pulse and `en` only fans out inside this tile.
        always_ff @(posedge clk or negedge rst_n)
          if (!rst_n) begin
            tile_run_q <= 1'b0;
            tile_en_q  <= 1'b0;
            tile_en_d  <= 1'b0;
          end else begin
            if (busy)          tile_run_q <= 1'b1;
            else if (done)     tile_run_q <= 1'b0;
            tile_en_q <= tile_run_q;
            tile_en_d <= tile_en_q;
          end
        assign tile_run[ti][tj] = tile_run_q;
        assign tile_run_f[ti*N+tj] = tile_run_q;
        assign tile_op[ti*N+tj]    = op;

        // Clock gating instead of a broadcast enable: the OR of the two enable
        // stages only drives one CLKGATE E pin per tile (16 loads total).  The
        // second stage keeps the gated clock on for one extra edge after the
        // run ends so the 3-stage PE drains completely (EX1 write-back plus the
        // 2-cycle MUL/MAC EX2 stage); with a single stage a trailing MUL/MAC
        // left `m2_valid_q` set and its write-back leaked into the next run.
        // The two taps move in order (en_q rises first, en_d falls last), so
        // the OR is glitch-free.
        assign tile_gate_en = tile_en_q | tile_en_d;
`ifdef SYNTHESIS
        (* keep, dont_touch *) CLKGATE_X1 u_cg (
            .CK(clk), .E(tile_gate_en), .GCK(tile_clk));
`else
        assign tile_clk = clk & tile_gate_en;
`endif

        // Local PC: +1 normally, load own jtgt when the array takes a jump.
        // A run start loads the segment's start row (NUM_CYCLES[30:17]); 0
        // keeps the legacy behaviour of starting at row 0.
        always_ff @(posedge clk or negedge rst_n)
          if (!rst_n)          pc_q <= 11'd0;
          else if (start_pulse) pc_q <= {2'b0, start_row_w[8:0]};
          else if (jump_any)   pc_q <= jtgt_q;
          else if (tile_run_q) pc_q <= pc_q + 11'd1;

        // Per-tile instruction memory: 512 x 64, one read port.
        // Simulation uses a behavioural array so the testbench can load
        // microcode; synthesis instantiates the macro.
        logic        imem_we;
        logic [8:0]  imem_waddr;
        logic [63:0] imem_wdata;
        /* 两个写源：主机 MMIO 槽写、拷贝引擎 RAM→IMEM 装载。同一拍只会有
         * 一个有效（HAL 串行调用），主机优先。 */
        assign imem_we    = imem_we_oh[ti*N+tj] | dma_imem_we_oh[ti*N+tj];
        assign imem_waddr = imem_we_oh[ti*N+tj] ? host_imem_addr : dma_imem_addr;
        assign imem_wdata = imem_we_oh[ti*N+tj] ? host_imem_data : dma_imem_data;
        // Fetch only while the array is busy.  When a run ends `pc_q` freezes
        // at an arbitrary row and the old code kept re-reading `imem[pc_q]`
        // into `inst_q` forever.  If that leftover row happens to be an ST,
        // the PE's ID-stage decode drives `spad_we` permanently: the idle PE
        // then rewrites the scratchpad on every clock and, because the PE wins
        // the spad write-port arbitration over the host, blocks every host/DMA
        // upload.  Forcing inst_q to NOP (0) while not busy also keeps a stale
        // fetch from leaking into the pipeline at the run boundary.
`ifdef IMEM_MACRO
        // Registered macro read: gate with a matching registered enable so
        // the macro path has the same cycle behaviour as the behavioural one.
        logic [63:0] imem_rdata;
        logic        fetch_en_q;
        always_ff @(posedge clk or negedge rst_n)
          if (!rst_n) fetch_en_q <= 1'b0;
          else        fetch_en_q <= busy;
        fakeram45_512x64 u_imem (
            .clk       (clk),
            .ce_in     (1'b1),
            .we_in     (imem_we),
            .addr_in   (imem_we ? imem_waddr : pc_q[8:0]),
            .wd_in     (imem_wdata),
            .w_mask_in (64'hFFFF_FFFF_FFFF_FFFF),
            .rd_out    (imem_rdata)
        );
        assign inst_q = fetch_en_q ? imem_rdata : 64'd0;
`else
        logic [63:0] imem [0:511];
        always_ff @(posedge clk) begin
          if (imem_we) imem[imem_waddr] <= imem_wdata;
          if (busy)    inst_q <= imem[pc_q[8:0]];
          else         inst_q <= 64'd0;
        end
`endif

        assign jmp_q  = inst_q[34];
        assign jtgt_q = inst_q[45:35];
        assign tile_jmp[ti][tj] = jmp_q;

        // 与 cgra_pkg.pack_inst / cgra_array 的 INST_* 位域一致：
        //   [46] op[4]  [33:30] op[3:0]  [29:25] src_a  [24:20] src_b
        //   [19:16] dst  [15:0] imm
        // 旧 4-bit 微码 bit46=0，编码完全兼容；ISA v2 新 op 用 bit46=1。
        assign op    = {inst_q[46], inst_q[33:30]};
        assign src_a = inst_q[29:25];
        assign src_b = inst_q[24:20];
        assign dst   = inst_q[19:16];
        assign imm   = inst_q[15:0];

        // Private local scratchpad: 2 banks x 64 words = 512 B/tile.
        // Two write sources share the single write port: the PE (ST) and the
        // host/copy engine.  The PE wins if both target the same bank.
        logic        dma_sel_tile, mmio_sel_tile, host_sel_tile;
        logic        host_bank;
        logic [5:0]  host_word;
        logic [31:0] host_wdata;

        assign dma_sel_tile  = dma_we_oh[ti*N+tj];
        assign mmio_sel_tile = mmio_we_oh[ti*N+tj];
        assign host_sel_tile = dma_sel_tile || mmio_sel_tile;
        assign host_bank     = dma_sel_tile ? host_dma_bank : host_spad_bank;
        assign host_word     = dma_sel_tile ? host_dma_word : host_spad_word;
        /* burst gather 的 64-bit R beat：低字写 tl tile，高字写 th tile。
         * 直接用 one-hot 选择（th_sel_tile）避免生成块里的位宽转换。 */
        logic th_sel_tile;
        assign th_sel_tile   = g_burst_pair && g_th_valid && dma_we_oh[ti*N+tj] &&
                               (g_tl_q != g_th_q) &&
                               ({2'b0, g_th_q[3:0]} == (ti*N+tj));
        assign host_wdata    = dma_sel_tile
                             ? (th_sel_tile ? host_dma_data_hi : host_dma_data)
                             : host_spad_wdata;

        // 冲突观测：PE 的 ST 与 host/DMA 的写落在同一 bank / 同一字（PE 优先，
        // host 写被丢弃）。每个 tile 私有 2 bank，PE 每拍最多 1 次访存，所以
        // 冲突只会出现在“PE 写 + host 写”同拍。
        /* PE 侧 bank 位经 0x0528 翻转；host/AGU/DMA 用物理 bank（host_bank）。 */
        logic pe_wbank;
        assign pe_wbank = spad_waddr[6] ^
                          (pe_bank_flip && (!pe_flip32 ||
                                            (spad_waddr[10:5] == 6'd0)));
        assign tile_bank_conf[ti*N+tj] = spad_we && host_sel_tile &&
                                         (g_dpair_we || (pe_wbank == host_bank));
        if (ti == 0 && tj == 0) begin : g_tile0_dbg
          assign tile0_spad_we  = spad_we;
          assign tile0_pe_wbank = pe_wbank;
        end
        assign tile_word_conf[ti*N+tj] = spad_we && host_sel_tile &&
                                         (g_dpair_we || (pe_wbank == host_bank)) &&
                                         (spad_waddr[5:0] == host_word);

        assign bank0_we = (spad_we && (pe_wbank == 1'b0)) ||
                          (host_sel_tile && (g_dpair_we || g_shuf_pair_we ||
                                             (host_bank == 1'b0)));
        assign bank1_we = (spad_we && (pe_wbank == 1'b1)) ||
                          (host_sel_tile && (g_dpair_we || g_shuf_pair_we ||
                                             (host_bank == 1'b1)));

        // Write address/data mux: PE ST has priority, host fills otherwise.
        // dpair：低字写 bank0、高字写 bank1，同 tile 同 word。
        logic [5:0]  b0_waddr, b1_waddr;
        logic [31:0] b0_wdata, b1_wdata;
        assign b0_waddr = (spad_we && (pe_wbank == 1'b0)) ? spad_waddr[5:0] : host_word;
        assign b1_waddr = (spad_we && (pe_wbank == 1'b1)) ? spad_waddr[5:0] : host_word;
        assign b0_wdata = (spad_we && (pe_wbank == 1'b0)) ? spad_wdata
                         : (g_dpair_we ? m_axi_rdata[31:0] : host_wdata);
        assign b1_wdata = (spad_we && (pe_wbank == 1'b1)) ? spad_wdata
                         : (g_dpair_we ? m_axi_rdata[63:32]
                            : (g_shuf_pair_we ? shuf_data_hi_q : host_wdata));

        logic [31:0] host_rd_b0, host_rd_b1;
        logic [31:0] dma_rd_b0, dma_rd_b1;
        spad_bank_bb64 u_spad_b0 (
            .clk   (clk),
            .we    (bank0_we),
            .waddr (b0_waddr),
            .wdata (b0_wdata),
            .raddr (spad_raddr[5:0]),
            .rdata (bank0_rdata),
            .raddr2(host_spad_word),
            .rdata2(host_rd_b0),
            .raddr3(dma_rd_word[5:0]),
            .rdata3(dma_rd_b0)
        );
        spad_bank_bb64 u_spad_b1 (
            .clk   (clk),
            .we    (bank1_we),
            .waddr (b1_waddr),
            .wdata (b1_wdata),
            .raddr (spad_raddr[5:0]),
            .rdata (bank1_rdata),
            .raddr2(host_spad_word),
            .rdata2(host_rd_b1),
            .raddr3(dma_rd_word[5:0]),
            .rdata3(dma_rd_b1)
        );
        // The SPAD bank output is registered: during EX of row r the PE reads
        // the word addressed in ID of row r-1, while `spad_raddr` now carries
        // row r's address.  The bank select must therefore be registered at the
        // same edge as the bank read data, otherwise back-to-back LDs that
        // switch bank (bit 6 toggles) pick the wrong bank's data.
        logic spad_bank_q;
        always_ff @(posedge tile_clk or negedge rst_n) begin
            if (!rst_n) spad_bank_q <= 1'b0;
            else        spad_bank_q <= spad_raddr[6] ^
                              (pe_bank_flip && (!pe_flip32 ||
                                                (spad_raddr[10:5] == 6'd0)));
        end
        assign spad_rdata = spad_bank_q ? bank1_rdata : bank0_rdata;
        assign tile_host_rd[ti][tj] = host_spad_bank ? host_rd_b1 : host_rd_b0;
        assign tile_dma_rd[ti*N+tj] = dma_rd_sel[6] ? dma_rd_b1 : dma_rd_b0;
        assign tile_dma_rd_b0[ti*N+tj] = dma_rd_b0;
        assign tile_dma_rd_b1[ti*N+tj] = dma_rd_b1;

        cgra_pe_p3 u_pe (
            .clk        (tile_clk),
            .rst_n      (rst_n),
            .en         (1'b1),
            .op         (op),
            .src_a      (src_a),
            .src_b      (src_b),
            .dst        (dst),
            .imm        (imm),
            .loop_idx   (pc_q),
            .in_n       (in_n[ti][tj]),
            .in_e       (in_e[ti][tj]),
            .in_s       (in_s[ti][tj]),
            .in_w       (in_w[ti][tj]),
            .host_we    (dbg_we_oh[ti*N+tj]),
            .host_waddr (host_dbg_waddr),
            .host_wdata (host_dbg_wdata),
            .host_raddr (host_dbg_raddr),
            .host_rdata (tile_dbg_rd[ti][tj]),
            .spad_raddr (spad_raddr),
            .spad_rdata (spad_rdata),
            .spad_we    (spad_we),
            .spad_waddr (spad_waddr),
            .spad_wdata (spad_wdata),
            .link_out   (link_out[ti][tj]),
            .dbg_rf     (),
            .dbg_acc    (),
            .dbg_link   (),
            .dbg_flags  ()
        );
      end
    end
  endgenerate



endmodule

`endif
