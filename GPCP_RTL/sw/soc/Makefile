# Bare-metal programs for the GPCP SoC (CVA6, RV64GC)

# 交叉工具链：用 linux-gnu 版（10.5.0）而非 unknown-elf 版（10.2.0）。
# 2026-11-25：unknown-elf gcc 10.2.0 的 RISC-V 后端在 -O2 下会错译 wlbench
# （-O0 正常、10.5.0 正常，见 wlbench/build/cmp_freestanding.sh 的对拍脚本），
# 症状是 SoC 与宿主参考差 1 个 ACK 翻转级联的几十个结果字。freestanding
# 裸机构建对两边工具链完全兼容（-nostdlib，无 newlib/glibc 依赖）。
CROSS   := riscv64-linux-gnu-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
# WLKB 通道的产物断言要用（nm 看符号弱/强、size 看 .bss/.rodata 体积）。
# make 内建的 NM 是宿主的 `nm`，看不了 riscv ELF，所以这里必须显式指定。
NM      := $(CROSS)nm
SIZE    := $(CROSS)size

ARCH    := -march=rv64gc -mabi=lp64d -mcmodel=medany
CFLAGS  := $(ARCH) -O2 -ffreestanding -fno-builtin -fno-pie -nostdlib -nostartfiles -Wall -Wextra \
           -ffp-contract=off \
           -I. -I../include -Igen -Istages -Iops -Ilib \
           -I../../../wlbench/include -I../../../wlbench/core
# -no-pie：Ubuntu 的 riscv64-linux-gnu-gcc 默认 PIE，静态指针表（proto_ops /
# proto_stages 等）会留成 .rela.dyn 运行时重定位；裸机没有动态加载器，指针读
# 出来全是 0（症状：proto_runner 每个阶段都查不到实现，errors == 阶段数）。
LDFLAGS := $(ARCH) -no-pie -nostdlib -nostartfiles -Wl,-T,link.ld -Wl,--build-id=none

BUILD ?= ../../build/sw
BENCH := bench
VPATH := bench:gen:stages:ops:lib

PROGS := cgra_bm dma_bm irq_bm ring_bm parallel_bm rxchain_bm fft_bm slot_rtos sync_bm sss_bm polar_sc_bm ssb_bm ssb_fft_bm ssb_slot_bm fftprobe_bm ssb_fid_bm pdsch_bm pdsch_bg2_bm pdsch_bn1_bm pdsch_gather_bm pdsch_iter_bm pdsch_full_bm pdsch_harq_bm pdcch_bm pdcch_loop_bm link_e2e_bm pusch_bm sib1_bm pucch_bm prach_bm pdsch_16qam_bm pdsch_64qam_bm pusch_tp_bm csi_bm mimo_ce_bm mimo_bm prach_cgra_bm pdsch_zc64_bm pdsch_bg1_bm pbch_tx_bm pbch_pack_bm ifft_bm overhead_bm ssb_tx_bm ldpc_enc_bm ldpc_enc_cgra_bm dl_mod_bm pdcch_tx_bm pdsch_loop_bm new_kernels_bm cgracc_dot_bm wl_blkops_bm wl_vitovl_bm wifi_kernels_bm
# 注：phy_fixed_bm 已移出 —— 它调用的 wl_phy_link_fx 已从 wl_phy_fixed.c 移除（见该文件头）。

# ---- wlbench 混合构建：cgracc 产物 + 弱符号替换 ----
# 编译器（cgracc）先跑：
#   python -m cgracc compile-c --auto --src ../wlbench/core \
#     -I ../wlbench/include --arch gpcp_4x4 \
#     --target-path ../compiler/targets --max-prog-words 16384 \
#     --emit-host ../../cgracc/build/wb_mixed --emit-build ../../cgracc/build/wb_mixed
WLBENCH     ?= ../../../wlbench
# wlbench 已重构为 core/ + programs/ + am/；旧的聚合源 src/wlbench.c 现由
# core/ 下 8 个 .c 组成，编译后 ld -r 合并成单个 wlbench.o（弱符号替换依赖单目标文件）。
WB_CORE_DIR  := $(WLBENCH)/core
WB_CORE_SRCS := $(WB_CORE_DIR)/wl_config.c $(WB_CORE_DIR)/wl_rng.c \
                $(WB_CORE_DIR)/wl_channel.c $(WB_CORE_DIR)/wl_mac.c \
                $(WB_CORE_DIR)/wl_result.c $(WB_CORE_DIR)/wl_bench.c \
                $(WB_CORE_DIR)/wl_crc.c $(WB_CORE_DIR)/wl_ldpc.c
WB_CORE_OBJS := $(WB_CORE_SRCS:$(WB_CORE_DIR)/%.c=$(BUILD)/wlcore/%.o)
WB_CORE_HDRS := $(WB_CORE_DIR)/wl_internal.h $(WB_CORE_DIR)/wl_math.h \
                $(WLBENCH)/include/wlbench.h \
                $(WLBENCH)/include/wl_ldpc.h $(WLBENCH)/include/wl_ldpc_bg2.h \
                $(WLBENCH)/include/wl_phy.h
CGRACC_WB   ?= ../../../cgracc/build/wb_mixed
WL_BM_SLOTS ?= 1
# smoke/整链 bench 的 seed（`wlbench_bm` / `wlbench_cgra_bm` 共用 -DWL_BM_SEED）。
# 显式给默认值：此前只有 sim 目标传，单独 `make wlbench_cgra_bm` 时宏为空，
# WCC_FLAGS_SIG 里也看不到它（同 BUILD 目录改 seed 不重建）。
WL_BM_SEED  ?= 1
# 1 = lite 口径（wlbench_bm.c 的 #ifdef WL_BM_LITE）：6 PRB / 1 UE / 2 slot /
# 1 cell / 简化信道，与 wlbench_host --lite 同参（run-wlbench-lite 传 1）。
WL_BM_LITE  ?= 0
# 1 = smoke 口径（wlbench_bm.c 的 #ifdef WL_BM_SMOKE）：1 PRB / 1 UE / 1 slot /
# 1 cell / 简化信道 / LDPC 1 迭代，与 wlbench_host --smoke 同参。
WL_BM_SMOKE ?= 0
# 1 = 主链切定点 PHY（wl_phy_fixed.c）。host 必须同开（wlbench/Makefile 同名开关），
# v5 结果字（309 字）与 golden 才逐字一致；定点路径的 CRC24 仍走 CGRA 桩。
WL_PHY_FIXED ?= 0
CFLAGS += -DWL_PHY_FIXED=$(WL_PHY_FIXED)
# 1 = start.S 清零 .bss（真机/上板必须为 1）；0 = 跳过（**只给仿真模型用**：
# Verilator 的 RAM 初值就是 0，而 .bss 有 12.5MB，WT D-cache 下逐个 sd 写 AXI
# 约 11M 拍，占 wlbench smoke 的 ~20%）。sim/soc 的 run-wlbench-smoke 显式传 0。
WL_BSS_CLEAR ?= 1
ifeq ($(WL_BSS_CLEAR),0)
CFLAGS += -DWL_NO_BSS_CLEAR
endif
# 0 = 纯 cgracc 混合构建；1 = 再把 wlbench 的 ph_viterbi 换成 CGRA 常驻内核
# 默认 0：新核已无 ph_viterbi（主链走 wl_phy_fixed 的 fx_viterbi），旧 viterbi
# offload 路径已失效，置 1 只会链接不到符号。
WL_VIT_CGRA ?= 0
# 1 = 打开 wl_phy.c 的 rdcycle 分段计时，profile 写到 0x81E80000
WL_PROFILE  ?= 0
# 1 = 跑 slot 级分项：record / MAC oracle / RX replay
WL_BENCH_SPLIT ?= 0
# 1 = 在计时区里追加 wl_heavy 重负载算子（宽 FFT / LDPC / MIMO）
WL_HEAVY    ?= 0
ifeq ($(WL_HEAVY),1)
WL_HEAVY_OBJ := $(BUILD)/wl_heavy.o
WL_HEAVY_DEF := -DWL_HEAVY=1
else
WL_HEAVY_OBJ :=
WL_HEAVY_DEF := -DWL_HEAVY=0
endif
ifeq ($(WL_BM_LITE),1)
WL_BM_LITE_DEF := -DWL_BM_LITE=1
else
WL_BM_LITE_DEF :=
endif
ifeq ($(WL_BM_SMOKE),1)
WL_BM_SMOKE_DEF := -DWL_BM_SMOKE=1
else
WL_BM_SMOKE_DEF :=
endif
VIT_DIR     := ../../build/op_bm
CGRACC_WEAK ?= $(shell sed -n 's/^CGRACC_WEAK := //p' $(CGRACC_WB)/partition.mk 2>/dev/null)
LDFLAGS_WB  := $(ARCH) -no-pie -nostdlib -nostartfiles -Wl,-T,link_wlbench.ld -Wl,--build-id=none

# 1 = wl_fast_zero.o 走 8 字节批量（默认，SoC 提速的关键）；
# 0 = 退回逐字节实现（与 core 完全一致的参考版）。
# 只用于 A/B 归因：当 SoC 结果与 host 参考出现极小数值差时，用它把"清零实现"
# 这个变量单独切掉重跑一次，用结果是否变化来判定差异归因，而不是靠推理。
# 进 WL_FLAGS_SIG，保证切换开关一定重建 wl_fast_zero.o（不靠 mtime 猜）。
WL_ZERO_FAST ?= 1
ifeq ($(WL_ZERO_FAST),0)
WL_ZERO_BW_DEF := -DWL_FZ_BYTEWISE=1
else
WL_ZERO_BW_DEF :=
endif

# 旗标 stamp：WL_PROFILE / WL_BENCH_SPLIT / WL_HEAVY 一变，相关 .o 必须重编，
# 否则会复用上一组旗标编出来的旧对象（2026-11 曾因此把 profile/分项结果测错）。
# 目标依赖 FORCE 保证每次尝试更新；只有内容变化才刷新 mtime，正常构建不重编。
WL_FLAGS_STAMP := $(BUILD)/.wl_flags
WL_FLAGS_SIG   := WL_PROFILE=$(WL_PROFILE) WL_BENCH_SPLIT=$(WL_BENCH_SPLIT) \
                  WL_HEAVY=$(WL_HEAVY) WL_BM_LITE=$(WL_BM_LITE) \
                  WL_BM_SMOKE=$(WL_BM_SMOKE) WL_ZERO_FAST=$(WL_ZERO_FAST) \
                  CC=$(CC) CFLAGS=$(CFLAGS)

$(WL_FLAGS_STAMP): FORCE | $(BUILD)
	@mkdir -p $(dir $@)
	@printf '%s\n' '$(WL_FLAGS_SIG)' > $@.new
	@if cmp -s $@.new $@; then rm -f $@.new; else mv $@.new $@; fi

.PHONY: FORCE
FORCE:

ifeq ($(WL_VIT_CGRA),1)
WL_PHY_OBJ  := $(BUILD)/wl_phy_vit.o
VIT_OBJ     := $(BUILD)/viterbi_cgra.o
else
WL_PHY_OBJ  := $(BUILD)/wl_phy.o
VIT_OBJ     :=
endif

# 定点主链：Viterbi 暂走 C 版（fx_viterbi 的 4th 参数与 ph_viterbi 不同），
# 仍链接 wl_phy.o 提供 split 路径的 prepare/rx 符号（默认不执行）。
ifeq ($(WL_PHY_FIXED),1)
WL_FX_OBJ   := $(BUILD)/wl_phy_fixed_fx.o
WL_PHY_OBJ  := $(BUILD)/wl_phy.o
VIT_OBJ     := $(BUILD)/viterbi_cgra.o
endif

# ---- SoC 侧清零原语强符号覆写（bench/wl_fast_zero.c） ----
# core 的 wl_memzero / ph_zero 是逐字节写；CVA6 的 D-cache 是 write-through，
# 每个字节 store 一次 AXI 写，于是清 .bss(12.5MB)+PHY ctx(3MB) 吃掉 ~84% 的
# smoke 仿真时间（PC 直方图实测，见 bench/wl_fast_zero.c 头部）。
# 优化只做在 SoC 镜像里：这里把 core 的两个清零符号先 globalize 再 weaken，
# 由 wl_fast_zero.o 的同名强符号接管。**不动 wlbench/wlbench_cgra 的 core**，
# host 参考与 VP 校准因此保持逐字节口径不变。
# 两步都要：local 符号必须先 globalize 才能 weaken；对已全局的符号幂等。
# （与下面 CGRACC_WEAK / ph_viterbi 的弱化替换同一条路径。）
WL_ZERO_OBJ  := $(BUILD)/wl_fast_zero.o
# wl_memzero 在 $(BUILD)/wlbench.o（core/wl_rng.c）里；ph_zero 在 $(WL_PHY_OBJ)
# 里 —— 注意 WL_PHY_OBJ 可能是 wl_phy.o 或它的副本 wl_phy_vit.o。为保证副本
# 也继承弱化结果，ph_zero 的弱化直接做在 wl_phy.o 上（wl_phy_vit.o 是 cp 它）。
WL_RNG_ZERO_WEAK := wl_memzero
WL_PHY_ZERO_WEAK := ph_zero


all: $(PROGS:%=$(BUILD)/%.bin)

# WiFi LDPC CGRA 解码基准（单独目标，run-wifi-ldpc-cgra 用）
.PHONY:
wifi_ldpc_cgra_bm: $(BUILD)/wifi_ldpc_cgra_bm.bin

.PHONY: wifi_kernels_bm
wifi_kernels_bm: $(BUILD)/wifi_kernels_bm.bin

# 共享运行时头 + 阶段实现 .inc：任何改动都必须触发全部基准重编，否则会悄悄跑旧
# 二进制（2026-11-15：改 *_stages.inc 后 make 不重建，把“描述符环基址改动”测成了
# 一次假失败）。.inc 一律当公共依赖，保守但正确。
COMMON_HDRS := ../include/soc_io.h ../include/gpcp_cgra.h \
               ../include/gpcp_layout.h ../include/gpcp_ring.h ../include/gpcp_desc64.h \
               $(wildcard gen/*_layout.h gen/*_prog.h) \
               $(wildcard stages/*.inc ops/*.inc lib/*.inc)
$(PROGS:%=$(BUILD)/%.elf): $(COMMON_HDRS)

$(BUILD):
	mkdir -p $@

$(BUILD)/%.elf: $(BENCH)/%.c start.S link.ld $(COMMON_HDRS) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start.S $< -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/$*.dis

# BN/CN 微码由规则映射器生成（对应 .c 只 include 它）；改了映射器就重新生成
gen/pdsch_bn_prog.h: ../../cgra/tools/gen_bn_prog.py ../../cgra/tools/rule_map.py
	python3 ../../cgra/tools/gen_bn_prog.py

gen/pdsch_cn_prog.h: ../../cgra/tools/gen_cn_prog.py ../../cgra/tools/rule_map.py
	python3 ../../cgra/tools/gen_cn_prog.py

gen/pdsch_cn20_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/rule_map.py ../../cgra/kernels/cn20.yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/cn20.yaml

# ---- 补齐"有 spec 但缺规则"的微码头（此前只能手工生成，改 spec 后易与头脱节）----
# 均已验证：由 spec 重建的微码与仓库中现有头**数值完全一致**（仅注释横幅可能不同）。
# 注：ldpc_enc_bg1/bg2_zc{20,64} 四项在本文件下方已有规则，不在此重复
GEN_SPECS := cplx_mul mmse_full pss_corr

define GEN_SPEC_RULE
gen/$(1)_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/kernels/$(1).yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/$(1).yaml --out gen/$(1)_prog.h
endef
$(foreach n,$(GEN_SPECS),$(eval $(call GEN_SPEC_RULE,$(n))))

# FFT 两级镜像：fft_image.py 没有 __main__，由 gen_kernel_prog 按 kind: fft_image 调用
gen/fft_stage_prog.h gen/fft_block_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/fft_image.py ../../cgra/kernels/fft_image.yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/fft_image.yaml

# cgracc_dot：由 cgracc 自身的 schedule/emit 生成（DFG 在 cgracc/examples）
gen/cgracc_dot_prog.h: ../../../cgracc/examples/imem_dot.json ../../compiler/targets/gpcp_4x4/model.yaml
	cd ../../../cgracc && PYTHONPATH=. python3 -m cgracc schedule --arch gpcp_4x4 \
	    --target-path ../GPCP_RTL/compiler/targets --dfg examples/imem_dot.json -o build/imem_dot.json
	cd ../../../cgracc && PYTHONPATH=. python3 -m cgracc emit --arch gpcp_4x4 \
	    --target-path ../GPCP_RTL/compiler/targets --dfg examples/imem_dot.json \
	    --schedule build/imem_dot.json -o ../GPCP_RTL/sw/soc/gen/cgracc_dot_prog.h

$(BUILD)/pdsch_bn1_bm.elf: pdsch_bn_prog.h
$(BUILD)/pdsch_bg2_bm.elf: pdsch_cn_prog.h
$(BUILD)/pdsch_zc64_bm.elf: pdsch_cn_prog.h ../include/ldpc_bg2_ils0.h
$(BUILD)/pbch_tx_bm.elf: polar_inword_s0_prog.h polar_inword_s1_prog.h polar_inword_s2_prog.h polar_inword_s3_prog.h polar_inword_s4_prog.h polar_word_d1_prog.h polar_word_d2_prog.h polar_word_d4_prog.h polar_word_d8_prog.h
$(BUILD)/pdsch_bg1_bm.elf: pdsch_cn20_prog.h ../include/ldpc_bg1.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DUSE_BG1=1 $(LDFLAGS) start.S $(BENCH)/pdsch_zc64_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/pdsch_bg1_bm.dis

# ---- P4.1：NR BG1 CPU 参考译码门（Zc 20/64/80/128）----
WL_LDPC_BG1_OBJ := $(BUILD)/wl_ldpc_bg1.o
$(WL_LDPC_BG1_OBJ): ../../../wlbench_cgra/core/wl_ldpc_bg1.c \
                   ../../../wlbench_cgra/include/wl_ldpc_bg1.h \
                   ../../../wlbench_cgra/include/wl_ldpc_bg1_tables.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I../../../wlbench_cgra/include -c $< -o $@

$(BUILD)/wlbench_ldpc_bg1_bm.elf: $(BENCH)/wlbench_ldpc_bg1_bm.c $(WL_LDPC_BG1_OBJ) start.S link.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I../../../wlbench_cgra/include $(LDFLAGS) start.S $(BENCH)/wlbench_ldpc_bg1_bm.c \
	    $(WL_LDPC_BG1_OBJ) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_ldpc_bg1_bm.dis

# PRACH 相关微码由编译器生成（cgra/kernels/prach_corr.yaml）
$(BUILD)/prach_bm.elf: prach_corr_prog.h zc_corr.inc

# cgracc 生成的微码（编译器在 cgracc/，target 在 compiler/targets/gpcp_4x4）
$(BUILD)/cgracc_dot_bm.elf: cgracc_dot_prog.h

# CRC24A 拆步内核真实运行时自校验（load_segment + run_row 换内核序列）
$(BUILD)/crc24_bm.elf: crc24_bm.c start.S link.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) \
	    -I../../../cgracc/build/wb_mixed \
	    $(LDFLAGS) start.S $(BENCH)/crc24_bm.c \
	    ../../compiler/targets/gpcp_4x4/runtime/cgracc_target.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/crc24_bm.dis

# 编译器生成的 PRACH 相关微码（cgra/kernels/prach_corr.yaml）
gen/prach_corr_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/rule_map.py ../../cgra/tools/kernel_spec.py ../../cgra/tools/bank_alloc.py ../../cgra/kernels/prach_corr.yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/prach_corr.yaml

gen/sss_corr_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/rule_map.py ../../cgra/tools/kernel_spec.py ../../cgra/tools/bank_alloc.py ../../cgra/kernels/sss_corr.yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/sss_corr.yaml

gen/polar_node_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/rule_map.py ../../cgra/tools/kernel_spec.py ../../cgra/tools/bank_alloc.py ../../cgra/kernels/polar_node.yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/polar_node.yaml

gen/wifi_cn8_wb_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/rule_map.py ../../cgra/kernels/wifi_cn8_wb.yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/wifi_cn8_wb.yaml

$(BUILD)/wifi_kernels_bm.elf: $(BENCH)/wifi_kernels_bm.c start.S link.ld \
		$(COMMON_HDRS) wifi_cn8_wb_prog.h wifi_vn_prog.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start.S $< -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wifi_kernels_bm.dis

# A 类下沉：LDPC 编码整条镜像（BG1/BG2 × Zc=20/64），专用调度器 ldpc_enc_sched.py
LDPC_ENC_YAMLS := $(addprefix ../../cgra/kernels/, \
	ldpc_enc_bg2_zc20.yaml ldpc_enc_bg2_zc64.yaml \
	ldpc_enc_bg1_zc20.yaml ldpc_enc_bg1_zc64.yaml)
$(addprefix gen/, ldpc_enc_bg2_zc20_prog.h ldpc_enc_bg2_zc64_prog.h \
	ldpc_enc_bg1_zc20_prog.h ldpc_enc_bg1_zc64_prog.h): \
		../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/ldpc_enc_sched.py \
		../../cgra/tools/rule_map.py ../../cgra/tools/target.py $(LDPC_ENC_YAMLS)
	@for f in $(LDPC_ENC_YAMLS); do python3 ../../cgra/tools/gen_kernel_prog.py --spec $$f; done

$(BUILD)/ldpc_enc_cgra_bm.elf: ldpc_enc_bg2_zc20_prog.h ldpc_enc_bg2_zc64_prog.h \
		ldpc_enc_bg1_zc20_prog.h ldpc_enc_bg1_zc64_prog.h ../include/ldpc_enc_tables.h

$(BUILD)/sss_bm.elf: sss_corr_prog.h
$(BUILD)/polar_sc_bm.elf: polar_node_prog.h

$(BUILD)/prach_cgra_bm.elf: prach_corr_prog.h

# run-rach: the whole 4-step process in one program, so it needs every kernel
# (PRACH correlation + Polar SC + LDPC CN/BN) plus the PDCCH LUTs.
# RACH_OCC = the PRACH occasion Msg1 was sent on, which is what the RA-RNTI is
# built from.  The binary is named after it, so an OCC=1 build can never be
# silently reused for an OCC=3 stimulus (AGENTS §5.4: "结果一字不变 → 先查构建").
RACH_OCC ?= 1
rach: $(BUILD)/rach_bm_$(RACH_OCC).bin

$(BUILD)/rach_bm_$(RACH_OCC).elf: rach_bm.c start.S link.ld pdcch_luts.h \
	                         pdsch_cn_prog.h pdsch_bn_prog.h prach_corr_prog.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DOCC=$(RACH_OCC) $(LDFLAGS) \
		start.S $(BENCH)/rach_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/rach_bm_$(RACH_OCC).dis

.SECONDARY: $(BUILD)/rach_bm_$(RACH_OCC).elf

# interrupt test: needs the trap-vector startup instead of the plain one
$(BUILD)/irq_bm.elf: irq_bm.c start_irq.S link.ld | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start_irq.S $< -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/irq_bm.dis

$(BUILD)/ring_bm.elf: ring_bm.c start_irq.S link.ld | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start_irq.S $< -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/ring_bm.dis

$(BUILD)/rxchain_bm.elf: rxchain_bm.c start_irq.S link.ld | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start_irq.S $< -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/rxchain_bm.dis

# Viterbi serial/overlap 对比台架：需要 HAL（cgracc_target.o）
$(BUILD)/cgracc_target_vit.o: ../../compiler/targets/gpcp_4x4/runtime/cgracc_target.c
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(abspath ../../../cgracc/build/wb_mixed) -c $< -o $@

$(BUILD)/wl_vitovl_bm.elf: $(BENCH)/wl_vitovl_bm.c start.S link.ld $(BUILD)/cgracc_target_vit.o
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(abspath ../../../cgracc/build/wb_mixed) $(LDFLAGS) start.S $(BENCH)/wl_vitovl_bm.c $(BUILD)/cgracc_target_vit.o -o $@

$(BUILD)/%.bin: $(BUILD)/%.elf
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

# ---------------- wlbench 混合构建 ----------------
# CVA6 跑 wlbench 的 12 个主机函数，CGRA 跑 3 个内核；wlbench.o 里这三个
# 符号先 globalize 再 weaken，由 host_stubs.c 的同名强符号接管。
$(CGRACC_WB)/host_stubs.c:
	@test -f "$@" || { \
	   echo "缺少 $@" >&2; \
	   echo "先运行 cgracc compile-c --auto ... --emit-host $(CGRACC_WB)" >&2; \
	   exit 1; }

# 内联口径：**默认回到整包 -fno-inline**。理由是实测语料：放开内联后 smoke 的
# 三个 PHY 数值字（raw_ber/post_ber/evm_mdb）与 host 参考不再逐字一致
# （306/309），且与 wl_phy.o 是否 -fno-inline 无关——说明是 IPA 级优化改动了
# 数值路径。周期收益只有 ~5%（12.77M vs 13.24M），不值得为此改门禁口径。
# 真要大改这里，必须先使 `make golden` + `run-wlbench-smoke` 同时 PASS。
# （本文件先把 -fno-inline 从“整包”收窄到 wl_crc.c 的实验因此回退。）
$(BUILD)/wlcore/%.o: $(WB_CORE_DIR)/%.c $(WB_CORE_HDRS) $(WL_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WLBENCH)/include -I$(WB_CORE_DIR) \
	    -fno-inline -c $< -o $@

# 合并为单个 wlbench.o，保持 wlbench.host.o 的 globalize/weaken 弱符号替换有效。
# 同一步里把 wl_memzero 弱化：wlbench_bm_cpu.elf 直接链 wlbench.o（不经
# wlbench.host.o），两颗镜像都必须让 wl_fast_zero.o 的强符号胜出，否则
# "weak 在 wlbench.host.o、strong 在 wl_fast_zero.o" 而 cpu 镜像仍是强定义
# 逐字节版 —— 两个镜像的清零口径就会不一致。
$(BUILD)/wlbench.o: $(WB_CORE_OBJS)
	env -u LD_LIBRARY_PATH $(CROSS)ld -r -o $@ $(WB_CORE_OBJS)
	@for s in $(WL_RNG_ZERO_WEAK); do \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=$$s $@ || exit 1; \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=$$s $@ || exit 1; \
	done

# 物理层链路：纯 C11、无 libm，与 MAC 一起交叉编译进裸机镜像
# ph_zero 在这里就地弱化（随后 wl_phy_vit.o 是 cp 它，自动继承），由
# bench/wl_fast_zero.c 的强符号接管。ph_viterbi 的弱化仍在下一条规则里，
# 两者互不影响（不同符号）。
$(BUILD)/wl_phy.o: $(WB_CORE_DIR)/wl_phy.c $(WLBENCH)/include/wl_phy.h \
                   $(WB_CORE_DIR)/wl_math.h $(WL_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WLBENCH)/include -I$(WB_CORE_DIR) \
	    -fno-inline -DWL_PROFILE=$(WL_PROFILE) -c $< -o $@
	@for s in $(WL_PHY_ZERO_WEAK); do \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=$$s $@ || exit 1; \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=$$s $@ || exit 1; \
	done

# SoC 侧清零原语：wl_memzero / ph_zero 的强符号实现（8 字节批量，64 B 展开）。
# 语义与 core 的逐字节版等价；只为真实核消除 store 风暴。
$(BUILD)/wl_fast_zero.o: $(BENCH)/wl_fast_zero.c $(WL_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(WL_ZERO_BW_DEF) -c $< -o $@

$(BUILD)/wl_phy_fixed_fx.o: $(WB_CORE_DIR)/wl_phy_fixed.c \
                            $(WLBENCH)/include/wl_phy_fixed.h $(WB_CORE_DIR)/wl_math.h \
                            $(WL_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WLBENCH)/include -I$(WB_CORE_DIR) \
	    -DWL_PHY_FIXED=1 -fno-inline -DWL_PROFILE=$(WL_PROFILE) -c $< -o $@
	env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=fx_viterbi $@
	env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=fx_viterbi $@

# Viterbi 下沉：把 wl_phy.o 里的 static ph_viterbi 变全局再弱化，由
# bench/viterbi_cgra.c 的强符号接管（与 vp 的弱符号替换同一条路径）。
$(BUILD)/wl_phy_vit.o: $(BUILD)/wl_phy.o
	cp $< $@
	env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=ph_viterbi $@
	env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=ph_viterbi $@

$(BUILD)/viterbi_cgra.o: bench/viterbi_cgra.c \
                         $(VIT_DIR)/acs_dec_asg_kernels.h \
                         $(VIT_DIR)/acs_dec_asg_consts.h \
                         $(VIT_DIR)/pm_copy_kernels.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(VIT_DIR) -I$(CGRACC_WB) -c $< -o $@

$(BUILD)/wlbench.host.o: $(BUILD)/wlbench.o $(CGRACC_WB)/partition.mk
	cp $< $@
	@test -n "$(CGRACC_WEAK)" || { echo "缺少 $(CGRACC_WB)/partition.mk 的 CGRACC_WEAK" >&2; exit 1; }
	@for s in $(CGRACC_WEAK); do \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=$$s $@ || exit 1; \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=$$s $@ || exit 1; \
	done

$(BUILD)/wlbench_stubs.o: $(CGRACC_WB)/host_stubs.c $(CGRACC_WB)/kernels.h \
                          $(CGRACC_WB)/cgracc_target.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(CGRACC_WB) -I$(WLBENCH)/include \
	    -c $< -o $@

$(BUILD)/cgracc_target.o: ../../compiler/targets/gpcp_4x4/runtime/cgracc_target.c \
                          ../include/gpcp_cgra.h ../include/gpcp_cgra_rt.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(CGRACC_WB) -c $< -o $@

$(BUILD)/wlbench_bm.o: $(BENCH)/wlbench_bm.c $(WLBENCH)/include/wlbench.h \
                       $(WLBENCH)/include/wl_heavy.h $(CGRACC_WB)/cgracc_target.h \
                       $(WL_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WLBENCH)/include \
	    -I$(CGRACC_WB) -DWL_BM_SLOTS=$(WL_BM_SLOTS) \
	    -DWL_PROFILE=$(WL_PROFILE) -DWL_BENCH_SPLIT=$(WL_BENCH_SPLIT) \
	    $(WL_BM_LITE_DEF) $(WL_BM_SMOKE_DEF) $(WL_HEAVY_DEF) -c $< -o $@

$(BUILD)/wl_heavy.o: $(WB_CORE_DIR)/wl_heavy.c $(WLBENCH)/include/wl_heavy.h \
                     $(WLBENCH)/include/wl_ldpc_bg2.h \
                     $(WLBENCH)/include/wl_ldpc_golden.h \
                     $(WB_CORE_DIR)/wl_math.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -c $< -o $@

# 纯 CPU 基线镜像（base）：只链 8-core 合并的 wlbench.o（含 CRC24 强实现），
# 不链 host_stubs / cgracc_target，故 CRC 走 CPU；供 run-wlbench-perf 自参照。
WLBM_CPU_ELF := $(BUILD)/wlbench_bm_cpu.elf
WLBM_CPU_BIN := $(BUILD)/wlbench_bm_cpu.bin
$(WLBM_CPU_ELF): $(BUILD)/wlbench_bm.o $(BUILD)/wlbench.o \
                 $(WL_PHY_OBJ) $(WL_FX_OBJ) $(WL_HEAVY_OBJ) $(WL_ZERO_OBJ) \
                 start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wlbench_bm.o $(BUILD)/wlbench.o $(WL_PHY_OBJ) $(WL_FX_OBJ) \
	    $(WL_HEAVY_OBJ) $(WL_ZERO_OBJ) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_bm_cpu.dis

.PHONY: wlbench_bm_cpu
wlbench_bm_cpu: $(WLBM_CPU_BIN)

$(BUILD)/wlbench_bm.elf: $(BUILD)/wlbench_bm.o $(BUILD)/wlbench.host.o \
                         $(WL_PHY_OBJ) $(WL_FX_OBJ) $(VIT_OBJ) $(WL_HEAVY_OBJ) \
                         $(WL_ZERO_OBJ) \
                         $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o \
                         start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wlbench_bm.o $(BUILD)/wlbench.host.o $(WL_PHY_OBJ) $(WL_FX_OBJ) \
	    $(VIT_OBJ) $(WL_HEAVY_OBJ) $(WL_ZERO_OBJ) \
	    $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_bm.dis

.PHONY: wlbench_bm
wlbench_bm: $(BUILD)/wlbench_bm.bin

# keep the ELF listings around for disassembly-driven debugging
.SECONDARY: $(PROGS:%=$(BUILD)/%.elf)

# ============================================================================
# wlbench_cgra 块核 → CGRA 通道（契约 WLKB@1，194 字）
#
# **纯新增**：下面所有目标、变量、规则都不会被既有 `wlbench_bm` / 其它 bench
# 引用；`rm` 掉这些目标即可完全退出本通道，既有 run-wlbench* 一行不受影响。
#
# 与 `wb_mixed` 主链通道的关系：同一条机制（cgracc emit → objcopy 弱化 →
# host_stubs 强符号接管 → HAL），但**独立的 emit 目录**，因为变体
# `wlbench_cgra/core/wl_crc.c` 与主版不同（`crc24_parity_fold` 收成
# static inline），微码必须按变体源重新生成。
# ============================================================================
WB_CGRA        ?= ../../../wlbench_cgra
WC_CORE_DIR    := $(WB_CGRA)/core
WC_INC_DIR     := $(WB_CGRA)/include
WC_HDR         := $(wildcard $(WC_INC_DIR)/*.h) $(wildcard $(WC_CORE_DIR)/*.h)
# 0 = 共享 SPAD（gpcp_4x4 / wb_cgra_soc）；1 = tiled 私有 SPAD（gpcp_4x4_tiled /
# wb_cgra_tiled，SoC 需以 CGRA_TILED=1 构建）。切换后 emit 口径、稀疏化、运行时
# 与输出目录都不同，必须分 BUILD 目录使用。
WCC_TILED      ?= 0
WLKB_ARCH      ?= $(if $(filter 1,$(WCC_TILED)),gpcp_4x4_tiled,gpcp_4x4)
CGRACC_WB_KB   ?= $(if $(filter 1,$(WCC_TILED)),../../../cgracc/build/wb_cgra_tiled,../../../cgracc/build/wb_cgra_soc)
# 弱化名单**从 emit 产物读**，不硬编码：内核清单以后会变（M2 加 FFT8），
# 硬编码就会在加核那天静默少弱化一个符号。
CGRACC_WEAK_KB ?= $(shell sed -n 's/^CGRACC_WEAK := //p' $(CGRACC_WB_KB)/partition.mk 2>/dev/null)
# M1 内核子集：只 CRC（白名单，绝不整目录编译——变体 core/ 正被用户改动）
# tiled 构建额外带 wl_tslice.c 的切片核（经 wl_tiled_kern.c 合并成单源）。
WLKB_CORE_SRCS := $(if $(filter 1,$(WCC_TILED)),$(WC_CORE_DIR)/wl_tiled_kern.c,$(WC_CORE_DIR)/wl_crc.c)
# 编译期口径（进 stamp，切换必重建）
WLKB_SEL       ?= 3
HOSTCC         ?= cc

WLKB_OBJ        := $(BUILD)/wl_cgra_kbm.o
# host 参考的可执行名**带 SEL**：`-DWLKB_SEL` 会改变 host 的输出（哪些组跑），
# 如果两个不同 SEL 共用同一个文件名，make 的 mtime 比较就可能让"sell=1 的
# golden 由 sel=3 的二进制生成"这种事故静默发生（2026-12 实际踩到一次：
# smoke golden 写进了 SEL=3 的字，直到逐字比对才暴露）。文件名带上 SEL 之后，
# 这种混用从"依赖 mtime 的巧合"变成"根本不可能"。
WLKB_HOST_BIN    = $(BUILD)/wl_cgra_kbm_host_sel$(WLKB_SEL)
WLKB_CORE_OBJ   := $(BUILD)/wlkcore/$(notdir $(WLKB_CORE_SRCS:.c=.o))
WLKB_CORE_HOBJ  := $(BUILD)/wlkcore/$(notdir $(WLKB_CORE_SRCS:.c=.host.o))
WLKB_STUB_OBJ   := $(BUILD)/wl_cgra_stubs.o
WLKB_TARGET_OBJ := $(BUILD)/cgracc_target.o
WLKB_ELF        := $(BUILD)/wl_cgra_kbm.elf
WLKB_BIN        := $(BUILD)/wl_cgra_kbm.bin

# ---- 旗标 stamp：换口径（WLKB_SEL）/ 换 emit 目录 / 换工具链必须重编 ----
WLKB_FLAGS_STAMP := $(BUILD)/.wlkb_flags
WLKB_FLAGS_SIG    = WLKB_SEL=$(WLKB_SEL) WB_CGRA=$(WB_CGRA) \
                    CGRACC_WB_KB=$(CGRACC_WB_KB) CC=$(CC) CFLAGS=$(CFLAGS)

$(WLKB_FLAGS_STAMP): FORCE | $(BUILD)
	@mkdir -p $(dir $@)
	@printf '%s\n' '$(WLKB_FLAGS_SIG)' > $@.new
	@if cmp -s $@.new $@; then rm -f $@.new; else mv $@.new $@; fi

# ---- emit（cgracc）：产物进独立目录 $(CGRACC_WB_KB) ----
# 用 `--src <单个文件>` 而不是整目录：`compile-c --auto` 的扫描入口是单文件
# （`compile_c_scan(src=file)`），整目录在 WSL 下会走到 clang 失败分支；而
# 我们的内核子集本来就是白名单（只有 wl_crc.c），单文件既正确又更快。
# 全路径：cgracc 会在 /mnt/d 与 Windows 路径之间转换，相对路径最容易踩到
# "clang 写不出 /tmp/*.ll" 那类问题。
#
# ⚠ emitter 的输出路径**必须传绝对路径**。2026-12 踩过：这里曾经传
# `$(notdir $(CGRACC_WB_KB))`（裸名 `wb_cgra_soc`，丢了 `build/`），而 emit 的
# recipe 又 `cd` 进 `../../..//cgracc` 执行，于是产物落到 `cgracc/wb_cgra_soc/`，
# 而构建/契约检查读的是 `cgracc/build/wb_cgra_soc/` —— 后果是"改了源、emit 白跑
# 90 s、通道继续跑旧微码、stamp 却宣告新鲜"，而且 `partition.mk` 也是旧的 ⇒
# 以后白名单加核时新符号不会被弱化、桩不接管、静默退回 CPU 跑，门还 PASS。
# 同文件的 `--src/--target-path/-I` 早就用 `$(abspath …)`，所以"绝对路径不安全"
# 的顾虑在这里不成立。
# tiled 目标：5 个 CRC 核全部下沉（模型 hop_latency 修正后大核也能编译/运行）。
# 如需调试回退，可临时传 WCC_TILED_EXCLUDE="--exclude crc24_step ..."。
WCC_TILED_EXCLUDE ?=
WLKB_EMIT_ARGS := compile-c --auto \
    --src $(abspath $(WLKB_CORE_SRCS)) \
    --arch $(WLKB_ARCH) --target-path $(abspath ../../compiler/targets) \
    $(if $(filter 1,$(WCC_TILED)),--spad-addressing replicate --route $(WCC_TILED_EXCLUDE) \
       --outline-bound "wl_tslice_scrllr16:%0=-32768:32767" \
       --outline-bound "wl_tslice_ldpc6:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpc6_i0:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpc4_i0:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpc3_i0:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpc5_i0:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpcst4:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpcst2:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpcap4:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpcap2:%0=-40000:40000" \
       --outline-bound "wl_tslice_ldpcmerge:%0=-40000:40000" \
       --outline-bound "wl_tslice_signpack:%0=-40000:40000" \
       --outline-bound "wl_tslice_fft8:%0=-8192:8192" \
       --outline-bound "wl_tslice_fft8_b1:%0=-8192:8192" \
       --outline-bound "wl_tslice_copy16_hi48:%0=-8192:8192" \
       --outline-bound "wl_tslice_cmul16:%0=-8192:8192" \
       --outline-bound "wl_tslice_cmul16x8:%0=-8192:8192" \
       --outline-bound "wl_tslice_cmul16x8_w64hi:%0=-8192:8192" \
       --outline-bound "wl_tslice_cmul16x8_w64lo:%0=-8192:8192" \
       --outline-bound "wl_tslice_cmul16x8_w64m:%0=-8192:8192" \
       --outline-bound "wl_tslice_fir8:%0=-8192:8192" \
       --outline-bound "wl_tslice_demap64_g0:%0=-16384:16384" \
       --outline-bound "wl_tslice_demap64_g1:%0=-16384:16384" \
       --outline-bound "wl_tslice_demap64_g2:%0=-16384:16384" \
       --outline-bound "wl_tslice_viterbi_acs:%0=-1000000000:1000000000" \
       --outline-bound "wl_tslice_viterbi_acs_b1:%0=-1000000000:1000000000" \
       --outline-bound "wl_tslice_turbo_fwd:%0=-268435456:268435456" \
       --outline-bound "wl_tslice_turbo_bwd:%0=-268435456:268435456" \
       --outline-bound "wl_tslice_turbo_llr:%0=-2147483647:2147483647" \
       --outline-bound "wl_tslice_fft4x2:%0=-1048576:1048576" \
       --outline-bound "wl_tslice_fft4x2_b2:%0=-1048576:1048576" \
       --outline-bound "wl_tslice_cmul16x8_b2:%0=-8192:8192" \
       --outline-bound "wl_tslice_fft8_tw:%0=-8192:8192" \
       --outline-bound "wl_tslice_fft8_tw_b1:%0=-8192:8192" \
       --outline-bound "wl_tslice_fft8_tw_b3:%0=-8192:8192") \
    --max-prog-words 16384 \
    -I $(abspath $(WC_INC_DIR)) -I $(abspath $(WC_CORE_DIR)) \
    --emit-host $(abspath $(CGRACC_WB_KB)) --emit-build $(abspath $(CGRACC_WB_KB))

# 切段墙钟预算必须显式给定，并且进 stamp：预算决定切段搜索走多远，直接影响
# 微码内容。默认 20 s 在冷启动 emit 时会让 crc24b_tail 的切段搜索超时
# （"预算耗尽" → 保留主机），manifest 只剩 4 个核，cgra-stubs-kb 的 5 核契约
# 检查必 FAIL——2026-12 冷启动实测：默认预算下 emit 83 s、4 核；600 s 下 5 核、
# 约 200 s，且连续两次 emit 产物逐字相同（搜索完整跑完，结果确定）。
# 不要降回默认值；改这个值等于换口径，stamp 会因签名变化自动重 emit。
WLKB_EMIT_ENV := CGRA_CUT_BUDGET_S=600 \
    CGRA_LINK_ROUTE_CAP_WL_TSLICE_FFT8_TW_B3_C=8 \
    $(if $(filter 1,$(WCC_TILED)),CGRACC_EMIT_ASYNC=0 CGRA_ROUTE_LINK_ONLY=1 CGRA_LINK_ROUTE_CAP=16 CGRA_CUT_FINE=1 CGRACC_TILED_BIG_CHAIN=1)
WLKB_TARGET_DIR := ../../compiler/targets/$(WLKB_ARCH)

# emit 产物清单（落位断言用）
WLKB_EMIT_PRODUCTS := host_stubs.c kernels.h manifest.json partition.mk cgracc_target.h

# .emit_stamp 的内容 = emit 命令行 + 被扫源/头的 sha256 + model.yaml 的 sha256
# + cgracc 编译器目录全部 .py 的 sha256（不再取 git HEAD：cgracc 就在主仓
# 工作树里，每次提交 HEAD 都变，会白触发 ~11 分钟全量 re-emit）。
# 防的是"变体源或编译器改了却没重 emit，静默跑旧微码"——
# 变体 wl_crc.c 已与主版不同，这条不是假想风险。
#
# 落位断言（写在 recipe 末尾，**每次**都跑，不只是 emit 之后）：
#   1) 产物确实存在于 $(CGRACC_WB_KB) —— 拦住"emit 落到别处"；
#   2) 产物不比 stamp 旧 —— 拦住"stamp 宣告新鲜但产物是上一次的"。
# `mv $@.new $@` 是同目录 rename，保留 `$@.new` 的 mtime（emit 之前），
# 所以正常路径下产物永远比 stamp 新，断言为真；一旦 emit 跑去别处，
# 产物 mtime 不刷新、或者文件根本不存在，两条断言必有一条炸。
WLKB_EMIT_LANDED = @ok=1; for f in $(WLKB_EMIT_PRODUCTS); do \
	   test -f $(CGRACC_WB_KB)/$$f || { echo "[wlkb] FAIL emit 未落到 $(CGRACC_WB_KB)：缺 $$f" >&2; ok=0; }; \
	done; \
	test $$ok -eq 1 || exit 1; \
	test $(CGRACC_WB_KB)/host_stubs.c -nt $(CGRACC_WB_KB)/.emit_stamp || { \
	   echo "[wlkb] FAIL 产物比 $(CGRACC_WB_KB)/.emit_stamp 旧（stamp 谎报新鲜，emit 很可能落了别处）" >&2; exit 1; }; \
	echo "[wlkb] emit 落位 OK：$(CGRACC_WB_KB) 下 $(words $(WLKB_EMIT_PRODUCTS)) 个产物齐全且不比 stamp 旧"

# emit 依赖的编译器源码：切段/调度/前端任何一处改动都会改变微码，
# 必须进 stamp 的依赖和签名（否则改了编译器 stamp 不变、静默跑旧微码）。
WLKB_EMIT_CC_SRCS := ../../../cgracc/cgracc/hostgen.py \
                     ../../../cgracc/cgracc/frontend/segments.py \
                     ../../../cgracc/cgracc/frontend/llvm.py \
                     ../../../cgracc/cgracc/clic.py \
                     ../../../cgracc/cgracc/sched/mesh.py \
                     ../../../cgracc/cgracc/sched/list_sched.py
# wl_tiled_kern.c 是 #include 合并源（wl_crc.c + wl_tslice.c）：改被 include
# 的 .c 不会改合并源本身——必须单独进依赖和签名，否则改了核源码不重 emit。
WLKB_EMIT_INCLUDED_SRCS := $(WC_CORE_DIR)/wl_crc.c \
    $(if $(filter 1,$(WCC_TILED)),$(WC_CORE_DIR)/wl_tslice.c) \
    $(if $(filter 1,$(WCC_TILED)),$(WC_CORE_DIR)/wl_tslice_demap.c) \
    $(if $(filter 1,$(WCC_TILED)),$(WC_CORE_DIR)/wl_tslice_d19.inc) \
    $(if $(filter 1,$(WCC_TILED)),$(WC_CORE_DIR)/wl_tslice_gen.inc) \
    $(if $(filter 1,$(WCC_TILED)),$(WC_CORE_DIR)/wl_tslice_turbo.inc) \
    $(WC_CORE_DIR)/wl_tslice_scrllr.inc \
    $(WC_CORE_DIR)/wl_tslice_map.inc

# 布局变体生成物：fft8_tw（C2/C4b b1 + b3）+ fft4x2/cmul16x8（C3 stage1 全 spair 布局）
# 由 cgracc.layout 生成；改源核或生成器自动重生成。
$(WC_CORE_DIR)/wl_tslice_gen.inc: $(WC_CORE_DIR)/wl_tslice.c ../../../cgracc/cgracc/layout.py
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.layout \
	    --src $(abspath $(WC_CORE_DIR)/wl_tslice.c) \
	    --header-src wlbench_cgra/core/wl_tslice.c \
	    --func wl_tslice_fft8_tw --name wl_tslice_fft8_tw_b1 --out $(abspath $@) )
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.layout \
	    --src $(abspath $(WC_CORE_DIR)/wl_tslice.c) \
	    --header-src wlbench_cgra/core/wl_tslice.c \
	    --func wl_tslice_fft4x2 --name wl_tslice_fft4x2_b1 \
	    --map "0-7:+8,8-15:+64,16-23:-16,24-31:+40" --append --out $(abspath $@) )
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.layout \
	    --src $(abspath $(WC_CORE_DIR)/wl_tslice.c) \
	    --header-src wlbench_cgra/core/wl_tslice.c \
	    --func wl_tslice_cmul16x8 --name wl_tslice_cmul16x8_b1 \
	    --map "0-7:+8,8-15:+64,16-23:-16,24-31:+40" --append --out $(abspath $@) )
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.layout \
	    --src $(abspath $(WC_CORE_DIR)/wl_tslice.c) \
	    --header-src wlbench_cgra/core/wl_tslice.c \
	    --func wl_tslice_fft8_tw --name wl_tslice_fft8_tw_b3 \
	    --map "8-15:+56,16-23:-8,24-31:+48" --append --out $(abspath $@) )
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.layout \
	    --src $(abspath $(WC_CORE_DIR)/wl_tslice.c) \
	    --header-src wlbench_cgra/core/wl_tslice.c \
	    --func wl_tslice_viterbi_acs --name wl_tslice_viterbi_acs_b1 \
	    --map "0=0,1=64,2=1,3=65,4=2,5=66,6=3,7=67,8=4,9=68,10=5,11=6,12=7,13=8,14=9,15=69" \
	    --append --out $(abspath $@) )
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.layout \
	    --src $(abspath $(WC_CORE_DIR)/wl_tslice.c) \
	    --header-src wlbench_cgra/core/wl_tslice.c \
	    --func wl_tslice_fft4x2 --name wl_tslice_fft4x2_b2 \
	    --map "0=8,1=10,2=12,3=14,4=9,5=11,6=13,7=15,8=72,9=74,10=76,11=78,12=73,13=75,14=77,15=79,16-23:-16,24-31:+40" \
	    --append --out $(abspath $@) )
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.layout \
	    --src $(abspath $(WC_CORE_DIR)/wl_tslice.c) \
	    --header-src wlbench_cgra/core/wl_tslice.c \
	    --func wl_tslice_cmul16x8 --name wl_tslice_cmul16x8_b2 \
	    --map "0=8,1=10,2=12,3=14,4=9,5=11,6=13,7=15,8=72,9=74,10=76,11=78,12=73,13=75,14=77,15=79,16-23:-16,24-31:+40" \
	    --append --out $(abspath $@) )

# S1.2 搬运表生成物：FFT256 stage2 数据 spair + stage3 tburst 的 lane 表/参数宏
# （cgracc.xfer_gen 由 cgracc.xfer.plan_pairs 规划生成）；改规划器自动重生成。
$(WC_CORE_DIR)/wl_fft256_xfer_gen.inc: ../../../cgracc/cgracc/xfer_gen.py \
                                       ../../../cgracc/cgracc/xfer.py
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.xfer_gen \
	    --out $(abspath $@) )

# S3.1：WiFi Viterbi 单拍调度（socsched.plan_schedule → socsched_gen → s3_steps + s3_run）
# 由 workloads/viterbi_step.json 生成（capability 取自 tiled target model.yaml）；勿手改。
$(WC_CORE_DIR)/s3_viterbi_step.h: ../../../cgracc/cgracc/socsched_gen.py \
                                  ../../../cgracc/cgracc/socsched.py \
                                  ../../../cgracc/workloads/viterbi_step.json \
                                  ../../../cgracc/configs/calibration.json \
                                  $(WLKB_TARGET_DIR)/model.yaml
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.socsched_gen \
	    --spec workloads/viterbi_step.json --arch gpcp_4x4_tiled \
	    --target-path ../GPCP_RTL/compiler/targets \
	    --calibration configs/calibration.json --out $(abspath $@) )

# C5（CB-06 非 pair 分支）：Viterbi step 级搬运由 cgracc.viterbi_xfer 生成
# （块布局 spec → plan_pairs 断言 tburst 16×5；npm/dec/flags 单拍 lane 表）。
$(WC_CORE_DIR)/wl_viterbi_xfer_gen.inc: ../../../cgracc/cgracc/viterbi_xfer.py \
                                        ../../../cgracc/cgracc/xfer.py
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.viterbi_xfer \
	    --out $(abspath $@) )

# S4 描述符运行时：动态 shape 注册表 + 任务图调度器（cgracc.rtdesc）
# 由 workloads/wifi_ldpc_shapes.json 推导/校验并生成（多码长 N648/N1296/N1944）；勿手改。
# S6：--calibration 把实测校准式（configs/calibration.json rtdesc 条目）回灌 est。
$(WC_CORE_DIR)/rtdesc_wifi_ldpc.h: ../../../cgracc/cgracc/rtdesc.py \
                                   ../../../cgracc/workloads/wifi_ldpc_shapes.json \
                                   ../../../cgracc/configs/calibration.json \
                                   $(WC_CORE_DIR)/wl_wifi_lanes.h \
                                   $(WC_CORE_DIR)/wl_wifi_1296_lanes.h \
                                   $(WC_CORE_DIR)/wl_wifi_1944_lanes.h
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.rtdesc \
	    --spec workloads/wifi_ldpc_shapes.json \
	    --calibration configs/calibration.json --out $(abspath $@) )

# C6：WiFi LDPC 行组 lane 表 + 每组 post 搬运模式（burst / element）由
# cgracc.ldpc_rg 从基图规划生成（原 wlbench_cgra/tools/gen_wifi_lanes.py 迁入
# cgracc，TD-10）；勿手改。post_burst_mask bit g=1 → 第 g 组 post gather/scatter
# 走 AGU CTRL[13] lane-major burst（tiles==16 && zc>=16；其余 element 单拍）。
$(WC_CORE_DIR)/wl_wifi_lanes.h: ../../../cgracc/cgracc/ldpc_rg.py \
                                ../../../cgracc/cgracc/xfer.py \
                                $(abspath gen)/wifi_ldpc_648_r12.h
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.ldpc_rg \
	    --code 648 --out $(abspath $@) )

$(WC_CORE_DIR)/wl_wifi_1296_lanes.h: ../../../cgracc/cgracc/ldpc_rg.py \
                                     ../../../cgracc/cgracc/xfer.py \
                                     $(abspath gen)/wifi_ldpc_1296_r12.h
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.ldpc_rg \
	    --code 1296 --out $(abspath $@) )

$(WC_CORE_DIR)/wl_wifi_1944_lanes.h: ../../../cgracc/cgracc/ldpc_rg.py \
                                     ../../../cgracc/cgracc/xfer.py \
                                     $(abspath gen)/wifi_ldpc_1944_r12.h
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.ldpc_rg \
	    --code 1944 --out $(abspath $@) )

$(CGRACC_WB_KB)/.emit_stamp: $(WLKB_CORE_SRCS) $(WLKB_EMIT_INCLUDED_SRCS) $(WC_HDR) \
                             $(WLKB_TARGET_DIR)/model.yaml \
                             $(WLKB_TARGET_DIR)/emitter.py \
                             $(WLKB_EMIT_CC_SRCS) FORCE
	@mkdir -p $(CGRACC_WB_KB)
	@sig=$$( { echo '$(WLKB_EMIT_ENV) $(WLKB_EMIT_ARGS)'; \
	    sha256sum $(WLKB_CORE_SRCS) $(WLKB_EMIT_INCLUDED_SRCS) $(WC_HDR) $(WLKB_TARGET_DIR)/model.yaml $(WLKB_TARGET_DIR)/emitter.py $(WLKB_EMIT_CC_SRCS) 2>/dev/null | sha256sum | cut -d' ' -f1; \
	    find ../../../cgracc/cgracc -name '*.py' -type f -print0 | sort -z | xargs -0 sha256sum | sha256sum | cut -d' ' -f1; } ); \
	 printf '%s\n' "$$sig" > $@.new; \
	 if cmp -s $@.new $@; then rm -f $@.new; echo "[wlkb] emit stamp 未变，跳过 emit"; else \
	   echo "[wlkb] emit 变，重新生成 $(CGRACC_WB_KB)（约 200 s）"; \
	   ( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. $(WLKB_EMIT_ENV) python3 -m cgracc $(WLKB_EMIT_ARGS) ) \
	     || { rm -f $@.new; exit 1; }; \
	   mv $@.new $@; fi
	$(WLKB_EMIT_LANDED)

# 前置门：毫秒级的"桩调用序列是否符合 RTL 硬件契约"静态检查。
# 放在编译之后、仿真之前——序列不合形状就别浪费一次 Verilator 运行。
.PHONY: cgra-stubs-kb cgra-stubs-tiled
cgra-stubs-kb: $(CGRACC_WB_KB)/.emit_stamp
	@python3 ../../../cgracc/tools/check_stub_contract.py $(CGRACC_WB_KB)
	@python3 -c 'import json,sys; m=json.load(open("$(CGRACC_WB_KB)/manifest.json")); n=[k["name"] for k in m]; \
	  want=["crc24_parity","crc24_step","crc24_tail","crc24b_step","crc24b_tail"]; \
	  miss=[w for w in want if w not in n]; \
	  sys.exit("[wlkb] FAIL manifest 缺少内核: %s"%miss) if miss else \
	  print("[wlkb] manifest OK: %d kernels = %s"%(len(n), ",".join(n)))'

cgra-stubs-tiled: $(CGRACC_WB_KB)/.emit_stamp
	@python3 ../../../cgracc/tools/check_stub_contract.py $(CGRACC_WB_KB) --allow-merged-run
	@python3 -c 'import json,sys; m=json.load(open("$(CGRACC_WB_KB)/manifest.json")); n=[k["name"] for k in m]; \
	  want=["crc24_parity","crc24_step","crc24_tail","crc24b_step","crc24b_tail", \
	        "wl_llr_clip_64_blk","wl_scr_llr_64_blk","wl_scr_xor_64_blk", \
	        "wl_tslice_scrllr16","wl_tslice_ldpc6", \
	        "wl_tslice_ldpcst4","wl_tslice_ldpcst4_b","wl_tslice_ldpcst2_c", \
        "wl_tslice_ldpcap4","wl_tslice_ldpcap4_b","wl_tslice_ldpcap2_c", \
        "wl_tslice_ldpcmerge_ab","wl_tslice_ldpcmerge_abc", \
        "wl_tslice_fft8","wl_tslice_fir8","wl_tslice_viterbi_acs"]; \
	  miss=[w for w in want if w not in n]; \
	  sys.exit("[wlkb] FAIL manifest 缺少内核: %s"%miss) if miss else \
	  print("[wlkb] tiled manifest OK: %d kernels = %s"%(len(n), ",".join(n)))'

# ---- host 参考 / golden 生成器（同一份 bench 源，链变体真实 C 内核）----
# 静态模式规则：`%` 是 SEL，`$*` 直接进 -DWLKB_SEL，保证"文件名里的 SEL"与
# "编进去的 SEL"永远一致。
#
# 注意（2026-12 踩过）：GNU make 的**目标专属变量只在 recipe 里生效，不会
# 影响 prerequisite 列表**（prereq 在解析期就展开了）。所以这里不能用
# `wl_cgra_kb_golden: WLKB_SEL := 3` 去控制依赖名——必须把两个 SEL 的二进制
# 显式写成两个具名目标，golden 目标直接依赖自己那个名字。
$(BUILD)/wl_cgra_kbm_host_sel%: $(BENCH)/wl_cgra_kbm.c $(WLKB_CORE_SRCS) \
                                $(WC_HDR) $(WLKB_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(HOSTCC) -O2 -std=c11 -Wall -Wextra \
	    -ffp-contract=off -DWLKB_HOST -DWLKB_SEL=$* \
	    -I$(WC_INC_DIR) -I$(WC_CORE_DIR) \
	    $(BENCH)/wl_cgra_kbm.c $(WLKB_CORE_SRCS) -o $@

WLKB_HOST_SEL3 := $(BUILD)/wl_cgra_kbm_host_sel3
WLKB_HOST_SEL1 := $(BUILD)/wl_cgra_kbm_host_sel1

# golden 首行把"怎么生成、什么源、什么契约版本"钉死：改动即失效可查。
# golden 是**真实的文件目标**（不是 .PHONY 别名）：这样门禁读的是文件本身，
# 一旦文件被人改过，门外层不会"顺手重算一遍把漂移抹掉"——门才有能力发现
# golden 漂移。别名目标只是方便调用，永远依赖同名文件。
WLKB_GOLDEN_DIR := $(BENCH)/golden
WLKB_GOLDEN     := $(WLKB_GOLDEN_DIR)/wl_cgra_kb.txt
WLKB_GOLDEN_SMK := $(WLKB_GOLDEN_DIR)/wl_cgra_kb_smoke.txt

$(WLKB_GOLDEN): $(WLKB_HOST_SEL3)
	@mkdir -p $(WLKB_GOLDEN_DIR)
	@{ printf '# WLKB@1 golden  spec=schema1/nwords194  sel=3  cmd="make -C sw/soc wl_cgra_kb_golden"\n'; \
	   printf '# bench_sha256=%s\n' "$$(sha256sum $(BENCH)/wl_cgra_kbm.c | cut -d' ' -f1)"; \
	   printf '# wl_crc_sha256=%s\n' "$$(sha256sum $(WLKB_CORE_SRCS) | cut -d' ' -f1)"; \
	   printf '# cgracc_emit=%s\n' '$(CGRACC_WB_KB)'; \
	   $(WLKB_HOST_SEL3); } > $@
	@echo "[wlkb] golden 重算 -> $@ ($$(wc -l < $@) 行，含 4 行注释)"

$(WLKB_GOLDEN_SMK): $(WLKB_HOST_SEL1)
	@mkdir -p $(WLKB_GOLDEN_DIR)
	@{ printf '# WLKB@1 golden  spec=schema1/nwords194  sel=1  cmd="make -C sw/soc wl_cgra_kb_golden_smoke"\n'; \
	   printf '# bench_sha256=%s\n' "$$(sha256sum $(BENCH)/wl_cgra_kbm.c | cut -d' ' -f1)"; \
	   printf '# wl_crc_sha256=%s\n' "$$(sha256sum $(WLKB_CORE_SRCS) | cut -d' ' -f1)"; \
	   printf '# cgracc_emit=%s\n' '$(CGRACC_WB_KB)'; \
	   $(WLKB_HOST_SEL1); } > $@
	@echo "[wlkb] golden 重算 -> $@ (sel=1)"

.PHONY: wl_cgra_kbm_host wl_cgra_kb_golden wl_cgra_kb_golden_smoke
wl_cgra_kbm_host: $(WLKB_HOST_BIN)
wl_cgra_kb_golden: $(WLKB_GOLDEN)
wl_cgra_kb_golden_smoke: $(WLKB_GOLDEN_SMK)

# ---- SoC 镜像：变体核（弱） + cgracc 桩（强） + 目标运行时 ----
# `-DWL_CGRA_LEAF=1` 与既有 wlbench 混合构建同口径；`-fno-inline` 是硬要求：
# 放开内联会让 GCC 把叶核内联进 stub 调用点，弱符号替换就失效了
# （sw/soc/Makefile 头部记着"放开内联后 smoke 306/309"的实测）。
$(WLKB_CORE_OBJ): $(WLKB_CORE_SRCS) $(WC_HDR) $(WLKB_FLAGS_STAMP) | $(BUILD)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WC_INC_DIR) -I$(WC_CORE_DIR) \
	    -DWL_CGRA_LEAF=1 -fno-inline -c $< -o $@

# local 符号必须先 globalize 才能 weaken；对已全局符号幂等。两步都做。
$(WLKB_CORE_HOBJ): $(WLKB_CORE_OBJ) $(CGRACC_WB_KB)/partition.mk
	cp $< $@
	@test -n "$(CGRACC_WEAK_KB)" || { \
	   echo "缺少 $(CGRACC_WB_KB)/partition.mk 的 CGRACC_WEAK" >&2; exit 1; }
	@for s in $(CGRACC_WEAK_KB); do \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=$$s $@ || exit 1; \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=$$s $@ || exit 1; \
	done

$(WLKB_STUB_OBJ): $(CGRACC_WB_KB)/host_stubs.c $(CGRACC_WB_KB)/kernels.h \
                  $(CGRACC_WB_KB)/cgracc_target.h $(CGRACC_WB_KB)/partition.mk \
                  $(CGRACC_WB_KB)/.emit_stamp
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(WLKB_OBJ): $(BENCH)/wl_cgra_kbm.c ../include/perf.h $(WLKB_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DWLKB_HAS_STUBS -DWLKB_SEL=$(WLKB_SEL) \
	    -c $< -o $@

# 链接：与 wlbench_bm 同款（link_wlbench.ld 保证 .bss 不撞结果区）。
# 不链 wlbench.o / wl_phy.o / wl_state ⇒ .bss 只有 bench 自己的几十字节，
# 所以 `WL_BSS_CLEAR` 保持默认 1，start.S 的 64B 清零只跑几十拍。
$(WLKB_ELF): start.S link_wlbench.ld $(WLKB_OBJ) $(WLKB_CORE_HOBJ) \
             $(WLKB_STUB_OBJ) $(WLKB_TARGET_OBJ)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WLKB_OBJ) $(WLKB_CORE_HOBJ) $(WLKB_STUB_OBJ) $(WLKB_TARGET_OBJ) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_cgra_kbm.dis

$(WLKB_BIN): $(WLKB_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_cgra_kbm
wl_cgra_kbm: $(WLKB_BIN)

# ---- 产物级断言：弱/强配对 + .bss < 4 KB + 微码真在镜像里 ----
# 这三条是"通道没被悄悄改坏"的机器化证据：
#   1) 5 个核在 *.host.o 里是 W、在 host_stubs.o 里是 T ⇒ 弱符号替换生效；
#   2) .bss < 4 KB ⇒ 没有把 wl_state 那类 MB 级结构链进来（R4）；
#   3) 微码符号在镜像的 .rodata 里 ⇒ 阵列真的会收到程序，不是空跑。
WLKB_BSS_MAX := 4096
.PHONY: wl_cgra_kb_sym
wl_cgra_kb_sym: $(WLKB_ELF) $(WLKB_CORE_HOBJ) $(WLKB_STUB_OBJ)
	@set -e; \
	for s in $(CGRACC_WEAK_KB); do \
	  a=$$(env -u LD_LIBRARY_PATH $(NM) $(WLKB_CORE_HOBJ) 2>/dev/null | awk -v s=$$s '$$3==s{print $$2}'); \
	  b=$$(env -u LD_LIBRARY_PATH $(NM) $(WLKB_STUB_OBJ) 2>/dev/null | awk -v s=$$s '$$3==s{print $$2}'); \
	  test "$$a" = "W" || { echo "[wlkb] FAIL $$s 在 $(WLKB_CORE_HOBJ) 不是弱符号（$$a）" >&2; exit 1; }; \
	  test "$$b" = "T" || { echo "[wlkb] FAIL $$s 在 $(WLKB_STUB_OBJ) 不是强符号（$$b）" >&2; exit 1; }; \
	  echo "[wlkb] sym OK  $$s: host.o=$$a  stubs.o=$$b"; \
	done; \
	bss=$$(env -u LD_LIBRARY_PATH $(SIZE) -A $(WLKB_ELF) | awk '$$1==".bss"{print $$2}'); \
	test -n "$$bss" || { echo "[wlkb] FAIL 找不到 .bss" >&2; exit 1; }; \
	test $$bss -lt $(WLKB_BSS_MAX) || { echo "[wlkb] FAIL .bss=$$bss >= $(WLKB_BSS_MAX)（R4：别把 MB 级结构链进来）" >&2; exit 1; }; \
	echo "[wlkb] size OK .bss=$$bss B (< $(WLKB_BSS_MAX))"; \
	ro=$$(env -u LD_LIBRARY_PATH $(SIZE) -A $(WLKB_ELF) | awk '$$1==".rodata"{print $$2}'); \
	test -n "$$ro" || { echo "[wlkb] FAIL 找不到 .rodata" >&2; exit 1; }; \
	test $$ro -gt 20000 || { echo "[wlkb] FAIL .rodata=$$ro 太小，微码没进镜像" >&2; exit 1; }; \
	n=$$(env -u LD_LIBRARY_PATH $(NM) $(WLKB_ELF) | grep -c -E ' [rR] crc24(b)?_(step|tail|parity)_prog$$' || true); \
	test $$n -ge 5 || { echo "[wlkb] FAIL 镜像里只找到 $$n 个微码符号（需 5）" >&2; exit 1; }; \
	echo "[wlkb] rodata OK $$ro B, 微码符号 $$n/5"

# ============================================================================
# wlbench_cgra 的 LDPC 层核 → CGRA 通道（契约 WLLB@1，64 字）
#
# 与上面 WLKB（CRC 块核）的分工：WLKB 走最窄的同步标量通道；本通道走
# **2D 搬运 + 双页视图 + 常驻常量 + 硬件循环**那一整套——也就是 42 层 LDPC
# compact 的桩形状。这套 HAL 此前 RTL 侧没有实现，是"VP 能沉 47 核、SoC 只沉
# 5 核"的直接原因（见 compiler/targets/gpcp_4x4/runtime/cgracc_target.c 的
# 2D/异步/视图 HAL 注释）。
#
# emit 复用 VP 已生成的那一套（$(WLLB_GEN)）：42 层 LDPC 的 emit 需要
# per-kernel extra_args（--outline-inwords 1536/1920、--dma2d 80:96:2），这些
# 在 vp/tools/selected_sinkable.json 里已配好并由 gen_mixed.sh 透传。在这里
# 重造一份等于维护两套口径，必然漂移。
#
# 选层：默认 layer 18（DEG=4、data 768 + 常量 10 = 778 字），现有 RTL 单页
# 1024 字装得下，所以本通道**不需要先扩 spad**。换到更大层（layer 0..3 需
# 1930 字）必须先做 spad 每页 1024→2048 的扩容（见 docs 与任务记录）。
# ============================================================================
WLLB_GEN        ?= ../../../vp/build/cgra-gen
WLLB_LAYER      ?= 18
WLLB_EXTRA_DEFS ?=
WLLB_BUILD      := $(BUILD)
WLLB_OBJ        := $(WLLB_BUILD)/wl_ldpc_kbm.o
WLLB_HOST_OBJ   := $(WLLB_BUILD)/wl_ldpc_kbm_host.o
WLLB_STUB_OBJ   := $(WLLB_BUILD)/wl_ldpc_stubs.o
WLLB_TARGET_OBJ := $(WLLB_BUILD)/cgracc_target_ldpc.o
WLLB_HOSTBUF_OBJ:= $(WLLB_BUILD)/wl_ldpc_c42host.o
WLLB_KERN_OBJ   := $(WLLB_BUILD)/wl_ldpc_c42kern.o
WLLB_ELF        := $(WLLB_BUILD)/wl_ldpc_kbm.elf
WLLB_BIN        := $(WLLB_BUILD)/wl_ldpc_kbm.bin
WLLB_HOST_BIN   := $(WLLB_BUILD)/wl_ldpc_kbm_host
WLLB_GOLDEN_DIR := $(BENCH)/golden
WLLB_GOLDEN     := $(WLLB_GOLDEN_DIR)/wl_ldpc_kb.txt

# 桩对象：从 VP 的 emit 产物编（同一份 host_stubs.c，42 层全在）
$(WLLB_STUB_OBJ): $(WLLB_GEN)/host_stubs.c $(WLLB_GEN)/kernels.h \
                  $(WLLB_GEN)/cgracc_target.h $(WLLB_GEN)/partition.mk
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WLLB_GEN) -c $< -o $@

# 目标运行时（HAL）：独立编一份，避免与 WLKB 的 CGRACC_WB 头混
$(WLLB_TARGET_OBJ): ../../compiler/targets/gpcp_4x4/runtime/cgracc_target.c \
                    ../include/gpcp_cgra.h ../include/gpcp_cgra_rt.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WLLB_GEN) -c $< -o $@

# host 视图包装（pack/unpack）：SoC 侧走非 REF 分支（调 cgracc 桩）
$(WLLB_HOSTBUF_OBJ): $(WB_CGRA)/core/wl_ldpc_cgra_compact42_host.c $(WC_HDR)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WC_INC_DIR) -I$(WC_CORE_DIR) \
	    -DWL_CGRA_LEAF=1 -fno-inline -c $< -o $@

# 真实 C 层核（弱符号，被桩接管）
# 必须先 globalize 再 weaken：wl_ldpc_cgra_compact42.c 里这些层核是普通全局
# 符号（不是 local），直接 --weaken-symbol 也有效，但两步都做是幂等的，且与
# WLKB 通道的口径一致。弱化名单从 VP emit 的 partition.mk 读（不硬编码 42 个
# 名字——层数以后会变）。
WLLB_KERN_WEAK := $(shell sed -n 's/^CGRACC_WEAK := //p' $(WLLB_GEN)/partition.mk 2>/dev/null)
$(WLLB_KERN_OBJ): $(WB_CGRA)/core/wl_ldpc_cgra_compact42.c $(WC_HDR)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WC_INC_DIR) -I$(WC_CORE_DIR) \
	    -DWL_CGRA_LEAF=1 -fno-inline -c $< -o $@
	@for s in $(WLLB_KERN_WEAK); do \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=$$s $@ 2>/dev/null || true; \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=$$s $@ 2>/dev/null || true; \
	done

$(WLLB_OBJ): $(BENCH)/wl_ldpc_kbm.c ../include/perf.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DWLLB_HAS_STUBS \
	    -DWLLB_LAYER=$(WLLB_LAYER) $(WLLB_EXTRA_DEFS) \
	    -I$(WC_INC_DIR) -I$(WC_CORE_DIR) -c $< -o $@

$(WLLB_ELF): start.S link_wlbench.ld $(WLLB_OBJ) $(WLLB_HOSTBUF_OBJ) \
             $(WLLB_KERN_OBJ) $(WLLB_STUB_OBJ) $(WLLB_TARGET_OBJ)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WLLB_OBJ) $(WLLB_HOSTBUF_OBJ) $(WLLB_KERN_OBJ) \
	    $(WLLB_STUB_OBJ) $(WLLB_TARGET_OBJ) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(WLLB_BUILD)/wl_ldpc_kbm.dis

$(WLLB_BIN): $(WLLB_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

# host 参考：同一份 bench 源 + REF 宏走真实 C 核（不链桩）
$(WLLB_HOST_OBJ): $(BENCH)/wl_ldpc_kbm.c
	env -u LD_LIBRARY_PATH $(HOSTCC) -O2 -std=c11 -Wall -Wextra -ffp-contract=off \
	    -DWLLB_HOST -DWL_LDPC_COMPACT_HOST_REF -DWLLB_LAYER=$(WLLB_LAYER) \
	    -I$(WC_INC_DIR) -I$(WC_CORE_DIR) -c $< -o $@

$(WLLB_HOST_BIN): $(WLLB_HOST_OBJ)
	env -u LD_LIBRARY_PATH $(HOSTCC) -O2 -std=c11 -Wall -Wextra -ffp-contract=off \
	    -DWLLB_HOST -DWL_LDPC_COMPACT_HOST_REF -DWLLB_LAYER=$(WLLB_LAYER) \
	    -I$(WC_INC_DIR) -I$(WC_CORE_DIR) \
	    $(BENCH)/wl_ldpc_kbm.c $(WB_CGRA)/core/wl_ldpc_cgra_compact42_host.c \
	    $(WB_CGRA)/core/wl_ldpc_cgra_compact42.c $(WB_CGRA)/core/wl_ldpc_cgra.c \
	    $(WB_CGRA)/core/wl_fixed.c $(WB_CGRA)/core/wl_ldpc.c -o $@

$(WLLB_GOLDEN): $(WLLB_HOST_BIN)
	@mkdir -p $(WLLB_GOLDEN_DIR)
	@{ printf '# WLLB@1 golden  layer=%s  cmd="make -C sw/soc wl_ldpc_kb_golden"\n' \
	     '$(WLLB_LAYER)'; \
	   printf '# bench_sha256=%s\n' "$$(sha256sum $(BENCH)/wl_ldpc_kbm.c | cut -d' ' -f1)"; \
	   $(WLLB_HOST_BIN); } > $@
	@echo "[wllb] golden 重算 -> $@ ($$(wc -l < $@) 行)"

.PHONY: wl_ldpc_kbm wl_ldpc_kb_golden wl_ldpc_kb_sym

wl_ldpc_kbm: $(WLLB_BIN)

wl_ldpc_kb_golden: $(WLLB_GOLDEN)

# 产物断言：桩真的接管了该层 + 微码在镜像里
#
# 这里**没有** WLKB 那条 `.bss < 4 KB` 断言，原因是真实的结构差异，不是放宽：
# `wl_ldpc_cgra_compact42_host.c` 的 C-LDPC-ASYNC@1 实现给**每一层**都分配了
# 一份 `static int32_t l42_adata_L[DATA_WORDS(D)]`（42 层合计 ≈1.4 MB），因为
# launch/join 要跨调用保存 in-flight 的 data。这是变体核心源自己的设计，不是
# 本通道引入的；WLKB 通道能保持 4 KB 是因为它只链 `wl_crc.c`（无静态缓冲）。
# 断言改为"足够小以致于 SoC 的 32 MB RAM 装得下且清零不失控"，并显式记数值，
# 让它在报告里可见而不是被静默忽略。
WLLB_BSS_MAX := 2097152
wl_ldpc_kb_sym: $(WLLB_ELF)
	@set -e; \
	s=wl_ldpc_layer_$(WLLB_LAYER)_compact; \
	a=$$(env -u LD_LIBRARY_PATH $(NM) $(WLLB_KERN_OBJ) 2>/dev/null | awk -v s=$$s '$$3==s{print $$2}'); \
	b=$$(env -u LD_LIBRARY_PATH $(NM) $(WLLB_STUB_OBJ) 2>/dev/null | awk -v s=$$s '$$3==s{print $$2}'); \
	echo "[wllb] sym  $$s: kern.o=$$a  stubs.o=$$b"; \
	test "$$a" = "W" || { echo "[wllb] FAIL $$s 在真实核里不是弱符号（$$a）" >&2; exit 1; }; \
	test "$$b" = "T" || { echo "[wllb] FAIL $$s 在桩里不是强符号（$$b）" >&2; exit 1; }; \
	bss=$$(env -u LD_LIBRARY_PATH $(SIZE) -A $(WLLB_ELF) | awk '$$1==".bss"{print $$2}'); \
	test -n "$$bss" || { echo "[wllb] FAIL 找不到 .bss" >&2; exit 1; }; \
	test $$bss -lt $(WLLB_BSS_MAX) || { echo "[wllb] FAIL .bss=$$bss >= $(WLLB_BSS_MAX)" >&2; exit 1; }; \
	echo "[wllb] size OK .bss=$$bss B（42 层各一份 data 缓冲，见 Makefile 注释）"; \
	n=$$(env -u LD_LIBRARY_PATH $(NM) $(WLLB_ELF) | grep -c "wl_ldpc_layer_$(WLLB_LAYER)_compact_prog" || true); \
	test $$n -ge 1 || { echo "[wllb] FAIL 镜像里没有 layer $(WLLB_LAYER) 的微码" >&2; exit 1; }; \
	echo "[wllb] rodata OK 微码符号 $$n"

clean:
	rm -rf $(BUILD)

.PHONY: all clean rach

# slot scheduler: needs the trap vector (timer + PLIC) startup
$(BUILD)/slot_rtos.elf: slot_rtos.c start_irq.S link.ld | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start_irq.S $< -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/slot_rtos.dis

# slot-scheduled SSB: P0.2 sample-level chain driven by the CLINT slot timer
$(BUILD)/ssb_slot_bm.elf: ssb_slot_bm.c start_irq.S link.ld | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start_irq.S $< -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/ssb_slot_bm.dis
# P1 real-mapping SSB benchmark: needs the inverse rate-match LUT header
$(BUILD)/ssb_fid_bm.elf: ssb_fid_bm.c start.S link.ld ssb_stages.inc | $(BUILD)
	@mkdir -p $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I../../tools $(LDFLAGS) start.S $< -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/ssb_fid_bm.dis

# PDSCH full receive chain: needs the generated CN/BN microcode headers
$(BUILD)/pdsch_full_bm.elf: pdsch_cn_prog.h pdsch_bn_prog.h pdsch_stages.inc
# G2/B5 PDSCH self-loop: 收发两侧都在一个程序里（编码表 + CN/BN 微码 + FFT 镜像）
$(BUILD)/pdsch_loop_bm.elf: pdsch_cn_prog.h pdsch_bn_prog.h ../include/ldpc_enc_tables.h \
		fft_stage_prog.h fft_block_prog.h pdsch_stages.inc ldpc_enc_bg2_zc20_prog.h
$(BUILD)/pusch_bm.elf: pdsch_cn_prog.h pdsch_bn_prog.h pusch_stages.inc

# DFT-s-OFDM variant: 360-point IDFT deprecoding, integer Q20 table.
$(BUILD)/pusch_tp_bm.elf: pusch_bm.c start.S link.ld pusch_idft_tab.h pusch_stages.inc pdsch_cn_prog.h pdsch_bn_prog.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DTP $(LDFLAGS) start.S $(BENCH)/pusch_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/pusch_tp_bm.dis

# CSI-RS + CQI report (no LDPC, no DMA; FFT + 80-point LS estimate)
$(BUILD)/csi_bm.elf: csi_bm.c start.S link.ld csi_cqi_tab.h csi_stages.inc | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start.S $(BENCH)/csi_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/csi_bm.dis

# 2x2 MIMO channel estimation (two antennas, FDM pilots)
$(BUILD)/mimo_ce_bm.elf: mimo_ce_bm.c start.S link.ld | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start.S $(BENCH)/mimo_ce_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/mimo_ce_bm.dis

# 2x2 MMSE receiver (channel estimate + per-RE solve + hard bits)
$(BUILD)/mimo_bm.elf: mimo_bm.c start.S link.ld mmse_2x1_prog.h mimo_stages.inc | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start.S $(BENCH)/mimo_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/mimo_bm.dis

# HARQ: same full-chain source, compiled for two RV transmissions
$(BUILD)/pdsch_harq_bm.elf: pdsch_full_bm.c start.S link.ld pdsch_cn_prog.h pdsch_bn_prog.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DHARQ_TX=2 $(LDFLAGS) start.S $(BENCH)/pdsch_full_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/pdsch_harq_bm.dis

# P4 MCS-driven downlink: same full-chain source with 16QAM max-log demapping.
# Its own RESULT_BASE (0x80070000) is clear of .bss -- keep the rule complete.
$(BUILD)/pdsch_16qam_bm.elf: pdsch_full_bm.c start.S link.ld pdsch_cn_prog.h pdsch_bn_prog.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DQAM16 $(LDFLAGS) start.S $(BENCH)/pdsch_full_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/pdsch_16qam_bm.dis

# 64QAM variant of the same source; its RESULT_BASE is also 0x80070000.
$(BUILD)/pdsch_64qam_bm.elf: pdsch_full_bm.c start.S link.ld pdsch_cn_prog.h pdsch_bn_prog.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DQAM64 $(LDFLAGS) start.S $(BENCH)/pdsch_full_bm.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/pdsch_64qam_bm.dis

# PDCCH: inverse rate-matching LUTs are generated from the Python model
gen/pdcch_luts.h: ../../tools/gen/gen_pdcch_luts.py ../../tools/gen/gen_luts.py ../../tools/models/nr_pbch.py
	python3 ../../tools/gen/gen_pdcch_luts.py gen/pdcch_luts.h

$(BUILD)/pdcch_bm.elf: pdcch_luts.h polar_node_prog.h ssb_fft.inc ../include/gpcp_cgra.h

# G2/B4 PDCCH 自环：发射链（polar 9 级）+ fft4096 IFFT + 接收链（polar SC）
$(BUILD)/pdcch_loop_bm.elf: pdcch_luts.h polar_node_prog.h \
		polar_inword_s0_prog.h polar_inword_s1_prog.h polar_inword_s2_prog.h \
		polar_inword_s3_prog.h polar_inword_s4_prog.h \
		polar_word_d1_prog.h polar_word_d2_prog.h polar_word_d4_prog.h \
		polar_word_d8_prog.h fft_stage_prog.h fft_block_prog.h pdcch_stages.inc

# link-e2e: PDCCH (polar) + PDSCH (LDPC) fused in one run -- needs both LUT sets
$(BUILD)/link_e2e_bm.elf: pdcch_luts.h pdsch_cn_prog.h pdsch_bn_prog.h

# SIB1: same verified PDCCH+PDSCH source, compiled for the SI-RNTI case
$(BUILD)/sib1_bm.elf: link_e2e_bm.c start.S link.ld pdcch_luts.h pdsch_cn_prog.h pdsch_bn_prog.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -DSIB1 $(LDFLAGS) start.S $(BENCH)/link_e2e_bm.c -o $@
# PUCCH format 0: reuses the PRACH correlation microcode header
$(BUILD)/pucch_bm.elf: pucch_bm.c start.S link.ld prach_corr_prog.h zc_corr.inc | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start.S $(BENCH)/pucch_bm.c -o $@

# 真实 kernel tile：由 L1/L2 编译器生成（mmse_2x1 供 run-mimo 的 b = H^H y）
gen/mmse_2x1_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/rule_map.py ../../cgra/tools/bank_alloc.py ../../cgra/kernels/mmse_2x1.yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/mmse_2x1.yaml

gen/fft_butterfly_prog.h: ../../cgra/tools/gen_kernel_prog.py ../../cgra/tools/rule_map.py ../../cgra/tools/bank_alloc.py ../../cgra/kernels/fft_butterfly.yaml
	python3 ../../cgra/tools/gen_kernel_prog.py --spec ../../cgra/kernels/fft_butterfly.yaml

# Turbo 粗粒度微码：一次生成 4 张镜像 + 1 张 spad 布局表（cgra/tools/turbo_seq.py）。
gen/turbo_seq_map.h gen/turbo_fwd32_prog.h gen/turbo_fwd11_prog.h gen/turbo_bwd32_prog.h gen/turbo_bwd11_prog.h &: ../../cgra/tools/turbo_seq.py
	python3 ../../cgra/tools/turbo_seq.py

# 4096 点 base-4 位反序常量表（ssb_fft.inc 的 rev4 查表）。
gen/rev4_lut.h: ../../cgra/tools/gen_rev4_lut.py
	python3 ../../cgra/tools/gen_rev4_lut.py

$(BUILD)/mimo_bm.elf: mmse_2x1_prog.h mimo_stages.inc

# ---- docs/protocols/README.md：协议基准（场景 -> plan.h -> 通用运行器）------------------------
# plan.h / stimulus.bin / golden.json 全部由 proto/emit.py 生成；-I 指向场景目录，
# 所以换场景只改 PROTO，不会把上一个场景的计划混进来。
PROTO     ?= nr_pdcch
PROTO_DIR := ../../build/proto/$(PROTO)
# PROTO_CPU=1 编出同一场景的"全 CPU"对照路径（-DPROTO_CPU_ONLY，docs/performance/README.md）
PROTO_CPU ?= 0
ifeq ($(PROTO_CPU),1)
PROTO_FLAGS := -DPROTO_CPU_ONLY
PROTO_SUF   := _cpu
else
PROTO_FLAGS :=
PROTO_SUF   :=
endif

proto: $(BUILD)/proto_runner_$(PROTO)$(PROTO_SUF).bin

# BG2 派生表（decode/encode 共用的常量头）：由 ldpc_bg2.h 生成。改了基图必须重跑。
gen/pdsch_bg2_tables.h: ../../tools/gen/gen_pdsch_bg2_tables.py ../include/ldpc_bg2.h
	python3 ../../tools/gen/gen_pdsch_bg2_tables.py

$(PROTO_DIR)/plan.h: ../../proto/emit.py ../../proto/models/$(PROTO).py \
		../../proto/compile.py ../../proto/lower.py ../../proto/hll.py \
		../../proto/scenarios/$(PROTO).py
	python3 ../../proto/compile.py --scenario $(PROTO)
	python3 ../../proto/emit.py --scenario $(PROTO)

$(BUILD)/proto_runner_$(PROTO)$(PROTO_SUF).elf: proto_runner.c start.S link.ld \
		$(PROTO_DIR)/plan.h $(PROTO)_ops.inc \
		pdcch_luts.h polar_node_prog.h \
		polar_inword_s0_prog.h polar_inword_s1_prog.h polar_inword_s2_prog.h \
		polar_inword_s3_prog.h polar_inword_s4_prog.h \
		polar_word_d1_prog.h polar_word_d2_prog.h polar_word_d4_prog.h \
		polar_word_d8_prog.h pdsch_cn_prog.h pdsch_bn_prog.h \
		../include/ldpc_bg2.h ../include/ldpc_enc_tables.h csi_cqi_tab.h \
		../include/perf.h ../include/gpcp_ring.h ../include/gpcp_desc64.h \
		ldpc_enc.inc pdsch_stages.inc pdsch_qam_rx_ops.inc pdcch_stages.inc csi_stages.inc zc_corr.inc mimo_stages.inc \
		ssb_stages.inc lte_stages.inc pdsch_harq_stages.inc \
		lte_ul_stages.inc lte_ul_dft200_tab.h lte_cell_stages.inc lte_pss_tab.h \
		wifi_stages.inc wifi_cos256_tab.h wifi_ldpc_648_r12.h \
		pusch_stages.inc fft_cpu.inc dft_bluestein.inc dft_bluestein_tab.h \
		turbo_seq_map.h turbo_fwd32_prog.h turbo_fwd11_prog.h \
		turbo_bwd32_prog.h turbo_bwd11_prog.h \
		prach_corr_prog.h prach_corr_layout.h mmse_2x1_prog.h ssb_fft.inc rev4_lut.h \
		pss_corr_prog.h pss_corr_layout.h ../../tools/ssb_fid_luts.h \
		fft_stage_prog.h fft_block_prog.h ldpc_enc_bg2_zc20_prog.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(PROTO_FLAGS) -I$(PROTO_DIR) -I../../tools \
		-DPROTO_OPS_INC='"$(PROTO)_ops.inc"' $(LDFLAGS) \
		start.S $(BENCH)/proto_runner.c -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/proto_runner_$(PROTO)$(PROTO_SUF).dis

# 802.11 R1/2 基图的 C 头文件由 tools/models/wifi_ldpc.py 生成（单一真相）。
gen/wifi_ldpc_648_r12.h: ../../tools/models/wifi_ldpc.py
	python3 ../../tools/models/wifi_ldpc.py dump-h $@

gen/wifi_ldpc_1296_r12.h: ../../tools/models/wifi_ldpc.py
	python3 ../../tools/models/wifi_ldpc.py dump-h $@ --code 1296

gen/wifi_ldpc_1944_r12.h: ../../tools/models/wifi_ldpc.py
	python3 ../../tools/models/wifi_ldpc.py dump-h $@ --code 1944

.PHONY: proto

# ============================================================================
# wl_diag_bm —— **纯诊断**镜像（不进任何门禁，删掉本节即完全退出）
#
# 目的：把 wlbench smoke 的三字差异（phy_raw_ber / phy_post_ber / phy_evm_mdb）
# 定位到具体链路级。源在 ../../../tmp/wl_diag.c（同一份源码另有 host 分支），
# job 表由 host 侧生成到 ../../../tmp/wl_diag_jobs.h（位模式精确）。
#
# 与 wlbench_bm 的差异：**不链** host_stubs/cgracc_target（走 CPU CRC），
# 也不跑 MAC —— 只按 job 表逐条调 wl_phy_link，因此镜像小、仿真秒级。
# 结果写到 0x81F00000（64 位字，见 wl_diag.c 的 DIAG_BASE），
# 不碰 0x81E00000 的 v5 结果区，任何既有门禁读到的字都不受影响。
# ============================================================================
WLDIAG_DIR  ?= ../../../tmp
WLDIAG_ELF  := $(BUILD)/wl_diag_bm.elf
WLDIAG_BIN  := $(BUILD)/wl_diag_bm.bin

# WLDIAG_REC=1：record 模式（抓 DUT 自己算出的 job 参数 + 聚合统计）；
# WLDIAG_REC=0：replay 模式（按 wl_diag_jobs.h 逐条重跑并抓检查点）。
WLDIAG_REC  ?= 0
WLDIAG_DEFS := -DWLDIAG_REC=$(WLDIAG_REC)

$(BUILD)/wl_diag_bm.o: $(WLDIAG_DIR)/wl_diag.c $(WLBENCH)/include/wlbench.h \
                       $(WLBENCH)/include/wl_phy.h $(WB_CORE_DIR)/wl_math.h \
                       $(WL_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(WLDIAG_DEFS) \
	    -I$(WLBENCH)/include -I$(WB_CORE_DIR) -I$(WLDIAG_DIR) -c $< -o $@

# WLDIAG_STUB=1：与 wlbench_bm 完全同款链接（CRC 走 CGRA 桩）——
# 用来把"CRC 通道"这一个变量单独切出来做 A/B；0 = 纯 CPU CRC（= host 参考路径）。
WLDIAG_STUB ?= 0
ifeq ($(WLDIAG_STUB),1)
WLDIAG_CORE_OBJ := $(BUILD)/wlbench.host.o
WLDIAG_EXTRA_OBJ := $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o
else
WLDIAG_CORE_OBJ := $(BUILD)/wlbench.o
WLDIAG_EXTRA_OBJ :=
endif

$(WLDIAG_ELF): $(BUILD)/wl_diag_bm.o $(WLDIAG_CORE_OBJ) $(WL_PHY_OBJ) $(WL_ZERO_OBJ) \
               $(WLDIAG_EXTRA_OBJ) start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wl_diag_bm.o $(WLDIAG_CORE_OBJ) $(WL_PHY_OBJ) $(WL_ZERO_OBJ) \
	    $(WLDIAG_EXTRA_OBJ) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_diag_bm.dis

.PHONY: wl_diag_bm
wl_diag_bm: $(WLDIAG_BIN)

# CRC24/CRC24B 通道对照探针（纯诊断，不进任何门禁）：CPU CRC 版 / CGRA 桩版
# 两个镜像跑同一份整数比特流，dump 出来逐字 diff，判定 CRC 通道是否等价。
WLCRC_DIR   ?= ../../../tmp
$(BUILD)/wl_crc_probe.o: $(WLCRC_DIR)/wl_crc_probe.c $(WLBENCH)/include/wl_phy.h \
                         $(WL_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WLBENCH)/include -c $< -o $@

$(BUILD)/wl_crc_probe_cpu.elf: $(BUILD)/wl_crc_probe.o $(BUILD)/wlbench.o \
                               $(WL_PHY_OBJ) $(WL_ZERO_OBJ) start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wl_crc_probe.o $(BUILD)/wlbench.o $(WL_PHY_OBJ) $(WL_ZERO_OBJ) -o $@

$(BUILD)/wl_crc_probe_cgra.elf: $(BUILD)/wl_crc_probe.o $(BUILD)/wlbench.host.o \
                                $(WL_PHY_OBJ) $(WL_ZERO_OBJ) \
                                $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o \
                                start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wl_crc_probe.o $(BUILD)/wlbench.host.o $(WL_PHY_OBJ) \
	    $(WL_ZERO_OBJ) $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o -o $@

.PHONY: wl_crc_probe
wl_crc_probe: $(BUILD)/wl_crc_probe_cpu.bin $(BUILD)/wl_crc_probe_cgra.bin

# CGRA 内核级 spad 快照探针（纯诊断，不进任何门禁）：绕开自动生成的桩，
# 直接调 HAL，把 crc24b_step 在真 RTL 上的 spad 中间状态 dump 出来，
# 与编译器自带 IMEM 模型逐字对拍（定位到具体 spad 地址/指令）。
WLSPAD_DIR ?= ../../../tmp
$(BUILD)/wl_cgra_spad_probe.o: $(WLSPAD_DIR)/wl_cgra_spad_probe.c \
                                $(CGRACC_WB)/kernels.h $(CGRACC_WB)/cgracc_target.h \
                                $(WL_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(CGRACC_WB) -c $< -o $@

$(BUILD)/wl_cgra_spad_probe.elf: $(BUILD)/wl_cgra_spad_probe.o \
                                 $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o \
                                 start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wl_cgra_spad_probe.o $(BUILD)/wlbench_stubs.o \
	    $(BUILD)/cgracc_target.o -o $@

.PHONY: wl_cgra_spad_probe
wl_cgra_spad_probe: $(BUILD)/wl_cgra_spad_probe.bin

# crc24b_step 历史依赖判定探针（纯诊断，不进任何门禁）：只用产品桩，
# 2 字 MMIO 读写，比较"第一次调用 / 夹过 CRC24A、CRC24B 之后"的结果。
WLHIST_DIR ?= ../../../tmp
$(BUILD)/wl_cgra_hist_probe.o: $(WLHIST_DIR)/wl_cgra_hist_probe.c \
                                $(WLBENCH)/include/wl_phy.h $(WL_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(WLBENCH)/include -c $< -o $@

$(BUILD)/wl_cgra_hist_probe_cpu.elf: $(BUILD)/wl_cgra_hist_probe.o $(BUILD)/wlbench.o \
                                     $(WL_PHY_OBJ) $(WL_ZERO_OBJ) start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wl_cgra_hist_probe.o $(BUILD)/wlbench.o $(WL_PHY_OBJ) \
	    $(WL_ZERO_OBJ) -o $@

$(BUILD)/wl_cgra_hist_probe_cgra.elf: $(BUILD)/wl_cgra_hist_probe.o $(BUILD)/wlbench.host.o \
                                      $(WL_PHY_OBJ) $(WL_ZERO_OBJ) \
                                      $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o \
                                      start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wl_cgra_hist_probe.o $(BUILD)/wlbench.host.o $(WL_PHY_OBJ) \
	    $(WL_ZERO_OBJ) $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o -o $@

.PHONY: wl_cgra_hist_probe
wl_cgra_hist_probe: $(BUILD)/wl_cgra_hist_probe_cpu.bin $(BUILD)/wl_cgra_hist_probe_cgra.bin

# 读回关键 spad 字（纯诊断，不进任何门禁）：验证"某条 ST 是否落地"。
$(BUILD)/wl_cgra_word_probe.o: $(WLSPAD_DIR)/wl_cgra_word_probe.c \
                               $(CGRACC_WB)/cgracc_target.h $(WL_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I$(CGRACC_WB) -c $< -o $@

$(BUILD)/wl_cgra_word_probe.elf: $(BUILD)/wl_cgra_word_probe.o \
                                 $(BUILD)/wlbench_stubs.o $(BUILD)/cgracc_target.o \
                                 start.S link_wlbench.ld
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BUILD)/wl_cgra_word_probe.o $(BUILD)/wlbench_stubs.o \
	    $(BUILD)/cgracc_target.o -o $@

.PHONY: wl_cgra_word_probe
wl_cgra_word_probe: $(BUILD)/wl_cgra_word_probe.bin

# ============================================================================
# wlbench_cgra 变体整链 smoke → CGRA CRC 桩（B0@1）
#
# **纯新增**：本节的变量/目标/规则不被既有 `wlbench_bm` / WLKB 通道引用；
# rm 掉本节即完全退出本通道。
#
# 与主链 `wlbench_bm`（主仓 wlbench core + wb_mixed）的区别：
#   - core 换成 `wlbench_cgra/core` 全部 17 个源（C-BLK@1 叶核编排）；
#   - emit 目录换成 `cgracc/build/wb_cgra_soc`（变体 wl_crc.c 的 5 个 CRC 核）；
#   - 弱化名单 = emit 的 5 个 CRC + 两个清零原语（wl_memzero / ph_zero，
#     由 bench/wl_fast_zero.c 强符号接管——12 MB .bss + 3 MB PHY ctx 在
#     WT D-cache 上逐字节清零会多花 ~50M 拍，超出 3e7 门限）。
# B0 口径：**只有 CRC 下沉**；MMSE/demap/FFT/LDPC 保持 CPU double/int，
# 因此 309 字 v5 结果必须与变体 golden 逐字一致（无容差）。
#
# ⚠ include 顺序：变体 core 的 `wlbench.h` 在 `$(WCC_INC_DIR)`，与主仓
# `wlbench/include/wlbench.h` **同名但不同布局**。绝对不能复用含
# `-I../../../wlbench/include` 的全局 CFLAGS（会先命中主仓头 → 结构体错位
# 且不报错），所以本节用独立的 `WCC_CFLAGS`，只给变体路径。
# ============================================================================
WCC_DIR        ?= ../../../wlbench_cgra
WCC_CORE_DIR   := $(WCC_DIR)/core
WCC_INC_DIR    := $(WCC_DIR)/include
WCC_HDR        := $(wildcard $(WCC_INC_DIR)/*.h) $(wildcard $(WCC_CORE_DIR)/*.h) \
                  $(WC_CORE_DIR)/wl_tslice_scrllr.inc \
                  $(WC_CORE_DIR)/wl_tslice_map.inc
# 与 wlbench_cgra/Makefile 的 CORE_SRC 同一清单（17 个，不含 wl_heavy /
# wl_phy_fixed —— 它们不在变体 default 主链路内）。
WCC_CORE_SRCS  := $(WCC_CORE_DIR)/wl_config.c $(WCC_CORE_DIR)/wl_rng.c \
                  $(WCC_CORE_DIR)/wl_channel.c $(WCC_CORE_DIR)/wl_mac.c \
                  $(WCC_CORE_DIR)/wl_result.c $(WCC_CORE_DIR)/wl_bench.c \
                  $(WCC_CORE_DIR)/wl_crc.c $(WCC_CORE_DIR)/wl_ldpc.c \
                  $(WCC_CORE_DIR)/wl_phy.c $(WCC_CORE_DIR)/wl_fixed.c \
                  $(WCC_CORE_DIR)/wl_fft_cgra.c $(WCC_CORE_DIR)/wl_ldpc_cgra.c \
                  $(WCC_CORE_DIR)/wl_mmse_cgra.c $(WCC_CORE_DIR)/wl_demap_cgra.c \
                  $(WCC_CORE_DIR)/wl_fft_blk.c $(WCC_CORE_DIR)/wl_scalar_blk.c \
                  $(WCC_CORE_DIR)/wl_map_blk.c $(WCC_CORE_DIR)/wl_bitops.c \
                  $(WCC_CORE_DIR)/wl_bitops_blk.c \
                  $(WCC_CORE_DIR)/wl_viterbi.c $(WCC_CORE_DIR)/wl_viterbi_blk.c \
                  $(WCC_CORE_DIR)/wl_tslice.c
WCC_CORE_OBJS  := $(WCC_CORE_SRCS:$(WCC_CORE_DIR)/%.c=$(BUILD)/wcccore/%.o)

# 编译口径 = 变体 host（-O2 -std=c11 -ffp-contract=off）+ 裸机三件套 + 叶核/不内联。
# -fno-inline 是弱符号替换的硬要求（放开内联后 GCC 会把 CRC 调用点内联展开，
# 桩就接管不到；与主链 Makefile:284-289 的实测结论同源）。
WCC_CFLAGS := $(ARCH) -O2 -std=c11 -Wall -Wextra -Wpedantic \
              -ffreestanding -fno-builtin -fno-pie -nostdlib -nostartfiles \
              -ffp-contract=off -I$(WCC_INC_DIR) -I$(WCC_CORE_DIR) -I../include               -I$(abspath $(CGRACC_WB_KB))
ifeq ($(WL_BSS_CLEAR),0)
WCC_CFLAGS += -DWL_NO_BSS_CLEAR
endif
# tiled 构建的算子路径开关：wl_bitops.c 在 WL_CGRA_TILED 下把整向量算子切成
# 64 元素块核调 tiled stub（共享构建不定义该宏，原实现不变）。
ifeq ($(WCC_TILED),1)
WCC_CFLAGS += -DWL_CGRA_TILED=1 -DWL_TSLICE_CPU_ALIAS=1
# 1 PRB（n_fft=64）的 TX IFFT / RX FFT 走 tiled FFT8 两级定点路径（新契约：见
# wlbench_cgra_tiled_fx 门禁；旧 double golden 不再逐字匹配，由容差门禁核验）。
WCC_CFLAGS += -DWL_PHY_FX_FFT=1
# C10：TX FFT64 输出走 4 KiB scratch + 内部 DMA（WL_TX_SCR_DMA=0 回退原版 WT store）
WCC_CFLAGS += $(if $(filter 0,$(WL_TX_SCR_DMA)),-DWL_TX_SCR_DMA=0,-DWL_TX_SCR_DMA=1)
endif
# 整链分段 profile（wl_phy.c PROF_MARK + bench 外层三段）：独立 BUILD 目录使用。
ifeq ($(WL_PROFILE),1)
WCC_CFLAGS += -DWL_PROFILE=1
endif
# LDPC 分阶段 profile：仅 profile 构建加打点（独立 BUILD 目录使用，不污染正式性能）。
ifeq ($(WL_LDPC_PROFILE),1)
WCC_CFLAGS += -DWL_LDPC_PROFILE=1
endif
# LDPC 硬判决路径：WL_LDPC_SIGNPACK=0 强制 CPU 硬判决（对照实验用）。
ifeq ($(WL_LDPC_SIGNPACK),0)
WCC_CFLAGS += -DWL_LDPC_NO_SIGNPACK=1
endif
# P1.0a FFT8 同算法对照：保留 Q12 定点路径，仅把 fft8 计算换成 CPU 核。
ifeq ($(WL_TSLICE_CPU_FFT8),1)
WCC_CFLAGS += -DWL_TSLICE_CPU_FFT8=1 -DWL_TSLICE_CPU_ALIAS=1
endif
# LDPC post gather burst 开关：WL_LDPC_BURST=0 编普通 per-element gather 对照。
ifeq ($(WL_LDPC_BURST),0)
WCC_CFLAGS += -DWL_LDPC_POST_BURST=0
endif

# 弱化名单 = emit 的 5 个 CRC（从 partition.mk 读，不硬编码）+ 2 个清零原语。
# 链路里同名强符号来自 wl_fast_zero.o / wb_cgra_soc 的 host_stubs.o；如果
# 弱化漏做，链接期会以 "multiple definition" 失败——不会静默退回 CPU。
#
# ⚠ 必须是**递归展开**（`=` 而非 `:=`）：干净检出时 cgracc/build/wb_cgra_soc
# 不存在，parse 期 sed 读不到 partition.mk。若在 parse 期就把名单拍死，会在
# 同一次 make 里先 emit 出 partition.mk、再用空名单弱化 → 链接期
# multiple definition，第二次 make 才成功（2026-12 审查发现的中-1 冷启动问题）。
# 递归展开让 `$(CGRACC_WEAK_KB)` 在 recipe 执行时（.emit_stamp 已就绪）再取，
# 单次 make 即完整。
WCC_WEAK = $(CGRACC_WEAK_KB) wl_memzero ph_zero

WCC_CHAIN_OBJ := $(BUILD)/wlbench_cgra_chain.o
WCC_BM_OBJ    := $(BUILD)/wlbench_cgra_bm.o
WCC_STUB_OBJ  := $(BUILD)/wlbench_cgra_stubs.o
WCC_RUNTIME_OBJ := $(if $(filter 1,$(WCC_TILED)),$(BUILD)/cgracc_target_tiled.o,$(BUILD)/cgracc_target.o)
WCC_ELF       := $(BUILD)/wlbench_cgra_bm.elf
WCC_BIN       := $(BUILD)/wlbench_cgra_bm.bin

# 旗标 stamp：换口径（BSS 清零 / emit 目录 / 架构 / 工具链 / include 顺序）必须重编，
# 否则会复用旧旗标编出来的 .o（2026-11 曾因此把 profile 测错）。
WCC_FLAGS_STAMP := $(BUILD)/.wcc_flags
WCC_FLAGS_SIG    = WCC_DIR=$(WCC_DIR) WCC_TILED=$(WCC_TILED) \
                   CGRACC_WB_KB=$(CGRACC_WB_KB) \
                   CGRACC_WEAK_KB=$(CGRACC_WEAK_KB) \
                   WL_BM_SLOTS=$(WL_BM_SLOTS) WL_BM_SEED=$(WL_BM_SEED) \
                   WL_LTE_STAGE_PROF=$(WL_LTE_STAGE_PROF) \
                   WL_LTE_WIN_PROF=$(WL_LTE_WIN_PROF) \
                   WL_TURBO_PROF=$(WL_TURBO_PROF) \
                   WL_WIFI_STAGE_PROF=$(WL_WIFI_STAGE_PROF) \
                   WL_WIFI_WIN_PROF=$(WL_WIFI_WIN_PROF) \
                   WL_FFT256_PROF=$(WL_FFT256_PROF) \
                   WL_FFT256_HALSTAT=$(WL_FFT256_HALSTAT) \
                   WL_WIFI_NO_TILED_FFT=$(WL_WIFI_NO_TILED_FFT) \
                   WL_WIFI_NO_TILED_VIT=$(WL_WIFI_NO_TILED_VIT) \
                   WL_FFT256_TBURST=$(WL_FFT256_TBURST) \
                   WL_FFT256_S2SPAIR=$(WL_FFT256_S2SPAIR) \
                   WL_FFT256_S1SPAIR=$(WL_FFT256_S1SPAIR) \
                   CC=$(CC) WCC_CFLAGS=$(WCC_CFLAGS)

$(WCC_FLAGS_STAMP): FORCE | $(BUILD)
	@mkdir -p $(dir $@)
	@printf '%s\n' '$(WCC_FLAGS_SIG)' > $@.new
	@if cmp -s $@.new $@; then rm -f $@.new; else mv $@.new $@; fi

$(BUILD)/wcccore/%.o: $(WCC_CORE_DIR)/%.c $(WCC_HDR) $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -DWL_CGRA_LEAF=1 -fno-inline \
	    -c $< -o $@

# 合并为单目标文件后再统一弱化（顺序同主链：先 globalize 再 weaken，
# 对已全局符号幂等；local 符号必须先 globalize 才能 weaken）。
$(WCC_CHAIN_OBJ): $(WCC_CORE_OBJS) $(CGRACC_WB_KB)/.emit_stamp
	@test -n "$(CGRACC_WEAK_KB)" || { \
	   echo "缺少 $(CGRACC_WB_KB)/partition.mk 的 CGRACC_WEAK" >&2; exit 1; }
	env -u LD_LIBRARY_PATH $(CROSS)ld -r -o $@ $(WCC_CORE_OBJS)
	@for s in $(WCC_WEAK); do \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --globalize-symbol=$$s $@ || exit 1; \
	   env -u LD_LIBRARY_PATH $(OBJCOPY) --weaken-symbol=$$s $@ || exit 1; \
	done

# 桩（强符号）：与 WLKB 同一 emit 目录、同一编译口径。
$(WCC_STUB_OBJ): $(CGRACC_WB_KB)/host_stubs.c $(CGRACC_WB_KB)/kernels.h \
                 $(CGRACC_WB_KB)/cgracc_target.h $(CGRACC_WB_KB)/partition.mk \
                 $(CGRACC_WB_KB)/.emit_stamp
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

# bench 主体：变体 wlbench.h（309 字 v5 契约）+ cgracc_target.h（HAL 基址）。
$(WCC_BM_OBJ): $(BENCH)/wlbench_cgra_bm.c $(WCC_INC_DIR)/wlbench.h \
               $(CGRACC_WB_KB)/cgracc_target.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -DWL_BM_SLOTS=$(WL_BM_SLOTS) -DWL_BM_SEED=$(WL_BM_SEED) -c $< -o $@

# tiled 目标运行时（私有 SPAD HAL）：与共享 runtime 同接口、不同 MMIO 桥。
$(BUILD)/cgracc_target_tiled.o: ../../compiler/targets/gpcp_4x4_tiled/runtime/cgracc_target.c \
                                $(CGRACC_WB_KB)/cgracc_target.h \
                                ../include/gpcp_cgra.h ../include/gpcp_cgra_rt.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

# 链接：start.S + link_wlbench.ld（.bss 上限/结果区 ASSERT 与主链同一脚本）。
# wl_fast_zero.o 复用前面已有的规则（同一 $(BUILD) 目录）；运行时按目标选择。
$(WCC_ELF): start.S link_wlbench.ld $(WCC_BM_OBJ) $(WCC_CHAIN_OBJ) \
            $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WCC_BM_OBJ) $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_cgra_bm.dis

$(WCC_BIN): $(WCC_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_cgra_bm
wlbench_cgra_bm: $(WCC_BIN)

# ---- wlbench_cgra CPU-only 基线（P0.1-V1：与 tiled 整链同负载/同 seed）----
# 目的：给覆盖账本一个真正的 CVA6 纯 CPU 全链基线，不链接任何 CGRA 桩/微码。
# 编译口径：变体 core 但不定义 WL_CGRA_LEAF / WL_CGRA_TILED / WL_PHY_FX_FFT，
# 使 wl_ldpc.c / wl_phy.c 走 CPU 实现；bench 侧 WL_CPU_ONLY 去掉 CGRA 访问。
WCC_CPU_SRCS := $(WCC_CORE_DIR)/wl_config.c $(WCC_CORE_DIR)/wl_rng.c \
                $(WCC_CORE_DIR)/wl_channel.c $(WCC_CORE_DIR)/wl_mac.c \
                $(WCC_CORE_DIR)/wl_result.c $(WCC_CORE_DIR)/wl_bench.c \
                $(WCC_CORE_DIR)/wl_crc.c $(WCC_CORE_DIR)/wl_ldpc.c \
                $(WCC_CORE_DIR)/wl_phy.c $(WCC_CORE_DIR)/wl_fixed.c \
                $(WCC_CORE_DIR)/wl_fft_blk.c $(WCC_CORE_DIR)/wl_scalar_blk.c \
                $(WCC_CORE_DIR)/wl_map_blk.c $(WCC_CORE_DIR)/wl_bitops.c \
                $(WCC_CORE_DIR)/wl_bitops_blk.c $(WCC_CORE_DIR)/wl_viterbi.c \
                $(WCC_CORE_DIR)/wl_viterbi_blk.c
WCC_CPU_OBJS := $(WCC_CPU_SRCS:$(WCC_CORE_DIR)/%.c=$(BUILD)/wcccore_cpu/%.o)
WCC_CPU_CFLAGS := $(filter-out -DWL_CGRA_TILED=1 -DWL_PHY_FX_FFT=1,$(WCC_CFLAGS))
WCC_CPU_BM_OBJ := $(BUILD)/wlbench_cgra_cpu_bm.o
WCC_CPU_ELF    := $(BUILD)/wlbench_cgra_cpu_bm.elf
WCC_CPU_BIN    := $(BUILD)/wlbench_cgra_cpu_bm.bin

$(BUILD)/wcccore_cpu/%.o: $(WCC_CORE_DIR)/%.c $(WCC_HDR) $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CPU_CFLAGS) -c $< -o $@

$(WCC_CPU_BM_OBJ): $(BENCH)/wlbench_cgra_bm.c $(WCC_INC_DIR)/wlbench.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CPU_CFLAGS) -DWL_CPU_ONLY=1 \
	    -DWL_BM_SLOTS=$(WL_BM_SLOTS) -DWL_BM_SEED=$(WL_BM_SEED) -c $< -o $@

$(WCC_CPU_ELF): start.S link_wlbench.ld $(WCC_CPU_BM_OBJ) $(WCC_CPU_OBJS)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CPU_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WCC_CPU_BM_OBJ) $(WCC_CPU_OBJS) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_cgra_cpu_bm.dis

$(WCC_CPU_BIN): $(WCC_CPU_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_cgra_cpu_bm
wlbench_cgra_cpu_bm: $(WCC_CPU_BIN)

# ---- wlbench_cgra same-ABI CPU 基线（P0.1-V1b）----
# 与 tiled 相同的软件结构（WL_CGRA_LEAF=1，走块核 CPU 实现），但：
#   - 不定义 WL_CGRA_TILED / WL_PHY_FX_FFT（不走 tiled 切片核/AGU）
#   - 定义 WL_LDPC_CPU_ONLY（LDPC 走 CPU 参考译码，而非 CGRA 分派）
WCC_SAMEABI_CFLAGS := $(WCC_CPU_CFLAGS) -DWL_CGRA_LEAF=1 -DWL_LDPC_CPU_ONLY=1
WCC_SAMEABI_OBJS := $(WCC_CPU_SRCS:$(WCC_CORE_DIR)/%.c=$(BUILD)/wcccore_sameabi/%.o)
WCC_SAMEABI_BM_OBJ := $(BUILD)/wlbench_cgra_sameabi_cpu_bm.o
WCC_SAMEABI_ELF    := $(BUILD)/wlbench_cgra_sameabi_cpu_bm.elf
WCC_SAMEABI_BIN    := $(BUILD)/wlbench_cgra_sameabi_cpu_bm.bin

$(BUILD)/wcccore_sameabi/%.o: $(WCC_CORE_DIR)/%.c $(WCC_HDR) $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_SAMEABI_CFLAGS) -c $< -o $@

$(WCC_SAMEABI_BM_OBJ): $(BENCH)/wlbench_cgra_bm.c $(WCC_INC_DIR)/wlbench.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_SAMEABI_CFLAGS) -DWL_CPU_ONLY=1 \
	    -DWL_BM_SLOTS=$(WL_BM_SLOTS) -DWL_BM_SEED=$(WL_BM_SEED) -c $< -o $@

$(WCC_SAMEABI_ELF): start.S link_wlbench.ld $(WCC_SAMEABI_BM_OBJ) $(WCC_SAMEABI_OBJS)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_SAMEABI_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WCC_SAMEABI_BM_OBJ) $(WCC_SAMEABI_OBJS) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_cgra_sameabi_cpu_bm.dis

$(WCC_SAMEABI_BIN): $(WCC_SAMEABI_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_cgra_sameabi_cpu_bm
wlbench_cgra_sameabi_cpu_bm: $(WCC_SAMEABI_BIN)

# ---- wlbench_cgra V1c：tiled 软件结构 + CGRA 关闭（CPU 块核/CPU LDPC）----
# 保留 WL_CGRA_TILED（tiled 位域/CRC CPU 路径），但去掉 WL_PHY_FX_FFT（FFT 走
# CPU 参考），并加 WL_LDPC_CPU_ONLY（LDPC 走 CPU 参考）。不链接任何 CGRA 桩。
WCC_V1C_CFLAGS := $(filter-out -DWL_PHY_FX_FFT=1,$(WCC_CFLAGS)) \
                  -DWL_CGRA_LEAF=1 -DWL_LDPC_CPU_ONLY=1
WCC_V1C_OBJS := $(WCC_CPU_SRCS:$(WCC_CORE_DIR)/%.c=$(BUILD)/wcccore_v1c/%.o)
WCC_V1C_BM_OBJ := $(BUILD)/wlbench_cgra_v1c_cpu_bm.o
WCC_V1C_ELF    := $(BUILD)/wlbench_cgra_v1c_cpu_bm.elf
WCC_V1C_BIN    := $(BUILD)/wlbench_cgra_v1c_cpu_bm.bin

$(BUILD)/wcccore_v1c/%.o: $(WCC_CORE_DIR)/%.c $(WCC_HDR) $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_V1C_CFLAGS) -c $< -o $@

$(WCC_V1C_BM_OBJ): $(BENCH)/wlbench_cgra_bm.c $(WCC_INC_DIR)/wlbench.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_V1C_CFLAGS) -DWL_CPU_ONLY=1 \
	    -DWL_BM_SLOTS=$(WL_BM_SLOTS) -DWL_BM_SEED=$(WL_BM_SEED) -c $< -o $@

$(WCC_V1C_ELF): start.S link_wlbench.ld $(WCC_V1C_BM_OBJ) $(WCC_V1C_OBJS)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_V1C_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WCC_V1C_BM_OBJ) $(WCC_V1C_OBJS) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_cgra_v1c_cpu_bm.dis

$(WCC_V1C_BIN): $(WCC_V1C_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_cgra_v1c_cpu_bm
wlbench_cgra_v1c_cpu_bm: $(WCC_V1C_BIN)

# ---- V1c-FX CPU 基线：WL_PHY_FX_FFT 保留但 FFT8 强制 CPU、LDPC CPU ----
# 用于 P3.5 同源码同算法 CPU-only 分母；runtime switch bit0=1、bit1=1。
WCC_V1CFX_CFLAGS := $(WCC_CFLAGS) -DWL_CGRA_LEAF=1 -DWL_LDPC_CPU_ONLY=1 \
                    -DWL_TSLICE_CPU_FFT8=1
WCC_V1CFX_OBJS := $(WCC_CPU_SRCS:$(WCC_CORE_DIR)/%.c=$(BUILD)/wcccore_v1cfx/%.o) \
                  $(BUILD)/wcccore_v1cfx/wl_tslice.o
WCC_V1CFX_BM_OBJ := $(BUILD)/wlbench_cgra_v1cfx_cpu_bm.o
WCC_V1CFX_ELF    := $(BUILD)/wlbench_cgra_v1cfx_cpu_bm.elf
WCC_V1CFX_BIN    := $(BUILD)/wlbench_cgra_v1cfx_cpu_bm.bin

$(BUILD)/wcccore_v1cfx/%.o: $(WCC_CORE_DIR)/%.c $(WCC_HDR) $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_V1CFX_CFLAGS) -c $< -o $@

$(WCC_V1CFX_BM_OBJ): $(BENCH)/wlbench_cgra_bm.c $(WCC_INC_DIR)/wlbench.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_V1CFX_CFLAGS) -DWL_CPU_ONLY=1 \
	    -DWL_BM_SLOTS=$(WL_BM_SLOTS) -DWL_BM_SEED=$(WL_BM_SEED) -c $< -o $@

$(WCC_V1CFX_ELF): start.S link_wlbench.ld $(WCC_V1CFX_BM_OBJ) $(WCC_V1CFX_OBJS) \
                  $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_V1CFX_CFLAGS) $(LDFLAGS_WB) -Wl,--allow-multiple-definition \
	    start.S $(WCC_V1CFX_BM_OBJ) $(WCC_V1CFX_OBJS) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_cgra_v1cfx_cpu_bm.dis

$(WCC_V1CFX_BIN): $(WCC_V1CFX_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_cgra_v1cfx_cpu_bm
wlbench_cgra_v1cfx_cpu_bm: $(WCC_V1CFX_BIN)

# ---- LDPC-only 性能基准（wlbench_ldpc_perf.c）----
# 只跑一次 wl_ldpc_decode_cgra(1 iter)，采集硬件计数器 + HAL/分核统计。
# 仅 tiled 构建使用（WCC_TILED=1）；共享架构冻结，不提供共享版。
LDPC_BM_OBJ := $(BUILD)/wlbench_ldpc_perf.o
LDPC_BM_ELF := $(BUILD)/wlbench_ldpc_perf.elf
LDPC_BM_BIN := $(BUILD)/wlbench_ldpc_perf.bin

$(LDPC_BM_OBJ): $(BENCH)/wlbench_ldpc_perf.c $(CGRACC_WB_KB)/cgracc_target.h \
                $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -DCGRACC_TILED_STATS=1 -DCGRACC_STATS=1 -c $< -o $@

# tiled 统计版 HAL：-DCGRACC_TILED_STATS 打开搬运/周期计数
$(BUILD)/cgracc_target_tiled_stats.o: ../../compiler/targets/gpcp_4x4_tiled/runtime/cgracc_target.c \
                                $(CGRACC_WB_KB)/cgracc_target.h \
                                ../include/gpcp_cgra.h ../include/gpcp_cgra_rt.h | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -DCGRACC_TILED_STATS=1 \
	    -I$(CGRACC_WB_KB) -c $< -o $@

# 分核统计版 stub：-DCGRACC_STATS 打开 calls/const_loads/imem_loads
$(BUILD)/wlbench_cgra_stubs_stats.o: $(CGRACC_WB_KB)/host_stubs.c $(CGRACC_WB_KB)/kernels.h \
                 $(CGRACC_WB_KB)/cgracc_target.h $(CGRACC_WB_KB)/partition.mk \
                 $(CGRACC_WB_KB)/.emit_stamp
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -DCGRACC_STATS=1 \
	    -I$(CGRACC_WB_KB) -c $< -o $@

$(LDPC_BM_ELF): start.S link_wlbench.ld $(LDPC_BM_OBJ) $(WCC_CHAIN_OBJ) \
            $(BUILD)/wlbench_cgra_stubs_stats.o $(BUILD)/cgracc_target_tiled_stats.o \
            $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(LDPC_BM_OBJ) $(WCC_CHAIN_OBJ) $(BUILD)/wlbench_cgra_stubs_stats.o \
	    $(BUILD)/cgracc_target_tiled_stats.o $(BUILD)/wl_fast_zero.o -o $@

$(LDPC_BM_BIN): $(LDPC_BM_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_ldpc_perf
wlbench_ldpc_perf: $(LDPC_BM_BIN)

# ---- LDPC 迭代扩展性基准（max_iter = 1/2/4/8，稳态）----
LDPC_IT_OBJ := $(BUILD)/wlbench_ldpc_iter_bm.o
LDPC_IT_ELF := $(BUILD)/wlbench_ldpc_iter_bm.elf
LDPC_IT_BIN := $(BUILD)/wlbench_ldpc_iter_bm.bin

$(LDPC_IT_OBJ): $(BENCH)/wlbench_ldpc_iter_bm.c $(CGRACC_WB_KB)/cgracc_target.h \
                $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -DCGRACC_TILED_STATS=1 -c $< -o $@

$(LDPC_IT_ELF): start.S link_wlbench.ld $(LDPC_IT_OBJ) $(WCC_CHAIN_OBJ) \
            $(BUILD)/wlbench_cgra_stubs_stats.o $(BUILD)/cgracc_target_tiled_stats.o \
            $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(LDPC_IT_OBJ) $(WCC_CHAIN_OBJ) $(BUILD)/wlbench_cgra_stubs_stats.o \
	    $(BUILD)/cgracc_target_tiled_stats.o $(BUILD)/wl_fast_zero.o -o $@

$(LDPC_IT_BIN): $(LDPC_IT_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_ldpc_iter_bm
wlbench_ldpc_iter_bm: $(LDPC_IT_BIN)

# ---- 位域子系统 E2 基准（CRC/LDPC encode/加扰/QAM map/demap/LLR 解扰）----
BD_OBJ := $(BUILD)/wlbench_bitdomain_bm.o
BD_ELF := $(BUILD)/wlbench_bitdomain_bm.elf
BD_BIN := $(BUILD)/wlbench_bitdomain_bm.bin

$(BD_OBJ): $(BENCH)/wlbench_bitdomain_bm.c $(WCC_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -DCGRACC_TILED_STATS=1 -c $< -o $@

$(BD_ELF): start.S link_wlbench.ld $(BD_OBJ) $(WCC_CHAIN_OBJ) \
           $(BUILD)/wlbench_cgra_stubs_stats.o $(BUILD)/cgracc_target_tiled_stats.o \
           $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BD_OBJ) $(WCC_CHAIN_OBJ) $(BUILD)/wlbench_cgra_stubs_stats.o \
	    $(BUILD)/cgracc_target_tiled_stats.o $(BUILD)/wl_fast_zero.o -o $@

$(BD_BIN): $(BD_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_bitdomain_bm
wlbench_bitdomain_bm: $(BD_BIN)

# 位域 E2 CPU-only 版本（同负载，不链 CGRA 桩）
BD_CPU_OBJ := $(BUILD)/wlbench_bitdomain_cpu_bm.o
BD_CPU_ELF := $(BUILD)/wlbench_bitdomain_cpu_bm.elf
BD_CPU_BIN := $(BUILD)/wlbench_bitdomain_cpu_bm.bin

$(BD_CPU_OBJ): $(BENCH)/wlbench_bitdomain_bm.c $(WCC_FLAGS_STAMP) | $(BUILD)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CPU_CFLAGS) -DWL_CPU_ONLY=1 -c $< -o $@

$(BD_CPU_ELF): start.S link_wlbench.ld $(BD_CPU_OBJ) $(WCC_CPU_OBJS)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CPU_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BD_CPU_OBJ) $(WCC_CPU_OBJS) -o $@

$(BD_CPU_BIN): $(BD_CPU_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_bitdomain_cpu_bm
wlbench_bitdomain_cpu_bm: $(BD_CPU_BIN)

# ---- LDPC CPU-only 性能基准（与 tiled CGRA 版同负载，用于同平台加速比）----
LDPC_CPU_OBJ := $(BUILD)/wlbench_ldpc_cpu.o
LDPC_CPU_ELF := $(BUILD)/wlbench_ldpc_cpu.elf
LDPC_CPU_BIN := $(BUILD)/wlbench_ldpc_cpu.bin

$(LDPC_CPU_OBJ): $(BENCH)/wlbench_ldpc_cpu.c $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -c $< -o $@

$(LDPC_CPU_ELF): start.S link_wlbench.ld $(LDPC_CPU_OBJ) $(BUILD)/wlbench.o \
                 $(WL_PHY_OBJ) $(WL_FX_OBJ) $(WL_HEAVY_OBJ) $(WL_ZERO_OBJ)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(LDPC_CPU_OBJ) $(BUILD)/wlbench.o $(WL_PHY_OBJ) $(WL_FX_OBJ) \
	    $(WL_HEAVY_OBJ) $(WL_ZERO_OBJ) -o $@

$(LDPC_CPU_BIN): $(LDPC_CPU_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_ldpc_cpu
wlbench_ldpc_cpu: $(LDPC_CPU_BIN)

# ---- LDPC 分阶段 profile 基准（wlbench_ldpc_prof.c + -DWL_LDPC_PROFILE）----
LDPC_PROF_OBJ := $(BUILD)/wlbench_ldpc_prof.o
LDPC_PROF_ELF := $(BUILD)/wlbench_ldpc_prof.elf
LDPC_PROF_BIN := $(BUILD)/wlbench_ldpc_prof.bin

$(LDPC_PROF_OBJ): $(BENCH)/wlbench_ldpc_prof.c $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(LDPC_PROF_ELF): start.S link_wlbench.ld $(LDPC_PROF_OBJ) $(WCC_CHAIN_OBJ) \
                  $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(LDPC_PROF_OBJ) $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@

$(LDPC_PROF_BIN): $(LDPC_PROF_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_ldpc_prof
wlbench_ldpc_prof: $(LDPC_PROF_BIN)

# ---- LDPC 分层差分门（42 层单层 + 整解码 2 迭代；wlbench_ldpc_layers.c）----
# 覆盖首迭代 zero_msg=1 掩盖的非零 msg 路径：单层与 host 金版逐字比 post/msg，
# 整解码与 host 金版 42 层调度逐字比 post/cw/迭代数（混合 LLR，同 perf 源）。
LDPC_LAY_OBJ := $(BUILD)/wlbench_ldpc_layers.o
LDPC_LAY_ELF := $(BUILD)/wlbench_ldpc_layers.elf
LDPC_LAY_BIN := $(BUILD)/wlbench_ldpc_layers.bin

$(LDPC_LAY_OBJ): $(BENCH)/wlbench_ldpc_layers.c $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(LDPC_LAY_ELF): start.S link_wlbench.ld $(LDPC_LAY_OBJ) $(WCC_CHAIN_OBJ) \
                 $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(LDPC_LAY_OBJ) $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@

$(LDPC_LAY_BIN): $(LDPC_LAY_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_ldpc_layers
wlbench_ldpc_layers: $(LDPC_LAY_BIN)

# ---- P4.1b：BG1/Zc=80 hybrid tiled decode 自检（wlbench_ldpc_bg1_tiled_bm.c）----
WLBG1_OBJ  := $(BUILD)/wlbench_ldpc_bg1_tiled.o
WLBG1_CORE := $(BUILD)/wlldpcbg1/wl_ldpc_bg1.o
WLBG1_ELF  := $(BUILD)/wlbench_ldpc_bg1_tiled.elf
WLBG1_BIN  := $(BUILD)/wlbench_ldpc_bg1_tiled.bin

$(WLBG1_OBJ): $(BENCH)/wlbench_ldpc_bg1_tiled_bm.c \
              $(WCC_INC_DIR)/wl_ldpc_bg1_cgra.h $(WCC_INC_DIR)/wl_ldpc_bg1.h \
              $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(WLBG1_CORE): $(WCC_CORE_DIR)/wl_ldpc_bg1.c \
               $(WCC_INC_DIR)/wl_ldpc_bg1.h $(WCC_INC_DIR)/wl_ldpc_bg1_tables.h
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(WLBG1_ELF): start.S link_wlbench.ld $(WLBG1_OBJ) $(WLBG1_CORE) \
              $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WLBG1_OBJ) $(WLBG1_CORE) $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_ldpc_bg1_tiled.dis

$(WLBG1_BIN): $(WLBG1_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_ldpc_bg1_tiled
wlbench_ldpc_bg1_tiled: $(WLBG1_BIN)

# ---- P4.2b：LTE Turbo tiled CGRA 递推译码门（wlbench_lte_turbo_cgra_bm.c）----
WLTURBO_OBJ  := $(BUILD)/wlbench_lte_turbo_cgra_bm.o
WLTURBO_CORE1 := $(BUILD)/wlturbo/wl_turbo.o
WLTURBO_CORE2 := $(BUILD)/wlturbo/wl_turbo_cgra.o
WLTURBO_ELF  := $(BUILD)/wlbench_lte_turbo_cgra.elf
WLTURBO_BIN  := $(BUILD)/wlbench_lte_turbo_cgra.bin

$(WLTURBO_OBJ): $(BENCH)/wlbench_lte_turbo_cgra_bm.c \
                $(WCC_INC_DIR)/wl_turbo.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(WLTURBO_CORE1): $(WCC_CORE_DIR)/wl_turbo.c $(WCC_INC_DIR)/wl_turbo.h
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(WLTURBO_CORE2): $(WCC_CORE_DIR)/wl_turbo_cgra.c \
                  $(WCC_INC_DIR)/wl_turbo.h $(WCC_CORE_DIR)/wl_tslice_turbo.inc
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -O3 -funroll-loops -I$(CGRACC_WB_KB) \
	    $(if $(filter 1,$(WL_TURBO_PROF)),-DWL_TURBO_PROF,) -c $< -o $@

$(WLTURBO_ELF): start.S link_wlbench.ld $(WLTURBO_OBJ) $(WLTURBO_CORE1) \
                $(WLTURBO_CORE2) $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) \
                $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WLTURBO_OBJ) $(WLTURBO_CORE1) $(WLTURBO_CORE2) \
	    $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_lte_turbo_cgra.dis

$(WLTURBO_BIN): $(WLTURBO_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_lte_turbo_cgra_bm
wlbench_lte_turbo_cgra_bm: $(WLTURBO_BIN)

# ---- P4.2c：LTE PDSCH 整链 + tiled CGRA Turbo（wlbench_lte_pdsch_cgra_bm.c）----
WLPDSCH_OBJ := $(BUILD)/wlbench_lte_pdsch_cgra_bm.o
WLPDSCH_ELF := $(BUILD)/wlbench_lte_pdsch_cgra.elf
WLPDSCH_BIN := $(BUILD)/wlbench_lte_pdsch_cgra.bin

$(WLPDSCH_OBJ): $(BENCH)/wlbench_lte_pdsch_cgra_bm.c \
                $(WCC_INC_DIR)/wl_turbo.h $(WCC_INC_DIR)/wl_tiled_fft4096.h \
                stages/lte_stages.inc $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -O3 -funroll-loops -I$(CGRACC_WB_KB) -I stages -I lib -I ops -I gen $(if $(WL_LTE_STAGE_PROF),-DWL_LTE_STAGE_PROF) $(if $(WL_LTE_WIN_PROF),-DWL_LTE_WIN_PROF=$(WL_LTE_WIN_PROF)) $(if $(filter 1,$(WL_TURBO_PROF)),-DWL_TURBO_PROF) -c $< -o $@

$(WLPDSCH_ELF): start.S link_wlbench.ld $(WLPDSCH_OBJ) \
                $(WLTURBO_CORE1) $(WLTURBO_CORE2) $(BUILD)/wlfft/wl_tiled_fft4096.o \
                $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
                $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WLPDSCH_OBJ) $(WLTURBO_CORE1) $(WLTURBO_CORE2) $(BUILD)/wlfft/wl_tiled_fft4096.o \
	    $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_lte_pdsch_cgra.dis

$(WLPDSCH_BIN): $(WLPDSCH_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_lte_pdsch_cgra_bm
wlbench_lte_pdsch_cgra_bm: $(WLPDSCH_BIN)

# ---- P4.5：tiled FFT4096 探针（wlbench_fft4096_probe_bm.c + wl_tiled_fft4096.c）----
WLFFT_OBJ  := $(BUILD)/wlbench_fft4096_probe_bm.o
WLFFT_CORE := $(BUILD)/wlfft/wl_tiled_fft4096.o
WLFFT_ELF  := $(BUILD)/wlbench_fft4096_probe.elf
WLFFT_BIN  := $(BUILD)/wlbench_fft4096_probe.bin

# C4b：FFT4096 搬运计划由 cgracc.fft4096_xfer 生成（勿手改生成物）
FFT4096_XFER_GEN := $(WCC_CORE_DIR)/wl_fft4096_xfer_gen.inc
$(FFT4096_XFER_GEN): ../../../cgracc/cgracc/fft4096_xfer.py \
                     ../../../cgracc/cgracc/xfer.py
	( cd ../../../cgracc && env -u LD_LIBRARY_PATH PYTHONPATH=. python3 -m cgracc.fft4096_xfer --out $(abspath $@) )

$(WLFFT_OBJ): $(BENCH)/wlbench_fft4096_probe_bm.c \
              $(WCC_INC_DIR)/wl_tiled_fft4096.h $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -I lib $(if $(WL_FFT4096_PROF),-DWL_FFT4096_PROF) $(if $(WL_FFT4096_LEVELS),-DWL_FFT4096_LEVELS=$(WL_FFT4096_LEVELS)) $(if $(WL_FFT4096_NO_CPU),-DWL_FFT4096_PROBE_SKIP_CPU) $(if $(WL_FFT4096_AGUTEST),-DWL_FFT4096_PROBE_AGUTEST) $(if $(WL_FFT4096_RT),-DWL_FFT4096_PROBE_RT) $(if $(WL_FFT4096_DBG),-DWL_FFT4096_DBG) $(if $(WL_FFT4096_K16),-DWL_FFT4096_PROBE_K16) $(if $(WL_FFT4096_ST),-DWL_FFT4096_PROBE_ST) -c $< -o $@

$(WLFFT_CORE): $(WCC_CORE_DIR)/wl_tiled_fft4096.c \
               $(WCC_INC_DIR)/wl_tiled_fft4096.h $(FFT4096_XFER_GEN)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -O3 -funroll-loops -I$(CGRACC_WB_KB) $(if $(WL_FFT4096_PROF),-DWL_FFT4096_PROF) $(if $(filter 0,$(WL_FFT4096_XFER)),,-DWL_FFT4096_XFER) $(if $(WL_FFT4096_XFER_LVLS),-DWL_FFT4096_XFER_LVLS=$(WL_FFT4096_XFER_LVLS)) $(if $(WL_FFT4096_LEVELS),-DWL_FFT4096_LEVELS=$(WL_FFT4096_LEVELS)) $(if $(WL_FFT4096_ONEBATCH),-DWL_FFT4096_ONEBATCH) $(if $(WL_FFT4096_LVL0),-DWL_FFT4096_LVL0=$(WL_FFT4096_LVL0)) $(if $(WL_FFT4096_DBG),-DWL_FFT4096_DBG) $(if $(WL_FFT4096_K16),-DWL_FFT4096_PROBE_K16) $(if $(WL_FFT4096_ST),-DWL_FFT4096_PROBE_ST) -c $< -o $@

$(WLFFT_ELF): start.S link_wlbench.ld $(WLFFT_OBJ) $(WLFFT_CORE) \
              $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WLFFT_OBJ) $(WLFFT_CORE) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_fft4096_probe.dis

$(WLFFT_BIN): $(WLFFT_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_fft4096_probe_bm
wlbench_fft4096_probe_bm: $(WLFFT_BIN)


# ---- P4.2：LTE Turbo（K=104）CPU 参考译码门（wlbench_lte_turbo_bm.c）----
LTE_T_OBJ  := $(BUILD)/wlbench_lte_turbo.o
LTE_T_CORE := $(BUILD)/wl_turbo.o
LTE_T_ELF  := $(BUILD)/wlbench_lte_turbo_bm.elf
LTE_T_BIN  := $(BUILD)/wlbench_lte_turbo_bm.bin

$(LTE_T_OBJ): $(BENCH)/wlbench_lte_turbo_bm.c \
              $(WCC_INC_DIR)/wl_turbo.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I../../../wlbench_cgra/include -c $< -o $@

$(LTE_T_CORE): ../../../wlbench_cgra/core/wl_turbo.c \
               $(WCC_INC_DIR)/wl_turbo.h
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) -I../../../wlbench_cgra/include -c $< -o $@

$(LTE_T_ELF): start.S link.ld $(LTE_T_OBJ) $(LTE_T_CORE)
	env -u LD_LIBRARY_PATH $(CC) $(CFLAGS) $(LDFLAGS) start.S \
	    $(LTE_T_OBJ) $(LTE_T_CORE) -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_lte_turbo_bm.dis

$(LTE_T_BIN): $(LTE_T_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_lte_turbo_bm
wlbench_lte_turbo_bm: $(LTE_T_BIN)

# ---- WiFi LDPC（N648_R12, Z=27）tiled 差分门（wlbench_wifi_ldpc.c）----
# 复用 LTE 大层 DEG8 五核链；核心源 wl_wifi_ldpc.c（金标准宏版）+
# wl_wifi_ldpc_cgra.c（tiled 驱动）编进 WCC_CHAIN_OBJ 同款 core 对象。
WWIFI_OBJ := $(BUILD)/wlbench_wifi_ldpc.o
WWIFI_CORE1 := $(BUILD)/wwifi/wl_wifi_ldpc.o
WWIFI_CORE2 := $(BUILD)/wwifi/wl_wifi_ldpc_cgra.o
WWIFI_ELF := $(BUILD)/wlbench_wifi_ldpc.elf
WWIFI_BIN := $(BUILD)/wlbench_wifi_ldpc.bin
WWIFI_RGC := $(BUILD)/wwifi/wl_ldpc_tiled_rg.o

$(WWIFI_OBJ): $(BENCH)/wlbench_wifi_ldpc.c $(WCC_INC_DIR)/wl_wifi_ldpc.h \
              $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(WWIFI_CORE1): $(WC_CORE_DIR)/wl_wifi_ldpc.c $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -O3 -funroll-loops -I$(CGRACC_WB_KB) \
	    -I$(abspath gen) -DWL_CGRA_LEAF=1 -fno-inline -c $< -o $@

$(WWIFI_CORE2): $(WC_CORE_DIR)/wl_wifi_ldpc_cgra.c \
              $(WC_CORE_DIR)/wl_wifi_lanes.h $(WC_CORE_DIR)/wl_wifi_1296_lanes.h \
              $(WC_CORE_DIR)/wl_wifi_1944_lanes.h $(WC_CORE_DIR)/rtdesc_wifi_ldpc.h \
              $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -O3 -funroll-loops -I$(CGRACC_WB_KB) \
	    -I$(abspath gen) -DWL_CGRA_LEAF=1 -fno-inline -c $< -o $@

$(WWIFI_RGC): $(WC_CORE_DIR)/wl_ldpc_tiled_rg.c $(WCC_INC_DIR)/wl_ldpc_tiled_rg.h \
              $(WC_CORE_DIR)/wl_wifi_lanes.h $(WC_CORE_DIR)/wl_wifi_1296_lanes.h \
              $(WC_CORE_DIR)/wl_wifi_1944_lanes.h $(WC_CORE_DIR)/rtdesc_wifi_ldpc.h \
              $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -O3 -funroll-loops -I$(CGRACC_WB_KB) \
	    $(if $(filter 0,$(WL_RG_POST_BURST)),-DWL_RG_POST_BURST=0,) \
	    $(if $(filter 0,$(WL_RG_PLAN)),-DWL_RG_PLAN=0,) -fno-inline -c $< -o $@

$(WWIFI_ELF): start.S link_wlbench.ld $(WWIFI_OBJ) $(WWIFI_CORE1) \
              $(WWIFI_CORE2) $(WWIFI_RGC) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
              $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WWIFI_OBJ) $(WWIFI_CORE1) $(WWIFI_CORE2) $(WWIFI_RGC) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@

$(WWIFI_BIN): $(WWIFI_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_wifi_ldpc
wlbench_wifi_ldpc: $(WWIFI_BIN)

# WiFi LDPC 迭代扩展性基准（max_iter = 1/2/4/8，复用 WiFi 驱动/金标准对象）
WWIFI_IT_OBJ := $(BUILD)/wlbench_wifi_ldpc_iter_bm.o
WWIFI_IT_ELF := $(BUILD)/wlbench_wifi_ldpc_iter_bm.elf
WWIFI_IT_BIN := $(BUILD)/wlbench_wifi_ldpc_iter_bm.bin

$(WWIFI_IT_OBJ): $(BENCH)/wlbench_wifi_ldpc_iter_bm.c $(WCC_INC_DIR)/wl_wifi_ldpc.h \
                 $(CGRACC_WB_KB)/cgracc_target.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(WWIFI_IT_ELF): start.S link_wlbench.ld $(WWIFI_IT_OBJ) $(WWIFI_CORE1) \
                 $(WWIFI_CORE2) $(WWIFI_RGC) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
                 $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WWIFI_IT_OBJ) $(WWIFI_CORE1) $(WWIFI_CORE2) $(WWIFI_RGC) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@

$(WWIFI_IT_BIN): $(WWIFI_IT_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_wifi_ldpc_iter_bm
wlbench_wifi_ldpc_iter_bm: $(WWIFI_IT_BIN)

# ---- WiFi N1296_R12（Z=54）第二描述表实例差分门 ----
# 无 N1296 专用驱动：bench 直接用生成的描述符 wl_wifi1296_desc + 通用 runner
# （wl_tiled_rg_decode）+ 通用 golden（wl_wifi_ldpc_gen.c）。
WW1296_OBJ := $(BUILD)/wlbench_wifi_ldpc_1296.o
WW1296_GOLD := $(BUILD)/wwifi/wl_wifi_ldpc_gen.o
WW1296_ELF := $(BUILD)/wlbench_wifi_ldpc_1296.elf
WW1296_BIN := $(BUILD)/wlbench_wifi_ldpc_1296.bin

$(WW1296_OBJ): $(BENCH)/wlbench_wifi_ldpc_1296.c $(WCC_INC_DIR)/wl_wifi_ldpc_gen.h \
               $(WCC_INC_DIR)/wl_ldpc_tiled_rg.h $(WC_CORE_DIR)/wl_wifi_1296_lanes.h \
               $(abspath gen)/wifi_ldpc_1296_r12.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -I$(abspath gen) -c $< -o $@

$(WW1296_GOLD): $(WC_CORE_DIR)/wl_wifi_ldpc_gen.c $(WCC_INC_DIR)/wl_wifi_ldpc_gen.h \
                $(WCC_FLAGS_STAMP)
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -fno-inline -c $< -o $@

$(WW1296_ELF): start.S link_wlbench.ld $(WW1296_OBJ) $(WW1296_GOLD) \
               $(WWIFI_RGC) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
               $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WW1296_OBJ) $(WW1296_GOLD) $(WWIFI_RGC) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@

$(WW1296_BIN): $(WW1296_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_wifi_ldpc_1296
wlbench_wifi_ldpc_1296: $(WW1296_BIN)

# ---- WiFi N1944_R12（Z=81）第三描述表实例差分门 ----
# 同 N1296：零专用驱动（生成的 wl_wifi1944_desc + 通用 runner + 通用 golden）。
WW1944_OBJ := $(BUILD)/wlbench_wifi_ldpc_1944.o
WW1944_GOLD := $(BUILD)/wwifi/wl_wifi_ldpc_gen.o
WW1944_ELF := $(BUILD)/wlbench_wifi_ldpc_1944.elf
WW1944_BIN := $(BUILD)/wlbench_wifi_ldpc_1944.bin

$(WW1944_OBJ): $(BENCH)/wlbench_wifi_ldpc_1944.c $(WCC_INC_DIR)/wl_wifi_ldpc_gen.h \
               $(WCC_INC_DIR)/wl_ldpc_tiled_rg.h $(WC_CORE_DIR)/wl_wifi_1944_lanes.h \
               $(abspath gen)/wifi_ldpc_1944_r12.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -I$(abspath gen) -c $< -o $@

$(WW1944_ELF): start.S link_wlbench.ld $(WW1944_OBJ) $(WW1944_GOLD) \
               $(WWIFI_RGC) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
               $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WW1944_OBJ) $(WW1944_GOLD) $(WWIFI_RGC) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@

$(WW1944_BIN): $(WW1944_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_wifi_ldpc_1944
wlbench_wifi_ldpc_1944: $(WW1944_BIN)

# ---- WiFi LDPC 描述符运行时（S4）：单镜像多 shape（N648/N1296/N1944） ----
# 零按码长分支：bench 只按生成的注册表 rd_shapes[] 循环，运行期按 n/z 查描述符；
# 9 个 decode job 走运行期任务图调度器（sched/worker worker），golden 为通用版。
WWRD_OBJ := $(BUILD)/wlbench_wifi_ldpc_rtdesc.o
WWRD_ELF := $(BUILD)/wlbench_wifi_ldpc_rtdesc.elf
WWRD_BIN := $(BUILD)/wlbench_wifi_ldpc_rtdesc.bin

$(WWRD_OBJ): $(BENCH)/wlbench_wifi_ldpc_rtdesc.c $(WCC_INC_DIR)/wl_wifi_ldpc_gen.h \
             $(WCC_INC_DIR)/wl_ldpc_tiled_rg.h $(WC_CORE_DIR)/rtdesc_wifi_ldpc.h \
             $(WC_CORE_DIR)/wl_wifi_lanes.h $(WC_CORE_DIR)/wl_wifi_1296_lanes.h \
             $(WC_CORE_DIR)/wl_wifi_1944_lanes.h $(abspath gen)/wifi_ldpc_648_r12.h \
             $(abspath gen)/wifi_ldpc_1296_r12.h $(abspath gen)/wifi_ldpc_1944_r12.h \
             $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -I$(abspath gen) \
	    -c $< -o $@

$(WWRD_ELF): start.S link_wlbench.ld $(WWRD_OBJ) $(WW1296_GOLD) \
             $(WWIFI_RGC) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
             $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WWRD_OBJ) $(WW1296_GOLD) $(WWIFI_RGC) $(WCC_STUB_OBJ) \
	    $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@

$(WWRD_BIN): $(WWRD_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_wifi_ldpc_rtdesc
wlbench_wifi_ldpc_rtdesc: $(WWRD_BIN)

# ---- WiFi 11be（802.11be EHT SU 20MHz, MCS0）整链 + tiled LDPC 解码 ----
# 复用 proto 场景的算子库 stages/wifi_stages.inc（PROTO_CPU_ONLY：CPU 阶段，
# 不依赖共享架构描述符环）；DATA LDPC 解码走 tiled 引擎（N648 描述表实例）。
WW11BE_OBJ := $(BUILD)/wlbench_wifi_11be.o
WW11BE_FFT := $(BUILD)/ww11be/wl_tiled_fft256.o
WW11BE_VIT := $(BUILD)/ww11be/wl_tiled_viterbi.o
WW11BE_ELF := $(BUILD)/wlbench_wifi_11be.elf
WW11BE_BIN := $(BUILD)/wlbench_wifi_11be.bin
# P4.16：WiFi bench/驱动按 64B 对齐函数，降低对象尺寸变化引起的 I$ 布局抖动
WW11BE_ALIGN := -falign-functions=64
WW11BE_OPT := -O3 -funroll-loops

$(WW11BE_OBJ): $(BENCH)/wlbench_wifi_11be.c stages/wifi_stages.inc \
               $(abspath gen)/wifi_cos256_tab.h $(abspath gen)/wifi_ldpc_648_r12.h \
               $(WCC_INC_DIR)/wl_wifi_ldpc.h $(WC_CORE_DIR)/wl_wifi_lanes.h \
               $(WCC_INC_DIR)/wl_tiled_fft256.h $(WCC_INC_DIR)/wl_tiled_viterbi.h \
               $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(WW11BE_OPT) $(WW11BE_ALIGN) -I$(CGRACC_WB_KB) -Istages \
	    -I$(abspath gen) $(if $(WL_WIFI_NO_TILED_FFT),-DWL_WIFI_NO_TILED_FFT) \
	    $(if $(WL_WIFI_NO_TILED_VIT),-DWL_WIFI_NO_TILED_VIT) \
	    $(if $(WL_WIFI_STAGE_PROF),-DWL_WIFI_STAGE_PROF) \
	    $(if $(WL_WIFI_WIN_PROF),-DWL_WIFI_WIN_PROF=$(WL_WIFI_WIN_PROF)) \
	    $(if $(WL_FFT256_PROF),-DWL_FFT256_PROF) \
	    $(if $(WL_FFT256_HALSTAT),-DWL_FFT256_HALSTAT) \
    $(if $(filter 0,$(WL_FFT256_TBURST)),,-DWL_FFT256_TBURST) \
    $(if $(filter 0,$(WL_FFT256_S2SPAIR)),,-DWL_FFT256_S2SPAIR) \
    $(if $(filter 0,$(WL_FFT256_S1SPAIR)),,-DWL_FFT256_S1SPAIR) -c $< -o $@

$(WW11BE_FFT): $(WCC_CORE_DIR)/wl_tiled_fft256.c $(WCC_INC_DIR)/wl_tiled_fft256.h \
               $(WC_CORE_DIR)/wl_fft256_xfer_gen.inc
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(WW11BE_OPT) $(WW11BE_ALIGN) -I$(CGRACC_WB_KB) \
	    $(if $(WL_FFT256_PROF),-DWL_FFT256_PROF) \
    $(if $(filter 0,$(WL_FFT256_TBURST)),,-DWL_FFT256_TBURST) \
    $(if $(filter 0,$(WL_FFT256_S2SPAIR)),,-DWL_FFT256_S2SPAIR) \
    $(if $(filter 0,$(WL_FFT256_S1SPAIR)),,-DWL_FFT256_S1SPAIR) \
    $(if $(filter 0,$(WL_FFT256_S1SCT)),,-DWL_FFT256_S1SCT) -c $< -o $@

$(WW11BE_VIT): $(WCC_CORE_DIR)/wl_tiled_viterbi.c $(WCC_INC_DIR)/wl_tiled_viterbi.h \
               $(WC_CORE_DIR)/s3_viterbi_step.h $(WC_CORE_DIR)/wl_viterbi_xfer_gen.inc
	@mkdir -p $(dir $@)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(WW11BE_OPT) $(WW11BE_ALIGN) -I$(CGRACC_WB_KB) \
	    $(if $(filter 0,$(WL_VIT_ASYNC)),-DWL_VIT_NO_ASYNC,) \
	    $(if $(filter 0,$(WL_VIT_XFER)),,-DWL_VIT_XFER) \
	    $(if $(filter 0,$(WL_VIT_LLR_SP)),,-DWL_VIT_LLR_SP) -c $< -o $@

$(WW11BE_ELF): start.S link_wlbench.ld $(WW11BE_OBJ) $(WW11BE_FFT) $(WW11BE_VIT) \
               $(WWIFI_CORE1) \
               $(WWIFI_CORE2) $(WWIFI_RGC) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
               $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WW11BE_OBJ) $(WW11BE_FFT) $(WW11BE_VIT) $(WWIFI_CORE1) $(WWIFI_CORE2) $(WWIFI_RGC) \
	    $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@

$(WW11BE_BIN): $(WW11BE_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_wifi_11be
wlbench_wifi_11be: $(WW11BE_BIN)

# ---- 非 LDPC 算子块核 smoke（tiled CGRA）：wl_tslice_fft8 / wl_tslice_fir8 ----
# 只链 bench + 强桩（host_stubs.o）+ tiled 运行时，不链 wlbench 内核弱符号；
# 这样 .bss 只有 bench 自己的几 KB 缓冲，门禁只判"算子结果逐字一致 + 桩无错"。
# 必须 WCC_TILED=1（gpcp_4x4_tiled + wl_cgra_tiled emit）；共享架构冻结不提供。
WLTOPS_OBJ := $(BUILD)/wl_tiled_ops_bm.o
WLTOPS_ELF := $(BUILD)/wl_tiled_ops_bm.elf
WLTOPS_BIN := $(BUILD)/wl_tiled_ops_bm.bin

$(WLTOPS_OBJ): $(BENCH)/wl_tiled_ops_bm.c $(CGRACC_WB_KB)/cgracc_target.h \
               $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -DWL_TOPS_STUBS=1 -c $< -o $@

$(WLTOPS_ELF): start.S link_wlbench.ld $(WLTOPS_OBJ) $(WCC_STUB_OBJ) \
               $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WLTOPS_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_tiled_ops_bm.dis

$(WLTOPS_BIN): $(WLTOPS_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_tiled_ops_bm
wlbench_tiled_ops_bm: $(WLTOPS_BIN)

# ---- FFT 描述符 0x0700 寄存器/FSM 骨架测试（P2.R1b）----
# 纯 MMIO 测试，不依赖 cgracc 内核；结果 12 字 @0x81E00000。
FFD_OBJ := $(BUILD)/wl_fft_desc_bm.o
FFD_ELF := $(BUILD)/wl_fft_desc_bm.elf
FFD_BIN := $(BUILD)/wl_fft_desc_bm.bin

$(FFD_OBJ): $(BENCH)/wl_fft_desc_bm.c $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -c $< -o $@

$(FFD_ELF): start.S link_wlbench.ld $(FFD_OBJ) $(WCC_STUB_OBJ) \
            $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(FFD_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@

$(FFD_BIN): $(FFD_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_fft_desc_bm
wl_fft_desc_bm: $(FFD_BIN)

# ---- AGU SPAD shuffle 单元测试（P2.R1d-1）----
# 纯 MMIO + SPAD 读写，不依赖 cgracc 内核；结果 12 字 @0x81E00000。
FFS_OBJ := $(BUILD)/wl_fft_shuffle_bm.o
FFS_ELF := $(BUILD)/wl_fft_shuffle_bm.elf
FFS_BIN := $(BUILD)/wl_fft_shuffle_bm.bin

$(FFS_OBJ): $(BENCH)/wl_fft_shuffle_bm.c $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -c $< -o $@

$(FFS_ELF): start.S link_wlbench.ld $(FFS_OBJ) $(WCC_STUB_OBJ) \
            $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(FFS_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@

$(FFS_BIN): $(FFS_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_fft_shuffle_bm
wl_fft_shuffle_bm: $(FFS_BIN)

# ---- R2.0 FFT64 全流水软件原型 ----
FFP_OBJ := $(BUILD)/wl_fft_pipeline_bm.o
FFP_ELF := $(BUILD)/wl_fft_pipeline_bm.elf
FFP_BIN := $(BUILD)/wl_fft_pipeline_bm.bin

$(FFP_OBJ): $(BENCH)/wl_fft_pipeline_bm.c $(CGRACC_WB_KB)/cgracc_target.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(FFP_ELF): start.S link_wlbench.ld $(FFP_OBJ) $(WCC_STUB_OBJ) \
            $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(FFP_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@

$(FFP_BIN): $(FFP_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_fft_pipeline_bm
wl_fft_pipeline_bm: $(FFP_BIN)

# ---- R2.1 FFT64 全流水硬件串链（一笔 0x0540 描述符） ----
FFC_OBJ := $(BUILD)/wl_fft_chain_bm.o
FFC_ELF := $(BUILD)/wl_fft_chain_bm.elf
FFC_BIN := $(BUILD)/wl_fft_chain_bm.bin

$(FFC_OBJ): $(BENCH)/wl_fft_chain_bm.c $(CGRACC_WB_KB)/cgracc_target.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) -c $< -o $@

$(FFC_ELF): start.S link_wlbench.ld $(FFC_OBJ) $(WCC_STUB_OBJ) \
            $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(FFC_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@

$(FFC_BIN): $(FFC_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_fft_chain_bm
wl_fft_chain_bm: $(FFC_BIN)

# ---- PHY 链真实数据算子门禁（FFT8/FIR8 接入 PHY 链数据）：需要整链 core ----
WTPH_OBJ := $(BUILD)/wlbench_cgra_tiled_phy_ops.o
WTPH_ELF := $(BUILD)/wlbench_cgra_tiled_phy_ops.elf
WTPH_BIN := $(BUILD)/wlbench_cgra_tiled_phy_ops.bin

$(WTPH_OBJ): $(BENCH)/wlbench_cgra_tiled_phy_ops_bm.c $(WCC_INC_DIR)/wlbench.h \
             $(WCC_INC_DIR)/wl_phy.h $(CGRACC_WB_KB)/cgracc_target.h $(WCC_FLAGS_STAMP)
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) -I$(CGRACC_WB_KB) \
	    -DWL_TOPS_STUBS=1 -c $< -o $@

$(WTPH_ELF): start.S link_wlbench.ld $(WTPH_OBJ) $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) \
             $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(WTPH_OBJ) $(WCC_CHAIN_OBJ) $(WCC_STUB_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wlbench_cgra_tiled_phy_ops.dis

$(WTPH_BIN): $(WTPH_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wlbench_cgra_tiled_phy_ops
wlbench_cgra_tiled_phy_ops: $(WTPH_BIN)


# ---- ISA v2（G1b）E0 定向向量：ABS / 变量移位 / CLZ / POPCNT / BSWAP ----
# 微码由 cgracc 从 wlbench_cgra/heldout/wl_isa_v2_probe.c 生成到
# cgracc/build/wb_isa_v2，本规则只负责编译链路。
ISA_V2_DIR      := ../../../cgracc/build/wb_isa_v2
ISA_V2_OBJ      := $(BUILD)/wl_isa_v2_bm.o
ISA_V2_STUB_OBJ := $(BUILD)/wl_isa_v2_stubs.o
ISA_V2_ELF      := $(BUILD)/wl_isa_v2.elf
ISA_V2_BIN      := $(BUILD)/wl_isa_v2.bin

$(ISA_V2_STUB_OBJ): $(ISA_V2_DIR)/host_stubs.c $(ISA_V2_DIR)/kernels.h \
                    $(ISA_V2_DIR)/cgracc_target.h
	env -u LD_LIBRARY_PATH $(CC) -I$(ISA_V2_DIR) $(WCC_CFLAGS) -c $< -o $@

$(ISA_V2_OBJ): $(BENCH)/wl_isa_v2_bm.c $(ISA_V2_DIR)/cgracc_target.h
	env -u LD_LIBRARY_PATH $(CC) -I$(ISA_V2_DIR) $(WCC_CFLAGS) -c $< -o $@

# bench 直接 #include host_stubs.c（与 crc24_bm 同模式），不再单独链桩对象。
$(ISA_V2_ELF): start.S link_wlbench.ld $(ISA_V2_OBJ) \
               $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(ISA_V2_OBJ) $(WCC_RUNTIME_OBJ) \
	    $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_isa_v2.dis

$(ISA_V2_BIN): $(ISA_V2_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_isa_v2
wl_isa_v2: $(ISA_V2_BIN)

# ---- G3 纯 CGRA BFP16（max + apply 两核，ISA v2 通用指令）----
BFP16_DIR       := ../../../cgracc/build/wb_bfp16_pure
BFP16_OBJ       := $(BUILD)/wl_bfp16_pure_bm.o
BFP16_ELF       := $(BUILD)/wl_bfp16_pure.elf
BFP16_BIN       := $(BUILD)/wl_bfp16_pure.bin

$(BFP16_OBJ): $(BENCH)/wl_bfp16_pure_bm.c $(BFP16_DIR)/cgracc_target.h
	env -u LD_LIBRARY_PATH $(CC) -I$(BFP16_DIR) $(WCC_CFLAGS) -c $< -o $@

$(BFP16_ELF): start.S link_wlbench.ld $(BFP16_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(BFP16_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_bfp16_pure.dis

$(BFP16_BIN): $(BFP16_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_bfp16_pure
wl_bfp16_pure: $(BFP16_BIN)

# ---- G3 跨算子：FIR8 运行期增益（wl_tslice_fir8_var，ISA v2 SHRV）----
FVAR_DIR        := ../../../cgracc/build/wb_fir8_var
FVAR_OBJ        := $(BUILD)/wl_fir8_var_bm.o
FVAR_ELF        := $(BUILD)/wl_fir8_var.elf
FVAR_BIN        := $(BUILD)/wl_fir8_var.bin

$(FVAR_OBJ): $(BENCH)/wl_fir8_var_bm.c $(FVAR_DIR)/cgracc_target.h
	env -u LD_LIBRARY_PATH $(CC) -I$(FVAR_DIR) $(WCC_CFLAGS) -c $< -o $@

$(FVAR_ELF): start.S link_wlbench.ld $(FVAR_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(FVAR_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_fir8_var.dis

$(FVAR_BIN): $(FVAR_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_fir8_var
wl_fir8_var: $(FVAR_BIN)

# ---- P3.1 demap64 原型（64QAM max-log tslice，16 tile = 16 SC）----
DM64_DIR        := ../../../cgracc/build/wb_demap64
DM64_OBJ        := $(BUILD)/wl_demap64_bm.o
DM64_ELF        := $(BUILD)/wl_demap64.elf
DM64_BIN        := $(BUILD)/wl_demap64.bin

$(DM64_OBJ): $(BENCH)/wl_demap64_bm.c $(DM64_DIR)/cgracc_target.h
	env -u LD_LIBRARY_PATH $(CC) -I$(DM64_DIR) $(WCC_CFLAGS) -c $< -o $@

$(DM64_ELF): start.S link_wlbench.ld $(DM64_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(DM64_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_demap64.dis

$(DM64_BIN): $(DM64_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_demap64
wl_demap64: $(DM64_BIN)

# ---- P3.1 接链微基准（_spad + AGU burst，核主序 A / 批主序 B 对照）----
DM64S_OBJ       := $(BUILD)/wl_demap64_spad_bm.o
DM64S_ELF       := $(BUILD)/wl_demap64_spad.elf
DM64S_BIN       := $(BUILD)/wl_demap64_spad.bin

$(DM64S_OBJ): $(BENCH)/wl_demap64_spad_bm.c $(DM64_DIR)/cgracc_target.h
	env -u LD_LIBRARY_PATH $(CC) -I$(DM64_DIR) $(WCC_CFLAGS) -c $< -o $@

$(DM64S_ELF): start.S link_wlbench.ld $(DM64S_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o
	env -u LD_LIBRARY_PATH $(CC) $(WCC_CFLAGS) $(LDFLAGS_WB) start.S \
	    $(DM64S_OBJ) $(WCC_RUNTIME_OBJ) $(BUILD)/wl_fast_zero.o -o $@
	env -u LD_LIBRARY_PATH $(OBJDUMP) -d $@ > $(BUILD)/wl_demap64_spad.dis

$(DM64S_BIN): $(DM64S_ELF)
	env -u LD_LIBRARY_PATH $(OBJCOPY) -O binary $< $@
	@ls -l $@

.PHONY: wl_demap64_spad
wl_demap64_spad: $(DM64S_BIN)
