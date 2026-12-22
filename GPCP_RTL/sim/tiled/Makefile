# Functional smoke test for the tiled CGRA (cgra_top_tiled), Verilator build.
#
# iverilog 12 cannot elaborate the PE's always_comb array indexing, so the
# harness is C++ on Verilator (the same simulator the SoC suite uses).
#
#   make          build and run
#   make clean
SHELL := /bin/bash
ROOT  := ../..
RTL   := $(ROOT)/rtl/cgra
OBJ   := sim/tiled/obj_dir

LOCAL_VERILATOR := $(wildcard $(CURDIR)/../../third_party/eda/oss-cad-suite/bin/verilator)
VERILATOR ?= $(if $(LOCAL_VERILATOR),$(LOCAL_VERILATOR),verilator)

SRCS := \
	$(RTL)/cgra_pkg.sv \
	$(RTL)/cgra_pe.sv \
	$(RTL)/cgra_pe_p3.sv \
	$(RTL)/cgra_buf.sv \
	$(RTL)/cgra_dff.sv \
	$(RTL)/spad_bank_bb64.sv \
	$(RTL)/cgra_top_tiled.sv \
	tb_tiled.sv \
	tb_tiled.cpp

VFLAGS := --cc --exe --build -O2 --build-jobs 4 --threads 1 \
	--top-module tb_tiled \
	-Wno-fatal -Wno-WIDTH -Wno-WIDTHEXPAND -Wno-WIDTHTRUNC \
	-Wno-UNUSEDSIGNAL -Wno-CASEINCOMPLETE -Wno-LATCH -Wno-UNOPTFLAT \
	-Wno-USEBEFOREDECL \
	-CFLAGS "-O2"

.PHONY: all run clean
all: run

run:
	env -u LD_LIBRARY_PATH $(VERILATOR) $(VFLAGS) --Mdir $(OBJ) $(SRCS)
	./$(OBJ)/Vtb_tiled

clean:
	rm -rf $(OBJ)
