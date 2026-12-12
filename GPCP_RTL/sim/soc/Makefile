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
	rtl/cgra/cgra_array.sv \
	rtl/cgra/cgra_top.sv \
	rtl/soc/gpcp_soc.sv \
	sim/soc/tb_soc.cpp

VFLAGS := --cc --exe --build -O3 --build-jobs 4 --threads 1 \
	--CFLAGS "-O3 -march=native" \
	--top-module gpcp_soc \
	-Wno-fatal -Wno-BLKANDNBLK -Wno-UNOPTFLAT -Wno-WIDTH -Wno-WIDTHTRUNC \
	-Wno-WIDTHEXPAND -Wno-CASEINCOMPLETE -Wno-LATCH -Wno-UNUSEDSIGNAL \
	-Wno-UNUSEDPARAM -Wno-DECLFILENAME -Wno-INITIALDLY

.PHONY: all run run-dma run-irq run-ring run-rxchain run-fft run-sync run-sss run-polar run-ssb run-ssbfft run-fftprobe run-slot run-ssb-slot linux clean run-ssb-fid run-pdsch-full run-pdsch-harq run-pdsch-16qam run-pdsch-64qam run-pdcch run-link-e2e run-pusch run-pusch-tp run-sib1 run-pucch run-csi run-mimo-ce run-mimo run-prach run-prach-cgra run-rach run-ifft run-overhead run-ssb-tx run-ldpc-enc run-dl-mod run-pdcch-tx run-proto-nr_pdcch run-proto-nr_pdsch run-proto-nr_csi run-proto-nr_prach run-proto-nr_pucch run-proto-nr_mimo run-proto-nr_pusch run-proto-nr_ssb run-proto-lte_pdsch run-proto-nr_pdsch_16qam run-proto-nr_pdsch_64qam run-proto-nr_pdsch_harq run-proto-nr_pusch_tp run-proto-lte_pusch run-proto-lte_prach run-proto-lte_cell_search run-proto-wifi_11be run-cgracc-dot run-wlbench run-wlbench-perf

# The model is only rebuilt when one of its inputs changes; `make all` used to
# re-run Verilator every time (~35 s), which made the run-* targets painful to
# chain.  Header/f-list changes inside CVA6 are not tracked: `make clean` if you
# touch third_party/cva6.
# Prerequisites are written relative to the repo root (that is where the
# recipes cd into), so they must be prefixed for make, which runs in sim/soc.
PREREQ := $(addprefix $(ROOT)/,$(SRCS)) $(ROOT)/sim/soc/cva6.f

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

# DMA + double buffering: CVA6 streams three slots through the two scratchpad
# pages while the array computes on the other page
run-dma: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/dma_bm.bin@0x80000000 --results 0x80010000 --nwords 50 \
		--dump $(ROOT)/$(OBJ)/dma_dump.txt
	python3 $(ROOT)/tools/checks/check_dma.py $(ROOT)/$(OBJ)/dma_dump.txt

# Interrupt-driven variant: the CPU waits in wfi and the CGRA raises a level
# interrupt through the PLIC on every copy-engine / array completion
run-irq: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) --load $(ROOT)/build/sw/irq_bm.bin@0x80000000 --results 0x80010000 --nwords 35 \
		--dump $(ROOT)/$(OBJ)/irq_dump.txt
	python3 $(ROOT)/tools/checks/check_irq.py $(ROOT)/$(OBJ)/irq_dump.txt

# Descriptor ring + 64-bit burst copy: the engine reads descriptors out of RAM
run-ring: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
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
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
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

# Multi-stage FFT (256/1024/4096): tiled radix-4 stages over the ring plus the
# fused radix-16 tail; twiddles come from a Q15 ROM image generated by
# tools/fft_plan.py
run-fft: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	@test -f $(ROOT)/build/fft/twiddle.bin || python3 $(ROOT)/tools/fft_plan.py lut $(ROOT)/build/fft/twiddle.bin
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/fft_bm.bin@0x80000000 \
		--load $(ROOT)/build/fft/twiddle.bin@0x80100000 \
		--results 0x80010000 --nwords 10760 \
		--dump $(ROOT)/$(OBJ)/fft_dump.txt
	python3 $(ROOT)/tools/checks/check_fft.py $(ROOT)/$(OBJ)/fft_dump.txt

# Slot-synchronous scheduler skeleton: CLINT timer ticks define the slot
# cadence, the main loop sleeps in wfi and services one slot per tick
run-sync: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/sync_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 53 \
		--dump $(ROOT)/$(OBJ)/sync_dump.txt \
		--max-cycles 2000000
	python3 $(ROOT)/tools/checks/check_sync.py $(ROOT)/$(OBJ)/sync_dump.txt

run-sss: all
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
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
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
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
	env -u LD_LIBRARY_PATH $(MAKE) -C $(ROOT)/sw/soc
	env -u LD_LIBRARY_PATH $(BIN) \
		--load $(ROOT)/build/sw/cgracc_dot_bm.bin@0x80000000 \
		--results 0x80010000 --nwords 8 \
		--dump $(ROOT)/$(OBJ)/cgracc_dot_dump.txt \
		--max-cycles 2000000
	python3 $(ROOT)/tools/checks/check_cgracc_dot.py $(ROOT)/$(OBJ)/cgracc_dot_dump.txt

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
#   [313..377)  64 个 CGRA 性能计数器
#   [377/378]   minstret 低/高
#   [379/380]   cgracc_stub_err / cgracc_stub_sat
# 共 381 字 → tb `--nwords 191`（64-bit word，覆盖 382 个 32-bit 字）。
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
	    --results 0x81E00000 --nwords 191 \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES) \
	    --dump $(ROOT)/$(OBJ)/wlbench_cgra_chain_dump.txt
	python3 $(ROOT)/tools/checks/check_wlbench_cgra_chain.py \
	    $(ROOT)/$(OBJ)/wlbench_cgra_chain_dump.txt \
	    --golden $(WCC_CHAIN_GOLDEN) \
	    --max-cycles $(WCC_CHAIN_MAX_CYCLES) \
	    --json $(ROOT)/$(OBJ)/wlbench_cgra_chain_check.json
