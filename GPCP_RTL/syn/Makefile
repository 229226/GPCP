# PPA flow for GPCP: Yosys (+slang) tech-maps the RTL onto an open standard-cell
# library; OpenSTA 3.2.0 reports the main-metric fmax (syn/ppa/run_dp_ppa.sh),
# while iEDA's iSTA is kept as the secondary timing/power check.
#
# Two PDKs are wired in, selected with PDK_NAME:
#   nangate45 (default)  45 nm, NangateOpenCellLibrary      -> build/syn/<design>-<freq>MHz
#   sky130hd            130 nm, sky130_fd_sc_hd (SkyWater)  -> build/syn/<design>-sky130-<freq>MHz
#
# The toolchain and the PDKs belong to this project (third_party/, gitignored
# and fetched by `make tools`); nothing here reads any other checkout on the
# machine.  iEDA is the open-source OSCC-Project/iEDA binary, the PDKs are
# OpenROAD-flow-scripts' flow/platforms/{nangate45,sky130hd} (Apache-2.0).
#
#   make tools                     # one-off: fetch yosys + iEDA + nangate45 + build OpenSTA
#   make tools-sky130              # one-off: fetch the sky130 HD liberty
#   make -C syn sta CLK_FREQ_MHZ=500                    # CGRA on nangate45
#   make -C syn sta CLK_FREQ_MHZ=500 DESIGN=cpu_top      # CPU  on nangate45
#   make -C syn sta PDK_NAME=sky130hd CLK_FREQ_MHZ=50   # CGRA on sky130
#
# Only the liberty is needed: the flow is pre-layout (no LEF/SPEF), so area,
# timing and power all come from the library alone.

ROOT      := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
# iEDA 的 STA/功耗支持多线程；Yosys/ABC 本身是单线程，JOBS 只影响 iEDA。
JOBS      ?= $(shell nproc)
EDA_HOME  ?= $(ROOT)/third_party/eda
IEDA      ?= $(EDA_HOME)/bin/iEDA
# Yosys + the slang frontend plugin ship in the project's own oss-cad-suite;
# fall back to PATH only if that has not been fetched yet.
LOCAL_YOSYS := $(wildcard $(EDA_HOME)/oss-cad-suite/bin/yosys)
YOSYS     ?= $(if $(LOCAL_YOSYS),$(LOCAL_YOSYS),yosys)
DESIGN    ?= cgra_top

PDK_NAME  ?= nangate45
ifeq ($(PDK_NAME),sky130hd)
PDK          ?= $(ROOT)/third_party/pdk/sky130hd
LIB          ?= $(PDK)/lib/sky130_fd_sc_hd__tt_025C_1v80.lib
MACRO_LIB    ?=
HI_CELL      ?= sky130_fd_sc_hd__conb_1
LO_CELL      ?= sky130_fd_sc_hd__conb_1
HI_PIN       ?= HI
LO_PIN       ?= LO
CLK_FREQ_MHZ ?= 50
OUT          := $(ROOT)/build/syn/$(DESIGN)-sky130-$(CLK_FREQ_MHZ)MHz
BUF_LEAF     ?= sky130_fd_sc_hd__buf_16
BUF_MID      ?= sky130_fd_sc_hd__buf_4
BUF_TOP      ?= sky130_fd_sc_hd__buf_2
else ifeq ($(PDK_NAME),nangate45)
PDK          ?= $(ROOT)/third_party/pdk/nangate45
LIB          ?= $(PDK)/lib/NangateOpenCellLibrary_typical.lib
# 512x64 fakeRAM45: 每 bank 2048 行由 4x512 深拼接，故 16 lane x 4 block x 2 bank = 128 macros.
MACRO_LIB    ?= $(PDK)/lib/fakeram45_512x64.lib
HI_CELL      ?= LOGIC1_X1
LO_CELL      ?= LOGIC0_X1
HI_PIN       ?= Z
LO_PIN       ?= Z
CLK_FREQ_MHZ ?= 500
OUT          := $(ROOT)/build/syn/$(DESIGN)-$(CLK_FREQ_MHZ)MHz
BUF_LEAF     ?= BUF_X16
BUF_MID      ?= BUF_X4
BUF_TOP      ?= BUF_X2
else
$(error PDK_NAME must be nangate45 or sky130hd, got '$(PDK_NAME)')
endif
NETLIST   := $(OUT)/$(DESIGN).netlist.syn.v
# 扇出修复（pre-layout）：abc 的 buffer 只处理组合网络内部节点，FF 输出/模块输入
# 直接挂 600+ 负载时不会被缓冲，STA 的 clk-to-Q 会被这些网支配（3 ns 里 2.6 ns）。
# 综合后用 syn/insert_buffers.py 给超扇出网插显式 BUF 树；STA/面积默认读修复后的网表。
NETLIST_BUF := $(OUT)/$(DESIGN).netlist.buf.v
FANOUT_FIX  ?= 1
PPA_NETLIST := $(if $(filter 1,$(FANOUT_FIX)),$(NETLIST_BUF),$(NETLIST))
PPA_DEP     := $(if $(filter 1,$(FANOUT_FIX)),$(NETLIST_BUF),)
# IMEM 宏化是 opt-in：默认仍按“逻辑-only”跑（存储单列），
# `make -C syn syn IMEM_MACRO=1` 才把 IMEM 换成 fakeram45_512x64 宏。
IMEM_MACRO ?= 0
MACRO_SEL  := $(if $(filter 1,$(IMEM_MACRO)),$(if $(wildcard $(MACRO_LIB)),$(MACRO_LIB),),)
MACRO_ARG  := $(MACRO_SEL)
# ABC -D 的单位是皮秒。注意：把 500MHz 折算成 2000ps 会让 CPU 网的
# `retime -D 2000` 真正启动并吃爆内存（实测 390k gate 映射 20 分钟/OOM），
# 因此这里保留 2（2ps 极限目标 → ABC 的“最小延迟”模式）。CPU 全量 ABC
# 实测约 29 分钟；这是刻意的延迟优先设置，不是 bug 规避，面积优先时可调大。
ABC_D     := 2
# PERF_EN=0（默认）：PPA 综合不含 perf_* 调试计数器；仿真/bench 的 RTL 默认仍是 1。
PERF_EN   ?= 0
export LIB OUT CLK_FREQ_MHZ ABC_D HI_CELL LO_CELL HI_PIN LO_PIN PDK_NAME PERF_EN
export BUF_LEAF BUF_MID BUF_TOP
# 脚本只看 MACRO_LIB；未开启宏化时为空 -> 走原行为路径。
export MACRO_LIB := $(MACRO_SEL)

.PHONY: all tools tools-sky130 syn sta area clean show cpu buf prune-old prune-cache
all: sta

# CPU (CVA6/ariane) PPA: synthesize the core logic fabric.  OUT, NETLIST, the
# synthesis script and the sdc are all derived from DESIGN at parse time, so
# DESIGN must be set on the command line: re-invoke make instead of using a
# target-specific variable.  NOTE: synthesis (area) completes, but the bundled
# iEDA cannot link this 321k-cell netlist for STA - see docs/performance/README.md section 9.4.
cpu:
	$(MAKE) sta DESIGN=cpu_top PDK_NAME=$(PDK_NAME) CLK_FREQ_MHZ=$(CLK_FREQ_MHZ)

tools:
	bash $(ROOT)/tools/fetch_eda.sh

# sky130 HD liberty (13 MB) from OpenROAD-flow-scripts, same project-local rule
tools-sky130:
	PDK_NAME=sky130hd bash $(ROOT)/tools/fetch_eda.sh

syn: $(LIB) $(MACRO_ARG)
	mkdir -p $(OUT)
	env -u LD_LIBRARY_PATH $(YOSYS) -m slang -c $(ROOT)/syn/$(DESIGN)_syn.tcl -l $(OUT)/yosys.log

sta: syn $(PPA_DEP)
	env -u LD_LIBRARY_PATH CLK_FREQ_MHZ=$(CLK_FREQ_MHZ) OMP_NUM_THREADS=$(JOBS) \
	  $(IEDA) -thread_number $(JOBS) -script $(ROOT)/syn/sta.tcl \
	  $(ROOT)/syn/$(DESIGN).sdc $(PPA_NETLIST) $(DESIGN) $(LIB) $(MACRO_ARG) 2>&1 | tee $(OUT)/sta.log

# 超扇出网插 BUF 树：不改逻辑功能，只让 pre-layout STA 不再被“一个 FF 驱动 600 个
# 负载”的假延迟支配（真 P&R 由 CTS/布线阶段的 buffer 树做同一件事）。
buf: $(NETLIST_BUF)
$(NETLIST_BUF): $(NETLIST)
	python3 $(ROOT)/syn/insert_buffers.py $(NETLIST) $(NETLIST_BUF) 24 \
	  $(BUF_TOP) $(BUF_MID) $(BUF_LEAF)

# fail loudly instead of producing numbers from a different library
$(LIB):
	@echo "missing $(LIB)" >&2
	@echo "run 'make -C syn tools' (nangate45) or 'make -C syn tools-sky130' (sky130hd)" >&2
	@exit 1

# Area distribution of the PPA netlist: registers keep their RTL names, so they
# can be attributed to a functional block; ABC-named combinational cells cannot
# (the slang frontend flattens at read time, see syn/area_report.py).
area: $(PPA_NETLIST) $(LIB)
	python3 $(ROOT)/syn/area_report.py $(PPA_NETLIST) $(LIB) | tee $(OUT)/area_groups.txt

$(NETLIST):
	$(MAKE) syn DESIGN=$(DESIGN) PDK_NAME=$(PDK_NAME) CLK_FREQ_MHZ=$(CLK_FREQ_MHZ)

show:
	@echo "area:  $(OUT)/synth_stat.txt"
	@echo "timing: $(OUT)/$(DESIGN).rpt"
	@echo "breakdown: $(OUT)/area_groups.txt（make area 生成）"

# D3 留存上限：带时间戳的 PPA 运行目录最多保留最近 2 次（docs/contracts/WORKFLOW-RULES.md）
prune-old:
	@for pat in '*_pwr_*' '*_sta_*'; do \
	  ls -1dt $(ROOT)/build/syn/$$pat 2>/dev/null | tail -n +3 | \
	  while read -r d; do echo "prune: $$d"; rm -rf "$$d"; done; \
	done

# D6 调试缓存：Verilator 预编译头与 GB 级 trace 不视为证据，可随时重建
prune-cache:
	find $(ROOT)/sim -name '*.gch' -type f -delete 2>/dev/null || true
	rm -f $(ROOT)/trace_hart_0.dasm $(ROOT)/sim/soc/trace_hart_0.dasm $(ROOT)/rf_trace.txt

# D1 产物分区：clean 覆盖本流程的全部输出目录（不止 $(ROOT)/build/syn）
clean:
	rm -rf $(ROOT)/build/syn $(ROOT)/../build/syn $(ROOT)/syn/build $(ROOT)/build/ppa
