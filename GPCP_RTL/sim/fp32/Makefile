# Verilator build of the chip-B float32 PE unit test
#
#   make            build ./build/Vcgra_pe
#   make run        build and run the unit test
#   make clean      remove build products

# Prefer the Verilator that ships with this project; fall back to PATH.
LOCAL_VERILATOR := $(wildcard $(CURDIR)/../../third_party/eda/oss-cad-suite/bin/verilator)
VERILATOR ?= $(if $(LOCAL_VERILATOR),$(LOCAL_VERILATOR),verilator)
TOP       := cgra_pe

RTL_DIR := ../../rtl/cgra_f32
OBJ_DIR := build
BIN     := $(OBJ_DIR)/V$(TOP)

RTL_SRCS := \
	$(RTL_DIR)/cgra_pkg.sv \
	$(RTL_DIR)/fp32_add.sv \
	$(RTL_DIR)/fp32_mul.sv \
	$(RTL_DIR)/fp32_div.sv \
	$(RTL_DIR)/cgra_pe.sv

VFLAGS := \
	--cc --exe --build -O3 -j 8 \
	--top-module $(TOP) \
	-I$(RTL_DIR) \
	-Wno-fatal -Wno-WIDTH -Wno-WIDTHTRUNC -Wno-WIDTHEXPAND \
	-Wno-UNOPTFLAT -Wno-DECLFILENAME -Wno-UNUSEDSIGNAL -Wno-UNUSEDPARAM \
	-Wno-USEBEFOREDECL

.PHONY: all run clean

all: $(BIN)

run: $(BIN)
	./$(BIN)

$(BIN): tb_pe.cpp $(RTL_SRCS)
	@mkdir -p $(OBJ_DIR)
	+env -u LD_LIBRARY_PATH $(VERILATOR) $(VFLAGS) --Mdir $(OBJ_DIR) -o V$(TOP) $(RTL_SRCS) tb_pe.cpp

clean:
	rm -rf $(OBJ_DIR)