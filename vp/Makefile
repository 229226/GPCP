# GPCP 架构级虚拟原型（VP）—— wlbench 的一个 am 平台实现
#
# 单一所有者原则：wlbench 不再在这里重复编译核心源码，也不做任何符号改写。
# 本 Makefile 只做三件事：
#   1. 编译模型（C++）            src/gpcp_vp.cpp -> build/gpcp_vp.o
#   2. 编译平台层（纯 C）          wlbench/am/vp/am_vp.c + am/common/am_sink.c
#   3. 链接 wlbench 的程序层与核心  wlbench/build/libwlbench.a
#
# 已彻底删除（旧方案的断点，见 wlbench/docs/architecture-am.md §6.1）：
#   - 编译 $(WB)/src/wlbench.c、$(WB)/src/wl_fft_cgra.c（文件早已不存在）
#   - host_stubs.c / partition.mk 的 CGRACC_WEAK
#   - objcopy --globalize-symbol / --weaken-symbol（弱符号接管已无必要）
#   - -fno-inline（它原本只为让弱符号可见而存在）
#
# 于是 VP 跑的是**纯 C 参考核**，与 host 编译同一份源码、同一套优化选项
# （-O2 -std=c11 -ffp-contract=off），因此"换 am 即换平台"是可验证的：
# 同一份程序 + 不同 am ⇒ 同一份 244 字。
ROOT ?= /mnt/d/Data/GPCP
WB   ?= $(ROOT)/wlbench
BUILD ?= build

CXX ?= g++
CC  ?= cc

# wlbench 侧的产物目录：必须显式传给子 make。原因：`make -C wlbench vp` 会把
# VP 自己的 BUILD（如 build/vp）作为命令行变量传给本 Makefile，而命令行变量会
# 覆盖子 makefile 里的 `BUILD := build` —— 不显式重置就会把核心库编到 build/vp/
# 下，链接时又去找 build/libwlbench*.a 而失败。
# Q16 变体：make WBBUILD=build/q16
WBBUILD ?= build
WBLIB   := $(WB)/$(WBBUILD)/libwlbench.a
WBPROG  := $(WB)/$(WBBUILD)/libwlbench_prog.a
AMINC   := -I$(WB)/include -I$(WB)/am/common

# ---- CPU 指令周期标定（编译期指纹注入 + 查表折算，见 docs/cpu-cycle.md） ----
# 指纹与标定走同一实现（tools/gcda2insn.py --fingerprint），避免双实现漂移。
# 指纹必须进依赖图（QA P2）：digest 写入 build/wb_calib_digest.h，am_vp_cpu.o
# 依赖该头文件 —— digest 变化 → 头文件重写（内容比对，避免无谓重编）→ 真重编。
# 否则 wlbench 变更后 make 输出 "Nothing to be done"，陈旧二进制沿用旧指纹漏报表过期。
CALIB_TABLE ?= calib/cpu_insn_table.json
DIGEST_FILE := $(BUILD)/wb_calib_digest.h
WB_DIGEST := $(shell python3 tools/gcda2insn.py --fingerprint --wb $(WB) --digest-only 2>/dev/null || echo unversioned)
CALIB_FLAGS := -DWB_CALIB_TABLE="\"$(CALIB_TABLE)\""

CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
CFLAGS   ?= -O2 -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off

# 架构配置注入（C-CFG@1）：如 `EXTRA_DEFS="-DVP_NPES=64 -DVP_NCOLS=8"`。
# 由 cgra 目标 / 扫描工具透传，只影响本次编译的模型与平台层；默认空 = 4x4。
EXTRA_DEFS ?=
CXXFLAGS += $(EXTRA_DEFS)
CFLAGS   += $(EXTRA_DEFS)

.PHONY: all lib probe check clean help cgra rv rv-run rv-check rv-novit rv-vit-ab \
        calibrate FORCE

all: $(BUILD)/gpcp-vp

# digest 头文件：FORCE 强制每次执行 recipe，但内容未变时不改写（cmp 保护），
# 因此 mtime 不变 → 不触发 am_vp_cpu.o 重编；digest 变化 → 重写 → 真重编。
# 注意必须定义在 all: 之后（make 默认目标 = 首个规则目标）。
$(DIGEST_FILE): FORCE | $(BUILD)
	@printf '#define WB_CALIB_DIGEST "%s"\n' '$(WB_DIGEST)' > $@.tmp; \
	  cmp -s $@.tmp $@ || mv $@.tmp $@; \
	  rm -f $@.tmp
FORCE:

help:
	@echo "make           构建 $(BUILD)/gpcp-vp（默认）"
	@echo "make lib       只构建模型静态库（供外部 testbench 链接）"
	@echo "make probe     构建 ctypes 探针 .so（tests/test_vp.py 用）"
	@echo "make cgra      构建 CGRA 混合可执行 $(BUILD)/gpcp-vp-cgra（ARCH=$(ARCH)）"
	@echo "make check     跑 tests/test_vp.py（ISA / 计数器 / wlbench 对账）"
	@echo "make calibrate PRESET=default SEED=1   标定 CPU 指令数表（qemu+gcov，分钟级）"
	@echo "make clean     清理 $(BUILD)"
	@echo "make rv-*      RISC-V/QEMU 路径：本次重构后未接线，见 README"

$(BUILD):
	mkdir -p $(BUILD)

# ---- 核心库与程序库由 wlbench 侧构建（单一所有者，避免两处编译规则漂移） ----
$(WBLIB) $(WBPROG):
	$(MAKE) -C $(WB) BUILD=$(WBBUILD) lib prog-lib

$(BUILD)/gpcp_vp.o: src/gpcp_vp.cpp include/gpcp_vp.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -Iinclude -c $< -o $@

$(BUILD)/am_vp_cpu.o: src/am_vp_cpu.c src/calib_table.h $(DIGEST_FILE) \
                  $(WB)/include/wl_am.h $(WB)/include/wl_program.h \
                  $(WB)/am/common/am_sink.h | $(BUILD)
	$(CC) $(CFLAGS) $(AMINC) $(CALIB_FLAGS) -include $(DIGEST_FILE) -c $< -o $@

$(BUILD)/calib_table.o: src/calib_table.c src/calib_table.h | $(BUILD)
	$(CC) $(CFLAGS) $(CALIB_FLAGS) -c $< -o $@

# offload 记账（CGRA 混合构建专用）：被 host_stubs 接管的内核名，由 gen_mixed.sh
# 按本次生成的 CGRACC_WEAK 传入。纯 C baseline 用 am_vp_cpu.o（不带该宏）⇒
# 不扣减 CPU 指令；两种口径分对象，互不污染。
CGRA_WEAK_KERNELS ?=
CGRA_OFFLOAD_DEFS := $(if $(strip $(CGRA_WEAK_KERNELS)),-DWB_CGRA_WEAK_KERNELS='"$(strip $(CGRA_WEAK_KERNELS))"')

$(BUILD)/am_vp_cpu_cgra.o: src/am_vp_cpu.c src/calib_table.h $(DIGEST_FILE) \
                  $(WB)/include/wl_am.h $(WB)/include/wl_program.h \
                  $(WB)/am/common/am_sink.h | $(BUILD)
	$(CC) $(CFLAGS) $(AMINC) $(CALIB_FLAGS) $(CGRA_OFFLOAD_DEFS) \
	      -include $(DIGEST_FILE) -c $< -o $@

# am_sink 原语（wlbench/am/common，零改动直接编译；显式规则便于 cgra 目标复用）。
$(BUILD)/am_sink.o: $(WB)/am/common/am_sink.c $(WB)/am/common/am_sink.h | $(BUILD)
	$(CC) $(CFLAGS) $(AMINC) -c $< -o $@

$(BUILD)/gpcp-vp: $(BUILD)/gpcp_vp.o $(BUILD)/am_vp_cpu.o $(BUILD)/calib_table.o \
                  $(BUILD)/am_sink.o $(WBPROG) $(WBLIB)
	$(CXX) $(CXXFLAGS) $^ -o $@

# 只构建模型静态库，便于外部 testbench 直接链接
$(BUILD)/libgpcp_vp.a: $(BUILD)/gpcp_vp.o
	ar rcs $@ $<

lib: $(BUILD)/libgpcp_vp.a

$(BUILD)/libgpcp_vp.so: src/vp_probe.cpp src/gpcp_vp.cpp include/gpcp_vp.h | $(BUILD)
	$(CXX) $(CXXFLAGS) -fPIC -shared -Iinclude src/vp_probe.cpp src/gpcp_vp.cpp -o $@

probe: $(BUILD)/libgpcp_vp.so

check: $(BUILD)/gpcp-vp $(BUILD)/libgpcp_vp.so
	python3 tests/test_vp.py --runner $(BUILD)/gpcp-vp --probe $(BUILD)/libgpcp_vp.so

# CPU 指令数标定（分钟级一次性成本，绝不进日常运行路径）
# 用法：make calibrate                     # default preset，seed 1
#       make calibrate PRESET=nr-full      # nr-full
#       make calibrate SEED=42 UES=8       # 显式 seed / ues
PRESET ?= default
SEED   ?= 1
UES    ?=
calibrate:
	bash tools/calibrate_cpu.sh --preset $(PRESET) --seed $(SEED) \
		--wb $(WB) $(if $(UES),--ues $(UES),) --out $(CALIB_TABLE)

# ---------------- RISC-V / QEMU 路径（本次重构后未接线） ----------------
# 旧 RV 路径依赖三样这次被删掉的东西：src/vp_main.cpp（已删）、
# $(WB)/src/wlbench.c（早已不存在）、objcopy 弱符号接管（已删）。
# 它原本要证明的性质是"同一份程序换个平台仍产出同样的 244 字"，该性质现在由
# `wlbench: make am-cross`（host vs VP，逐字对账）覆盖，且不依赖 QEMU。
# 需要恢复时：用 riscv64-linux-gnu-gcc 交叉编译 am/vp/am_vp.c，与 gpcp_vp.o 一起
# -static 链接即可，程序层与核心库一行不改。
rv rv-run rv-check rv-novit rv-vit-ab:
	@echo "rv-* 目标已废弃：本次重构删除了 vp_main.cpp 与弱符号/stub 机制。"
	@echo "跨平台对账请用： cd ../wlbench && make vp && make am-cross"
	@exit 2

# ---------------- CGRA 混合构建（C-HAL@1） ----------------
# 把 wlbench 选定 kernel 经 cgracc 下沉为微码、用 host_stubs.c 强符号接管，
# 链接 VP 自身的 cgracc_target_* HAL，产出 $(BUILD)/gpcp-vp-cgra（命令行与
# gpcp-vp 一致）。wlbench 源树零改动，接管只作用在 build/ 下的对象副本。
ARCH        ?= gpcp_4x4
CONFIG_MK   ?=
KERNEL_JSON ?=
cgra:
	ROOT="$(ROOT)" WB="$(WB)" VP="$(CURDIR)" BUILD="$(BUILD)" \
	ARCH="$(ARCH)" CONFIG_MK="$(CONFIG_MK)" KERNEL_JSON="$(KERNEL_JSON)" \
	bash tools/gen_mixed.sh

clean:
	rm -rf $(BUILD)
