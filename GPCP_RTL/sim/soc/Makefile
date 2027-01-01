# Verilator model of the GPCP SoC (CVA6 + CGRA), milestone B2/B3
#
# NOTE: --threads must stay 1.  With --threads >1 this design (CVA6 + our AXI
# slave) miscompiles under Verilator 5.035: OpenSBI/Kernel hangs at random
# points (e.g. _start_hang / fw_platform_init fail path) even though the RTL
# is correct.  Verified by rebuilding with --threads 1.
#
#   make          build sim/soc/build/Vgpcp_soc (this takes a while: CVA6 is large)
#   make run      run the bare-metal CGRA test and compare results
#   make clean

SHELL     := /bin/bash          # recipes use bash (set -o pipefail in `linux`)
ROOT      := ../..
OBJ       := sim/soc/build
BIN       := $(ROOT)/$(OBJ)/Vgpcp_soc
# VP reference model object, linked into the tb for same-process co-sim
# (C-COSIM@1). Defined early so VFLAGS / PREREQ below can reference it.
VP_ROOT   := $(abspath $(ROOT)/../vp)
VP_BUILD  := $(VP_ROOT)/build
VP_OBJ    := $(VP_BUILD)/gpcp_vp.o
# Prefer the Verilator that ships with this project (third_party/eda, fetched by
# tools/fetch_eda.sh); fall back to PATH if it is not installed.
WL_BM_SLOTS ?= 1
# 1 = wlbench 的 ph_viterbi 走 CGRA 常驻内核（vp 已验证 232/232 逐字一致；
# vp A/B：阵列忙 70,440 -> 869,490，SoC 预期整链 -8%~-15%，见 vp/docs/viterbi_offload.md）
WL_VIT_CGRA ?= 1
# 1 = 打开 wl_phy 的 rdcycle 分段计时（profile 写到 0x81E80000）
WL_PROFILE  ?= 0
# 1 = slot 级分项：record / MAC oracle / RX replay
WL_BENCH_SPLIT ?= 0
# profile 用独立构建目录，避免 WL_PROFILE 编译旗标不触发重编而污染正常镜像
PROFILE_BUILD := $(ROOT)/build/sw_prof
LOCAL_VERILATOR := $(wildcard $(CURDIR)/../../third_party/eda/oss-cad-suite/bin/verilator)
VERILATOR ?= $(if $(LOCAL_VERILATOR),$(LOCAL_VERILATOR),verilator)

INC := \
	-Ithird_party/cva6/core/include \
	-Ithird_party/cva6/vendor/pulp-platform/common_cells/include \
	-Ithird_party/cva6/vendor/pulp-platform/axi/include \
	-Ithird_party/cva6/corev_apu/register_interface/include \
	-Ithird_party/cva6/core/cvfpu/src \
	-Ithird_party/cva6/corev_apu/tb

SRCS := rtl/cgra/cgra_pkg.sv \
	rtl/cgra/cgra_desc_pkg.sv \
	rtl/cgra/cgra_pe.sv \
	rtl/cgra/cgra_pe_p3.sv \
	rtl/cgra/cgra_array.sv \
	rtl/cgra/cgra_buf.sv \
	rtl/cgra/cgra_dff.sv \
	rtl/cgra/cgra_spad_rowarch.sv \
	rtl/cgra/spad_bank_bb64.sv \
	rtl/cgra/cgra_top.sv \
	rtl/cgra/cgra_top_tiled.sv \
	rtl/soc/gpcp_soc.sv \
	sim/soc/tb_soc.cpp

VFLAGS := --cc --exe --build -O3 --build-jobs 4 --threads 1 \
	--CFLAGS "-O3 -march=native" \
	--top-module gpcp_soc \
	$(if $(CGRA_TILED),-GCGRA_TILED=$(CGRA_TILED) -DCGRA_TILED=$(CGRA_TILED),) \
	$(if $(GPCP_DBG),-GGPCP_DBG=$(GPCP_DBG),) \
	-Wno-fatal -Wno-BLKANDNBLK -Wno-UNOPTFLAT -Wno-WIDTH -Wno-WIDTHTRUNC \
	-Wno-WIDTHEXPAND -Wno-CASEINCOMPLETE -Wno-LATCH -Wno-UNUSEDSIGNAL \
	-Wno-UNUSEDPARAM -Wno-DECLFILENAME -Wno-INITIALDLY -Wno-USEBEFOREDECL
# Link the VP reference object into the tb so --co-sim can drive it in-process.
VFLAGS += -LDFLAGS $(VP_OBJ)

# ---- CVA6 指令 trace（Verilator mock tracer）开关 -------------------------
# cva6.sv 的 Verilator 分支会对**每条提交指令**做一次 $fwrite（sformat 格式化
# + 文件写），写出 GB 级 trace_hart_0.dasm。它只服务 spike-dasm 反汇编，
# 对功能/结果字没有任何影响，却是长程序（wlbench smoke ≈ 5e7 条指令）仿真的
# 主要开销之一。默认关闭；要 PC trace 时 `make CVA6_INSTR_TRACE=1`。
CVA6_INSTR_TRACE ?= 0
ifeq ($(CVA6_INSTR_TRACE),1)
VFLAGS += -DCVA6_INSTR_TRACE
endif

.PHONY: all run run-dma run-irq run-ring run-rxchain run-fft run-sync run-sss run-polar run-ssb run-ssbfft run-fftprobe run-slot run-ssb-slot linux clean run-ssb-fid run-pdsch-full run-pdsch-harq run-pdsch-16qam run-pdsch-64qam run-pdcch run-link-e2e run-pusch run-pusch-tp run-sib1 run-pucch run-csi run-mimo-ce run-mimo run-prach run-prach-cgra run-rach run-ifft run-overhead run-ssb-tx run-ldpc-enc run-dl-mod run-pdcch-tx run-proto-nr_pdcch run-proto-nr_pdsch run-proto-nr_csi run-proto-nr_prach run-proto-nr_pucch run-proto-nr_mimo run-proto-nr_pusch run-proto-nr_ssb run-proto-lte_pdsch run-proto-nr_pdsch_16qam run-proto-nr_pdsch_64qam run-proto-nr_pdsch_harq run-proto-nr_pusch_tp run-proto-lte_pusch run-proto-lte_prach run-proto-lte_cell_search run-proto-wifi_11be run-cgracc-dot run-cgracc-dot-cosim run-fft-cosim cosim-selftest run-soc-suite run-wlbench run-wlbench-lite run-wlbench-smoke run-wlbench-perf run-smoke-ops run-wl-diag run-wl-crc-probe run-wl-spad-probe run-wl-hist-probe run-wl-word-probe run-wl-crc-errata

# The model is only rebuilt when one of its inputs changes; `make all` used to
# re-run Verilator every time (~35 s), which made the run-* targets painful to
# chain.  Header/f-list changes inside CVA6 are not tracked: `make clean` if you
# touch third_party/cva6.
# Prerequisites are written relative to the repo root (that is where the
# recipes cd into), so they must be prefixed for make, which runs in sim/soc.
PREREQ := $(addprefix $(ROOT)/,$(SRCS)) $(ROOT)/sim/soc/cva6.f $(VP_OBJ)

# VFLAGS 变化（如 CVA6_INSTR_TRACE 0<->1、-D/-O 选项）必须重建模型：make 只看
# 源码 mtime，否则会静默复用上一组选项编出的模型（同 sw/soc 的 WL_FLAGS_STAMP）。
VFLAGS_STAMP := $(ROOT)/$(OBJ)/.vflags
$(VFLAGS_STAMP): FORCE
	@mkdir -p $(dir $@)
	@printf '%s\n' '$(VFLAGS) | $(INC) | $(SRCS)' > $@.new
	@if cmp -s $@.new $@; then rm -f $@.new; else mv $@.new $@; fi

.PHONY: FORCE
FORCE:

PREREQ += $(VFLAGS_STAMP)

all: $(BIN)

$(BIN): $(PREREQ)
	@mkdir -p $(ROOT)/$(OBJ)
	cd $(ROOT) && env -u LD_LIBRARY_PATH $(VERILATOR) $(VFLAGS) $(INC) \
		-f sim/soc/cva6.f $(SRCS) --Mdir $(OBJ) -o Vgpcp_soc

run: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/cgra_bm.bin@0x80000000 --results 0x80002000 --nwords 24 \
		--dump $(ROOT)/$(OBJ)/soc_dump.txt
	python3 $(ROOT)/tools/checks/check_soc.py $(ROOT)/$(OBJ)/soc_dump.txt

# Tiled CGRA copy engine: RAM <-> private per-tile SPAD through the real AXI
# slave in this SoC.  Builds with CGRA_TILED=1 so the DUT is cgra_top_tiled.
run-tiled-e2e: all
	cd $(ROOT) && CGRA_TARGET_YAML=cgra/target_tiled.yaml python3 cgra/tools/gen_kernel_prog.py \
		--spec cgra/kernels/tiled_add16.yaml --out sw/soc/gen/tiled_add16_prog.h
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/tiled_e2e_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/tiled_e2e_bm.bin@0x80000000 --results 0x80002000 --nwords 24 \
		--dump $(ROOT)/$(OBJ)/tiled_e2e_dump.txt

run-tiled-dma: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/tiled_dma_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/tiled_dma_bm.bin@0x80000000 --results 0x80002000 --nwords 40 \
		--dump $(ROOT)/$(OBJ)/tiled_dma_dump.txt

# DMA + double buffering: CVA6 streams three slots through the two scratchpad
# pages while the array computes on the other page
run-dma: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/dma_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/dma_bm.bin@0x80000000 --results 0x80010000 --nwords 50 \
		--dump $(ROOT)/$(OBJ)/dma_dump.txt
	python3 $(ROOT)/tools/checks/check_dma.py $(ROOT)/$(OBJ)/dma_dump.txt

# Interrupt-driven variant: the CPU waits in wfi and the CGRA raises a level
# interrupt through the PLIC on every copy-engine / array completion
run-irq: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/irq_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/irq_bm.bin@0x80000000 --results 0x80010000 --nwords 35 \
		--dump $(ROOT)/$(OBJ)/irq_dump.txt
	python3 $(ROOT)/tools/checks/check_irq.py $(ROOT)/$(OBJ)/irq_dump.txt

# CPU + DMA + CGRA parallel gate: CPU busy-work runs while array (page k) and
# copy engine (page k^1) overlap; perf counters prove the three-way overlap.
run-parallel: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/parallel_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/parallel_bm.bin@0x80000000 --results 0x80010000 --nwords 134 \
		--dump $(ROOT)/$(OBJ)/parallel_dump.txt
	python3 $(ROOT)/tools/checks/check_parallel.py $(ROOT)/$(OBJ)/parallel_dump.txt

# Descriptor ring + 64-bit burst copy: the engine reads descriptors out of RAM
run-ring: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/ring_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/ring_bm.bin@0x80000000 --results 0x80010000 --nwords 40 \
		--dump $(ROOT)/$(OBJ)/ring_dump.txt
	python3 $(ROOT)/tools/checks/check_ring.py $(ROOT)/$(OBJ)/ring_dump.txt

# L1 receive chain: chnest -> mmse -> LDPC-CN, fused microcode per slot, ring +
# double buffering (array works one page while the engine fills/drains the other)
run-rxchain: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/rxchain_bm.bin@0x80000000 --results 0x80010000 --nwords 101 \
		--dump $(ROOT)/$(OBJ)/rxchain_dump.txt
	python3 $(ROOT)/tools/checks/check_rxchain.py $(ROOT)/$(OBJ)/rxchain_dump.txt

# PDSCH LDPC iteration loop: 8 variable nodes / 4 check nodes, one PGBA run per
# stage per iteration (check node 50 cycles, variable node 12 cycles)
run-pdsch: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/pdsch_bm.bin@0x80000000 --results 0x80010000 --nwords 14 \
		--dump $(ROOT)/$(OBJ)/pdsch_dump.txt
	python3 $(ROOT)/tools/checks/check_pdsch.py $(ROOT)/$(OBJ)/pdsch_dump.txt

# Real BG2 block, DMA-blocked: every check node streamed in/out, 10-input
# min-sum with sentinel padding, one summary + 42x3x20 result words
ZC64_ITERS = $(if $(ITERS),$(ITERS),4)
ZC64_SNR   = $(if $(SNR),$(SNR),3)
ZC64_SIGMA = $(if $(SIGMA),$(SIGMA),5)
ZC64_TD    = $(ROOT)/build/ldpc/pdsch_zc64.td

# Zc=64 的边消息按 4 x 16 分页过 16 PE 阵列：每个 (检查节点, 页) 一次 DMA + 一次 86 拍
# 半镜像；CN 结果回主机窗口，CPU 就地做分层 VN 更新。TD 由 tools/models/nr_ldpc.py 生成。
BG1_TD = $(ROOT)/build/ldpc/pdsch_bg1_zc64.td

# 同一个分页/分层基准，换成 38.212 BG1（46 x 68，Kb=22，行度最大 19 -> 20 bank）
run-pdsch-bg1-zc64: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(BG1_TD))
	python3 $(ROOT)/tools/models/nr_ldpc.py dump --out $(BG1_TD) --bg 1 --zc 64 \
		--snr $(ZC64_SNR) --iters $(ZC64_ITERS) --sigma $(ZC64_SIGMA)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdsch_bg1_bm.bin@0x80000000 \
		--load $(BG1_TD)@0x80400000 \
		--results 0x80010000 --nwords 6600 \
		--dump $(ROOT)/$(OBJ)/pdsch_bg1_zc64_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pdsch_zc64.py $(ROOT)/$(OBJ)/pdsch_bg1_zc64_dump.txt $(BG1_TD)

# ---- P4.2：LTE Turbo（K=104）CPU 参考译码门（proto 模型对拍）----
LTE_TURBO_TD = $(ROOT)/build/ldpc/lte_turbo.td
.PHONY: run-wlbench-lte-turbo
run-wlbench-lte-turbo:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/wlbench_lte_turbo_bm.bin
	@mkdir -p $(dir $(LTE_TURBO_TD))
	python3 $(ROOT)/tools/models/lte_turbo_td.py $(LTE_TURBO_TD) 0x1234 2.0 8
	env -u LD_LIBRARY_PATH $(BIN) \
	    --load $(ROOT)/build/sw/wlbench_lte_turbo_bm.bin@0x80000000 \
	    --load $(LTE_TURBO_TD)@0x80400000 \
	    --results 0x80010000 --nwords 8 \
	    --max-cycles 20000000 \
	    --dump $(ROOT)/$(OBJ)/wlbench_lte_turbo_dump.txt
	python3 $(ROOT)/tools/checks/check_wlbench_lte_turbo.py \
	    $(ROOT)/$(OBJ)/wlbench_lte_turbo_dump.txt $(LTE_TURBO_TD)

# ---- P4.2b：LTE Turbo tiled CGRA 递推门 ----
.PHONY: run-wlbench-lte-turbo-cgra
run-wlbench-lte-turbo-cgra:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_lte_turbo_cgra_bm
	@mkdir -p $(dir $(LTE_TURBO_TD))
	python3 $(ROOT)/tools/models/lte_turbo_td.py $(LTE_TURBO_TD) 0x1234 2.0 8
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_cgra_tiled_smoke/wlbench_lte_turbo_cgra.bin@0x80000000 \
	    --load $(LTE_TURBO_TD)@0x80400000 \
	    --results 0x80010000 --nwords 8 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_lte_turbo_cgra_dump.txt
	python3 $(ROOT)/tools/checks/check_wlbench_lte_turbo.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_lte_turbo_cgra_dump.txt $(LTE_TURBO_TD)

# ---- P4.2c：LTE PDSCH 整链 + tiled CGRA Turbo ----
.PHONY: run-wlbench-lte-pdsch-cgra
run-wlbench-lte-pdsch-cgra:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_lte_pdsch_cgra_bm
	$(if $(filter 1,$(FN_PROF)),python3 $(ROOT)/../tools/fn_prof_syms.py $(ROOT)/build/sw_cgra_tiled_smoke/wlbench_lte_pdsch_cgra.elf -o $(ROOT)/$(WCC_TILED_OBJ)/fnprof_lte.syms)
	@mkdir -p $(GATE_LOG_DIR) $(GATE_DATA_DIR)
	cd $(ROOT)/sw/soc && python3 ../../proto/compile.py --scenario lte_pdsch
	cd $(ROOT)/sw/soc && python3 ../../proto/emit.py --scenario lte_pdsch
	@test -f $(ROOT)/build/fft/twiddle.bin || \
	    python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	@test -f $(ROOT)/build/fft/fft4096_tw.bin || \
	    python3 $(ROOT)/../wlbench_cgra/tools/gen_fft4096_tw.py $(ROOT)/build/fft/fft4096_tw.bin
	set -o pipefail; env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_cgra_tiled_smoke/wlbench_lte_pdsch_cgra.bin@0x80000000 \
	    --load $(ROOT)/build/proto/lte_pdsch/stimulus.bin@0x80400000 \
	    --load $(ROOT)/build/proto/lte_pdsch/stimulus.bin@0x80600000 \
	    --load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
	    --load $(ROOT)/build/fft/fft4096_tw.bin@0x80700000 \
	    --results 0x80070000 --nwords 65 \
	    --max-cycles 40000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_lte_pdsch_cgra_dump.txt \
	    $(FNPROF_LTE_FLAGS) 2>&1 | tee $(GATE_LOG_DIR)/$(GATE_TAG)-gate-lte.log
	@cp $(ROOT)/$(WCC_TILED_OBJ)/wlbench_lte_pdsch_cgra_dump.txt $(GATE_DATA_DIR)/$(GATE_TAG)-lte-dump.txt
	set -o pipefail; python3 $(ROOT)/tools/checks/check_wlbench_lte_pdsch_cgra.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_lte_pdsch_cgra_dump.txt 2>&1 | tee -a $(GATE_LOG_DIR)/$(GATE_TAG)-gate-lte.log
	$(if $(filter 1,$(FN_PROF)),python3 $(ROOT)/../tools/fn_prof_report.py $(ROOT)/$(WCC_TILED_OBJ)/lte.fnprof.csv --json $(ROOT)/$(WCC_TILED_OBJ)/lte.fnprof.json --md $(ROOT)/$(WCC_TILED_OBJ)/lte.fnprof.md 2>&1 | tee -a $(GATE_LOG_DIR)/$(GATE_TAG)-gate-lte.log)

# ---- P4.5：tiled FFT4096 探针（8^4 radix-8 DIF vs fft4096_cpu）----
FFT4096_TW := $(ROOT)/build/fft/fft4096_tw.bin
.PHONY: run-wlbench-fft4096-probe
run-wlbench-fft4096-probe:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    WL_FFT4096_LEVELS=$(WL_FFT4096_LEVELS) WL_FFT4096_NO_CPU=$(WL_FFT4096_NO_CPU) \
	    WL_FFT4096_AGUTEST=$(WL_FFT4096_AGUTEST) WL_FFT4096_RT=$(WL_FFT4096_RT) \
	    WL_FFT4096_K16=$(WL_FFT4096_K16) WL_FFT4096_DBG=$(WL_FFT4096_DBG) WL_FFT4096_ST=$(WL_FFT4096_ST) \
	    WL_FFT4096_PROF=$(WL_FFT4096_PROF) \
	    wlbench_fft4096_probe_bm
	@test -f $(FFT4096_TW) || \
	    python3 $(ROOT)/../wlbench_cgra/tools/gen_fft4096_tw.py $(FFT4096_TW)
	@test -f $(ROOT)/build/fft/twiddle.bin || \
	    python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_cgra_tiled_smoke/wlbench_fft4096_probe.bin@0x80000000 \
	    --load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
	    --load $(FFT4096_TW)@0x80700000 \
	    --results 0x81E00000 --nwords 240 \
	    --max-cycles 20000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_fft4096_probe_dump.txt
	python3 $(ROOT)/tools/checks/check_fft4096_probe.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_fft4096_probe_dump.txt

# ---- P4.1b：NR BG1/Zc=80 hybrid tiled（32 small 行阵列 + 14 大行 CPU）----
.PHONY: run-wlbench-ldpc-bg1-tiled
run-wlbench-ldpc-bg1-tiled:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_ldpc_bg1_tiled
	@mkdir -p $(ROOT)/build/ldpc
	@for it in 1 2; do \
	    td=$(ROOT)/build/ldpc/wlbench_bg1_zc80_tiled_i$$it.td; \
	    echo "==== BG1 tiled Zc=80 iters=$$it ===="; \
	    python3 $(ROOT)/tools/models/nr_ldpc.py dump --out $$td \
	        --bg 1 --zc 80 --snr 3.0 --iters $$it --sigma 3.0 || exit 1; \
	    env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	        --load $(WCC_TILED_BUILD)/wlbench_ldpc_bg1_tiled.bin@0x80000000 \
	        --load $$td@0x80400000 \
	        --results 0x80010000 --nwords 8 \
	        --max-cycles 30000000 \
	        --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_bg1_zc80_tiled_i$$it_dump.txt || exit 1; \
	    python3 $(ROOT)/tools/checks/check_wlbench_ldpc_bg1_tiled.py \
	        $(ROOT)/$(WCC_TILED_OBJ)/wlbench_bg1_zc80_tiled_i$$it_dump.txt $$td || exit 1; \
	done

# ---- P4.1：NR BG1 CPU 参考译码（Zc 20/64/80/128，nr_ldpc.py 生成 TD）----
.PHONY: run-wlbench-ldpc-bg1
run-wlbench-ldpc-bg1: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw ../../build/sw/wlbench_ldpc_bg1_bm.bin
	@mkdir -p $(ROOT)/build/ldpc
	@for zc in 20 64 80 128; do \
	    td=$(ROOT)/build/ldpc/wlbench_bg1_zc$$zc.td; \
	    echo "==== BG1 Zc=$$zc ===="; \
	    python3 $(ROOT)/tools/models/nr_ldpc.py dump --out $$td --bg 1 --zc $$zc \
	        --snr 3.0 --iters 8 --sigma 3.0 || exit 1; \
	    env -u LD_LIBRARY_PATH $(BIN) \
	        --load $(ROOT)/build/sw/wlbench_ldpc_bg1_bm.bin@0x80000000 \
	        --load $$td@0x80400000 \
	        --results 0x80010000 --nwords 4 \
	        --max-cycles 100000000 \
	        --dump $(ROOT)/$(OBJ)/wlbench_bg1_zc$$zc_dump.txt || exit 1; \
	    python3 $(ROOT)/tools/checks/check_wlbench_ldpc_bg1.py \
	        $(ROOT)/$(OBJ)/wlbench_bg1_zc$$zc_dump.txt $$td || exit 1; \
	done

PBCH_TD = $(ROOT)/build/pbch/pbch_tx.td

# gNB 发射链 G1：PBCH 的 polar 变换（N=512）过 CGRA（docs/project/README.md）
run-pbch-tx: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PBCH_TD))
	python3 $(ROOT)/tools/models/nr_pbch.py dump --out $(PBCH_TD)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pbch_tx_bm.bin@0x80000000 \
		--load $(PBCH_TD)@0x80400000 \
		--results 0x80010000 --nwords 16 \
		--dump $(ROOT)/$(OBJ)/pbch_tx_dump.txt \
		--max-cycles 10000000
	python3 $(ROOT)/tools/checks/check_pbch_tx.py $(ROOT)/$(OBJ)/pbch_tx_dump.txt $(PBCH_TD)

PBCH_PACK_TD0 = $(ROOT)/build/pbch/pbch_pack_m0.td
PBCH_PACK_TD1 = $(ROOT)/build/pbch/pbch_pack_m1.td

# gNB 发射链 G1/A2：PBCH 载荷装配（纯 CVA6）。
# 两个模式：K=32 无 CRC（与现有接收链同口径）/ K=56 带 CRC24C（38.212 7.1.1）。
run-pbch-pack: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PBCH_PACK_TD0))
	python3 $(ROOT)/tools/models/nr_pbch.py selftest-pack
	python3 $(ROOT)/tools/models/nr_pbch.py dump-pack --out $(PBCH_PACK_TD0) --mode 0
	python3 $(ROOT)/tools/models/nr_pbch.py dump-pack --out $(PBCH_PACK_TD1) --mode 1
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pbch_pack_bm.bin@0x80000000 \
		--load $(PBCH_PACK_TD0)@0x80400000 \
		--results 0x80010000 --nwords 420 \
		--dump $(ROOT)/$(OBJ)/pbch_pack_m0_dump.txt \
		--max-cycles 10000000
	python3 $(ROOT)/tools/checks/check_pbch_pack.py $(ROOT)/$(OBJ)/pbch_pack_m0_dump.txt $(PBCH_PACK_TD0)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pbch_pack_bm.bin@0x80000000 \
		--load $(PBCH_PACK_TD1)@0x80400000 \
		--results 0x80010000 --nwords 420 \
		--dump $(ROOT)/$(OBJ)/pbch_pack_m1_dump.txt \
		--max-cycles 10000000
	python3 $(ROOT)/tools/checks/check_pbch_pack.py $(ROOT)/$(OBJ)/pbch_pack_m1_dump.txt $(PBCH_PACK_TD1)

run-pdsch-zc64: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/pdsch_zc64_bm.bin
	@mkdir -p $(dir $(ZC64_TD))
	python3 $(ROOT)/tools/models/nr_ldpc.py dump --out $(ZC64_TD) --zc 64 \
		--snr $(ZC64_SNR) --iters $(ZC64_ITERS) --sigma $(ZC64_SIGMA)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdsch_zc64_bm.bin@0x80000000 \
		--load $(ZC64_TD)@0x80400000 \
		--results 0x80010000 --nwords 5704 \
		--dump $(ROOT)/$(OBJ)/pdsch_zc64_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pdsch_zc64.py $(ROOT)/$(OBJ)/pdsch_zc64_dump.txt $(ZC64_TD)

run-pdsch-bg2: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/pdsch_bg2_bm.bin@0x80000000 --results 0x80010000 --nwords 1270 \
		--dump $(ROOT)/$(OBJ)/pdsch_bg2_dump.txt
	python3 $(ROOT)/tools/checks/check_pdsch_bg2.py $(ROOT)/$(OBJ)/pdsch_bg2_dump.txt

# Debug: one variable block through the streaming BN microcode (26 x 20 words)
# 新增 7 个 CGRA kernel 的 SoC 逐值自检（docs/performance/README.md 待补项）
run-new-kernels: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/new_kernels_bm.bin@0x80000000 --results 0x80010000 --nwords 1800 \
		--dump $(ROOT)/$(OBJ)/new_kernels_dump.txt
	python3 $(ROOT)/tools/checks/check_new_kernels_hw.py $(ROOT)/$(OBJ)/new_kernels_dump.txt

run-pdsch-bn1: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/pdsch_bn1_bm.bin@0x80000000 --results 0x80010000 --nwords 268 \
		--dump $(ROOT)/$(OBJ)/pdsch_bn1_dump.txt
	python3 $(ROOT)/tools/checks/check_pdsch_bn1.py $(ROOT)/$(OBJ)/pdsch_bn1_dump.txt

# P1: full BG2 LDPC iteration (52 variable blocks x 8) on the generated microcode
run-pdsch-iter: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/pdsch_iter_bm.bin@0x80000000 --results 0x80010000 --nwords 1060 \
		--dump $(ROOT)/$(OBJ)/pdsch_iter_dump.txt
	python3 $(ROOT)/tools/checks/check_pdsch_iter.py $(ROOT)/$(OBJ)/pdsch_iter_dump.txt

# Debug: per-edge reconstruction + 24-slot gather for variable block 0
run-pdsch-gather: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/pdsch_gather_bm.bin@0x80000000 --results 0x80010000 --nwords 2060 \
		--dump $(ROOT)/$(OBJ)/pdsch_gather_dump.txt
	python3 $(ROOT)/tools/checks/check_pdsch_gather.py $(ROOT)/$(OBJ)/pdsch_gather_dump.txt

# ---- P2.R2 交付物：FFT64 全流水微基准（R0 仅登记目标，R2 实现） ----
run-fft64:
	@echo "[run-fft64] P2.R2 deliverable (FFT64 full-pipeline microbenchmark) not implemented yet"
	@echo "            spec: docs/history/P2-RTL-SPEC.md; plan: docs/history/P2-RTL-PLAN.md v2"
	@exit 2

# ---- P2.R3 交付物：FFT 子系统 A/B（CPU/tiled/RTL 三模式，R0 仅登记目标） ----
run-wlbench-fft:
	@echo "[run-wlbench-fft] P2.R3 deliverable (FFT subsystem A/B) not implemented yet"
	@echo "            spec: docs/history/P2-RTL-SPEC.md; plan: docs/history/P2-RTL-PLAN.md v2"
	@exit 2

# Multi-stage FFT (256/1024/4096): tiled radix-4 stages over the ring plus the
# fused radix-16 tail; twiddles come from a Q15 ROM image generated by
# tools/fft_plan.py
run-fft: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/fft_bm.bin
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/fft_bm.bin@0x80000000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 10760 \
		--dump $(ROOT)/$(OBJ)/fft_dump.txt
	python3 $(ROOT)/tools/checks/check_fft.py $(ROOT)/$(OBJ)/fft_dump.txt

# ---- run-fft-cosim: 未改动的 fft_bm + 同进程逐拍 co-sim（run 边界镜像驱动） ----
# DUT 固件/微码/check 一律不动，只打开 --co-sim。默认 mask=rf（可 COSIM_MASK=rf,spad）。
# 一致 -> [COSIM] PASS；真实差异 -> [COSIM] mismatch ... + 上下文并 abort（退出码 1）。
run-fft-cosim: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/fft_bm.bin
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/fft_bm.bin@0x80000000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 10760 \
		--co-sim $(COSIM_MASK) --co-sim-context $(COSIM_CONTEXT) \
		$(if $(COSIM_MIRROR),--co-sim-mirror $(COSIM_MIRROR),) \
		--dump $(ROOT)/$(OBJ)/fft_cosim_dump.txt

# ---- trace diff-test: run-fft 的 DUT trace + 通用 VP 参考 trace -> 首个差异 ----
# DUT 侧：**不改动** 的 fft_bm，只打开 --trace run,spad（不过滤 spad_rd、不重
#         编号）。REF 侧：通用参考执行器 vp/tests/ref_run.c + 数据描述
#         suite/fft_block0.ref.json —— 同微码/同输入/同 run 序列（前序 57 个
#         stage run + block0），trace 只从 block0 输出，run= 保持绝对编号 57。
# difftest 用 --kinds run,spad --run 57 原样对齐（C-DIFF2@1）。
# 用法：make run-fft-diff [FFT_DUT_RUN=..] [DIFF_MAX_REPORT=..]
#                        [FFT_TRACE_FROM=.. FFT_TRACE_TO=..]
VP_ROOT         ?= $(abspath $(ROOT)/../vp)
VP_BUILD        ?= $(VP_ROOT)/build
FFT_REF_SRC     := $(VP_ROOT)/tests/ref_run.c
FFT_REF_OBJ     := $(ROOT)/$(OBJ)/ref_run.o
FFT_REF_BIN     := $(ROOT)/$(OBJ)/ref_run
FFT_SIDECAR     := $(CURDIR)/suite/fft_block0.ref.json
FFT_PROG_INC    := $(ROOT)/sw/soc/gen/fft_stage_prog.h $(ROOT)/sw/soc/gen/fft_block_prog.h
FFT_PROG_LIST   := REF_PROG(fft_stage_prog),REF_PROG(fft_block_prog)
FFT_TWIDDLE     ?= $(ROOT)/build/fft/twiddle.bin
FFT_DUT_KINDS   ?= run,spad
FFT_REF_KINDS   ?= run,spad
FFT_DUT_RUN     ?= 57
DIFF_KINDS      ?= run,spad
DIFF_RUN        ?= $(FFT_DUT_RUN)
DIFF_ADDR_FROM  ?=
DIFF_ADDR_TO    ?=
DIFF_MAX_REPORT ?= 10
FFT_TRACE_FROM  ?=
FFT_TRACE_TO    ?=
FFT_DUT_TRACE   := $(ROOT)/$(OBJ)/fft_dut.trace
FFT_REF_TRACE   := $(ROOT)/$(OBJ)/fft_ref.trace

# VP 模型对象：由 vp/Makefile 构建，供参考执行器直接链接（不依赖 wlbench）。
# 显式依赖 VP 源文件：否则 VP 改了 spad_rd/顺序而这里仍用陈旧对象。
VP_SRCS         := $(VP_ROOT)/src/gpcp_vp.cpp $(VP_ROOT)/include/gpcp_vp.h $(VP_ROOT)/include/vp_config.h
$(VP_BUILD)/gpcp_vp.o: $(VP_SRCS)
	$(MAKE) -C $(VP_ROOT) BUILD=$(VP_BUILD) $(VP_BUILD)/gpcp_vp.o

# 微码符号的 image 在编译期绑定（sidecar 只点名）——新增 bench 只需新 sidecar
# 加一行 REF_PROG(符号)，仍不需要任何新的 *_ref_bm.c。
$(FFT_REF_BIN): $(FFT_REF_SRC) $(FFT_PROG_INC) $(VP_BUILD)/gpcp_vp.o
	@mkdir -p $(ROOT)/$(OBJ)
	$(CC) -std=c11 -O2 $(addprefix -include ,$(FFT_PROG_INC)) \
		-DREF_PROG_LIST='$(FFT_PROG_LIST)' \
		-c $(FFT_REF_SRC) -o $(FFT_REF_OBJ)
	$(CXX) -std=c++17 -O2 $(FFT_REF_OBJ) $(VP_BUILD)/gpcp_vp.o -o $@

.PHONY: run-fft-diff
run-fft-diff: all $(FFT_REF_BIN)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/fft_bm.bin
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	@mkdir -p $(ROOT)/$(OBJ)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/fft_bm.bin@0x80000000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 10760 \
		--dump $(ROOT)/$(OBJ)/fft_dump.txt \
		--trace $(FFT_DUT_KINDS) --trace-file $(FFT_DUT_TRACE) \
		$(if $(FFT_TRACE_FROM),--trace-from $(FFT_TRACE_FROM),) \
		$(if $(FFT_TRACE_TO),--trace-to $(FFT_TRACE_TO),)
	env -u LD_LIBRARY_PATH $(FFT_REF_BIN) --sidecar $(FFT_SIDECAR) \
		--trace $(FFT_REF_KINDS) --trace-file $(FFT_REF_TRACE) \
		$(if $(FFT_TRACE_FROM),--trace-from $(FFT_TRACE_FROM),) \
		$(if $(FFT_TRACE_TO),--trace-to $(FFT_TRACE_TO),)
	python3 $(ROOT)/tools/difftest/difftest.py \
		--dut $(FFT_DUT_TRACE) --ref $(FFT_REF_TRACE) \
		--kinds $(DIFF_KINDS) --max-report $(DIFF_MAX_REPORT) \
		$(if $(DIFF_RUN),--run $(DIFF_RUN),) \
		$(if $(DIFF_ADDR_FROM),--addr-from $(DIFF_ADDR_FROM),) \
		$(if $(DIFF_ADDR_TO),--addr-to $(DIFF_ADDR_TO),)

# ---- rf 寄存器级 diff：run-fft 每拍每 PE 寄存器堆(r0..r15) 比对 ----
# DUT 侧 fft_bm 只额外开 --trace rf；REF 侧同一 ref_run + sidecar 开 --trace rf。
# difftest --kinds rf 按 (run,toff,pe) 对齐，逐 PE 比 r0..r15，报首个不一致的
# 寄存器（run-fft 有真实 bug，首个寄存器级失配即本目标的预期产物）。
# 用法：make run-fft-rfdiff [RFD_DUT_RUN=..] [RFD_MAX_REPORT=..]
# rf trace 为上百万行/228 MB：写到 /mnt/d（9p）要十几分钟，写本地盘十几秒，
# 故默认落 $(RFD_TMPDIR)；需要保留产物可 RFD_TMPDIR=$(OBJ)。
RFD_TMPDIR     ?= /tmp/gpcp-rfdiff
RFD_DUT_TRACE  := $(RFD_TMPDIR)/fft_dut_rf.trace
RFD_REF_TRACE  := $(RFD_TMPDIR)/fft_ref_rf.trace
RFD_DUT_RUN    ?= 57
RFD_MAX_REPORT ?= 16

.PHONY: run-fft-rfdiff
run-fft-rfdiff: all $(FFT_REF_BIN)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/fft_bm.bin
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	@mkdir -p $(RFD_TMPDIR) $(ROOT)/$(OBJ)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/fft_bm.bin@0x80000000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 10760 \
		--dump $(ROOT)/$(OBJ)/fft_dump.txt \
		--trace rf --trace-file $(RFD_DUT_TRACE)
	env -u LD_LIBRARY_PATH $(FFT_REF_BIN) --sidecar $(FFT_SIDECAR) \
		--trace rf --trace-file $(RFD_REF_TRACE)
	python3 $(ROOT)/tools/difftest/difftest.py \
		--dut $(RFD_DUT_TRACE) --ref $(RFD_REF_TRACE) \
		--kinds rf --run $(RFD_DUT_RUN) --max-report $(RFD_MAX_REPORT)

# Slot-synchronous scheduler skeleton: CLINT timer ticks define the slot
# cadence, the main loop sleeps in wfi and services one slot per tick
run-sync: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/sync_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/sync_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 53 \
		--dump $(ROOT)/$(OBJ)/sync_dump.txt \
		--max-cycles 2000000
	python3 $(ROOT)/tools/checks/check_sync.py $(ROOT)/$(OBJ)/sync_dump.txt

run-sss: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/sss_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/sss_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 41 \
		--dump $(ROOT)/$(OBJ)/sss_dump.txt \
		--max-cycles 4000000
	python3 $(ROOT)/tools/checks/check_sss.py $(ROOT)/$(OBJ)/sss_dump.txt

run-polar: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/polar_sc_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 135 \
		--dump $(ROOT)/$(OBJ)/polar_dump.txt \
		--max-cycles 4000000
	python3 $(ROOT)/tools/checks/check_sc.py $(ROOT)/$(OBJ)/polar_dump.txt

run-ssb: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/ssb_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 45 \
		--dump $(ROOT)/$(OBJ)/ssb_dump.txt \
		--max-cycles 20000000
	python3 $(ROOT)/tools/checks/check_ssb.py $(ROOT)/$(OBJ)/ssb_dump.txt

SSBTD = $(ROOT)/build/ssb/td.bin

# the image must follow the model: changing ssb_plan.py changes the samples
$(SSBTD): $(ROOT)/tools/models/ssb_plan.py
	@mkdir -p $(dir $(SSBTD))
	python3 $(ROOT)/tools/models/ssb_plan.py dump $(SSBTD)

run-ssbfft: all $(SSBTD)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/ssb_fft_bm.bin@0x80000000 \
		--load $(SSBTD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 992 \
		--dump $(ROOT)/$(OBJ)/ssb_fft_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/tools/checks/check_ssb_fft.py $(ROOT)/$(OBJ)/ssb_fft_dump.txt

# FFT port used by the sample-level SSB chain (ssb_fft.inc): every bin compared
# bit-exactly with the fixed-point reference for the same time-domain symbol
# P0.2: sample-level SSB chain driven by the CLINT slot timer -- the 336 SSS
# hypotheses are amortised across slot ticks (one batch per tick) instead of run
# as one straight line.  Same loads as run-ssbfft; the checker validates the MIB
# plus the slot-scheduling bookkeeping (ticks / overruns / bad traps).
run-ssb-slot: all $(SSBTD)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/ssb_slot_bm.bin@0x80000000 \
		--load $(SSBTD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 1000 \
		--dump $(ROOT)/$(OBJ)/ssb_slot_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/tools/checks/check_ssb_slot.py $(ROOT)/$(OBJ)/ssb_slot_dump.txt

run-fftprobe: all $(SSBTD)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/fftprobe_bm.bin@0x80000000 \
		--load $(SSBTD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 4097 \
		--dump $(ROOT)/$(OBJ)/fftprobe_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/tools/checks/check_fftprobe.py $(ROOT)/$(OBJ)/fftprobe_dump.txt

run-slot: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/slot_rtos.bin@0x80000000 \
		--results 0x80010000 --nwords 282 \
		--dump $(ROOT)/$(OBJ)/slot_dump.txt
	python3 $(ROOT)/tools/checks/check_slot.py $(ROOT)/$(OBJ)/slot_dump.txt

# B3: OpenSBI + Linux + initramfs
# Linux boot (B3).  The model runs at ~32 k cycles/s here, so a full boot is a
# long background job; the log is kept so tools/checks/check_linux.py can grade (and
# re-grade) it without re-running anything.
#
#   make linux                       # default budget, then grade stage 7
#   make linux LINUX_MAX_CYCLES=1e8 LINUX_REQUIRE=3   # probe: "did init run?"
#   make linux-status                # re-grade the existing log only
LINUX_MAX_CYCLES ?= 200000000
LINUX_LOG        ?= $(ROOT)/build/linux_boot.log
LINUX_REQUIRE    ?= 7
LINUX_DTB        ?= $(ROOT)/build/linux/gpcp.dtb
# LINUX_TRACE=1000000 asks the bench to print the retired PC every N cycles
# (use with tools/sym_pc.py to see where a silent boot is spending its time)
LINUX_TRACE      ?=
LINUX_IMAGES      = --load $(ROOT)/third_party/opensbi/build/platform/generic/firmware/fw_jump.bin@0x80000000 \
                    --load $(ROOT)/third_party/linux-6.6.52/arch/riscv/boot/Image@0x80200000 \
                    --load $(LINUX_DTB)@0x81F00000 \
                    --load $(ROOT)/build/linux/initramfs.cpio@0x82000000

linux: all
	$(MAKE) -C $(ROOT)/sw/linux
	set -o pipefail; env -u LD_LIBRARY_PATH $(BIN) $(LINUX_IMAGES) \
		--max-cycles $(LINUX_MAX_CYCLES) $(if $(LINUX_TRACE),--trace-pc $(LINUX_TRACE),) \
		2>&1 | tee $(LINUX_LOG)
	python3 $(ROOT)/tools/checks/check_linux.py $(LINUX_LOG) --require $(LINUX_REQUIRE)

linux-status:
	python3 $(ROOT)/tools/checks/check_linux.py $(LINUX_LOG) --require $(LINUX_REQUIRE)

# Same boot with the earlycon-only DTB (the 16550 console goes silent mid-boot)
LINUX_EARLYCON := $(subst gpcp.dtb,gpcp-earlycon.dtb,$(LINUX_DTB))

linux-earlycon: all
	$(MAKE) -C $(ROOT)/sw/linux
	set -o pipefail; env -u LD_LIBRARY_PATH $(BIN) $(subst $(LINUX_DTB),$(LINUX_EARLYCON),$(LINUX_IMAGES)) \
		--max-cycles $(LINUX_MAX_CYCLES) $(if $(LINUX_TRACE),--trace-pc $(LINUX_TRACE),) \
		2>&1 | tee $(LINUX_LOG)
	python3 $(ROOT)/tools/checks/check_linux.py $(LINUX_LOG) --require $(LINUX_REQUIRE)

clean:
	rm -rf $(ROOT)/$(OBJ)

# D6 调试缓存：.gch 与 GB 级 CVA6 指令 trace 不视为证据，门禁后可清
prune-cache:
	find $(ROOT)/sim -name '*.gch' -type f -delete 2>/dev/null || true
	rm -f $(ROOT)/trace_hart_0.dasm $(ROOT)/sim/soc/trace_hart_0.dasm

# ---- P1 real-mapping SSB benchmark (38.211/38.212 chain on the SoC) ----
SSBFID_TD = $(ROOT)/build/soc/ssb_fid.td

$(SSBFID_TD): $(ROOT)/tools/models/ssb_plan_p1.py $(ROOT)/tools/models/nr_pbch.py
	@mkdir -p $(dir $(SSBFID_TD))
	python3 $(ROOT)/tools/models/ssb_plan_p1.py dump $@ $(if $(SNR),--snr $(SNR),)

run-ssb-fid: all $(SSBFID_TD)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/ssb_fid_bm.bin@0x80000000 \
		--load $(SSBFID_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 32 \
		--dump $(ROOT)/$(OBJ)/ssb_fid_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_ssb_fid.py $(ROOT)/$(OBJ)/ssb_fid_dump.txt

# ---- PDSCH (SISO) full receive chain: TD samples -> TB ----
PDSCHFULL_TD = $(ROOT)/build/soc/pdsch_full.td

run-pdsch-full: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PDSCHFULL_TD))
	python3 $(ROOT)/tools/pdsch_full_plan.py dump $(PDSCHFULL_TD) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdsch_full_bm.bin@0x80000000 \
		--load $(PDSCHFULL_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 544 \
		--dump $(ROOT)/$(OBJ)/pdsch_full_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pdsch_full.py $(ROOT)/$(OBJ)/pdsch_full_dump.txt --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)

# ---- P4 MCS-driven downlink: 16QAM PDSCH (pdsch_full_bm.c -DQAM16) ----
PDSCH16_TD = $(ROOT)/build/soc/pdsch_16qam.td

run-pdsch-16qam: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PDSCH16_TD))
	python3 $(ROOT)/tools/models/nr_pdsch_amc.py dump $(PDSCH16_TD) --mcs $(if $(MCS),$(MCS),13) --rv $(if $(RV),$(RV),0) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdsch_16qam_bm.bin@0x80000000 \
		--load $(PDSCH16_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 544 \
		--dump $(ROOT)/$(OBJ)/pdsch_16qam_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pdsch_16qam.py $(ROOT)/$(OBJ)/pdsch_16qam_dump.txt --mcs $(if $(MCS),$(MCS),13) --rv $(if $(RV),$(RV),0) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)

# ---- PDSCH 64QAM: same chain, Qm=6 (120 symbols on the first 120 data REs) ----
PDSCH64_TD = $(ROOT)/build/soc/pdsch_64qam.td

run-pdsch-64qam: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PDSCH64_TD))
	python3 $(ROOT)/tools/models/nr_pdsch_amc.py dump $(PDSCH64_TD) --mcs $(if $(MCS),$(MCS),20) --rv $(if $(RV),$(RV),0) --snr $(if $(SNR),$(SNR),25) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdsch_64qam_bm.bin@0x80000000 \
		--load $(PDSCH64_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 544 \
		--dump $(ROOT)/$(OBJ)/pdsch_64qam_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pdsch_64qam.py $(ROOT)/$(OBJ)/pdsch_64qam_dump.txt --mcs $(if $(MCS),$(MCS),20) --rv $(if $(RV),$(RV),0) --snr $(if $(SNR),$(SNR),25) --seed $(if $(SEED),$(SEED),1)

# ---- PDSCH HARQ: two RV transmissions Chase-combined before LDPC ----
PDSCHHARQ_TD = $(ROOT)/build/soc/pdsch_harq.td

run-pdsch-harq: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PDSCHHARQ_TD))
	python3 $(ROOT)/tools/pdsch_full_plan.py dump-harq $(PDSCHHARQ_TD) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdsch_harq_bm.bin@0x80000000 \
		--load $(PDSCHHARQ_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 544 \
		--dump $(ROOT)/$(OBJ)/pdsch_harq_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pdsch_full.py $(ROOT)/$(OBJ)/pdsch_harq_dump.txt --harq --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)

# ---- PUSCH (SISO) full receive chain: TD samples -> TB ----
PUSCH_TD = $(ROOT)/build/soc/pusch.td

run-pusch: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PUSCH_TD))
	python3 $(ROOT)/tools/models/nr_pusch.py dump $(PUSCH_TD) --rv $(if $(RV),$(RV),0) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pusch_bm.bin@0x80000000 \
		--load $(PUSCH_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 544 \
		--dump $(ROOT)/$(OBJ)/pusch_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pusch.py $(ROOT)/$(OBJ)/pusch_dump.txt --rv $(if $(RV),$(RV),0) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)

# ---- PUSCH DFT-s-OFDM: 360-point IDFT deprecoding on the SoC ----
PUSCHTP_TD = $(ROOT)/build/soc/pusch_tp.td

run-pusch-tp: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PUSCHTP_TD))
	python3 $(ROOT)/tools/models/nr_pusch.py dump $(PUSCHTP_TD) --rv $(if $(RV),$(RV),0) --tp --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pusch_tp_bm.bin@0x80000000 \
		--load $(PUSCHTP_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 544 \
		--dump $(ROOT)/$(OBJ)/pusch_tp_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pusch.py $(ROOT)/$(OBJ)/pusch_tp_dump.txt --rv $(if $(RV),$(RV),0) --tp --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)

# ---- CSI-RS + CQI report (38.211 7.4.1.5 / 38.214 5.2.2.1) ----
CSI_TD = $(ROOT)/build/soc/csi.td

run-csi: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(CSI_TD))
	python3 $(ROOT)/tools/models/nr_csi.py dump $(CSI_TD) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/csi_bm.bin@0x80000000 \
		--load $(CSI_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 32 \
		--dump $(ROOT)/$(OBJ)/csi_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_csi.py $(ROOT)/$(OBJ)/csi_dump.txt --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)

# ---- 2x2 MIMO channel estimation (two antennas, FDM pilots) ----
MIMOCE_TD = $(ROOT)/build/soc/mimo_ce.td

run-mimo-ce: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/mimo_ce_bm.bin
	@mkdir -p $(dir $(MIMOCE_TD))
	python3 $(ROOT)/tools/models/nr_mimo_ce.py dump $(MIMOCE_TD) --snr $(if $(SNR),$(SNR),25) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/mimo_ce_bm.bin@0x80000000 \
		--load $(MIMOCE_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 16 \
		--dump $(ROOT)/$(OBJ)/mimo_ce_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_mimo_ce.py $(ROOT)/$(OBJ)/mimo_ce_dump.txt --snr $(if $(SNR),$(SNR),25) --seed $(if $(SEED),$(SEED),1)

# ---- 2x2 MMSE receiver: pilots -> H -> per-RE solve -> hard bits ----
MIMO_TD = $(ROOT)/build/soc/mimo.td

run-mimo: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(MIMO_TD))
	python3 $(ROOT)/tools/models/nr_mimo_ce.py dump $(MIMO_TD) --snr $(if $(SNR),$(SNR),25) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/mimo_bm.bin@0x80000000 \
		--load $(MIMO_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 200 \
		--dump $(ROOT)/$(OBJ)/mimo_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_mimo.py $(ROOT)/$(OBJ)/mimo_dump.txt --snr $(if $(SNR),$(SNR),25) --seed $(if $(SEED),$(SEED),1)

# ---- PUCCH format 0: 1-bit SR / HARQ-ACK on the CGRA ----
PUCCH_TD = $(ROOT)/build/soc/pucch.td

run-pucch: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PUCCH_TD))
	python3 $(ROOT)/tools/models/nr_pucch.py dump $(PUCCH_TD) --ack $(if $(ACK),$(ACK),1) --snr $(if $(SNR),$(SNR),6) --seed $(if $(SEED),$(SEED),1)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pucch_bm.bin@0x80000000 \
		--load $(PUCCH_TD)@0x80400000 \
		--results 0x80070000 --nwords 128 \
		--dump $(ROOT)/$(OBJ)/pucch_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pucch.py $(ROOT)/$(OBJ)/pucch_dump.txt --ack $(if $(ACK),$(ACK),1) --snr $(if $(SNR),$(SNR),6) --seed $(if $(SEED),$(SEED),1)

# ---- SIB1: Type0-PDCCH (SI-RNTI) + PDSCH -> SIB1 ----
SIB1_TD = $(ROOT)/build/soc/sib1.td

run-sib1: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(SIB1_TD))
	python3 $(ROOT)/tools/models/nr_sib1.py dump $(SIB1_TD) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1) --rv $(if $(RV),$(RV),0)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/sib1_bm.bin@0x80000000 \
		--load $(SIB1_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 1100 \
		--dump $(ROOT)/$(OBJ)/sib1_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_sib1.py $(ROOT)/$(OBJ)/sib1_dump.txt --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1) --rv $(if $(RV),$(RV),0)

# ---- PDCCH / DCI blind detection (38.211 7.3 + 38.212 7.3) ----
PDCCH_TD = $(ROOT)/build/soc/pdcch.td

run-pdcch: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PDCCH_TD))
	python3 $(ROOT)/tools/models/nr_pdcch.py dump $(PDCCH_TD) $(if $(SNR),$(SNR),12) $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdcch_bm.bin@0x80000000 \
		--load $(PDCCH_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 72 \
		--dump $(ROOT)/$(OBJ)/pdcch_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_pdcch.py $(ROOT)/$(OBJ)/pdcch_dump.txt --snr $(if $(SNR),$(SNR),12) --seed $(if $(SEED),$(SEED),1)

# ---- DCI-driven link: PDCCH (DCI) -> rv -> PDSCH circular buffer (38.211/38.212)
# One combined TD (PDCCH symbol + PDSCH symbols) at 0x8040_0000; the SoC decodes
# the DCI, reads rv out of it, and uses that rv as the PDSCH k0 offset.
LINK_E2E_TD = $(ROOT)/build/soc/link_e2e.td

run-link-e2e: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(LINK_E2E_TD))
	python3 $(ROOT)/tools/dump_link_e2e.py $(LINK_E2E_TD) --rv $(if $(RV),$(RV),0) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/link_e2e_bm.bin@0x80000000 \
		--load $(LINK_E2E_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 1100 \
		--dump $(ROOT)/$(OBJ)/link_e2e_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_link_e2e.py $(ROOT)/$(OBJ)/link_e2e_dump.txt --rv $(if $(RV),$(RV),0) --snr $(if $(SNR),$(SNR),20) --seed $(if $(SEED),$(SEED),1)

# ---- PRACH Msg1: ZC cyclic-shift search -> preamble index + timing advance ----
# Stimulus is the 139-chip received preamble plus all L_RA rotated 127-tap
# references; the CGRA does one 128-cycle run per candidate shift (complex
# reference, real part in `acc`, imaginary in a register, 16-lane butterfly
# reduction inside the same program).  PRE=/TA=/SNR=/SEED= pick the point.
PRACH_TD = $(ROOT)/build/rach/prach.td

run-prach: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PRACH_TD))
	python3 $(ROOT)/tools/models/nr_rach.py dump --prach-out $(PRACH_TD) \
		--preamble $(if $(PRE),$(PRE),2) --ta $(if $(TA),$(TA),9) \
		--prach-snr $(if $(SNR),$(SNR),6) --seed $(if $(SEED),$(SEED),1)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/prach_bm.bin@0x80000000 \
		--load $(PRACH_TD)@0x80400000 \
		--results 0x80070000 --nwords 296 \
		--dump $(ROOT)/$(OBJ)/prach_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_prach.py $(ROOT)/$(OBJ)/prach_dump.txt \
		--preamble $(if $(PRE),$(PRE),2) --ta $(if $(TA),$(TA),9) \
		--snr $(if $(SNR),$(SNR),6) --seed $(if $(SEED),$(SEED),1)

# ---- 4-step random access: Msg1 PRACH + Msg2 RAR + Msg3 PUSCH + Msg4 --------
# One SoC run does the whole process: the CGRA finds the preamble and the TA, the
# RA-RNTI is built from the occasion, Msg2's DCI carries the rv that places k0,
# the RAR hands its TC-RNTI to Msg3's descrambling and to Msg4's CRC mask, and
# Msg3's FFT window is the Msg1-measured TA.  OCC= must match the occasion the
# stimulus used (it picks both the RA-RNTI and the binary); MSG4_RV=2 gives a
# non-zero k0, so the DCI -> rv -> k0 coupling cannot be satisfied by a constant.
RACH_TD = $(ROOT)/build/rach/rach.td

PCGRA_TD = $(ROOT)/build/rach/prach_cgra.td

# 同一套 PRACH 检测，但相关微码由 L1/L2 编译器生成（16 PE x 8 tap 部分和，CPU 归约）
run-prach-cgra: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PCGRA_TD))
	python3 $(ROOT)/tools/models/nr_rach.py dump --prach-out $(PCGRA_TD) \
		--preamble $(if $(PRE),$(PRE),2) --ta $(if $(TA),$(TA),9) \
		--prach-snr $(if $(SNR),$(SNR),6) --seed $(if $(SEED),$(SEED),1)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/prach_cgra_bm.bin@0x80000000 \
		--load $(PCGRA_TD)@0x80400000 \
		--results 0x80070000 --nwords 296 \
		--dump $(ROOT)/$(OBJ)/prach_cgra_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_prach_cgra.py $(ROOT)/$(OBJ)/prach_cgra_dump.txt \
		--preamble $(if $(PRE),$(PRE),2) --ta $(if $(TA),$(TA),9) \
		--snr $(if $(SNR),$(SNR),6) --seed $(if $(SEED),$(SEED),1)

run-rach: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc rach RACH_OCC=$(if $(OCC),$(OCC),1)
	@mkdir -p $(dir $(RACH_TD))
	python3 $(ROOT)/tools/models/nr_rach.py dump --prach-out $(RACH_TD).prach --msg-out $(RACH_TD) \
		--preamble $(if $(PRE),$(PRE),2) --ta $(if $(TA),$(TA),9) \
		--occ $(if $(OCC),$(OCC),1) --seed $(if $(SEED),$(SEED),1) \
		$(if $(MSG4_RV),--msg4-rv $(MSG4_RV))
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/rach_bm_$(if $(OCC),$(OCC),1).bin@0x80000000 \
		--load $(RACH_TD)@0x80400000 \
		--load $(RACH_TD).prach@0x80480000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80180000 --nwords 3620 \
		--dump $(ROOT)/$(OBJ)/rach_dump.txt \
		--max-cycles $(if $(MAXC),$(MAXC),100000000)
	python3 $(ROOT)/tools/checks/check_rach.py $(ROOT)/$(OBJ)/rach_dump.txt \
		--preamble $(if $(PRE),$(PRE),2) --ta $(if $(TA),$(TA),9) \
		--occ $(if $(OCC),$(OCC),1) --seed $(if $(SEED),$(SEED),1) \
		$(if $(MSG4_RV),--msg4-rv $(MSG4_RV))

# ---- G1/A3: OFDM IFFT + CP, zero new microcode (conjugate FFT trick) ------
IFFT_TD = $(ROOT)/build/ofdm/ifft.td

run-ifft: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(IFFT_TD))
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	python3 $(ROOT)/tools/models/nr_ofdm_tx.py selftest-ifft
	python3 $(ROOT)/tools/models/nr_ofdm_tx.py dump-ifft --out $(IFFT_TD)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/ifft_bm.bin@0x80000000 \
		--load $(IFFT_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80040000 --nwords 16976 \
		--dump $(ROOT)/$(OBJ)/ifft_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/tools/checks/check_ifft.py $(ROOT)/$(OBJ)/ifft_dump.txt $(IFFT_TD)

# ---- T0: fixed cost of one array run (no changes to rt_array_run) ---------
run-overhead: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/overhead_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 24 \
		--dump $(ROOT)/$(OBJ)/overhead_dump.txt \
		--max-cycles 10000000
	python3 $(ROOT)/tools/checks/check_overhead.py $(ROOT)/$(OBJ)/overhead_dump.txt

# ---- cgracc: compiler-generated microcode on the real RTL -------------------
run-cgracc-dot: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/cgracc_dot_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/cgracc_dot_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 8 \
		--dump $(ROOT)/$(OBJ)/cgracc_dot_dump.txt \
		--max-cycles 2000000
	python3 $(ROOT)/tools/checks/check_cgracc_dot.py $(ROOT)/$(OBJ)/cgracc_dot_dump.txt

# ---- co-sim difftest: DUT + VP lockstep driven by the run-boundary mirror ----
# 同一进程内逐拍比：RTL 每执行拍经 tb_cosim_* 推状态，tb 调 VP co_sim_step 比较
# 选中字段（C-COSIM@1 / C-COSIMMIRROR@1）。不一致立即 abort，全部一致打印 PASS。
# 每个 run 的 prog/spad page/PE 状态由 RTL 经 tb_cosim_run_setup 交给 tb。
# COSIM_MIRROR=cgracc_dot 是旧硬编码注入的兼容开关（RTL 未提供镜像时才需要）。
COSIM_MASK ?= rf
COSIM_CONTEXT ?= 4
COSIM_MIRROR ?=
run-cgracc-dot-cosim: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc ../../build/sw/cgracc_dot_bm.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/cgracc_dot_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 8 \
		--co-sim $(COSIM_MASK) --co-sim-context $(COSIM_CONTEXT) \
		$(if $(COSIM_MIRROR),--co-sim-mirror $(COSIM_MIRROR),) \
		--dump $(ROOT)/$(OBJ)/cgracc_dot_cosim_dump.txt \
		--max-cycles 2000000

# Synthetic self-test of the co-sim compare/report path (no RTL/VP needed):
#   make cosim-selftest                  # consistent -> [COSIM] PASS
#   make cosim-selftest MODE=mismatch    # injected diff -> [COSIM] mismatch ...
cosim-selftest: all
	env -u LD_LIBRARY_PATH $(BIN) --co-sim-selftest $(or $(MODE),pass)

# ---- SoC 基本功能测试集：13 个 cgracc 混合 case + 5 个系统基础门 ----------
# 系统基础门：run-overhead / run-ring / run-dma / run-irq / run-cgracc-dot。
# 用法：make run-soc-suite [SUITE_CASES="dot8 vadd8"] [SUITE_SKIP_GATES=1]
SUITE_CASES ?=
SUITE_SKIP_GATES ?= 0
run-soc-suite: all
	SUITE_SKIP_GATES=$(SUITE_SKIP_GATES) bash $(ROOT)/sim/soc/suite/runner.sh $(SUITE_CASES)

# wlbench 混合构建：CVA6 跑仿真主体，CGRA 跑 3 个内核。
# 编译器产物先由 cgracc --emit-host 生成到 cgracc/build/wb_mixed。
run-wlbench: all
	@# 毫秒级硬件契约检查：调用序列不合 RTL 形状就别浪费 30~50 分钟仿真
	python3 $(ROOT)/../cgracc/tools/check_stub_contract.py \
	    $(ROOT)/../cgracc/build/wb_mixed
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wlbench_bm \
	    WL_BM_SLOTS=$(WL_BM_SLOTS) WL_VIT_CGRA=$(WL_VIT_CGRA) \
	    WL_PROFILE=$(WL_PROFILE)
	# v5 结果区（RESULT_WORDS=309 + 4 尾部 + 64 计数器 = 377 个 32-bit 字）；
# --nwords 单位是 64-bit word，309 笔 = 618 个 32-bit 字，足够覆盖。
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wlbench_bm.bin@0x80000000 \
		--results 0x81E00000 --nwords 309 \
		--dump $(ROOT)/$(OBJ)/wlbench_dump.txt
	python3 $(ROOT)/tools/checks/check_wlbench.py $(ROOT)/$(OBJ)/wlbench_dump.txt \
		--cpu $(ROOT)/../wlbench/build/wlbench_host

# lite 口径（契约 C-SOCLITE@1）：6 PRB / 1 UE / 2 slot / 1 cell / 简化信道，
# 与 wlbench_host --lite 完全同参，把整链 RTL 仿真压进可接受时长；
# 结构门禁与 309 字逐字比对口径不变（CGRA 仍只需 CRC 下沉，沿用 wb_mixed）。
run-wlbench-lite: all
	python3 $(ROOT)/../cgracc/tools/check_stub_contract.py \
	    $(ROOT)/../cgracc/build/wb_mixed
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wlbench_bm \
	    WL_BM_LITE=1 WL_BM_SLOTS=2 WL_VIT_CGRA=$(WL_VIT_CGRA) \
	    WL_PROFILE=$(WL_PROFILE)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wlbench_bm.bin@0x80000000 \
		--results 0x81E00000 --nwords 309 \
		--dump $(ROOT)/$(OBJ)/wlbench_lite_dump.txt
	python3 $(ROOT)/tools/checks/check_wlbench.py \
		$(ROOT)/$(OBJ)/wlbench_lite_dump.txt \
		--cpu $(ROOT)/../wlbench/build/wlbench_host --lite

# smoke 口径（契约 C-SMOKE@1 / C-SOCSMOKE@1）：1 PRB / 1 UE / 1 slot / 1 cell /
# 简化信道 / LDPC 1 迭代，与 wlbench_host --smoke 完全同参，RTL 仿真时长最短；
# 结构门禁与 309 字逐字比对口径不变（CGRA 仍只需 CRC 下沉，沿用 wb_mixed）。
run-wlbench-smoke: all
	python3 $(ROOT)/../cgracc/tools/check_stub_contract.py \
	    $(ROOT)/../cgracc/build/wb_mixed
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wlbench_bm \
	    WL_BM_SMOKE=1 WL_BM_SLOTS=1 WL_VIT_CGRA=$(WL_VIT_CGRA) \
	    WL_BSS_CLEAR=0 \
	    WL_PROFILE=$(WL_PROFILE)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wlbench_bm.bin@0x80000000 \
		--results 0x81E00000 --nwords 309 \
		--dump $(ROOT)/$(OBJ)/wlbench_smoke_dump.txt
	python3 $(ROOT)/tools/checks/check_wlbench.py \
		$(ROOT)/$(OBJ)/wlbench_smoke_dump.txt \
		--cpu $(ROOT)/../wlbench/build/wlbench_host --smoke

# wl_diag —— **纯诊断**镜像（不进任何门禁）。只按 host 侧记录的 PHY 调用序列
# 逐条调 wl_phy_link，把逐级 FNV 摘要写到 0x81F00000（不碰 0x81E00000 结果区），
# 供 tmp/wl_diag_host 的 host 分支逐字 diff。单次仿真应在秒级。
WLDIAG_REC ?= 0
# 1 = CRC 走 CGRA 桩（与 wlbench_bm 同款链接）；0 = 纯 CPU CRC（host 参考路径）
WLDIAG_STUB ?= 0
run-wl-diag: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wl_diag_bm \
	    WL_BSS_CLEAR=0 WLDIAG_REC=$(WLDIAG_REC) WLDIAG_STUB=$(WLDIAG_STUB)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wl_diag_bm.bin@0x80000000 \
		--results 0x81F00000 --nwords 32 \
		--dump $(ROOT)/$(OBJ)/wl_diag_dump.txt

# wl_cgra_spad_probe —— CGRA 内核级 spad 快照（纯诊断，不进任何门禁）。
# 绕开自动生成的桩直接调 HAL，把 crc24b_step 的 spad 中间状态 dump 出来，
# 供 cgracc/build/diag_crc24b_rtl.py 与 IMEM 模型逐字对拍。
run-wl-spad-probe: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wl_cgra_spad_probe \
	    WL_BSS_CLEAR=0
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wl_cgra_spad_probe.bin@0x80000000 \
		--results 0x81F00000 --nwords 1032 --max-cycles 2000000 \
		--dump $(ROOT)/$(OBJ)/wl_cgra_spad_dump.txt

# wl_cgra_word_probe —— 读回关键 spad 字（纯诊断，不进任何门禁）。
run-wl-word-probe: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wl_cgra_word_probe WL_BSS_CLEAR=0
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wl_cgra_word_probe.bin@0x80000000 \
		--results 0x81F00000 --nwords 32 --max-cycles 2000000 \
		--dump $(ROOT)/$(OBJ)/wl_word_probe_dump.txt
	@grep "^word" $(ROOT)/$(OBJ)/wl_word_probe_dump.txt | sed 's/^/  /'

# wl-crc-errata 哨兵（不进任何门禁）：用 5 核 emit 快照单独构建一份
# "crc24b 已下沉"的镜像，8 次 A 段 + 8 次 B 段调用必须全对。
# 2026-12-12 起 errata 状态为 FIXED，哨兵语义反转：全对=PASS(0)，
# 出现 840121,460100×7 = FAIL(1, bug 复发)。见 errata-cgra-run-boundary.md §7。
CGRACC_ERRATA := $(ROOT)/../cgracc/build/wb_cgra_errata
ERRATA_BUILD  := $(ROOT)/build/sw_errata
run-wl-crc-errata: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wl_cgra_hist_probe \
	    BUILD=$(ERRATA_BUILD) CGRACC_WB=$(CGRACC_ERRATA) WL_BSS_CLEAR=0
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ERRATA_BUILD)/wl_cgra_hist_probe_cgra.bin@0x80000000 \
		--results 0x81F00000 --nwords 24 --max-cycles 4000000 \
		--dump $(ROOT)/$(OBJ)/wl_crc_errata_dump.txt
	python3 $(ROOT)/tools/checks/check_wl_crc_resink.py \
		$(ROOT)/$(OBJ)/wl_crc_errata_dump.txt

# wl_cgra_hist_probe —— crc24b_step 历史依赖判定（纯诊断，不进任何门禁）。
run-wl-hist-probe: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wl_cgra_hist_probe WL_BSS_CLEAR=0
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wl_cgra_hist_probe_cpu.bin@0x80000000 \
		--results 0x81F00000 --nwords 16 --max-cycles 4000000 \
		--dump $(ROOT)/$(OBJ)/wl_hist_cpu_dump.txt
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wl_cgra_hist_probe_cgra.bin@0x80000000 \
		--results 0x81F00000 --nwords 16 --max-cycles 4000000 \
		--dump $(ROOT)/$(OBJ)/wl_hist_cgra_dump.txt
	@echo "== CPU(真 C) vs CGRA(桩) =="
	@grep "^word" $(ROOT)/$(OBJ)/wl_hist_cpu_dump.txt  | sed 's/^/  cpu  /'
	@grep "^word" $(ROOT)/$(OBJ)/wl_hist_cgra_dump.txt | sed 's/^/  cgra /'

# wl_crc_probe —— CRC24/CRC24B 通道对照探针（纯诊断，不进任何门禁）。
# 同一份整数比特流分别经 CPU CRC 与 CGRA 桩计算，两份 dump 逐字 diff。
run-wl-crc-probe: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wl_crc_probe WL_BSS_CLEAR=0
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wl_crc_probe_cpu.bin@0x80000000 \
		--results 0x81F00000 --nwords 460 --max-cycles 4000000 \
		--dump $(ROOT)/$(OBJ)/wl_crc_probe_cpu_dump.txt
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wl_crc_probe_cgra.bin@0x80000000 \
		--results 0x81F00000 --nwords 460 --max-cycles 4000000 \
		--dump $(ROOT)/$(OBJ)/wl_crc_probe_cgra_dump.txt
	python3 $(ROOT)/tools/checks/check_wl_crc_probe.py \
		$(ROOT)/$(OBJ)/wl_crc_probe_cpu_dump.txt \
		$(ROOT)/$(OBJ)/wl_crc_probe_cgra_dump.txt

# ============================================================================
# wlbench_cgra 块核 → CGRA 通道（契约 WLKB@1，194 字）
#
# 判的是"变体真实块核经 cgracc 桩在 RTL CGRA 上算得对不对"，不是整链结果：
# 5 个 CRC 块核各连续调 2 次（首装 + 免重装复用 + 4 次换核重装），逐字对
# golden（同源 host 参考），无容差。周期 ≈3.5e4，仿真 <1 s，只受 Verilator
# 模型构建（~35 s）主导，所以墙钟 ~40 s。
#
# 与 run-wlbench-smoke 完全解耦：独立 BUILD 目录、独立结果区契约、独立判定器。
# 纯新增——删掉这两个目标即完全退出本通道。
# ============================================================================
WLKB_BUILD         := $(ROOT)/build/sw_cgra
WLKB_SMOKE_BUILD   := $(ROOT)/build/sw_cgra_smoke
WLKB_CGRACC_DIR    := $(ROOT)/../cgracc/build/wb_cgra_soc
# tb 侧兜底上限（出错时会挂很久）：预期用量 ~3.5e4，留 50x 余量。
WLKB_TB_MAX_CYCLES := 2000000

.PHONY: run-wlbench-cgra run-wlbench-cgra-smoke

run-wlbench-cgra: all
	python3 $(ROOT)/tools/checks/wlkb_spec.py --selfcheck
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra WLKB_SEL=3 \
	    cgra-stubs-kb wl_cgra_kbm wl_cgra_kb_sym
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wl_cgra_kb_golden
	@python3 $(ROOT)/tools/checks/wlkb_spec.py --golden-check \
	    $(ROOT)/sw/soc/bench/golden/wl_cgra_kb.txt --sel 3
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(WLKB_BUILD)/wl_cgra_kbm.bin@0x80000000 \
		--results 0x81E00000 --nwords 97 \
		--max-cycles $(WLKB_TB_MAX_CYCLES) \
		--dump $(ROOT)/$(OBJ)/wl_cgra_kb_dump.txt
	python3 $(ROOT)/tools/checks/check_wl_cgra_kb.py \
		$(ROOT)/$(OBJ)/wl_cgra_kb_dump.txt \
		--golden $(ROOT)/sw/soc/bench/golden/wl_cgra_kb.txt \
		--max-cycles 1000000 \
		--json $(ROOT)/$(OBJ)/wl_cgra_kb_check.json

# 最快档：只 CRC24A 三核各 2 次（K_N=6），改完构建脚本 40 秒内确认通道没断。
run-wlbench-cgra-smoke: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_smoke WLKB_SEL=1 \
	    cgra-stubs-kb wl_cgra_kbm wl_cgra_kb_sym
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wl_cgra_kb_golden_smoke
	@python3 $(ROOT)/tools/checks/wlkb_spec.py --golden-check \
	    $(ROOT)/sw/soc/bench/golden/wl_cgra_kb_smoke.txt --sel 1
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(WLKB_SMOKE_BUILD)/wl_cgra_kbm.bin@0x80000000 \
		--results 0x81E00000 --nwords 97 \
		--max-cycles 200000 \
		--dump $(ROOT)/$(OBJ)/wl_cgra_kb_smoke_dump.txt
	python3 $(ROOT)/tools/checks/check_wl_cgra_kb.py \
		$(ROOT)/$(OBJ)/wl_cgra_kb_smoke_dump.txt \
		--golden $(ROOT)/sw/soc/bench/golden/wl_cgra_kb_smoke.txt \
		--max-cycles 200000 \
		--json $(ROOT)/$(OBJ)/wl_cgra_kb_smoke_check.json

# 变异自检：把 golden 的一个 payload 字改 1 位，判定器必须 FAIL；恢复后必须 PASS。
# 这是"判定器真的在看字"的唯一机器化证据——没有它，一个恒返回 PASS 的脚本
# 也能通过所有正常门禁。
WLKB_MUTATE_IDX ?= 16
.PHONY: wl_cgra_kb_mutate
wl_cgra_kb_mutate:
	@bash $(ROOT)/tools/checks/wl_cgra_kb_mutate.sh $(WLKB_BUILD) $(WLKB_MUTATE_IDX)

# ============================================================================
# LDPC 层核 → CGRA 通道（契约 WLLB@1，64 字）
#
# 与上面 WLKB 的区别：那条只跑 5 个 CRC 标量核、走同步 upload/run/download；
# 本目标跑 **一层 LDPC compact**（默认 layer 18，DEG=4、data 768 + 常量 10 =
# 778 字，现有 RTL 单页 1024 装得下），走 upload_2d/download_2d/set_view/
# run_row_bank/reg_write 整套 HAL——这是"VP 能沉 47 核、SoC 只沉 5 核"缺的
# 那一环。
#
# 独立 BUILD 目录：不与 WLKB / 主链混产物（三者 .bss 与桩口径都不同）。
# 预算：单层 81 拍阵列 + 2 次调用 + 2D 搬运，预期 <2e5 拍；封顶 4e6 留 20x。
# ============================================================================
WLLB_BUILD      := $(ROOT)/build/sw_ldpc
WLLB_MAX_CYCLES := 4000000
WLLB_GOLDEN     := $(ROOT)/sw/soc/bench/golden/wl_ldpc_kb.txt

.PHONY: run-wl-ldpc-cgra run-wl-ldpc-cgra-sym

run-wl-ldpc-cgra: all
	@mkdir -p $(WLLB_BUILD)
	@# golden 的目标路径固定（bench/golden/wl_ldpc_kb.txt），而它按 WLLB_LAYER
	@# 编译出的 host 参考算出。若上次跑的是别的层（或跑过 sweep_ldpc_layers.sh），
	@# 文件还在且比依赖新 ⇒ make 跳过重算，拿到的就是**别层的 golden**，判定必
	@# 误报 FAIL（实测：L41 的 golden 拿去判 L18）。所以这里先删，强制按当前层重算。
	@rm -f $(ROOT)/sw/soc/bench/golden/wl_ldpc_kb.txt \
	       $(WLLB_BUILD)/wl_ldpc_kbm_host $(WLLB_BUILD)/wl_ldpc_kbm_host.o
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_ldpc wl_ldpc_kbm
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_ldpc wl_ldpc_kb_golden
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_ldpc wl_ldpc_kb_sym
	env -u LD_LIBRARY_PATH $(BIN) \
	    --load $(WLLB_BUILD)/wl_ldpc_kbm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 34 \
	    --max-cycles $(WLLB_MAX_CYCLES) \
	    --dump $(ROOT)/$(OBJ)/wl_ldpc_kb_dump.txt
	python3 $(ROOT)/tools/checks/check_wl_ldpc_kb.py \
	    $(ROOT)/$(OBJ)/wl_ldpc_kb_dump.txt \
	    --golden $(WLLB_GOLDEN) \
	    --max-cycles $(WLLB_MAX_CYCLES) \
	    --json $(ROOT)/$(OBJ)/wl_ldpc_kb_check.json

# 只做镜像与符号断言（毫秒级，改构建脚本后先跑这个）
run-wl-ldpc-cgra-sym:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_ldpc wl_ldpc_kb_sym

# ============================================================================
# wlbench_cgra 变体**整链** smoke（B0@1）：CRC 五核 → CGRA 桩，其余 CPU
#
# 与上面 WLKB 通道的区别：WLKB 只跑 5 个 CRC 块核、判 194 字块核契约；
# 本目标跑变体 `core/wl_phy.c` 的**完整 TX/信道/RX 链**（C-BLK@1 叶核编排），
# 判的是 v5 309 字整链结果（对变体 golden 逐字一致）。B0 阶段只有 CRC 下沉，
# MMSE/demap/FFT/LDPC 保持 CPU double/int——这是与 golden 逐字一致的唯一口径。
#
# 结果区布局（32-bit 字）：
#   [0..309)    v5 结果（schema 5）
#   [309]       0x574C4243 ("WLBC")
#   [310]       slots          [311] seed     [312] 0x600D
#   [313..378)  65 个 CGRA 性能计数器（perf.h 索引 0..64；64=agu_busy）
#   [378/379]   minstret 低/高
#   [380/381]   cgracc_stub_err / cgracc_stub_sat（[382] wl_rt_cgra_off）
# 共 382 字 → tb `--nwords 192`（64-bit word，覆盖 384 个 32-bit 字）。
#
# 独立 BUILD 目录（不与主链 / WLKB 混产物）。WL_BSS_CLEAR=0 只跳过 start.S 的
# .bss 清零（Verilator RAM 初值即 0）；wl_state_init 的清零走 wl_fast_zero.o。
# 单次仿真预期 ~1e7 拍，兜底 3e7（超时先看 dump 的 cycles）。
#
# 冷启动（干净检出）：`cgracc/build/` 被 gitignore，wb_cgra_soc 不存在。所以
# 第一条 recipe 用独立 make 调 `cgra-stubs-kb`——它先按 stamp 补跑 emit（约
# 200 s，sw/soc 固定 CGRA_CUT_BUDGET_S=600；默认 20 s 会切丢 crc24b_tail、只剩
# 4 核而契约要 5 核），再执行 check_stub_contract + manifest 检查。**不要**把
# 这一步并回 bench 构建或改成直接调 check_stub_contract：前者曾因 parse 期弱化
# 名单为空导致链接 multiple definition（第二次 make 才过），后者在无 emit 目录时
# 直接 exit 2。单条 `make run-wlbench-cgra-chain-smoke` 必须从零成功。
# ============================================================================
WCC_CHAIN_BUILD      := $(ROOT)/build/sw_cgra_chain_smoke
WCC_CHAIN_MAX_CYCLES := 30000000
WCC_CHAIN_GOLDEN     := $(ROOT)/../wlbench_cgra/testbench/golden/smoke_s1_seed1.txt
# tiled 私有 SPAD 版本：独立模型目录（与共享 Vgpcp_soc 并存），编译
# --arch gpcp_4x4_tiled 产物 + tiled HAL 运行时。
WCC_TILED_OBJ := sim/soc/build_tiled
WCC_TILED_BIN := $(ROOT)/$(WCC_TILED_OBJ)/Vgpcp_soc
WCC_TILED_BUILD := $(ROOT)/build/sw_cgra_tiled_smoke

# ---- C15：门禁产物自动归档 + C-FNPROF@1 可选钩子 ----------------------------
# 门禁日志自动 tee 到 docs/reports/logs/<TAG>-gate-{nr,lte,wifi}.log，
# dump 自动归档到 docs/reports/data/<TAG>-{nr,lte,wifi}-dump.txt；
# FN_PROF=1 时自动生成 ELF 函数区间表并启用 --fn-prof（零扰动函数归因），
# 产物 fnprof_*.syms / {nr,lte,wifi}.fnprof.{csv,json,md} 落在 $(WCC_TILED_OBJ)。
GATE_TAG ?= C15
GATE_LOG_DIR := $(abspath $(ROOT)/../docs/reports/logs)
GATE_DATA_DIR := $(abspath $(ROOT)/../docs/reports/data)
FN_PROF ?= 0
FNPROF_NR_FLAGS := $(if $(filter 1,$(FN_PROF)),--fn-prof --fn-syms $(ROOT)/$(WCC_TILED_OBJ)/fnprof_nr.syms --fn-prof-out $(ROOT)/$(WCC_TILED_OBJ)/nr.fnprof.csv)
FNPROF_LTE_FLAGS := $(if $(filter 1,$(FN_PROF)),--fn-prof --fn-syms $(ROOT)/$(WCC_TILED_OBJ)/fnprof_lte.syms --fn-prof-out $(ROOT)/$(WCC_TILED_OBJ)/lte.fnprof.csv)
FNPROF_WIFI_FLAGS := $(if $(filter 1,$(FN_PROF)),--fn-prof --fn-syms $(ROOT)/$(WCC_TILED_OBJ)/fnprof_wifi.syms --fn-prof-out $(ROOT)/$(WCC_TILED_OBJ)/wifi.fnprof.csv)

.PHONY: run-wlbench-cgra-chain-smoke

run-wlbench-cgra-chain-smoke: all
	@# 冷启动安全：生成（必要时 emit ~200 s）并校验 wb_cgra_soc；
	@# cgra-stubs-kb 自带 check_stub_contract + manifest 检查，不重复前置。
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_chain_smoke cgra-stubs-kb
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_chain_smoke WL_BSS_CLEAR=0 \
	    WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_bm
	env -u LD_LIBRARY_PATH $(BIN) \
	    --load $(WCC_CHAIN_BUILD)/wlbench_cgra_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 192 \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES) \
	    --dump $(ROOT)/$(OBJ)/wlbench_cgra_chain_dump.txt
	python3 $(ROOT)/tools/checks/check_wlbench_cgra_chain.py \
	    $(ROOT)/$(OBJ)/wlbench_cgra_chain_dump.txt \
	    --golden $(WCC_CHAIN_GOLDEN) \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES) \
	    --json $(ROOT)/$(OBJ)/wlbench_cgra_chain_check.json

# tiled 版 wlbench_cgra 整链 smoke（B0@1）：CGRA 换成 cgra_top_tiled（私有 SPAD），
# 微码用 --arch gpcp_4x4_tiled 重新生成（独立 emit 目录 wb_cgra_tiled + tiled HAL）。
# 判定契约与共享版完全相同（复用 check_wlbench_cgra_chain.py + 变体 golden）。
.PHONY: run-wlbench-cgra-tiled-smoke
# 先跑 LDPC 分层差分门（42 层单层 + 整解码 2 迭代）：它是 LDPC/流水/常量改动的
# 最小正确性门，失败时不必再等 6 分钟的整链 smoke。
run-wlbench-cgra-tiled-smoke: run-wlbench-ldpc-layers
	@# 独立 OBJ 目录构建 CGRA_TILED=1 的 SoC 模型，不覆盖共享 Vgpcp_soc。
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_bm
	$(if $(filter 1,$(FN_PROF)),python3 $(ROOT)/../tools/fn_prof_syms.py $(WCC_TILED_BUILD)/wlbench_cgra_bm.elf -o $(ROOT)/$(WCC_TILED_OBJ)/fnprof_nr.syms)
	@mkdir -p $(GATE_LOG_DIR) $(GATE_DATA_DIR)
	set -o pipefail; env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wlbench_cgra_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 192 \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES) \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_tiled_dump.txt \
	    $(FNPROF_NR_FLAGS) 2>&1 | tee $(GATE_LOG_DIR)/$(GATE_TAG)-gate-nr.log
	@cp $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_tiled_dump.txt $(GATE_DATA_DIR)/$(GATE_TAG)-nr-dump.txt
	set -o pipefail; python3 $(ROOT)/tools/checks/check_wlbench_cgra_chain.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_tiled_dump.txt \
	    --golden $(WCC_CHAIN_GOLDEN) \
	    --fx-phy \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES) \
	    --json $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_tiled_check.json 2>&1 | tee -a $(GATE_LOG_DIR)/$(GATE_TAG)-gate-nr.log
	@echo "--- CGRA 利用率（tiled 阵列）---"
	set -o pipefail; python3 $(ROOT)/tools/checks/cgra_util_chain.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_tiled_dump.txt 2>&1 | tee -a $(GATE_LOG_DIR)/$(GATE_TAG)-gate-nr.log
	$(if $(filter 1,$(FN_PROF)),python3 $(ROOT)/../tools/fn_prof_report.py $(ROOT)/$(WCC_TILED_OBJ)/nr.fnprof.csv --json $(ROOT)/$(WCC_TILED_OBJ)/nr.fnprof.json --md $(ROOT)/$(WCC_TILED_OBJ)/nr.fnprof.md 2>&1 | tee -a $(GATE_LOG_DIR)/$(GATE_TAG)-gate-nr.log)

# ---- P1.0c 严格同二进制 A/B：同一 ELF，运行期开关字 @0x81F00000 ----
# bit0=1 FFT8 走 CPU；bit1=1 LDPC 走 CPU；未加载开关字 = 全 CGRA。
.PHONY: run-wlbench-cgra-samebin-ab
run-wlbench-cgra-samebin-ab:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_bm
	python3 -c "import struct,pathlib; pathlib.Path(r'$(ROOT)/build/rt_switch_off.bin').write_bytes(struct.pack('<I', 0x0FF1C6A3))"
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wlbench_cgra_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 192 \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES) \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_samebin_cgra_dump.txt
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wlbench_cgra_bm.bin@0x80000000 \
	    --load $(ROOT)/build/rt_switch_off.bin@0x81E00800 \
	    --results 0x81E00000 --nwords 192 \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES) \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_samebin_cpu_dump.txt
	python3 $(ROOT)/tools/checks/check_wlbench_cgra_chain.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_samebin_cgra_dump.txt \
	    --golden $(WCC_CHAIN_GOLDEN) --fx-phy --max-cycles $(WCC_CHAIN_MAX_CYCLES)
	python3 $(ROOT)/tools/checks/check_wlbench_cgra_chain.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_samebin_cpu_dump.txt \
	    --golden $(WCC_CHAIN_GOLDEN) --fx-phy --cpu-reference \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES)
	python3 $(ROOT)/../tools/samebin_ab.py \
	    --a GPCP_RTL/$(WCC_TILED_OBJ)/wlbench_cgra_samebin_cgra_dump.txt \
	    --b GPCP_RTL/$(WCC_TILED_OBJ)/wlbench_cgra_samebin_cpu_dump.txt \
	    --label-a "same ELF: CGRA (FFT8+LDPC)" \
	    --label-b "same ELF: CPU (FFT8+LDPC)" \
	    --out docs/history/reports/P1.0c-samebin-ab.md \
	    --json docs/history/data/P1.0c-samebin-ab.json

# ---- LDPC 分层差分门（42 层单层 + 整解码 2 迭代）：改 LDPC/流水/常量前先跑 ----
.PHONY: run-wlbench-ldpc-layers
run-wlbench-ldpc-layers:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	@# 冷启动（cgracc/build 已清）：先生成 wb_cgra_tiled 微码/桩，供 wl_phy.c 的 cgracc_target.h 使用
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_ldpc_layers WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_ldpc_layers
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_ldpc_layers/wlbench_ldpc_layers.bin@0x80000000 \
	    --results 0x81E00000 --nwords 16 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_layers_dump.txt
	python3 $(ROOT)/tools/checks/check_ldpc_layers.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_layers_dump.txt

# ---- WiFi LDPC（N648_R12, Z=27）tiled 差分门：12 层整层 + 整解码 1/2/3 迭代 ----
# 复用 LTE 大层 DEG8 五核链（353 拍），无 RTL/微码改动；金标准 = wl_wifi_ldpc.c
# 宏版（host），逐字对比 648 post + 层 msg 区 + 码字与迭代数。
.PHONY: run-wlbench-wifi-ldpc
run-wlbench-wifi-ldpc:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_wifi_ldpc
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_wifi_tiled/wlbench_wifi_ldpc.bin@0x80000000 \
	    --results 0x81E00000 --nwords 21 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_dump.txt
	python3 $(ROOT)/tools/checks/check_wifi_ldpc.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_dump.txt

# ---- WiFi LDPC 迭代扩展性（max_iter = 1/2/4/8，与 LTE 同口径）----
.PHONY: run-wlbench-wifi-ldpc-iter
run-wlbench-wifi-ldpc-iter:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_wifi_ldpc_iter_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_wifi_tiled/wlbench_wifi_ldpc_iter_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 7 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_iter_dump.txt
	python3 $(ROOT)/tools/checks/check_wifi_ldpc_iter.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_iter_dump.txt

# ---- WiFi LDPC N1296_R12（Z=54）第二描述表实例差分门（无专用驱动代码）----
.PHONY: run-wlbench-wifi-ldpc-1296
run-wlbench-wifi-ldpc-1296:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_wifi_ldpc_1296
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_wifi_tiled/wlbench_wifi_ldpc_1296.bin@0x80000000 \
	    --results 0x81E00000 --nwords 9 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_1296_dump.txt
	python3 $(ROOT)/tools/checks/check_wifi_ldpc_1296.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_1296_dump.txt

# ---- WiFi LDPC N1944_R12（Z=81）第三描述表实例差分门（零专用驱动代码）----
.PHONY: run-wlbench-wifi-ldpc-1944
run-wlbench-wifi-ldpc-1944:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_wifi_ldpc_1944
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_wifi_tiled/wlbench_wifi_ldpc_1944.bin@0x80000000 \
	    --results 0x81E00000 --nwords 9 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_1944_dump.txt
	python3 $(ROOT)/tools/checks/check_wifi_ldpc_1944.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_1944_dump.txt

# ---- WiFi LDPC 描述符运行时（S4）：单镜像多 shape（N648/N1296/N1944，运行时查表）----
.PHONY: run-wlbench-wifi-ldpc-rtdesc
run-wlbench-wifi-ldpc-rtdesc:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_wifi_ldpc_rtdesc
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_wifi_tiled/wlbench_wifi_ldpc_rtdesc.bin@0x80000000 \
	    --results 0x81E00000 --nwords 34 \
	    --max-cycles 60000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_rtdesc_dump.txt
	python3 $(ROOT)/tools/checks/check_wifi_ldpc_rtdesc.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wifi_ldpc_rtdesc_dump.txt

# ---- WiFi 11be 整链（7 符号 256 点 OFDM）+ tiled LDPC 解码 ----
# 阶段实现复用 proto 的 stages/wifi_stages.inc；激励由 proto/compile.py +
# emit.py 生成（build/proto/wifi_11be/stimulus.bin）。解码 A/B：CPU 标量参考
# vs tiled 引擎（N648_R12 描述表实例）。
.PHONY: run-wlbench-wifi-11be
run-wlbench-wifi-11be:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_wifi_11be
	$(if $(filter 1,$(FN_PROF)),python3 $(ROOT)/../tools/fn_prof_syms.py $(ROOT)/build/sw_wifi_tiled/wlbench_wifi_11be.elf -o $(ROOT)/$(WCC_TILED_OBJ)/fnprof_wifi.syms)
	@mkdir -p $(GATE_LOG_DIR) $(GATE_DATA_DIR)
	cd $(ROOT)/sw/soc && python3 ../../proto/compile.py --scenario wifi_11be
	cd $(ROOT)/sw/soc && python3 ../../proto/emit.py --scenario wifi_11be
	@test -f $(ROOT)/build/fft/fft256_tw.bin || \
	    python3 $(ROOT)/../wlbench_cgra/tools/gen_fft256_tw.py $(ROOT)/build/fft/fft256_tw.bin
	set -o pipefail; env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_wifi_tiled/wlbench_wifi_11be.bin@0x80000000 \
	    --load $(ROOT)/build/proto/wifi_11be/stimulus.bin@0x80400000 \
	    --load $(ROOT)/build/fft/fft256_tw.bin@0x80800000 \
	    --results 0x80070000 --nwords 65 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wifi_11be_dump.txt \
	    $(FNPROF_WIFI_FLAGS) 2>&1 | tee $(GATE_LOG_DIR)/$(GATE_TAG)-gate-wifi.log
	@cp $(ROOT)/$(WCC_TILED_OBJ)/wifi_11be_dump.txt $(GATE_DATA_DIR)/$(GATE_TAG)-wifi-dump.txt
	set -o pipefail; python3 $(ROOT)/tools/checks/check_wifi_11be.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wifi_11be_dump.txt 2>&1 | tee -a $(GATE_LOG_DIR)/$(GATE_TAG)-gate-wifi.log
	$(if $(filter 1,$(FN_PROF)),python3 $(ROOT)/../tools/fn_prof_report.py $(ROOT)/$(WCC_TILED_OBJ)/wifi.fnprof.csv --json $(ROOT)/$(WCC_TILED_OBJ)/wifi.fnprof.json --md $(ROOT)/$(WCC_TILED_OBJ)/wifi.fnprof.md 2>&1 | tee -a $(GATE_LOG_DIR)/$(GATE_TAG)-gate-wifi.log)

# ---- 非 LDPC 算子块核 smoke（tiled CGRA）：wl_tslice_fft8 + wl_tslice_fir8 ----
.PHONY: run-wlbench-tiled-ops
run-wlbench-tiled-ops:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_tiled_ops_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_tiled_ops_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 36 \
	    --max-cycles 3000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_tiled_ops_dump.txt
	python3 $(ROOT)/tools/checks/check_tiled_ops.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_tiled_ops_dump.txt

# ---- FFT 描述符 0x0700 寄存器/FSM 骨架测试（P2.R1b）----
.PHONY: run-fft-desc
run-fft-desc:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 wl_fft_desc_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_fft_desc_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 12 \
	    --max-cycles 100000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_fft_desc_dump.txt
	python3 $(ROOT)/tools/checks/check_fft_desc.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_fft_desc_dump.txt

# ---- AGU SPAD shuffle 单元测试（P2.R1d-1）----
.PHONY: run-fft-shuffle
run-fft-shuffle:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 wl_fft_shuffle_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_fft_shuffle_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 12 \
	    --max-cycles 200000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_fft_shuffle_dump.txt
	python3 $(ROOT)/tools/checks/check_fft_shuffle.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_fft_shuffle_dump.txt

# ---- R2.0 FFT64 全流水软件原型 ----
.PHONY: run-fft-pipeline
run-fft-pipeline:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 wl_fft_pipeline_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_fft_pipeline_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 8 \
	    --max-cycles 500000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_fft_pipeline_dump.txt
	python3 $(ROOT)/tools/checks/check_fft_pipeline.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_fft_pipeline_dump.txt

# ---- R2.1 FFT64 全流水硬件串链：一笔 0x0540 描述符 ----
.PHONY: run-fft-chain
run-fft-chain:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 wl_fft_chain_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_fft_chain_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 8 \
	    --max-cycles 500000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_fft_chain_dump.txt
	python3 $(ROOT)/tools/checks/check_fft_chain.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_fft_chain_dump.txt

# ---- 整链分段 profile（tiled）：init / run_to_end / pack + wl_phy 12 段 ----
# 独立 BUILD 目录（WL_PROFILE=1 会改所有 core 目标文件），不污染正式 smoke。
WCC_TILED_PROF_BUILD := $(ROOT)/build/sw_cgra_tiled_prof
.PHONY: run-wlbench-cgra-tiled-profile
run-wlbench-cgra-tiled-profile:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_prof WCC_TILED=1 WL_PROFILE=1 \
	    cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_prof WCC_TILED=1 WL_PROFILE=1 \
	    WL_BSS_CLEAR=0 WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_PROF_BUILD)/wlbench_cgra_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 336 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_tiled_prof_dump.txt
	python3 $(ROOT)/tools/checks/parse_chain_prof.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_tiled_prof_dump.txt

# ---- P1.0a FFT8 同算法对照 profile（Q12 定点路径不变，仅 FFT8 计算换 CPU）----
WCC_CPUFFT_PROF_BUILD := $(ROOT)/build/sw_cgra_cpufft_prof
.PHONY: run-wlbench-cgra-cpufft-profile
run-wlbench-cgra-cpufft-profile:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_cpufft_prof WCC_TILED=1 WL_PROFILE=1 \
	    WL_TSLICE_CPU_FFT8=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_cpufft_prof WCC_TILED=1 WL_PROFILE=1 \
	    WL_TSLICE_CPU_FFT8=1 WL_BSS_CLEAR=0 WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_CPUFFT_PROF_BUILD)/wlbench_cgra_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 240 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_cpufft_prof_dump.txt
	python3 $(ROOT)/tools/checks/parse_chain_prof.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_cpufft_prof_dump.txt

# ---- 纯 CPU 整链 profile（P0.1-V1：同负载/同 seed，不链接任何 CGRA 桩）----
WCC_CPU_PROF_BUILD := $(ROOT)/build/sw_cgra_cpu_prof
.PHONY: run-wlbench-cgra-cpu-profile
run-wlbench-cgra-cpu-profile:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_cpu_prof WCC_TILED=0 WL_PROFILE=1 \
	    WL_BSS_CLEAR=0 WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_cpu_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_CPU_PROF_BUILD)/wlbench_cgra_cpu_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 240 \
	    --max-cycles 100000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_cpu_prof_dump.txt
	python3 $(ROOT)/tools/checks/parse_chain_prof.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_cpu_prof_dump.txt

# ---- same-ABI CPU 整链 profile（P0.1-V1b：WL_CGRA_LEAF=1 + CPU 块核 + CPU LDPC）----
WCC_SAMEABI_PROF_BUILD := $(ROOT)/build/sw_cgra_sameabi_prof
.PHONY: run-wlbench-cgra-sameabi-cpu-profile
run-wlbench-cgra-sameabi-cpu-profile:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_sameabi_prof WCC_TILED=0 WL_PROFILE=1 \
	    WL_BSS_CLEAR=0 WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_sameabi_cpu_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_SAMEABI_PROF_BUILD)/wlbench_cgra_sameabi_cpu_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 240 \
	    --max-cycles 100000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_sameabi_cpu_prof_dump.txt
	python3 $(ROOT)/tools/checks/parse_chain_prof.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_sameabi_cpu_prof_dump.txt

# ---- V1c：tiled 软件结构 + CGRA 关闭（CPU 块核/CPU LDPC）----
WCC_V1C_PROF_BUILD := $(ROOT)/build/sw_cgra_v1c_prof
.PHONY: run-wlbench-cgra-v1c-cpu-profile
run-wlbench-cgra-v1c-cpu-profile:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_v1c_prof WCC_TILED=1 WL_PROFILE=1 \
	    WL_BSS_CLEAR=0 WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_v1c_cpu_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_V1C_PROF_BUILD)/wlbench_cgra_v1c_cpu_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 240 \
	    --max-cycles 100000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_v1c_cpu_prof_dump.txt
	python3 $(ROOT)/tools/checks/parse_chain_prof.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_v1c_cpu_prof_dump.txt

# ---- V1c-FX：同源码同算法 CPU-only 基线（FX FFT 在 CPU、LDPC CPU）----
WCC_V1CFX_PROF_BUILD := $(ROOT)/build/sw_cgra_v1cfx_prof
.PHONY: run-wlbench-cgra-v1cfx-cpu-profile
run-wlbench-cgra-v1cfx-cpu-profile:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_v1cfx_prof WCC_TILED=1 WL_PROFILE=1 \
	    WL_BSS_CLEAR=0 WL_BM_SLOTS=1 WL_BM_SEED=1 wlbench_cgra_v1cfx_cpu_bm
	python3 -c "import struct,pathlib; pathlib.Path(r'$(ROOT)/build/rt_switch_cpu.bin').write_bytes(struct.pack('<I', 0x0FF10003))"
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_V1CFX_PROF_BUILD)/wlbench_cgra_v1cfx_cpu_bm.bin@0x80000000 \
	    --load $(ROOT)/build/rt_switch_cpu.bin@0x81E00800 \
	    --results 0x81E00000 --nwords 264 \
	    --max-cycles 100000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_v1cfx_cpu_prof_dump.txt
	python3 $(ROOT)/tools/checks/parse_chain_prof.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_cgra_v1cfx_cpu_prof_dump.txt

# ---- PHY 链真实数据算子门禁（FFT8/FIR8）----
.PHONY: run-wlbench-tiled-phy-ops
run-wlbench-tiled-phy-ops:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_cgra_tiled_phy_ops
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wlbench_cgra_tiled_phy_ops.bin@0x80000000 \
	    --results 0x81E00000 --nwords 16 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_tiled_phy_ops_dump.txt
	python3 $(ROOT)/tools/checks/check_tiled_phy_ops.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_tiled_phy_ops_dump.txt

# ---- LDPC 译码（tiled CGRA）性能基准：单次 decode 1 iter，采集全量计数器 ----
.PHONY: run-wlbench-ldpc-perf
run-wlbench-ldpc-perf:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_ldpc_perf
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wlbench_ldpc_perf.bin@0x80000000 \
	    --results 0x81E00000 --nwords 96 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_perf_dump.txt
	python3 $(ROOT)/tools/checks/cgra_util_ldpc.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_perf_dump.txt

# ---- LDPC 译码（纯 CPU）性能基准：与 tiled CGRA 版同负载，用于同平台加速比 ----
.PHONY: run-wlbench-ldpc-cpu
run-wlbench-ldpc-cpu:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_ldpc_cpu
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wlbench_ldpc_cpu.bin@0x80000000 \
	    --results 0x81E00000 --nwords 8 \
	    --max-cycles 100000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_cpu_dump.txt
	@python3 $(ROOT)/tools/checks/parse_ldpc_cpu.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_cpu_dump.txt

# ---- LDPC 分阶段 profile（host / AGU load / gather / kernel / scatter）----
.PHONY: run-wlbench-ldpc-prof
run-wlbench-ldpc-prof:
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_ldpc_prof WCC_TILED=1 WL_BSS_CLEAR=0 WL_LDPC_PROFILE=1 \
	    wlbench_ldpc_prof
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_ldpc_prof/wlbench_ldpc_prof.bin@0x80000000 \
	    --results 0x81E00000 --nwords 16 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_prof_dump.txt
	@python3 $(ROOT)/tools/checks/parse_ldpc_prof.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_prof_dump.txt

# ---- LDPC 迭代扩展性（max_iter = 1/2/4/8，稳态，分离固定开销）----
.PHONY: run-wlbench-ldpc-iter
run-wlbench-ldpc-iter:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_ldpc_iter_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wlbench_ldpc_iter_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 10 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_iter_dump.txt
	python3 $(ROOT)/tools/checks/check_ldpc_iter.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_iter_dump.txt

# ---- LDPC 迭代扩展性对照：CPU 硬判决（WL_LDPC_SIGNPACK=0）----
.PHONY: run-wlbench-ldpc-iter-nosign
run-wlbench-ldpc-iter-nosign:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_ldpc_nosign WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_ldpc_nosign WCC_TILED=1 WL_BSS_CLEAR=0 WL_LDPC_SIGNPACK=0 \
	    wlbench_ldpc_iter_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_ldpc_nosign/wlbench_ldpc_iter_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 10 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_iter_nosign_dump.txt
	python3 $(ROOT)/tools/checks/check_ldpc_iter.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_ldpc_iter_nosign_dump.txt

# ---- 位域子系统 E2 基准（P1.3）----
.PHONY: run-wlbench-bitdomain
run-wlbench-bitdomain:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 cgra-stubs-tiled
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 \
	    wlbench_bitdomain_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_cgra_tiled_smoke/wlbench_bitdomain_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 10 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_bitdomain_dump.txt
	python3 $(ROOT)/tools/checks/parse_bitdomain.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_bitdomain_dump.txt

# ---- 位域子系统 E2 CPU-only 对照 ----
.PHONY: run-wlbench-bitdomain-cpu
run-wlbench-bitdomain-cpu:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_bitdomain_cpu WCC_TILED=0 WL_BSS_CLEAR=0 \
	    wlbench_bitdomain_cpu_bm
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(ROOT)/build/sw_bitdomain_cpu/wlbench_bitdomain_cpu_bm.bin@0x80000000 \
	    --results 0x81E00000 --nwords 10 \
	    --max-cycles 30000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wlbench_bitdomain_cpu_dump.txt
	python3 $(ROOT)/tools/checks/parse_bitdomain.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wlbench_bitdomain_cpu_dump.txt

# ---- smoke-ops：通信算法 smoke（PSS/SSS）----------------------------------
# 只保留通信算法门（run-sync=PSS 相关、run-sss=SSS 相关）。非通信基础门
# （run-overhead / run-ring / run-dma / run-irq / run-cgracc-dot）归
# run-soc-suite；未来并入 FFT/LDPC/MMSE 等通信算法门。
SMOKE_OPS ?= run-sync run-sss
SMOKE_OPS_TIMEOUT ?= 600
run-smoke-ops:
	@set -e; \
	for g in $(SMOKE_OPS); do \
	  echo "[smoke-ops] $$g ..."; \
	  t0=$$(date +%s); \
	  timeout $(SMOKE_OPS_TIMEOUT) $(MAKE) $$g; \
	  rc=$$?; t1=$$(date +%s); \
	  echo "[smoke-ops] $$g rc=$$rc dt=$$((t1-t0))s"; \
	  if [ $$rc -ne 0 ]; then echo "[smoke-ops] FAIL at $$g"; exit 1; fi; \
	done; echo "[smoke-ops] PASS (ops: $(SMOKE_OPS))"
.PHONY: run-smoke-ops

# CPU 分段 profile：独立 build 目录，避免 WL_PROFILE 旗标不触发重编污染正常镜像。
# 输出 TX/STIM/RX/MAC 四类周期，不替代上面的 309 字正确性门禁。
PROF_BASE := $(ROOT)/build/sw_prof_base
PROF_DUT  := $(ROOT)/build/sw_prof_dut
run-wlbench-profile: all
	python3 $(ROOT)/../cgracc/tools/check_stub_contract.py \
	    $(ROOT)/../cgracc/build/wb_mixed
	mkdir -p $(PROFILE_BUILD)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc BUILD=../../build/sw_prof \
	    wlbench_bm WL_BM_SLOTS=$(WL_BM_SLOTS) WL_VIT_CGRA=$(WL_VIT_CGRA) \
	    WL_PROFILE=1 WL_BENCH_SPLIT=1
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(PROFILE_BUILD)/wlbench_bm.bin@0x80000000 \
		--results 0x81E80000 --nwords 20 \
		--dump $(ROOT)/$(OBJ)/wl_profile_dump.txt
	python3 $(ROOT)/../wlbench/eval/score.py \
		--profile $(ROOT)/$(OBJ)/wl_profile_dump.txt \
		--slots $(WL_BM_SLOTS) --slot-ms 1.0

# 性能自参照闭环：base=纯 CPU 镜像（CRC 走 CPU 强实现）vs dut=CGRA-CRC 镜像
# （host_stubs 接管 CRC24），两者 WL_PROFILE=1 测 prof[12]（wl_run 周期），
# 再交给 perf_report.py 产出 wlbench-perf/1（自参照加速比）。WL_VIT_CGRA=0：
# 新 wlbench 已无 viterbi 下沉，真实加速点只有 CRC。
# dump 一次覆盖“结果区 0x81E00000..0x81E80000（65536 个 64-bit word）+ 16 字
# profile 区”，perf_report 才能先逐字对账结果区再取 word[65536+12] 周期。
# v5 结果区只占 309+4+64=377 个 32-bit 字（< 1KB），profile 偏移 65536 不变。
run-wlbench-perf: all
	python3 $(ROOT)/../cgracc/tools/check_stub_contract.py \
	    $(ROOT)/../cgracc/build/wb_mixed
	mkdir -p $(PROF_BASE) $(PROF_DUT)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc BUILD=../../build/sw_prof_base \
	    wlbench_bm_cpu WL_BM_SLOTS=$(WL_BM_SLOTS) WL_VIT_CGRA=0 WL_PROFILE=1
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc BUILD=../../build/sw_prof_dut \
	    wlbench_bm WL_BM_SLOTS=$(WL_BM_SLOTS) WL_VIT_CGRA=0 WL_PROFILE=1
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(PROF_BASE)/wlbench_bm_cpu.bin@0x80000000 \
		--results 0x81E00000 --nwords 65552 \
		--dump $(ROOT)/$(OBJ)/wl_perf_base.txt
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(PROF_DUT)/wlbench_bm.bin@0x80000000 \
		--results 0x81E00000 --nwords 65552 \
		--dump $(ROOT)/$(OBJ)/wl_perf_dut.txt
	python3 $(ROOT)/../wlbench/eval/perf_report.py \
		--base-dump $(ROOT)/$(OBJ)/wl_perf_base.txt \
		--dut-dump $(ROOT)/$(OBJ)/wl_perf_dut.txt \
		--profile-offset 65536 \
		--slots $(WL_BM_SLOTS) --out $(ROOT)/$(OBJ)/wl_perf.json

# 重负载分项：WL_HEAVY=1 的镜像在计时区里跑宽 FFT / LDPC / MIMO，
# 统计写到 0x81EC0000，不替代 309 字正确性门禁。
HEAVY_BUILD := $(ROOT)/build/sw_heavy
run-wlbench-heavy: all
	python3 $(ROOT)/../cgracc/tools/check_stub_contract.py \
	    $(ROOT)/../cgracc/build/wb_mixed
	mkdir -p $(HEAVY_BUILD)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc BUILD=../../build/sw_heavy \
	    wlbench_bm WL_BM_SLOTS=$(WL_BM_SLOTS) WL_VIT_CGRA=$(WL_VIT_CGRA) \
	    WL_HEAVY=1
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(HEAVY_BUILD)/wlbench_bm.bin@0x80000000 \
		--results 0x81EC0000 --nwords 86 \
		--dump $(ROOT)/$(OBJ)/wl_heavy_dump.txt
	python3 $(ROOT)/../wlbench/eval/heavy_report.py \
		--dump $(ROOT)/$(OBJ)/wl_heavy_dump.txt \
		--max-ldpc-ber 0.05 --max-mimo-ser 0.10

# ---- G1/A4: 4-symbol SSB TX + hardware loopback (MIB 32/32) ----------------
# One gate, two simulations: ssb_tx_bm produces the waveform on the CGRA,
# check_ssb_tx exports it verbatim as the P1 TD, then the existing P1 receiver
# (ssb_fid_bm) decodes it.  Keeping both in one target avoids a race when
# verify.sh runs gates in parallel.
SSB_TX_CONJ_TD = $(ROOT)/build/soc/ssb_tx_conj.td
SSB_LOOP_TD    = $(ROOT)/build/soc/ssb_loop.td

run-ssb-tx: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(SSB_TX_CONJ_TD))
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	python3 $(ROOT)/tools/models/nr_ofdm_tx.py selftest-ssb-tx
	python3 $(ROOT)/tools/models/nr_ofdm_tx.py dump-ssb-tx --out $(SSB_TX_CONJ_TD)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/ssb_tx_bm.bin@0x80000000 \
		--load $(SSB_TX_CONJ_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80040000 --nwords 35088 \
		--dump $(ROOT)/$(OBJ)/ssb_tx_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/tools/checks/check_ssb_tx.py $(ROOT)/$(OBJ)/ssb_tx_dump.txt $(SSB_TX_CONJ_TD) $(SSB_LOOP_TD)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/ssb_fid_bm.bin@0x80000000 \
		--load $(SSB_LOOP_TD)@0x80400000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 32 \
		--dump $(ROOT)/$(OBJ)/ssb_loop_dump.txt \
		--max-cycles 100000000
	python3 $(ROOT)/tools/checks/check_ssb_fid.py $(ROOT)/$(OBJ)/ssb_loop_dump.txt

# ---- G2/B1: 38.212 LDPC encoder on CVA6 (BG1/BG2 x Zc=20/64) --------------
LDPC_ENC_TD = $(ROOT)/build/ldpc/enc.td

DL_MOD_TD = $(ROOT)/build/dl/mod.td

PDCCH_TX_TD = $(ROOT)/build/pdcch/tx.td

run-pdcch-tx: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PDCCH_TX_TD))
	python3 $(ROOT)/tools/models/nr_pdcch_tx.py selftest
	python3 $(ROOT)/tools/models/nr_pdcch_tx.py dump-td --out $(PDCCH_TX_TD)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdcch_tx_bm.bin@0x80000000 \
		--load $(PDCCH_TX_TD)@0x80400000 \
		--results 0x80010000 --nwords 1890 \
		--dump $(ROOT)/$(OBJ)/pdcch_tx_dump.txt \
		--max-cycles 20000000
	python3 $(ROOT)/tools/checks/check_pdcch_tx.py $(ROOT)/$(OBJ)/pdcch_tx_dump.txt $(PDCCH_TX_TD)

# G2/B4: PDCCH self-loopback -- the transmit chain builds the waveform in RAM and
# the receive chain decodes it in the same program (no host round trip).
run-pdcch-loop: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(PDCCH_TX_TD))
	python3 $(ROOT)/tools/models/nr_pdcch_tx.py selftest
	python3 $(ROOT)/tools/models/nr_pdcch_tx.py dump-td --out $(PDCCH_TX_TD)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdcch_loop_bm.bin@0x80000000 \
		--load $(PDCCH_TX_TD)@0x80600000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 544 \
		--dump $(ROOT)/$(OBJ)/pdcch_loop_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/tools/checks/check_pdcch_loop.py $(ROOT)/$(OBJ)/pdcch_loop_dump.txt $(PDCCH_TX_TD)

# G2/B5: PDSCH self-loopback -- TB -> LDPC -> two-symbol waveform -> LDPC -> TB
# in one program (the second half of docs/project/README.md G2's acceptance).
run-pdsch-loop: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(DL_MOD_TD))
	python3 $(ROOT)/tools/models/nr_dl_mod.py selftest
	python3 $(ROOT)/tools/models/nr_dl_mod.py dump-td --out $(DL_MOD_TD)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/pdsch_loop_bm.bin@0x80000000 \
		--load $(DL_MOD_TD)@0x80600000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 1260 \
		--dump $(ROOT)/$(OBJ)/pdsch_loop_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/tools/checks/check_pdsch_loop.py $(ROOT)/$(OBJ)/pdsch_loop_dump.txt $(DL_MOD_TD)

# ---- docs/protocols/README.md：协议基准（场景 -> plan.h -> 通用运行器）------------------------
# 阶段 0 的等价门由顶层 `make proto PROTO=nr_pdcch` 编排：
#   本目标只跑协议运行器并做"模型判据 + 按时率 + 阶段占比"（自己写自己的 dump，
#   不与 run-pdcch-loop 争文件）；与手写基准的逐值对账在 proto_eval --ref 里。
# 目标名自带场景：`make run-proto-nr_pdsch` 就选中该场景（verify.sh 的门名
# 必须自解释，不能靠外部再传 PROTO）。不带 run-proto-* 目标时才用默认值。
PROTO_CPU_GOALS := $(filter run-proto-cpu-%,$(MAKECMDGOALS))
PROTO_GOALS := $(filter run-proto-%,$(filter-out run-proto-cpu-%,$(MAKECMDGOALS)))
PROTO ?= $(if $(PROTO_CPU_GOALS),$(patsubst run-proto-cpu-%,%,$(firstword $(PROTO_CPU_GOALS))),$(or $(patsubst run-proto-%,%,$(firstword $(PROTO_GOALS))),nr_pdcch))
PROTO_DIR := $(ROOT)/build/proto/$(PROTO)
PROTO_CPU ?= $(if $(PROTO_CPU_GOALS),1,0)
PROTO_SUF := $(if $(filter 1,$(PROTO_CPU)),_cpu,)

run-proto-$(PROTO): all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc proto PROTO=$(PROTO)
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/proto_runner_$(PROTO).bin@0x80000000 \
		--load $(PROTO_DIR)/stimulus.bin@0x80400000 \
		--load $(PROTO_DIR)/stimulus.bin@0x80600000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 1500 \
		--dump $(ROOT)/$(OBJ)/proto_$(PROTO)_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/proto/proto_eval.py --scenario $(PROTO) \
		--dump $(ROOT)/$(OBJ)/proto_$(PROTO)_dump.txt

# 同一场景的"全 CPU"对照路径（-DPROTO_CPU_ONLY）：阶段表/激励/判据完全不变，
# 只把阵列承担的部分换成 CVA6 标量实现，用于逐阶段比较落点（docs/performance/README.md）。
run-proto-cpu-$(PROTO): all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc proto PROTO=$(PROTO) PROTO_CPU=1
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/proto_runner_$(PROTO)_cpu.bin@0x80000000 \
		--load $(PROTO_DIR)/stimulus.bin@0x80400000 \
		--load $(PROTO_DIR)/stimulus.bin@0x80600000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80070000 --nwords 1500 \
		--dump $(ROOT)/$(OBJ)/proto_$(PROTO)_cpu_dump.txt \
		--max-cycles 40000000
	python3 $(ROOT)/proto/proto_eval.py --scenario $(PROTO) --cpu-only \
		--dump $(ROOT)/$(OBJ)/proto_$(PROTO)_cpu_dump.txt
	# proto_eval 在 --cpu-only 下直接写 report_cpu.md，不再覆盖 CGRA 的 report.md

.PHONY: $(PROTO_CPU_GOALS)

run-dl-mod: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(DL_MOD_TD))
	python3 $(ROOT)/tools/models/nr_dl_mod.py selftest
	python3 $(ROOT)/tools/models/nr_dl_mod.py dump-td --out $(DL_MOD_TD)
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/dl_mod_bm.bin@0x80000000 \
		--load $(DL_MOD_TD)@0x80400000 \
		--results 0x80010000 --nwords 3460 \
		--dump $(ROOT)/$(OBJ)/dl_mod_dump.txt \
		--max-cycles 20000000
	python3 $(ROOT)/tools/checks/check_dl_mod.py $(ROOT)/$(OBJ)/dl_mod_dump.txt $(DL_MOD_TD)

run-ldpc-enc: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(LDPC_ENC_TD))
	@set -e; for spec in "2 20" "2 64" "1 20" "1 64"; do \
		set -- $$spec; bg=$$1; zc=$$2; \
		echo "---- LDPC encode BG$$bg Zc=$$zc ----"; \
		python3 $(ROOT)/tools/models/nr_ldpc.py dump-enc --out $(LDPC_ENC_TD) --bg $$bg --zc $$zc; \
		env -u LD_LIBRARY_PATH $(BIN) \
			--load $(ROOT)/build/sw/ldpc_enc_bm.bin@0x80000000 \
			--load $(LDPC_ENC_TD)@0x80400000 \
			--results 0x80010000 --nwords 160 \
			--dump $(ROOT)/$(OBJ)/ldpc_enc_bg$${bg}_zc$${zc}.txt \
			--max-cycles 20000000; \
		python3 $(ROOT)/tools/checks/check_ldpc_enc.py \
			$(ROOT)/$(OBJ)/ldpc_enc_bg$${bg}_zc$${zc}.txt $(LDPC_ENC_TD); \
	done

# A 类下沉第 1 批：同一条编码在 CVA6 与 CGRA 上各跑一次，逐位对账（golden = ldpc_nr）
# TD 用独立文件名：verify 是并行跑门的，和 run-ldpc-enc 共用 build/ldpc/enc.td
# 会出现「模拟用 Zc=20 的 TD、检查器读到 Zc=64 的 TD」这种假失败。
LDPC_ENC_CGRA_TD = $(ROOT)/build/ldpc/enc_cgra.td
run-ldpc-enc-cgra: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@mkdir -p $(dir $(LDPC_ENC_CGRA_TD))
	@set -e; for spec in "2 20" "2 64" "1 20" "1 64"; do \
		set -- $$spec; bg=$$1; zc=$$2; \
		echo "---- CGRA LDPC encode BG$$bg Zc=$$zc ----"; \
		python3 $(ROOT)/tools/models/nr_ldpc.py dump-enc --out $(LDPC_ENC_CGRA_TD) --bg $$bg --zc $$zc; \
		env -u LD_LIBRARY_PATH $(BIN) \
			--load $(ROOT)/build/sw/ldpc_enc_cgra_bm.bin@0x80000000 \
			--load $(LDPC_ENC_CGRA_TD)@0x80400000 \
			--results 0x80010000 --nwords 160 \
			--dump $(ROOT)/$(OBJ)/ldpc_enc_cgra_bg$${bg}_zc$${zc}.txt \
			--max-cycles 20000000; \
		python3 $(ROOT)/tools/checks/check_ldpc_enc_cgra.py \
			$(ROOT)/$(OBJ)/ldpc_enc_cgra_bg$${bg}_zc$${zc}.txt $(LDPC_ENC_CGRA_TD); \
	done


# ---- WiFi LDPC CGRA 微码自检（wifi_vn / wifi_cn8_wb）----
.PHONY: run-wifi-kernels
run-wifi-kernels: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc wifi_kernels_bm
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/wifi_kernels_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 8 \
		--max-cycles 3000000 \
		--dump $(ROOT)/$(OBJ)/wifi_kernels_dump.txt
	python3 $(ROOT)/tools/checks/check_wifi_kernels.py \
		$(ROOT)/$(OBJ)/wifi_kernels_dump.txt

# ---- ISA v2（G1b）E0 定向向量：ABS / 变量移位 / CLZ / POPCNT / BSWAP ----
.PHONY: run-isa-v2
run-isa-v2:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	cd $(ROOT)/../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. CGRACC_EMIT_ASYNC=0 python3 -m cgracc compile-c \
	    --auto --arch gpcp_4x4_tiled --target-path $(abspath $(ROOT))/compiler/targets \
	    -I $(abspath $(ROOT))/../wlbench_cgra/include -I $(abspath $(ROOT))/../wlbench_cgra/core \
	    --src $(abspath $(ROOT))/../wlbench_cgra/heldout/wl_isa_v2_probe.c \
	    --spad-addressing replicate --route --max-prog-words 16384 \
	    --emit-host build/wb_isa_v2 --emit-build build/wb_isa_v2
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 wl_isa_v2
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_isa_v2.bin@0x80000000 \
	    --results 0x81E00000 --nwords 16 \
	    --max-cycles 3000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_isa_v2_dump.txt
	python3 $(ROOT)/tools/checks/check_isa_v2.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_isa_v2_dump.txt

# ---- G3 纯 CGRA BFP16（max + apply）----
.PHONY: run-bfp16-pure
run-bfp16-pure:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	cd $(ROOT)/../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. CGRACC_EMIT_ASYNC=0 python3 -m cgracc compile-c \
	    --auto --arch gpcp_4x4_tiled --target-path $(abspath $(ROOT))/compiler/targets \
	    -I $(abspath $(ROOT))/../wlbench_cgra/include -I $(abspath $(ROOT))/../wlbench_cgra/core \
	    --src $(abspath $(ROOT))/../wlbench_cgra/heldout/wl_tslice_bfp16_probe.c \
	    --outline-bound wl_tslice_bfp16_max:%0=-8192:8192 \
	    --outline-bound wl_tslice_bfp16_apply:%0=-8192:8192 \
	    --spad-addressing replicate --route --max-prog-words 16384 \
	    --emit-host build/wb_bfp16_pure --emit-build build/wb_bfp16_pure
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 wl_bfp16_pure
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_bfp16_pure.bin@0x80000000 \
	    --results 0x81E00000 --nwords 10 \
	    --max-cycles 3000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_bfp16_pure_dump.txt
	python3 $(ROOT)/tools/checks/check_bfp16_pure.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_bfp16_pure_dump.txt

# ---- G3 跨算子：FIR8 运行期增益（ISA v2 SHRV）----
.PHONY: run-fir8-var
run-fir8-var:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	cd $(ROOT)/../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. CGRACC_EMIT_ASYNC=0 python3 -m cgracc compile-c \
	    --auto --arch gpcp_4x4_tiled --target-path $(abspath $(ROOT))/compiler/targets \
	    -I $(abspath $(ROOT))/../wlbench_cgra/include -I $(abspath $(ROOT))/../wlbench_cgra/core \
	    --src $(abspath $(ROOT))/../wlbench_cgra/heldout/wl_fir8_var_probe.c \
	    --outline-bound wl_tslice_fir8_var:%0=-8192:8192 \
	    --spad-addressing replicate --route --max-prog-words 16384 \
	    --emit-host build/wb_fir8_var --emit-build build/wb_fir8_var
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 wl_fir8_var
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_fir8_var.bin@0x80000000 \
	    --results 0x81E00000 --nwords 10 \
	    --max-cycles 3000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_fir8_var_dump.txt
	python3 $(ROOT)/tools/checks/check_fir8_var.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_fir8_var_dump.txt

# ---- P3.1 demap64 原型（64QAM max-log，16 tile = 16 SC）----
.PHONY: run-demap64
run-demap64:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	cd $(ROOT)/../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. CGRACC_EMIT_ASYNC=0 python3 -m cgracc compile-c \
	    --auto --arch gpcp_4x4_tiled --target-path $(abspath $(ROOT))/compiler/targets \
	    -I $(abspath $(ROOT))/../wlbench_cgra/include -I $(abspath $(ROOT))/../wlbench_cgra/core \
	    --src $(abspath $(ROOT))/../wlbench_cgra/core/wl_tslice_demap.c \
	    --outline-bound wl_tslice_demap64_g0:%0=-16384:16384 \
	    --outline-bound wl_tslice_demap64_g1:%0=-16384:16384 \
	    --outline-bound wl_tslice_demap64_g2:%0=-16384:16384 \
	    --spad-addressing replicate --route --max-prog-words 16384 \
	    --emit-host build/wb_demap64 --emit-build build/wb_demap64
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 wl_demap64
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_demap64.bin@0x80000000 \
	    --results 0x81E00000 --nwords 10 \
	    --max-cycles 3000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_demap64_dump.txt
	python3 $(ROOT)/tools/checks/check_demap64.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_demap64_dump.txt

# ---- P3.1 接链微基准：_spad + AGU burst，核主序 A / 批主序 B 拍数对照 ----
.PHONY: run-demap64-spad
run-demap64-spad:
	env -u LD_LIBRARY_PATH $(MAKE) all CGRA_TILED=1 OBJ=$(WCC_TILED_OBJ)
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc \
	    BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 wl_demap64_spad
	env -u LD_LIBRARY_PATH $(WCC_TILED_BIN) \
	    --load $(WCC_TILED_BUILD)/wl_demap64_spad.bin@0x80000000 \
	    --results 0x81E00000 --nwords 18 \
	    --max-cycles 3000000 \
	    --dump $(ROOT)/$(WCC_TILED_OBJ)/wl_demap64_spad_dump.txt
	python3 $(ROOT)/tools/checks/check_demap64_spad.py \
	    $(ROOT)/$(WCC_TILED_OBJ)/wl_demap64_spad_dump.txt
