// -----------------------------------------------------------------------------
// GPCP SoC (milestone B3: Linux-capable)
//
// Memory map follows the QEMU "virt" layout so that stock RISC-V Linux and
// OpenSBI drivers work unmodified:
//
//   0x0200_0000  CLINT   (msip / mtimecmp / mtime)
//   0x0C00_0000  PLIC    (minimal register file, no external sources)
//   0x1000_0000  UART0   (16550A, TX only -> $write)
//   0x4001_0000  SIM     (write = exit)
//   0x5000_0000  CGRA    (GPCP CGRA register window, 64 KiB)
//   0x5100_0000  SCR     (4 KiB CPU fast-write scratch + internal DMA)
//   0x8000_0000  64 MiB  RAM (cacheable)
//
// AXI slave: single outstanding transaction; bursts supported for the cache
// line refill engine; byte lanes handled per the AXI spec.
// -----------------------------------------------------------------------------
`ifndef GPCP_SOC_SV
`define GPCP_SOC_SV

`include "rvfi_types.svh"

module gpcp_soc #(
    // set to 1 (Verilator -GGPCP_DBG=1) to print PC / AXI / atomic traces
    parameter bit GPCP_DBG = 1'b0,
    // 0 = original cgra_top (shared 64-bank SPAD), 1 = cgra_top_tiled
    // (private per-tile SPAD + copy engine).  Both share the host register
    // window; the tiled variant adds IMEM/SPAD/DMA ports.
    parameter bit CGRA_TILED = 1'b0
) (
    input  logic        clk_i,
    input  logic        rst_ni,
    // backdoor memory access for the Verilator testbench (64-bit word index)
    input  logic        ram_we,
    input  logic [22:0] ram_waddr,
    input  logic [63:0] ram_wdata,
    input  logic [22:0] ram_raddr,
    output logic [63:0] ram_rdata,
    // simulation control
    output logic        exit_o,
    output logic [31:0] exit_code_o,
    // last committed PC (testbench-side tracing, avoids $display in RTL)
    output logic [63:0] dbg_pc_o,
    // tiled copy-engine state (simulation observability)
    output logic [31:0] dbg_cgra_o,
`ifndef SYNTHESIS
    // C-PERFOBS@1: simulation-only read-only taps into the tiled CGRA perf
    // counters for the testbench-side function profiler (10 x 32-bit lanes:
    // cycles, array_busy, inst_issued, inst_nop, dma_beats, shuf_cycles,
    // state_dma, state_cpu, agu_busy, bus_busy).  Zero functional effect:
    // no write path, no extra state, no bus transaction.
    output logic [319:0] dbg_perf_o,
`endif
    // simulation-only fast DDR4 timing model (all 0 = ideal 1 beat/cycle).
    // CPU reads use mem_rd_base; CPU writes are posted (B immediate, to keep
    // CVA6 WT store/flush timing intact); CGRA reads/writes use rd/wr base.
    input  logic [7:0]  mem_rd_base,
    input  logic [7:0]  mem_wr_base,
    input  logic [7:0]  mem_single_extra,
    input  logic [7:0]  mem_tail_add,
    input  logic [7:0]  mem_tail_pct,
    input  logic        mem_cpu_en,
    input  logic        mem_cgra_en
);

  import ariane_pkg::*;
  import cgra_pkg::*;

`ifndef SYNTHESIS
  // C-TRACE@1 hooks: implemented in sim/soc/tb_soc.cpp.  The testbench owns the
  // enable mask, the cycle window and the output file, so the RTL itself never
  // prints unless a trace was requested on the command line.
  import "DPI-C" function void tb_trace_run(input int is_end, input longint cyc,
                                            input int page, input int cycles);
  import "DPI-C" function void tb_trace_dma(input int dir_in, input longint cyc,
                                            input int addr, input int nwords);
  import "DPI-C" function void tb_trace_reg(input longint cyc, input int reg_addr,
                                            input int data);
  import "DPI-C" function void tb_trace_commit(input longint cyc, input longint pc,
                                              input int inst);
  // C-MEMTRACE@1: RAM 事务级 trace（burst 起点，不逐 beat）。master: 0=CPU 1=CGRA；
  // is_wr: 0=read 1=write；beats/len 与 AXI 语义一致。仅仿真构建存在。
  import "DPI-C" function void tb_trace_mem(input int is_wr, input int master,
                                            input longint cyc, input longint addr,
                                            input int beats, input int size);
  // C-DUTDBG2@1 co-sim hooks: DMA start/done and RVFI commit events.
  import "DPI-C" function void tb_cosim_dma(input int run, input int dir_in,
                                            input int addr, input int nwords);
  import "DPI-C" function void tb_cosim_commit(input longint cyc, input longint pc,
                                               input int inst);
  // C-COSIMMIRROR@1: at each CGRA run boundary the SoC hands the tb this run's
  // IMEM program (cycles*NPES words, page bit resolved), the full spad page it
  // runs on (1024 words, logical bank*32+word order) and every PE's rf/acc/link.
  // The tb primes the in-process VP from this same snapshot (see tb_soc.cpp).
  import "DPI-C" function void tb_cosim_run_setup(
      input int run, input int page, input int cycles,
      input longint unsigned prog[0:CGRA_MAX_CYCLES*CGRA_NPES-1], input int prog_words,
      input int unsigned spad_page[0:1023], input int spad_words,
      input int unsigned rf[0:CGRA_NPES*16-1],
      input int unsigned acc[0:CGRA_NPES-1],
      input int unsigned link[0:CGRA_NPES-1]);
`endif

  localparam config_pkg::cva6_cfg_t CVA6Cfg =
      build_config_pkg::build_config(cva6_config_pkg::cva6_cfg);

  localparam type axi_req_t = ariane_axi::req_t;
  localparam type axi_rsp_t = ariane_axi::resp_t;

  // RVFI probes are used only for the debug PC trace
  localparam type rvfi_instr_t = `RVFI_PROBES_INSTR_T(CVA6Cfg);
  typedef struct packed {
    logic      csr;
    rvfi_instr_t instr;
  } rvfi_probes_t;

  // ---------------------------------------------------------------- peripherals
  logic [63:0] mtime;
  logic [63:0] mtimecmp;
  logic [31:0] msip;
  logic        time_irq;
  logic        plic_irq;
  logic        cgra_irq;

  assign time_irq = (mtime >= mtimecmp);

  // UART register file (16550A subset)
  logic [7:0] uart_ier, uart_lcr, uart_mcr, uart_scr;
  logic [7:0] uart_dll, uart_dlm;

  // ---------------------------------------------------------------- core
  axi_req_t core_req;
  axi_rsp_t core_rsp;

  rvfi_probes_t rvfi_probes;

  ariane #(
      .CVA6Cfg          (CVA6Cfg),
      .rvfi_probes_instr_t (rvfi_instr_t),
      .rvfi_probes_t    (rvfi_probes_t)
  ) u_core (
      .clk_i       (clk_i),
      .rst_ni      (rst_ni),
      .boot_addr_i (64'h8000_0000),
      .hart_id_i   (64'h0),
      // CVA6: irq_i[0] = machine external (PLIC), irq_i[1] = supervisor external
      .irq_i       ({1'b0, plic_irq}),
      .ipi_i       (msip[0]),
      .time_irq_i  (time_irq),
      .mtime_i     (mtime),
      .debug_req_i (1'b0),
      .rvfi_probes_o (rvfi_probes),
      .noc_req_o   (core_req),
      .noc_resp_i  (core_rsp)
  );

  // ---------------------------------------------------------------- memory
  localparam int RAM_BYTES  = 64 * 1024 * 1024;
  localparam int RAM_WORDS  = RAM_BYTES / 8;   // 8 Mi words

  logic [63:0] ram [0:RAM_WORDS-1];

  /* C10 B-route: 4 KiB CPU 快速写暂存（512 x 64-bit，0x5100_0000）。
   * CPU 写此区不经过 DDR-M 延迟模型（仅 R_RAM 加 mem_lat_calc），由 SoC
   * 内部突发 DMA 一次性写回 RAM，避免 CVA6 WT 逐 8B store 等 DDR-M。
   * 综合 gpcp_soc 时可替换为 fakeram45_512x64（512x64 正好匹配）。 */
  localparam int SCR_WORDS = 512;
  logic [63:0] scratch [0:SCR_WORDS-1];
  logic        scr_dma_busy_q, scr_dma_done_q, scr_dma_start_q;
  logic [8:0]  scr_dma_src_q;
  logic [22:0] scr_dma_dst_q;   // RAM word address (byte[25:3])
  logic [8:0]  scr_dma_len_q, scr_dma_cnt_q;
  logic [15:0] scr_dma_lat_q;
  logic [31:0] scr_dma_cyc_q;   /* 累计 busy 拍（0x5100_1020 只读；内部 DMA 占用率分子） */

  // Simulation-only fast DDR4 timing model (calibrated from Ramulator 2
  // DDR4-3200AA traces).  All knob inputs are 0 in normal runs, which leaves
  // the ideal 1-beat/cycle behavior unchanged.  Latency is extra cycles before
  // the first beat / B response; bursts still stream one beat per cycle.
  function automatic logic [15:0] mem_lat_calc(
      input logic [31:0] addr,
      input logic [7:0]  len,
      input logic [2:0]  size,
      input logic [7:0]  base,
      input logic [15:0] cyc);
    logic [15:0] lat;
    logic [15:0] h;
    lat = {8'd0, base};
    if (len == 8'd0)
      lat = lat + {8'd0, mem_single_extra};
    h = addr[15:0] ^ addr[31:16] ^ {8'd0, len} ^ {10'd0, size} ^ cyc;
    h = (h ^ (h << 5)) + 16'h9e37;
    if ((h % 16'd100) < {8'd0, mem_tail_pct})
      lat = lat + {8'd0, mem_tail_add};
    mem_lat_calc = lat;
  endfunction

  function automatic logic [7:0] ram_byte(input logic [25:0] a);
    ram_byte = ram[a[25:3]][{a[2:0], 3'b000} +: 8];
  endfunction

  // ---------------------------------------------------------------- CGRA
  logic        cgra_busy, cgra_done;
  logic [15:0] cgra_cycle;
  logic [63:0] cgra_rd;
  logic        cgra_wr_en;
  logic [16:0] cgra_wr_addr;
  logic [63:0] cgra_wr_data;
  logic [16:0] cgra_rd_addr;
  // CGRA copy engine: AXI4 master #2 (64-bit beats, INCR bursts, 8-byte aligned).
  // The SoC grants it RAM cycles only when the CPU is idle, so the CPU (AXI4
  // slave #1) always wins the arbitration.
  logic        cg_awvalid, cg_awready, cg_wvalid, cg_wready;
  logic [31:0] cg_awaddr;

  // ---- tiled-only ports ----
  logic        t_imem_we;
  logic        t_imem_bcast;
  logic [3:0]  t_imem_tile;
  logic [8:0]  t_imem_addr;
  logic [63:0] t_imem_data;
  logic [3:0]  t_dbg_tile;
  logic        t_dbg_we;
  logic [4:0]  t_dbg_waddr;
  logic [31:0] t_dbg_wdata;
  logic [4:0]  t_dbg_raddr;
  logic [31:0] t_dbg_rdata;
  logic        t_spad_we;
  logic [3:0]  t_spad_tile;
  logic        t_spad_bank;
  logic [5:0]  t_spad_word;
  logic [31:0] t_spad_wdata;
  logic        t_spad_bcast;
  logic        t_spad_re;
  logic [31:0] t_spad_rdata;
  logic        t_dma_start, t_dma_dir, t_dma_tgt, t_dma_busy, t_dma_done;
  logic        t_dma_imem_bcast;
  logic [31:0] t_dbg_o;
  assign dbg_cgra_o = t_dbg_o;
  logic [31:0] t_dma_ram;
  logic [11:0] t_dma_word;
  logic [15:0] t_dma_words;
  logic [7:0]  cg_awlen, cg_arlen;
  logic [2:0]  cg_awsize;
  logic [63:0] cg_wdata;
  logic [7:0]  cg_wstrb;
  logic        cg_wlast;
  logic        cg_bvalid, cg_bready;
  logic        cg_arvalid, cg_arready;
  logic [2:0]  cg_arsize;
  logic [31:0] cg_araddr;
  logic        cg_rvalid, cg_rready, cg_rlast;
  logic [63:0] cg_rdata;
`ifndef SYNTHESIS
  // C-PERFOBS@1: tap vector assembled inside the generate branch that owns
  // the CGRA instance (zeros for the non-tiled variant).
  logic [319:0] perf_obs_w;
  assign dbg_perf_o = perf_obs_w;
`endif

  generate
  if (!CGRA_TILED) begin : g_cgra_orig
`ifndef SYNTHESIS
    assign perf_obs_w = 320'b0;
`endif
    cgra_top #(.DBG(GPCP_DBG)) u_cgra (
        .clk    (clk_i),
        .rst_n  (rst_ni),
        .wr_en  (cgra_wr_en),
        .wr_addr(cgra_wr_addr),
        .wr_data(cgra_wr_data),
        .rd_addr(cgra_rd_addr),
        .rd_data(cgra_rd),
        .din    (32'b0),
        .m_axi_awvalid(cg_awvalid), .m_axi_awready(cg_awready),
        .m_axi_awid(), .m_axi_awaddr(cg_awaddr),
        .m_axi_awlen(cg_awlen), .m_axi_awsize(cg_awsize), .m_axi_awburst(),
        .m_axi_wvalid(cg_wvalid), .m_axi_wready(cg_wready),
        .m_axi_wdata(cg_wdata), .m_axi_wstrb(cg_wstrb), .m_axi_wlast(cg_wlast),
        .m_axi_bvalid(cg_bvalid), .m_axi_bready(cg_bready),
        .m_axi_bid(4'd0), .m_axi_bresp(2'd0),
        .m_axi_arvalid(cg_arvalid), .m_axi_arready(cg_arready),
        .m_axi_arid(), .m_axi_araddr(cg_araddr),
        .m_axi_arlen(cg_arlen), .m_axi_arsize(cg_arsize), .m_axi_arburst(),
        .m_axi_rvalid(cg_rvalid), .m_axi_rready(cg_rready),
        .m_axi_rdata(cg_rdata), .m_axi_rlast(cg_rlast),
        .m_axi_rid(4'd0), .m_axi_rresp(2'd0),
        .busy   (cgra_busy),
        .done   (cgra_done),
        .cycle_o(cgra_cycle),
        .irq_o  (cgra_irq),
        .dbg_soc_state(4'(astate))
    );
  end else begin : g_cgra_tiled
    cgra_top_tiled u_cgra (
        .clk            (clk_i),
        .rst_n          (rst_ni),
        .wr_en          (cgra_wr_en),
        .wr_addr        (cgra_wr_addr),
        .wr_data        (cgra_wr_data),
        .rd_addr        (cgra_rd_addr),
        .rd_data        (cgra_rd),
        .din            (32'b0),
        .busy           (cgra_busy),
        .done           (cgra_done),
        .cycle_o        (cgra_cycle),
        .irq_o          (cgra_irq),
        .dbg_o          (t_dbg_o),
        .host_imem_we   (t_imem_we),
        .host_imem_bcast(t_imem_bcast),
        .host_imem_tile (t_imem_tile),
        .host_imem_addr (t_imem_addr),
        .host_imem_data (t_imem_data),
        .host_dbg_tile  (t_dbg_tile),
        .host_dbg_we    (t_dbg_we),
        .host_dbg_waddr (t_dbg_waddr),
        .host_dbg_wdata (t_dbg_wdata),
        .host_dbg_raddr (t_dbg_raddr),
        .host_dbg_rdata (t_dbg_rdata),
        .host_spad_we   (t_spad_we),
        .host_spad_tile (t_spad_tile),
        .host_spad_bank (t_spad_bank),
        .host_spad_word (t_spad_word),
        .host_spad_wdata(t_spad_wdata),
        .host_spad_bcast(t_spad_bcast),
        .host_spad_re   (t_spad_re),
        .host_spad_rdata(t_spad_rdata),
        .m_axi_awvalid  (cg_awvalid), .m_axi_awready(cg_awready),
        .m_axi_awid     (),           .m_axi_awaddr (cg_awaddr),
        .m_axi_awlen    (cg_awlen),   .m_axi_awsize (cg_awsize),
        .m_axi_awburst  (),           .m_axi_awcache(),
        .m_axi_awprot   (),
        .m_axi_wvalid   (cg_wvalid),  .m_axi_wready (cg_wready),
        .m_axi_wdata    (cg_wdata),   .m_axi_wstrb  (cg_wstrb),
        .m_axi_wlast    (cg_wlast),
        .m_axi_bvalid   (cg_bvalid),  .m_axi_bready (cg_bready),
        .m_axi_bid      (4'd0),       .m_axi_bresp  (2'd0),
        .m_axi_arvalid  (cg_arvalid), .m_axi_arready(cg_arready),
        .m_axi_arid     (),           .m_axi_araddr (cg_araddr),
        .m_axi_arlen    (cg_arlen),   .m_axi_arsize (cg_arsize),
        .m_axi_arburst  (),           .m_axi_arcache(),
        .m_axi_arprot   (),
        .m_axi_rvalid   (cg_rvalid),  .m_axi_rready (cg_rready),
        .m_axi_rdata    (cg_rdata),   .m_axi_rlast  (cg_rlast),
        .m_axi_rid      (4'd0),       .m_axi_rresp  (2'd0),
        .dma_start      (t_dma_start),
        .dma_dir        (t_dma_dir),
        .dma_tgt        (t_dma_tgt),
        .dma_imem_bcast (t_dma_imem_bcast),
        .dma_ram_addr   (t_dma_ram),
        .dma_word       (t_dma_word),
        .dma_words      (t_dma_words),
        .dma_busy       (t_dma_busy),
        .dma_done       (t_dma_done)
    );
`ifndef SYNTHESIS
    // C-PERFOBS@1: read-only counter taps (lane 0 in LSB).  The testbench
    // samples these each cycle; no write path and no extra DUT state.
    assign perf_obs_w = {
      u_cgra.perf_bus_busy,     // lane 9
      u_cgra.perf_agu_busy,     // lane 8
      u_cgra.perf_state_cpu,    // lane 7
      u_cgra.perf_state_dma,    // lane 6
      u_cgra.perf_shuf_cycles,  // lane 5
      u_cgra.perf_dma_beats,    // lane 4
      u_cgra.perf_inst_nop,     // lane 3
      u_cgra.perf_inst_issued,  // lane 2
      u_cgra.perf_array_busy,   // lane 1
      u_cgra.perf_cycles        // lane 0
    };
`endif
  end
  endgenerate


`ifndef SYNTHESIS
  // The cosim mirror reaches into cgra_top internals; it only exists for the
  // shared-SPAD variant, which is the one the VP co-simulation targets.
`ifndef CGRA_TILED
  // C-COSIMMIRROR@1 run-boundary snapshot.  The array (cgra_array) already
  // reports every execution cycle and the run id via tb_cosim_*; here we emit
  // the *inputs* of that run exactly once, at the en-rising edge that the array
  // also treats as the run start, so both calls carry the same run id.  All
  // state is read straight out of u_cgra (IMEM bank/base/rows, run length, live
  // spad page, PE debug ports) - no bench-side knowledge of the microcode.
  localparam int CSX_IMEM_ROWS = CGRA_IMEM_WORDS / CGRA_NPES;

  // Physical spad word (LB,LW) lives at bank {page, LW^M(LB)}, word LB; M is the
  // same GF(2) map as cgra_array's spad_hash.
  function automatic logic [4:0] csx_spad_hash(input logic [4:0] lb);
    csx_spad_hash = (lb[0] ? 5'd14 : 5'd0) ^ (lb[1] ? 5'd25 : 5'd0) ^
                    (lb[2] ? 5'd1  : 5'd0) ^ (lb[3] ? 5'd20 : 5'd0) ^
                    (lb[4] ? 5'd11 : 5'd0);
  endfunction

  longint unsigned csx_prog [0:CGRA_MAX_CYCLES*CGRA_NPES-1];
  int unsigned     csx_spad [0:1023];
  int unsigned     csx_rf   [0:CGRA_NPES*16-1];
  int unsigned     csx_acc  [0:CGRA_NPES-1];
  int unsigned     csx_link [0:CGRA_NPES-1];

  wire  csx_en      = g_cgra_orig.u_cgra.u_array.en;   // busy && !l1_filling
  logic csx_en_d, csx_started;
  logic [31:0] csx_ctr;

  always_ff @(posedge clk_i) begin
    integer c, p, r, lb, lw, cyc;
    logic [10:0] row;
    logic [CGRA_INST_W-1:0] iw;
    if (!rst_ni) begin
      csx_en_d    <= 1'b0;
      csx_started <= 1'b0;
      csx_ctr     <= 32'd0;
    end else begin
      csx_en_d <= csx_en;
      if (csx_en && !csx_en_d) begin
        // Mirror cgra_array's run-id assignment (first run 0, then 1,2,...).
        if (!csx_started) begin
          csx_started <= 1'b1;
          csx_ctr     <= 32'd0;
        end else begin
          csx_ctr     <= csx_ctr + 32'd1;
        end

        cyc = int'(g_cgra_orig.u_cgra.num_cycles);
        if (cyc > CGRA_MAX_CYCLES) cyc = CGRA_MAX_CYCLES;

        for (c = 0; c < cyc; c++) begin
          row = 11'(g_cgra_orig.u_cgra.imem_base_q + c);
          for (p = 0; p < CGRA_NPES; p++) begin
            iw = g_cgra_orig.u_cgra.imem[g_cgra_orig.u_cgra.imem_sel_bank][row][p][CGRA_INST_W-1:0];
            csx_prog[c*CGRA_NPES + p] =
                {iw[CGRA_INST_W-1:11], g_cgra_orig.u_cgra.buf_page, iw[9:0]};
          end
        end

        for (lb = 0; lb < 32; lb++)
          for (lw = 0; lw < 32; lw++)
            csx_spad[lb*32 + lw] =
                g_cgra_orig.u_cgra.u_array.spad[(g_cgra_orig.u_cgra.buf_page ? 32 : 0) +
                                    (lw ^ int'(csx_spad_hash(5'(lb))))][lb];

        for (p = 0; p < CGRA_NPES; p++) begin
          for (r = 0; r < 16; r++)
            csx_rf[p*16 + r] = g_cgra_orig.u_cgra.u_array.pe_dbg_rf[p][r];
          csx_acc[p]  = g_cgra_orig.u_cgra.u_array.pe_dbg_acc[p];
          csx_link[p] = g_cgra_orig.u_cgra.u_array.pe_dbg_link[p];
        end

        tb_cosim_run_setup(
            csx_started ? int'(csx_ctr + 32'd1) : 0, 32'(g_cgra_orig.u_cgra.buf_page), cyc,
            csx_prog, cyc * CGRA_NPES,
            csx_spad, 1024,
            csx_rf, csx_acc, csx_link);
      end
    end
  end
`endif
`endif

  // ---------------------------------------------------------------- AXI slave FSM
  typedef enum logic [2:0] {
    S_IDLE = 3'd0,
    S_RD   = 3'd1,
    S_WR   = 3'd2,
    S_B    = 3'd3,
    S_ATOM_B = 3'd4,
    S_ATOM_R = 3'd5
  } state_e;

  typedef enum logic [2:0] {
    R_RAM  = 3'd0,
    R_CLINT= 3'd1,
    R_PLIC = 3'd2,
    R_UART = 3'd3,
    R_CGRA = 3'd4,
    R_SIM  = 3'd5,
    R_ERR  = 3'd6,
    R_SCR  = 3'd7
  } region_e;

  state_e  state;
  region_e rd_region_q, wr_region_q;

  logic [63:0] rd_addr_q, wr_addr_q;
  logic [7:0]  rd_len_q, wr_len_q, rd_cnt_q, wr_cnt_q;
  logic [2:0]  rd_size_q, wr_size_q;
  logic [3:0]  rd_id_q, wr_id_q;
  logic [7:0]  rd_bpb, wr_bpb;
  // AXI exclusive access (LR/SC) reservation
  logic        resv_valid;
  logic [63:0] resv_addr_q;
  logic [1:0]  bresp_q;
  logic        rd_excl_q;
  logic [63:0] atom_old_q;
  logic        atom_b_done, atom_r_done;
  logic [7:0]  atom_dbg_cnt;
  logic [15:0] rd_lat_q, wr_lat_q;   // simulation DRAM timing countdowns

  function automatic region_e decode_region(input logic [63:0] addr);
    if (addr[63:32] != 32'h0)                    decode_region = R_ERR;
    else if (addr[31:26] == 6'b100000)           decode_region = R_RAM;   // 64 MiB
    else if (addr[31:16] == 16'h0200)            decode_region = R_CLINT;
    else if (addr[31:22] == 10'h030)              decode_region = R_PLIC;  // 4 MiB (claim at 0x0C20_0000)
    else if (addr[31:16] == 16'h1000)            decode_region = R_UART;
    else if (addr[31:16] == 16'h4001)            decode_region = R_SIM;
    else if (addr[31:16] == 16'h5000)            decode_region = R_CGRA;
    else if (addr[31:16] == 16'h5100)            decode_region = R_SCR;
    else                                         decode_region = R_ERR;
  endfunction

  logic aw_accept, ar_accept;
  assign rd_bpb = 8'b1 << rd_size_q;

  // ---------------------------------------------------------------- CGRA AXI slave
  // AXI4 slave for the copy engine: one outstanding INCR burst, 64-bit beats.
  // A beat is admitted only in a cycle where the CPU side accepts nothing.
  typedef enum logic [1:0] {
    A_IDLE = 2'd0,
    A_WR   = 2'd1,
    A_B    = 2'd2,
    A_RD   = 2'd3
  } astate_e;
  astate_e astate;

  logic [15:0] a_rd_lat_q, a_wr_lat_q;   // CGRA-side DRAM timing countdowns
  logic [31:0] a_addr_q;
  logic [7:0]  a_beats, a_len_q;
  logic [2:0]  a_size_q;
  logic [2:0]  a_wsize_q;   /* AW size: 2=32-bit beat (burst scatter), 3=64-bit */
  logic        a_grant;
  // read data already offered but not yet accepted: RVALID must stay asserted
  // (with the same payload) until RREADY arrives, so the beat is latched here
  // whenever the master is not ready in the cycle we first offer it
  logic        a_rpend;
  // one-entry read-address queue: the CGRA AGU may prefetch the next gather
  // element's AR while the current single-beat read is in A_RD.  Capturing it
  // here removes the A_IDLE bubble between consecutive AR/R pairs.
  logic        a_q_valid;
  logic [31:0] a_q_addr;
  logic [7:0]  a_q_len;
  logic [2:0]  a_q_size;

  // CGRA 优先级：只要 CGRA 有在途/待发 AXI 请求，CPU 暂缓接收新请求。
  // AGU 的 gather/scatter 与 CPU 轮询共用总线；让 CGRA 连续完成一笔 burst
  // 可以避免每个 beat 都被取指打断。
  wire cg_bus_req = cg_arvalid || cg_awvalid || cg_wvalid ||
                    (astate != A_IDLE);
  assign aw_accept = (state == S_IDLE) & core_req.aw_valid & core_req.w_valid &
                     ~core_req.ar_valid & ~cg_bus_req;
  assign ar_accept = (state == S_IDLE) & core_req.ar_valid & ~cg_bus_req;

  // AXI4 handshake rules (both sides):
  //  * a valid, once asserted, is held until the partner's ready is seen - it
  //    is never withdrawn just because ready happens to be low;
  //  * a transfer happens only on valid && ready (never on ready alone);
  //  * a payload (address / data / last) does not change while its valid waits;
  //  * ready may be asserted and withdrawn freely (nothing depends on it).
  // The CGRA side only gets a bus slot when the CPU leaves one free, so the
  // ready signals below (and the first cycle of the read state) are gated by
  // a_grant; the held read beat (a_rpend) keeps RVALID valid across the gap.
  assign a_grant    = (state == S_IDLE) && !ar_accept && !aw_accept;
  /* A_B 拍 BREADY 有效时（B 握手同拍）也允许接收下一笔 AW：AGU burst scatter
   * 在 B_B 拍提前给出下一 lane/段的 AW，与 B 响应重叠，省掉一笔 lane 间的
   * 1 拍空转；Slave 在 B 握手同拍锁存新 AW 并直接从 A_B 进 A_WR。 */
  wire cg_aw_early_ok = (astate == A_B) && cg_bvalid && cg_bready;
  assign cg_awready = a_grant && ((astate == A_IDLE) || cg_aw_early_ok);
  assign cg_arready = a_grant && ((astate == A_IDLE) ||
                                  ((astate == A_RD) && !a_q_valid));
  assign cg_wready  = (astate == A_WR) && a_grant;
  assign cg_rvalid  = (astate == A_RD) && (a_rd_lat_q == 16'd0) && (a_grant || a_rpend);
  // 32-bit read beats (arsize=2, used by the AGU burst gather): pick the
  // addressed 32-bit half of the 64-bit RAM word and return it in lane 0.
  wire [63:0] a_ram_word = ram[a_addr_q[25:3]];
  assign cg_rdata   = (decode_region({32'b0, a_addr_q}) == R_RAM)
                      ? ((a_size_q == 3'd2)
                         ? {32'b0, a_addr_q[2] ? a_ram_word[63:32]
                                               : a_ram_word[31:0]}
                         : a_ram_word)
                      : 64'b0;
  wire [31:0] a_step = (a_size_q == 3'd2) ? 32'd4 : 32'd8;
  assign cg_rlast   = (a_beats == a_len_q);
  assign cg_bvalid  = (astate == A_B) && (a_wr_lat_q == 16'd0);

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      astate  <= A_IDLE;
      a_addr_q <= 32'b0;
      a_beats  <= 8'd0;
      a_len_q  <= 8'd0;
      a_size_q <= 3'd3;
      a_wsize_q <= 3'd3;
      a_rpend  <= 1'b0;
      a_q_valid <= 1'b0;
      a_q_addr <= 32'b0;
      a_q_len  <= 8'd0;
      a_q_size <= 3'd3;
      a_rd_lat_q <= 16'd0;
      a_wr_lat_q <= 16'd0;
    end else begin
      // one default per cycle: RVALID is only "sticky" while the master is
      // unwilling to take the beat offered right now
      a_rpend <= (astate == A_RD) && cg_rvalid && !cg_rready;
      if (a_rd_lat_q != 16'd0) a_rd_lat_q <= a_rd_lat_q - 16'd1;
      if (GPCP_DBG) begin
        if (cg_awvalid && cg_awready) $display("[cg-axi] AW addr=%h len=%0d", cg_awaddr, cg_awlen);
        if (cg_wvalid && cg_wready)   $display("[cg-axi] W  addr=%h last=%b", a_addr_q, cg_wlast);
        if (cg_arvalid && cg_arready) $display("[cg-axi] AR addr=%h len=%0d", cg_araddr, cg_arlen);
        if (cg_rvalid && cg_rready)   $display("[cg-axi] R  addr=%h last=%b rr=%b", a_addr_q, cg_rlast, cg_rready);
        if (cg_bvalid && cg_bready)   $display("[cg-axi] B");
      end
      unique case (astate)
        A_IDLE: begin
          if (cg_awvalid && cg_awready) begin
            a_addr_q  <= cg_awaddr;
            a_len_q   <= cg_awlen;
            a_wsize_q <= cg_awsize;
            a_beats   <= 8'd0;
            a_wr_lat_q <= mem_cgra_en
                ? mem_lat_calc(cg_awaddr, cg_awlen, cg_awsize, mem_wr_base, mtime[15:0])
                : 16'd0;
            astate    <= A_WR;
          end else if (cg_arvalid && cg_arready) begin
            a_addr_q <= cg_araddr;
            a_len_q  <= cg_arlen;
            a_size_q <= cg_arsize;
            a_beats  <= 8'd0;
            a_rd_lat_q <= mem_cgra_en
                ? mem_lat_calc(cg_araddr, cg_arlen, cg_arsize, mem_rd_base, mtime[15:0])
                : 16'd0;
            astate   <= A_RD;
          end
        end
        A_WR: begin
          if (cg_wvalid && cg_wready) begin
            a_addr_q <= a_addr_q + ((a_wsize_q == 3'd2) ? 32'd4 : 32'd8);
            a_beats  <= a_beats + 8'd1;
            if (cg_wlast) astate <= A_B;
          end
        end
        A_B: begin
          if (a_wr_lat_q != 16'd0) a_wr_lat_q <= a_wr_lat_q - 16'd1;
          // BVALID (astate == A_B) is held until BREADY is seen; both sides
          // advance only on the handshake, so the response cannot be lost.
          // 同拍若 CGRA 提前给出下一笔 AW（与 B 重叠），直接进 A_WR。
          if (cg_bvalid && cg_bready) begin
            if (cg_awvalid && cg_awready) begin
              a_addr_q  <= cg_awaddr;
              a_len_q   <= cg_awlen;
              a_wsize_q <= cg_awsize;
              a_beats   <= 8'd0;
              a_wr_lat_q <= mem_cgra_en
                  ? mem_lat_calc(cg_awaddr, cg_awlen, cg_awsize, mem_wr_base, mtime[15:0])
                  : 16'd0;
              astate    <= A_WR;
            end else begin
              astate <= A_IDLE;
            end
          end
        end
        A_RD: begin
          // Queue a prefetched AR when it arrives in the middle of a burst.
          if (cg_arvalid && cg_arready &&
              !(cg_rvalid && cg_rready && cg_rlast)) begin
            a_q_valid <= 1'b1;
            a_q_addr  <= cg_araddr;
            a_q_len   <= cg_arlen;
            a_q_size  <= cg_arsize;
          end
          if (cg_rvalid && cg_rready) begin
            if (cg_rlast) begin
              if (a_q_valid) begin
                // Start the queued read without returning to A_IDLE.
                a_addr_q <= a_q_addr;
                a_len_q  <= a_q_len;
                a_size_q <= a_q_size;
                a_beats  <= 8'd0;
                a_q_valid <= 1'b0;
                a_rd_lat_q <= mem_cgra_en
                    ? mem_lat_calc(a_q_addr, a_q_len, a_q_size, mem_rd_base, mtime[15:0])
                    : 16'd0;
              end else if (cg_arvalid && cg_arready) begin
                // One-beat read ending this cycle: bypass the queue and start
                // the prefetched element immediately.
                a_addr_q <= cg_araddr;
                a_len_q  <= cg_arlen;
                a_size_q <= cg_arsize;
                a_beats  <= 8'd0;
                a_rd_lat_q <= mem_cgra_en
                    ? mem_lat_calc(cg_araddr, cg_arlen, cg_arsize, mem_rd_base, mtime[15:0])
                    : 16'd0;
              end else begin
                astate <= A_IDLE;
              end
            end else begin
              a_addr_q <= a_addr_q + a_step;
              a_beats  <= a_beats + 8'd1;
            end
          end
        end
        default: astate <= A_IDLE;
      endcase
    end
  end

  // ---------------------------------------------------------------- peripheral read helpers
  function automatic logic [63:0] clint_read(input logic [15:0] off);
    case (off)
      16'h0000: clint_read = {32'b0, msip};
      16'h4000: clint_read = mtimecmp;
      16'hBFF8: clint_read = mtime;
      default:  clint_read = 64'b0;
    endcase
  endfunction

  function automatic logic [31:0] uart_read(input logic [15:0] off);
    // 16550 with reg-shift = 2: register index = byte offset [4:2]
    case (off[4:2])
      3'd0: uart_read = uart_lcr[7] ? {24'b0, uart_dll} : 32'b0;   // RBR (no rx)
      3'd1: uart_read = uart_lcr[7] ? {24'b0, uart_dlm} : {24'b0, uart_ier};
      3'd2: uart_read = 32'h0000_0001;                             // IIR: no pending irq
      3'd3: uart_read = {24'b0, uart_lcr};
      3'd4: uart_read = {24'b0, uart_mcr};
      3'd5: uart_read = 32'h0000_0060;                             // LSR: THRE | TEMT
      3'd6: uart_read = 32'h0000_0020;                             // MSR
      3'd7: uart_read = {24'b0, uart_scr};
      default: uart_read = 32'b0;
    endcase
  endfunction

  // ---------------------------------------------------------------- PLIC
  // Minimal RISC-V PLIC: one source (ID 1 = CGRA interrupt), one context
  // (hart 0 M-mode), register layout following the QEMU "virt" map:
  //   0x0C00_0004  priority of source 1
  //   0x0C00_1000  enable bitmap of context 0
  //   0x0C00_2000  priority threshold of context 0
  //   0x0C20_0000  claim (read) / complete (write)
  localparam logic [21:0] PLIC_CLAIM_OFF = 22'h20_0000;

  logic [31:0] plic_prio, plic_en, plic_thresh;
  logic        plic_pending, plic_insvc;
  logic [31:0] plic_claim_rdata_q;
  logic        plic_claim_rd, plic_claim_hit, plic_complete_hit;

  assign plic_irq = plic_pending && plic_en[1] && (plic_prio > plic_thresh);

  assign plic_claim_rd = ar_accept && (decode_region(core_req.ar.addr) == R_PLIC) &&
                         (core_req.ar.addr[21:0] == PLIC_CLAIM_OFF);
  assign plic_claim_hit    = plic_claim_rd && plic_pending && plic_en[1] &&
                             (plic_prio > plic_thresh);
  assign plic_complete_hit = aw_accept && (decode_region(core_req.aw.addr) == R_PLIC) &&
                             (core_req.aw.addr[21:0] == PLIC_CLAIM_OFF);

  function automatic logic [31:0] plic_read(input logic [21:0] off);
    case (off)
      22'h00_0004: plic_read = plic_prio;
      22'h00_1000: plic_read = plic_en;
      22'h00_2000: plic_read = plic_thresh;
      PLIC_CLAIM_OFF: plic_read = plic_claim_rdata_q;
      default:        plic_read = 32'b0;
    endcase
  endfunction

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      plic_prio          <= 32'b0;
      plic_en            <= 32'b0;
      plic_thresh        <= 32'b0;
      plic_pending       <= 1'b0;
      plic_insvc         <= 1'b0;
      plic_claim_rdata_q <= 32'b0;
    end else begin
      // source state: pending follows the level unless the source is in service
      if (plic_claim_hit) begin
        plic_claim_rdata_q <= 32'd1;
        plic_pending       <= 1'b0;
        plic_insvc         <= 1'b1;
      end else if (plic_claim_rd) begin
        plic_claim_rdata_q <= 32'd0;
      end else if (!plic_insvc) begin
        plic_pending <= cgra_irq;
      end

      if (plic_complete_hit) begin
        plic_insvc   <= 1'b0;
        plic_pending <= cgra_irq;
      end

      if (aw_accept && (decode_region(core_req.aw.addr) == R_PLIC)) begin
        case (core_req.aw.addr[21:0])
          22'h00_0004: plic_prio   <= core_req.w.data[31:0];
          22'h00_1000: plic_en     <= core_req.w.data[31:0];
          22'h00_2000: plic_thresh <= core_req.w.data[31:0];
          default: ;
        endcase
      end
    end
  end

  // ---------------------------------------------------------------- read data
  logic [63:0] rd_data_c;
  logic [2:0]  rd_off;
  logic [63:0] periph64;
  logic [31:0] periph32;
  logic [4:0]  rd_start, rd_stop, lane;

  assign rd_off   = rd_addr_q[2:0];
  assign rd_start = {2'b0, rd_off};
  assign rd_stop  = rd_start + {2'b0, rd_bpb};

  always_comb begin
    rd_data_c = 64'b0;
    periph64  = 64'b0;
    periph32  = 32'b0;
    case (rd_region_q)
      R_RAM: begin
        for (int b = 0; b < 8; b++) begin
          lane = b[4:0];
          if ((lane >= rd_start) && (lane < rd_stop))
            rd_data_c[b*8 +: 8] = ram_byte(rd_addr_q[25:0] + 26'(b));
        end
      end
      // 32-bit peripherals: replicate on both halves so that a 4-byte access
      // at offset 4 still returns the register value on the addressed lanes
      R_CLINT: periph64 = clint_read(rd_addr_q[15:0]);
      R_PLIC:  begin
        periph32 = plic_read(rd_addr_q[21:0]);
        periph64 = {periph32, periph32};
      end
      R_UART:  begin
        periph32 = uart_read(rd_addr_q[15:0]);
        periph64 = {periph32, periph32};
      end
      // CGRA 的 host 读口是 64-bit，但寄存器/SPAD 读回只在低 32 位有效。
      // 4 字节访问落在 offset 4（lane 4..7）时必须把低 32 位复到高半，
      // 否则 RING_DONE(0x5C)、perf(0x154) 等奇数 4 字节寄存器读回 0。
      R_CGRA:  begin
        logic [63:0] cg_view;
        cg_view = cgra_rd;
        if (CGRA_TILED) begin
          // tiled 间接口读寄存器放在 0x0200 段（perf 窗口 0x0100..0x01FF 之外）：
          // 0x120/0x140/0x168 恰好是 perf 索引 8/16/26（inst_st / pe_active[4]），
          // 旧的拦截会把性能计数器读回 0。
          unique case (rd_addr_q[8:0])
            9'h220: cg_view = {32'b0, t_dbg_rdata};
            9'h240: cg_view = {32'b0, t_spad_rdata};
            9'h268: cg_view = {62'b0, t_dma_busy, t_dma_done};
            default: ;
          endcase
        end
        periph64 = (rd_addr_q[2] && (rd_bpb <= 8'd4))
                   ? {cg_view[31:0], cg_view[31:0]}
                   : cg_view;
      end
      R_SCR: begin
        if (rd_addr_q[15:12] == 4'h1) begin
          // DMA 编程寄存器（0x5100_1000..1018）
          case (rd_addr_q[11:0])
            12'h000: periph64 = {55'b0, scr_dma_src_q};
            12'h008: periph64 = {38'b0, scr_dma_dst_q, 3'b0};
            12'h010: periph64 = {55'b0, scr_dma_len_q};
            12'h018: periph64 = {62'b0, scr_dma_busy_q, scr_dma_done_q};
            12'h020: periph64 = {32'b0, scr_dma_cyc_q};
            default: periph64 = 64'b0;
          endcase
        end else begin
          periph64 = scratch[rd_addr_q[11:3]];
        end
      end
      default: periph64 = 64'b0;
    endcase

    if (rd_region_q != R_RAM) begin
      for (int b = 0; b < 8; b++) begin
        lane = b[4:0]; if ((lane >= rd_start) && (lane < rd_stop))
          rd_data_c[b*8 +: 8] = periph64[b*8 +: 8];
      end
    end
  end

  assign cgra_rd_addr = rd_addr_q[16:0];

  // ---------------------------------------------------------------- CGRA write port
  // The CGRA host port is 64-bit wide (one IMEM slot = 8 bytes), so a 64-bit
  // store passes through untouched.  A narrower store selects the addressed
  // 32-bit lane and replicates it on both halves so the low-32-bit register
  // file still sees the value on its own lane.
  logic [31:0] cgra_wdata_lane;
  assign cgra_wdata_lane = (core_req.aw.addr[2:0] == 3'd0) ? core_req.w.data[31:0]
                                                           : core_req.w.data[63:32];
  always_comb begin
    cgra_wr_en   = 1'b0;
    cgra_wr_addr = core_req.aw.addr[16:0];
    cgra_wr_data = (core_req.aw.size == 3'b011) ? core_req.w.data
                                                : {2{cgra_wdata_lane}};
    if (aw_accept && (decode_region(core_req.aw.addr) == R_CGRA)) begin
      cgra_wr_en = 1'b1;
      if (GPCP_DBG)
        $display("[cgra-wr] addr=%h size=%0d strb=%b data=%h", core_req.aw.addr,
                 core_req.aw.size, core_req.w.strb, core_req.w.data);
    end
  end

  // ---------------------------------------------------------------- tiled CGRA host bridge
  // The tiled array keeps the same 0x0000/0x0004 control words but exposes
  // microcode, PE registers and the private scratchpads through a small
  // indirect port set:
  //   0x0100  W: {tile[3:0], addr[8:0]}      IMEM slot select
  //   0x0108  W: slot data (64-bit)
  //   0x0110  W: {tile[3:0], reg[4:0], we}   PE register write (data on 0x0118)
  //   0x0118  W: PE write data
  //   0x0120  R: PE read data                (select via 0x0110)
  //   0x0130  W: {tile[3:0], bank, word[5:0]} SPAD word select
  //   0x0138  W: SPAD write data
  //   0x0140  R: SPAD read data
  //   0x0150  W: DMA {start, dir, word[11:0]}（bit14=1: RAM→IMEM，word=起始行）
  //   0x0158  W: DMA RAM byte address
  //   0x0160  W: DMA word count（IMEM: 64-bit 槽数）
  //   0x0168  R: {dma_busy, dma_done}
  generate
  if (CGRA_TILED) begin : g_tiled_bridge
    logic [3:0]  sel_imem_tile;
    logic        sel_imem_bcast;
    logic [8:0]  sel_imem_addr;
    logic [3:0]  imem_wr_tile_q;
    logic [8:0]  imem_wr_addr_q;
    logic [63:0] slot_data;
    logic [3:0]  sel_dbg_tile;
    logic [4:0]  sel_dbg_addr;
    logic [31:0] dbg_wdata;
    logic [3:0]  sel_spad_tile;
    logic        sel_spad_bank;
`ifndef SYNTHESIS
    logic        oow_wr_q;   /* 上一拍是否有外设窗口外的 CGRA 写（断言用） */
`endif
    logic [5:0]  sel_spad_word;
    logic        sel_spad_bcast;
    logic        sel_spad_inc;    // 0x130 bit14：每次 0x138 写后 local word 自增
    logic [31:0] spad_wdata;
    logic        dma_start_q, dma_dir_q;
    logic        dma_imem_bcast_q;
    logic        dma_tgt_q;
    logic [11:0] dma_word_q;
    logic [31:0] dma_ram_q;
    logic [15:0] dma_words_q;

    always_ff @(posedge clk_i or negedge rst_ni) begin
      if (!rst_ni) begin
        sel_imem_tile <= 4'd0;
        sel_imem_bcast<= 1'b0;
        sel_imem_addr <= 9'd0;
        imem_wr_tile_q <= 4'd0;
        imem_wr_addr_q <= 9'd0;
        slot_data     <= 64'd0;
        sel_dbg_tile  <= 4'd0;
        sel_dbg_addr  <= 5'd0;
        dbg_wdata     <= 32'd0;
        sel_spad_tile <= 4'd0;
        sel_spad_bank <= 1'b0;
`ifndef SYNTHESIS
        oow_wr_q      <= 1'b0;
`endif
        sel_spad_word <= 6'd0;
        sel_spad_bcast<= 1'b0;
        sel_spad_inc  <= 1'b0;
        spad_wdata    <= 32'd0;
        dma_start_q   <= 1'b0;
        dma_dir_q     <= 1'b0;
        dma_imem_bcast_q <= 1'b0;
        dma_tgt_q     <= 1'b0;
        dma_word_q    <= 12'd0;
        dma_ram_q     <= 32'd0;
        dma_words_q   <= 16'd0;
        t_imem_we     <= 1'b0;
        t_dbg_we      <= 1'b0;
        t_spad_we     <= 1'b0;
        t_spad_re     <= 1'b0;
      end else begin
        t_imem_we   <= 1'b0;
        t_dbg_we    <= 1'b0;
        t_spad_we   <= 1'b0;
        t_spad_re   <= 1'b0;
        dma_start_q <= 1'b0;

        /* 只译码 0x000..0x1FF 的外设窗（IMEM/SPAD/DMA/DBG 间接口）。
         * 不能只看低 9 位：tiled top 的 AGU lane 表寄存器在 0x420..0x518，
         * lane 28(0x500)/lane 29(0x508) 的低 9 位正好是 0x100/0x108，
         * 以前会被这里同时当成 IMEM_SEL/IMEM_DATA 写，把 lane 表项写进
         * 某个 tile 的 IMEM 一行（LDPC 小层每次装 post 表都会误写，表现为
         * 个别 tile 某条指令执行异常/丢更新）。 */
`ifndef SYNTHESIS
        /* 外设写窗口外（0x200..0x5FF，例如 AGU lane 表 0x500/0x508）的写
         * 不得触发任何外设写脉冲；旧译码只看低 9 位，会把 lane 28/29 别名成
         * IMEM_SEL/DATA（0x100/0x108）写坏某 tile 的 IMEM 一行。这里延迟一
         * 拍检查寄存器写脉冲，防止窗口译码再被放宽。 */
        oow_wr_q <= cgra_wr_en && (cgra_wr_addr[16:9] != 8'd0);
        if (oow_wr_q && (t_imem_we || t_spad_we || t_dbg_we))
          $error("[gpcp_soc] CGRA 外设窗口外写触发了外设写脉冲");
`endif
        if (cgra_wr_en && (cgra_wr_addr[16:9] == 8'd0)) begin
          unique case (cgra_wr_addr[8:0])
            9'h100: begin sel_imem_tile <= cgra_wr_data[12:9];
                           sel_imem_bcast<= cgra_wr_data[15];
                           sel_imem_addr <= cgra_wr_data[8:0]; end
            9'h108: begin
                slot_data      <= cgra_wr_data;
                t_imem_we      <= 1'b1;
                imem_wr_tile_q <= sel_imem_tile;
                imem_wr_addr_q <= sel_imem_addr;
                /* 自动推进下一个槽：同 row 内 tile 0..15，满 16 个后 row+1。
                 * 主机每段只需写一次 SEL，随后连续写 DATA64 即可（旧写法
                 * 每次重写 SEL 仍然兼容：下一次 SEL 写会覆盖这里的自增）。 */
                if (sel_imem_bcast) begin
                  sel_imem_tile <= 4'd0;
                  sel_imem_addr <= sel_imem_addr + 9'd1;
                end else if (sel_imem_tile == 4'd15) begin
                  sel_imem_tile <= 4'd0;
                  sel_imem_addr <= sel_imem_addr + 9'd1;
                end else begin
                  sel_imem_tile <= sel_imem_tile + 4'd1;
                end
            end
            9'h110: begin sel_dbg_tile <= cgra_wr_data[8:5];
                           sel_dbg_addr <= cgra_wr_data[4:0]; end
            9'h118: begin dbg_wdata <= cgra_wr_data[31:0];
                           t_dbg_we <= 1'b1; end
            9'h130: begin sel_spad_tile <= cgra_wr_data[10:7];
                           sel_spad_bank <= cgra_wr_data[6];
                           sel_spad_word <= cgra_wr_data[5:0];
                           sel_spad_bcast<= cgra_wr_data[15];
                           sel_spad_inc  <= cgra_wr_data[14]; end
            9'h138: begin spad_wdata <= cgra_wr_data[31:0];
                           t_spad_we <= 1'b1;
                         end
            9'h150: begin dma_start_q <= cgra_wr_data[0];
                           dma_dir_q   <= cgra_wr_data[1];
                           dma_tgt_q   <= cgra_wr_data[14];
                           dma_imem_bcast_q <= cgra_wr_data[15];
                           dma_word_q  <= cgra_wr_data[13:2]; end
            9'h158: dma_ram_q   <= cgra_wr_data[31:0];
            9'h160: dma_words_q <= cgra_wr_data[15:0];
            default: ;
          endcase
        end
        /* 0x138 写的数据在下一拍 t_spad_we 脉冲时才落到 SPAD；数据字地址
         * 要等这个写脉冲完成后才自增，否则第一字会写到 local+1。 */
        if (t_spad_we && sel_spad_inc) begin
          if (sel_spad_word == 6'h3F) begin
            sel_spad_word <= 6'd0;
            sel_spad_bank <= ~sel_spad_bank;
          end else begin
            sel_spad_word <= sel_spad_word + 6'd1;
          end
        end
        // a read from the SPAD window requests one word
        if ((core_req.ar.addr[16:0] == 17'h240) && ar_accept)
          t_spad_re <= 1'b1;
      end
    end

    assign t_imem_bcast = sel_imem_bcast;
    assign t_imem_tile = t_imem_we ? imem_wr_tile_q : sel_imem_tile;
    assign t_imem_addr = t_imem_we ? imem_wr_addr_q : sel_imem_addr;
    assign t_imem_data = slot_data;
    assign t_dbg_tile  = sel_dbg_tile;
    assign t_dbg_waddr = sel_dbg_addr;
    assign t_dbg_wdata = dbg_wdata;
    assign t_dbg_raddr = sel_dbg_addr;
    assign t_spad_tile = sel_spad_tile;
    assign t_spad_bank = sel_spad_bank;
    assign t_spad_word = sel_spad_word;
    assign t_spad_bcast= sel_spad_bcast;
    assign t_spad_wdata= spad_wdata;
    assign t_dma_start = dma_start_q;
    assign t_dma_dir   = dma_dir_q;
    assign t_dma_tgt   = dma_tgt_q;
    assign t_dma_imem_bcast = dma_imem_bcast_q;
    assign t_dma_word  = dma_word_q;
    assign t_dma_ram   = dma_ram_q;
    assign t_dma_words = dma_words_q;
  end else begin : g_tiled_off
    assign t_imem_we = 1'b0; assign t_imem_bcast = 1'b0; assign t_imem_tile = 4'd0; assign t_imem_addr = 9'd0;
    assign t_imem_data = 64'd0; assign t_dbg_tile = 4'd0; assign t_dbg_we = 1'b0;
    assign t_dbg_waddr = 5'd0; assign t_dbg_wdata = 32'd0; assign t_dbg_raddr = 5'd0;
    assign t_spad_we = 1'b0; assign t_spad_tile = 4'd0; assign t_spad_bank = 1'b0;
    assign t_spad_word = 6'd0; assign t_spad_wdata = 32'd0; assign t_spad_bcast = 1'b0;
    assign t_spad_re = 1'b0;
    assign t_dma_start = 1'b0; assign t_dma_dir = 1'b0; assign t_dma_tgt = 1'b0;
    assign t_dma_imem_bcast = 1'b0;
    assign t_dma_word = 12'd0;
    assign t_dma_ram = 32'd0; assign t_dma_words = 16'd0;
  end
  endgenerate

  // ---------------------------------------------------------------- exit
  logic        exit_q;
  logic [63:0] exit_code_q;
  assign exit_o      = exit_q;
  assign exit_code_o = exit_code_q[31:0];

  // ---------------------------------------------------------------- timer
  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      mtime    <= 64'b0;
      mtimecmp <= 64'hFFFF_FFFF_FFFF_FFFF;
      msip     <= 32'b0;
    end else begin
      mtime <= mtime + 64'd1;
    end
  end

  // ---------------------------------------------------------------- FSM + writes
  always_ff @(posedge clk_i or negedge rst_ni) begin
    // backdoor preload works even while the reset is asserted
    if (ram_we) ram[ram_waddr] <= ram_wdata;

    if (!rst_ni) begin
      state       <= S_IDLE;
      rd_addr_q   <= 64'b0;
      wr_addr_q   <= 64'b0;
      rd_len_q    <= 8'b0;
      wr_len_q    <= 8'b0;
      rd_cnt_q    <= 8'b0;
      wr_cnt_q    <= 8'b0;
      rd_size_q   <= 3'b0;
      wr_size_q   <= 3'b0;
      rd_id_q     <= 4'b0;
      wr_id_q     <= 4'b0;
      rd_region_q <= R_ERR;
      wr_region_q <= R_ERR;
      rd_lat_q    <= 16'd0;
      wr_lat_q    <= 16'd0;
      exit_q      <= 1'b0;
      exit_code_q <= 64'b0;
      atom_old_q  <= 64'b0;
      atom_b_done <= 1'b0;
      atom_r_done <= 1'b0;
      resv_valid  <= 1'b0;
      resv_addr_q <= 64'b0;
      bresp_q     <= axi_pkg::RESP_OKAY;
      rd_excl_q   <= 1'b0;
      uart_ier    <= 8'b0;
      uart_lcr    <= 8'b0;
      uart_mcr    <= 8'b0;
      uart_scr    <= 8'b0;
      uart_dll    <= 8'b0;
      uart_dlm    <= 8'b0;
      scr_dma_busy_q   <= 1'b0;
      scr_dma_done_q   <= 1'b0;
      scr_dma_start_q  <= 1'b0;
      scr_dma_src_q    <= 9'b0;
      scr_dma_dst_q    <= 23'b0;
      scr_dma_len_q    <= 9'b0;
      scr_dma_cnt_q    <= 9'b0;
      scr_dma_lat_q    <= 16'b0;
      scr_dma_cyc_q    <= 32'b0;
    end else begin
      // C10 scratch -> RAM 内部突发 DMA（与 CPU/CGRA 端口并行，写同一 ram 数组）
      if (scr_dma_busy_q || scr_dma_start_q)
        scr_dma_cyc_q <= scr_dma_cyc_q + 32'd1;
      scr_dma_start_q <= 1'b0;
      if (scr_dma_start_q && scr_dma_len_q != 9'd0) begin
        scr_dma_busy_q <= 1'b1;
        scr_dma_done_q <= 1'b0;
        scr_dma_cnt_q  <= 9'b0;
        scr_dma_lat_q  <= mem_cgra_en
            ? mem_lat_calc({scr_dma_dst_q, 3'b0},
                           (scr_dma_len_q[7:0] - 8'd1), 3'd3,
                           mem_wr_base, mtime[15:0])
            : 16'd0;
      end else if (scr_dma_busy_q) begin
        if (scr_dma_lat_q != 16'd0) begin
          scr_dma_lat_q <= scr_dma_lat_q - 16'd1;
        end else begin
          ram[scr_dma_dst_q + {14'b0, scr_dma_cnt_q}]
              <= scratch[scr_dma_src_q + scr_dma_cnt_q];
          if (scr_dma_cnt_q + 9'd1 == scr_dma_len_q) begin
            scr_dma_busy_q <= 1'b0;
            scr_dma_done_q <= 1'b1;
          end else begin
            scr_dma_cnt_q <= scr_dma_cnt_q + 9'd1;
          end
        end
      end

      unique case (state)
        S_IDLE: begin
          if (ar_accept) begin
            rd_addr_q   <= core_req.ar.addr;
            rd_len_q    <= core_req.ar.len;
            rd_size_q   <= core_req.ar.size;
            rd_id_q     <= core_req.ar.id;
            rd_cnt_q    <= 8'b0;
            rd_region_q <= decode_region(core_req.ar.addr);
            rd_lat_q    <= (mem_cpu_en && (decode_region(core_req.ar.addr) == R_RAM))
                           ? mem_lat_calc(core_req.ar.addr[31:0], core_req.ar.len,
                                          core_req.ar.size, mem_rd_base, mtime[15:0])
                           : 16'd0;
            rd_excl_q   <= core_req.ar.lock;
            if (core_req.ar.lock) begin
              resv_valid  <= 1'b1;
              resv_addr_q <= {core_req.ar.addr[63:3], 3'b000};
            end
            state       <= S_RD;
          end else if (aw_accept && (core_req.aw.atop != 0) &&
                       (decode_region(core_req.aw.addr) == R_RAM)) begin
            // AXI atomic: read-modify-write, return the old value on RVALID
            automatic logic [63:0] old_w;
            automatic logic [63:0] new_w;
            automatic logic [2:0]  lane0;
            automatic logic        is64;
            old_w  = ram[core_req.aw.addr[25:3]];
            new_w  = old_w;
            lane0  = core_req.aw.addr[2:0];
            is64   = (core_req.aw.size == 3'b011);
            if (core_req.aw.atop[5:4] == 2'b11) begin
              // ATOMICSWAP: store the operand
              for (int b = 0; b < 8; b++)
                if ((b >= lane0) && (b < lane0 + (1 << core_req.aw.size)))
                  new_w[b*8 +: 8] = core_req.w.data[b*8 +: 8];
            end else begin
              // ATOMICLOAD/STORE + op
              if (is64) begin
                case (core_req.aw.atop[2:0])
                  3'b001: new_w = old_w & ~core_req.w.data;   // CLR
                  3'b010: new_w = old_w ^ core_req.w.data;    // EOR
                  3'b011: new_w = old_w | core_req.w.data;    // SET
                  default: new_w = old_w + core_req.w.data;   // ADD
                endcase
              end else if (lane0 == 3'd0) begin
                case (core_req.aw.atop[2:0])
                  3'b001: new_w[31:0] = old_w[31:0] & ~core_req.w.data[31:0];
                  3'b010: new_w[31:0] = old_w[31:0] ^ core_req.w.data[31:0];
                  3'b011: new_w[31:0] = old_w[31:0] | core_req.w.data[31:0];
                  default: new_w[31:0] = old_w[31:0] + core_req.w.data[31:0];
                endcase
              end else begin
                case (core_req.aw.atop[2:0])
                  3'b001: new_w[63:32] = old_w[63:32] & ~core_req.w.data[63:32];
                  3'b010: new_w[63:32] = old_w[63:32] ^ core_req.w.data[63:32];
                  3'b011: new_w[63:32] = old_w[63:32] | core_req.w.data[63:32];
                  default: new_w[63:32] = old_w[63:32] + core_req.w.data[63:32];
                endcase
              end
            end
            if (GPCP_DBG)
              $display("[atom] addr=%h id=%b atop=%b size=%0d wdata=%h old=%h",
                       core_req.aw.addr, core_req.aw.id, core_req.aw.atop,
                       core_req.aw.size, core_req.w.data, old_w);
            ram[core_req.aw.addr[25:3]] <= new_w;
            atom_old_q  <= old_w;
            wr_id_q     <= core_req.aw.id;
            if (core_req.aw.lock) begin
              if (resv_valid && (core_req.aw.addr[63:3] == resv_addr_q[63:3])) begin
                bresp_q    <= axi_pkg::RESP_EXOKAY;
              end else begin
                bresp_q    <= axi_pkg::RESP_OKAY;
              end
              resv_valid <= 1'b0;
            end else begin
              bresp_q <= axi_pkg::RESP_OKAY;
              if (resv_valid && (core_req.aw.addr[63:3] == resv_addr_q[63:3]))
                resv_valid <= 1'b0;
            end
            state       <= S_ATOM_R;
          end else if (aw_accept) begin
            wr_addr_q   <= core_req.aw.addr;
            wr_len_q    <= core_req.aw.len;
            wr_size_q   <= core_req.aw.size;
            wr_id_q     <= core_req.aw.id;
            wr_cnt_q    <= 8'b0;
            wr_region_q <= decode_region(core_req.aw.addr);
            wr_lat_q    <= (mem_cpu_en && (decode_region(core_req.aw.addr) == R_RAM))
                           ? mem_lat_calc(core_req.aw.addr[31:0], core_req.aw.len,
                                          core_req.aw.size, mem_wr_base, mtime[15:0])
                           : 16'd0;

            if (core_req.aw.lock) begin
              if (resv_valid && (core_req.aw.addr[63:3] == resv_addr_q[63:3])) begin
                bresp_q    <= axi_pkg::RESP_EXOKAY;
              end else begin
                bresp_q    <= axi_pkg::RESP_OKAY;
              end
              resv_valid <= 1'b0;
            end else begin
              bresp_q <= axi_pkg::RESP_OKAY;
              if (resv_valid && (core_req.aw.addr[63:3] == resv_addr_q[63:3]))
                resv_valid <= 1'b0;
            end

            case (decode_region(core_req.aw.addr))
              R_RAM: begin
                for (int b = 0; b < 8; b++) begin
                  if (core_req.w.strb[b])
                    ram[core_req.aw.addr[25:3]][b*8 +: 8] <= core_req.w.data[b*8 +: 8];
                end
              end
              R_CLINT: begin
                case (core_req.aw.addr[15:0])
                  16'h0000: if (core_req.w.strb[0]) msip <= core_req.w.data[31:0];
                  16'h4000: begin
                    if (core_req.w.strb[0]) mtimecmp[7:0]   <= core_req.w.data[7:0];
                    if (core_req.w.strb[1]) mtimecmp[15:8]  <= core_req.w.data[15:8];
                    if (core_req.w.strb[2]) mtimecmp[23:16] <= core_req.w.data[23:16];
                    if (core_req.w.strb[3]) mtimecmp[31:24] <= core_req.w.data[31:24];
                    if (core_req.w.strb[4]) mtimecmp[39:32] <= core_req.w.data[39:32];
                    if (core_req.w.strb[5]) mtimecmp[47:40] <= core_req.w.data[47:40];
                    if (core_req.w.strb[6]) mtimecmp[55:48] <= core_req.w.data[55:48];
                    if (core_req.w.strb[7]) mtimecmp[63:56] <= core_req.w.data[63:56];
                  end
                  16'h4004: begin
                    if (core_req.w.strb[0]) mtimecmp[39:32] <= core_req.w.data[7:0];
                    if (core_req.w.strb[1]) mtimecmp[47:40] <= core_req.w.data[15:8];
                    if (core_req.w.strb[2]) mtimecmp[55:48] <= core_req.w.data[23:16];
                    if (core_req.w.strb[3]) mtimecmp[63:56] <= core_req.w.data[31:24];
                  end
                  default: ;
                endcase
              end
              R_UART: begin
                case (core_req.aw.addr[4:2])
                  3'd0: begin
                    if (core_req.w.strb[0]) begin
                      $write("%c", core_req.w.data[7:0]);
                      $fflush();
                    end
                  end
                  3'd1: if (core_req.w.strb[0]) uart_ier <= core_req.w.data[7:0];
                  3'd3: if (core_req.w.strb[0]) uart_lcr <= core_req.w.data[7:0];
                  3'd4: if (core_req.w.strb[0]) uart_mcr <= core_req.w.data[7:0];
                  3'd7: if (core_req.w.strb[0]) uart_scr <= core_req.w.data[7:0];
                  default: ;
                endcase
              end
              R_SIM: begin
                exit_q      <= 1'b1;
                exit_code_q <= {32'b0, core_req.w.data[31:0]};
              end
              R_SCR: begin
                if (core_req.aw.addr[15:12] == 4'h1) begin
                  case (core_req.aw.addr[11:0])
                    12'h000: scr_dma_src_q <= core_req.w.data[8:0];
                    12'h008: scr_dma_dst_q <= core_req.w.data[22:0];
                    12'h010: scr_dma_len_q <= core_req.w.data[8:0];
                    12'h018: if (core_req.w.strb[0] && core_req.w.data[0])
                               scr_dma_start_q <= 1'b1;
                    default: ;
                  endcase
                end else begin
                  for (int b = 0; b < 8; b++)
                    if (core_req.w.strb[b])
                      scratch[core_req.aw.addr[11:3]][b*8 +: 8]
                          <= core_req.w.data[b*8 +: 8];
                end
              end
              default: ;
            endcase

            if (core_req.w.last) state <= S_B;
            else                 state <= S_WR;
          end else if (cg_wvalid && cg_wready) begin
            // CGRA AXI slave: one beat of a write burst (CPU has priority).
            // Byte strobes cover both 64-bit beats and 32-bit beats (burst
            // scatter puts its 4 bytes on the addressed lane group).
            if (decode_region({32'b0, a_addr_q}) == R_RAM) begin
              for (int b = 0; b < 8; b++)
                if (cg_wstrb[b])
                  ram[a_addr_q[25:3]][b*8 +: 8] <= cg_wdata[b*8 +: 8];
            end
          end
        end

        S_RD: begin
          if (rd_lat_q != 16'd0) begin
            rd_lat_q <= rd_lat_q - 16'd1;
          end else if (core_req.r_ready) begin
            if (rd_cnt_q == rd_len_q) begin
              state <= S_IDLE;
            end else begin
              rd_addr_q <= rd_addr_q + {56'b0, rd_bpb};
              rd_cnt_q  <= rd_cnt_q + 8'd1;
            end
          end
        end

        S_WR: begin
          if (core_req.w_valid) begin
            if (wr_region_q == R_RAM) begin
              for (int b = 0; b < 8; b++) begin
                if (core_req.w.strb[b])
                  ram[wr_addr_q[25:3]][b*8 +: 8] <= core_req.w.data[b*8 +: 8];
              end
            end else if (wr_region_q == R_UART) begin
              if (wr_addr_q[4:2] == 3'd0 && core_req.w.strb[0]) begin
                $write("%c", core_req.w.data[7:0]);
                $fflush();
              end
            end else if (wr_region_q == R_SCR && wr_addr_q[15:12] != 4'h1) begin
              for (int b = 0; b < 8; b++)
                if (core_req.w.strb[b])
                  scratch[wr_addr_q[11:3]][b*8 +: 8]
                      <= core_req.w.data[b*8 +: 8];
            end
            if (core_req.w.last) begin
              state <= S_B;
            end else begin
              wr_addr_q <= wr_addr_q + {56'b0, 8'b1 << wr_size_q};
              wr_cnt_q  <= wr_cnt_q + 8'd1;
            end
          end
        end

        S_B: begin
          if (wr_lat_q != 16'd0) begin
            wr_lat_q <= wr_lat_q - 16'd1;
          end else if (core_req.b_ready) begin
            state <= S_IDLE;
          end
        end

        S_ATOM_R: begin
          if (GPCP_DBG)
            $display("[atomR] cyc=%0d rv=%b rr=%b id=%b rdata=%h oldq=%h",
                     dbg_cnt, core_rsp.r_valid, core_req.r_ready, core_rsp.r.id,
                     core_rsp.r.data, atom_old_q);
          if (core_req.r_ready) state <= S_ATOM_B;
        end

        S_ATOM_B: begin
          if (core_req.b_ready) state <= S_IDLE;
        end

        default: state <= S_IDLE;
      endcase
    end
  end

  // ---------------------------------------------------------------- responses
  always_comb begin
    core_rsp           = '0;
    core_rsp.aw_ready  = aw_accept;
    core_rsp.ar_ready  = ar_accept;
    core_rsp.w_ready   = (state == S_WR) || (state == S_IDLE && aw_accept);
    core_rsp.b_valid   = ((state == S_B) && (wr_lat_q == 16'd0)) || (state == S_ATOM_B);
    core_rsp.b.id      = wr_id_q;
    core_rsp.b.resp    = bresp_q;
    core_rsp.r_valid   = ((state == S_RD) && (rd_lat_q == 16'd0)) || (state == S_ATOM_R);
    core_rsp.r.data    = (state == S_ATOM_R) ? atom_old_q : rd_data_c;
    core_rsp.r.id      = (state == S_ATOM_R) ? wr_id_q : rd_id_q;
    core_rsp.r.resp    = (state == S_ATOM_R) ? axi_pkg::RESP_OKAY :
                         rd_excl_q ? axi_pkg::RESP_EXOKAY :
                         (rd_region_q == R_ERR) ? axi_pkg::RESP_SLVERR : axi_pkg::RESP_OKAY;
    core_rsp.r.last    = (state == S_ATOM_R) ? 1'b1 : (rd_cnt_q == rd_len_q);
  end

  assign ram_rdata = ram[ram_raddr];
  assign dbg_pc_o   = last_pc;

  // ---------------------------------------------------------------- debug PC trace
  logic [63:0] last_pc;
  logic [63:0] dbg_cnt;
  // trap trace: record kernel -> OpenSBI transitions (bounded output)
  logic [63:0] prev_pc_q;
  logic [31:0] trap_trace_cnt;
  logic [63:0] cur_pc;
  logic [31:0] ar_cnt, aw_cnt, atop_cnt, commit_cnt;
  logic [63:0] last_ar_a, last_aw_a;
  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      last_pc <= 64'b0;
      dbg_cnt <= 64'b0;
      prev_pc_q <= 64'b0;
      trap_trace_cnt <= 32'b0;
      ar_cnt  <= 32'b0;
      aw_cnt  <= 32'b0;
      atop_cnt<= 32'b0;
      commit_cnt <= 32'b0;
      last_ar_a <= 64'b0;
      last_aw_a <= 64'b0;
    end else begin
      dbg_cnt <= dbg_cnt + 64'd1;
      cur_pc = rvfi_probes.instr.commit_instr_pc[0];
      if (rvfi_probes.instr.commit_instr_valid[0]) begin
        last_pc <= cur_pc;
        // kernel (0xffffffff8...) -> OpenSBI (0x8000_xxxx): this is a trap
        if ((prev_pc_q[63:32] == 32'hFFFF_FFFF) && (cur_pc[63:32] == 32'h0) &&
            (cur_pc[31:24] == 8'h80) && (trap_trace_cnt < 32'd32)) begin
          $display("[trap] from=%h to=%h", prev_pc_q, cur_pc);
          trap_trace_cnt <= trap_trace_cnt + 32'd1;
        end
        prev_pc_q <= cur_pc;
      end
      if (rvfi_probes.instr.commit_instr_valid != 0) commit_cnt <= commit_cnt + 1;
`ifndef SYNTHESIS
      for (int c = 0; c < CVA6Cfg.NrCommitPorts; c++)
        if (rvfi_probes.instr.commit_instr_valid[c]) begin
          tb_trace_commit(dbg_cnt, rvfi_probes.instr.commit_instr_pc[c],
                          rvfi_probes.instr.instruction[0]);
          tb_cosim_commit(dbg_cnt, rvfi_probes.instr.commit_instr_pc[c],
                          rvfi_probes.instr.instruction[c]);
        end
`endif
      if (ar_accept) begin ar_cnt <= ar_cnt + 1; last_ar_a <= core_req.ar.addr; end
      if (aw_accept) begin
        aw_cnt  <= aw_cnt + 1;
        last_aw_a <= core_req.aw.addr;
        if (core_req.aw.atop != 0) atop_cnt <= atop_cnt + 1;
      end
`ifndef SYNTHESIS
      // C-MEMTRACE@1: AXI RAM 事务起点（burst 级，不逐 beat；backdoor 不经过这里）
      if (ar_accept && (decode_region(core_req.ar.addr) == R_RAM))
        tb_trace_mem(1'b0, 1'b0, dbg_cnt, core_req.ar.addr,
                     int'(core_req.ar.len) + 1, int'(core_req.ar.size));
      if (aw_accept && (decode_region(core_req.aw.addr) == R_RAM))
        tb_trace_mem(1'b1, 1'b0, dbg_cnt, core_req.aw.addr,
                     int'(core_req.aw.len) + 1, int'(core_req.aw.size));
      if (cg_arvalid && cg_arready && (decode_region({32'b0, cg_araddr}) == R_RAM))
        tb_trace_mem(1'b0, 1'b1, dbg_cnt, {32'b0, cg_araddr},
                     int'(cg_arlen) + 1, int'(cg_arsize));
      if (cg_awvalid && cg_awready && (decode_region({32'b0, cg_awaddr}) == R_RAM))
        tb_trace_mem(1'b1, 1'b1, dbg_cnt, {32'b0, cg_awaddr},
                     int'(cg_awlen) + 1, int'(cg_awsize));
`endif
      if (GPCP_DBG && (dbg_cnt[15:0] == 16'hFFFF))
        $display("[soc] cyc=%0d pc=%h v=%b pc0=%h pc1=%h cmt=%0d ar=%0d aw=%0d atop=%0d",
                 dbg_cnt, last_pc, rvfi_probes.instr.commit_instr_valid,
                 rvfi_probes.instr.commit_instr_pc[0], rvfi_probes.instr.commit_instr_pc[1],
                 commit_cnt, ar_cnt, aw_cnt, atop_cnt);
    end
  end

`ifndef SYNTHESIS
  // ---------------------------------------------------------------- trace events
  // run_begin/run_end follow the array busy signal; `cycles`/`page` come from the
  // most recent host writes to NUM_CYCLES/BUF_PAGE (ring-driven runs that never
  // program them report the last programmed value).  The DMA event takes the
  // start bit of DMA_CTRL plus the latched DST/LEN, i.e. the scratchpad side.
  // spad_wr/spad_rd are emitted inside cgra_array.
  logic [15:0] tr_num_cycles_q;
  logic        tr_page_q;
  logic [15:0] tr_dma_dst_q;
  logic [15:0] tr_dma_len_q;
  logic        tr_busy_q;
  logic        tr_done_q;

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      tr_num_cycles_q <= 16'd0;
      tr_page_q       <= 1'b0;
      tr_dma_dst_q    <= 16'd0;
      tr_dma_len_q    <= 16'd0;
      tr_busy_q       <= 1'b0;
      tr_done_q       <= 1'b0;
    end else begin
      if (cgra_wr_en) begin
        tb_trace_reg(dbg_cnt, 32'(cgra_wr_addr), cgra_wr_data[31:0]);
        case (cgra_wr_addr[15:0])
          16'h0004: tr_num_cycles_q <= cgra_wr_data[15:0];
          16'h0014: tr_dma_dst_q    <= cgra_wr_data[15:0];
          16'h0018: tr_dma_len_q    <= cgra_wr_data[15:0];
          16'h0020: tr_page_q       <= cgra_wr_data[0];
          16'h001C: if (cgra_wr_data[0]) begin
                      tb_trace_dma(cgra_wr_data[1], dbg_cnt,
                                   32'(tr_dma_dst_q), 32'(tr_dma_len_q));
                      tb_cosim_dma(32'd0, 32'(cgra_wr_data[1]),
                                   32'(tr_dma_dst_q), 32'(tr_dma_len_q));
                    end
          default: ;
        endcase
      end

      tr_busy_q <= cgra_busy;
      if (cgra_busy && !tr_busy_q)
        tb_trace_run(1'b0, dbg_cnt, 32'(tr_page_q), 32'(tr_num_cycles_q));
      else if (!cgra_busy && tr_busy_q)
        tb_trace_run(1'b1, dbg_cnt, 32'(tr_page_q), 32'd0);

      tr_done_q <= cgra_done;
      if (cgra_done && !tr_done_q)
        tb_cosim_dma(32'd0, 32'd0, 32'(tr_dma_dst_q), 32'(tr_dma_len_q));
    end
  end
`endif

endmodule

`endif
