# wlbench_cgra —— 面向 cgracc 的 wlbench 变体（仅 default 主链路）
#
# 本目录由 wlbench/ 复制而来，原 wlbench/ 零改动。与源仓的差异只有三处：
#   1. 只构建 default preset 主链路：overload/cell-edge/high-mobility/phy-heavy/
#      nr-full 与重负载算子（core/wl_heavy.c、heavy_selftest、perf_probe）不进构建；
#   2. 产物落在变体自有 build/，host 可执行名为 build/wlbench_cgra_host；
#   3. 新增 golden 重算与 CGRA 混合构建入口（tools/gen_golden.sh、tools/cgra_build.sh）。
#
# 产物：
#   build/libwlbench.a        核心静态库（无 main）
#   build/libwlbench_prog.a   程序层静态库（无 main）
#   build/wlbench_cgra_host   host 可执行
# 库文件名与原仓保持一致：vp/Makefile 与 vp/tools/gen_mixed.sh 按此名取库，
# 因此复用 VP 工具链时不需要改任何 VP 脚本（R6）。
#
# WL_CGRA_LEAF=1（默认）：core/ 走 C-BLK@1 块核路径；=0 回落到原浮点参考路径。
# 该宏参与 core/ 编译，切换后必须 make clean（同一 build/ 目录不做变体隔离）。
CC     ?= gcc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off

WL_CGRA_LEAF ?= 1
CFLAGS += -DWL_CGRA_LEAF=$(WL_CGRA_LEAF)

BUILD   := build
ROOT    := $(abspath $(CURDIR)/..)
VP_ROOT ?= $(ROOT)/vp
ARCH    ?= gpcp_4x4

# ------------------------------------------------------------------ 源文件清单
# 不含 core/wl_heavy.c 与 core/wl_phy_fixed.c：重负载算子与 Q16 全链路 PHY
# 都不在 default 主链路内，变体的定点化走 wl_fixed + 块核，而不是旧 Q16 PHY。
# C-BLK@1 块核源 wl_fft_blk.c / wl_scalar_blk.c 始终参与构建：WL_CGRA_LEAF=1
# 时被 wl_phy.c 调用；=0 时无调用者，不影响浮点参考路径行为。
# 旧 Q16 叶核源（wl_fft_cgra/wl_mmse_cgra/wl_demap_cgra）保留为 host 侧参考实现。
CORE_SRC := core/wl_config.c core/wl_rng.c core/wl_channel.c core/wl_mac.c \
            core/wl_result.c core/wl_bench.c core/wl_crc.c core/wl_ldpc.c \
            core/wl_phy.c core/wl_fixed.c core/wl_fft_cgra.c \
            core/wl_ldpc_cgra.c core/wl_mmse_cgra.c core/wl_demap_cgra.c \
            core/wl_fft_blk.c core/wl_scalar_blk.c core/wl_map_blk.c \
            core/wl_bitops.c core/wl_bitops_blk.c core/wl_viterbi.c core/wl_viterbi_blk.c

PROG_SRC := programs/wl_run.c programs/wl_cli.c programs/wl_report.c \
            programs/wl_emit.c programs/wl_fmt.c

AM_COMMON_SRC := am/common/am_sink.c
AM_SRC        := am/host/am_host.c

HDR := include/wlbench.h include/wl_phy.h include/wl_ldpc.h \
       include/wl_ldpc_bg2.h include/wl_ldpc_golden.h include/wl_heavy.h \
       include/wl_compat.h include/wl_am.h include/wl_program.h \
       include/wl_fixed.h include/wl_fft_cgra.h include/wl_ldpc_cgra.h \
       include/wl_mmse_cgra.h include/wl_demap_cgra.h include/wl_cgra_blk.h \
       include/wl_bitops.h include/wl_viterbi.h \
       core/wl_internal.h core/wl_math.h \
       programs/wl_cli.h programs/wl_report.h programs/wl_emit.h \
       programs/wl_fmt.h programs/wl_prog_internal.h am/common/am_sink.h

LIBW    := $(BUILD)/libwlbench.a
LIBAPP  := $(BUILD)/libwlbench_prog.a
HOST    := $(BUILD)/wlbench_cgra_host

CORE_OBJ      := $(CORE_SRC:%.c=$(BUILD)/%.o)
PROG_OBJ      := $(PROG_SRC:%.c=$(BUILD)/%.o)
AM_COMMON_OBJ := $(AM_COMMON_SRC:%.c=$(BUILD)/%.o)
AM_OBJ        := $(AM_SRC:%.c=$(BUILD)/%.o)

INCS := -Iinclude -Icore -Iprograms -Iam/common

SLOTS ?= 200
SEED  ?= 1
PY    ?= $(shell command -v python3 >/dev/null 2>&1 && echo python3 || echo python)

# ------------------------------------------------------------------ 构建规则
all: $(HOST)

$(BUILD):
	@mkdir -p $(BUILD)

$(BUILD)/%.o: %.c $(HDR) | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INCS) -c $< -o $@

$(LIBW): $(CORE_OBJ)
	@mkdir -p $(dir $@)
	ar rcs $@ $^

$(LIBAPP): $(PROG_OBJ)
	@mkdir -p $(dir $@)
	ar rcs $@ $^

$(HOST): $(LIBW) $(PROG_OBJ) $(AM_COMMON_OBJ) $(AM_OBJ)
	$(CC) $(CFLAGS) -o $@ $(PROG_OBJ) $(AM_COMMON_OBJ) $(AM_OBJ) $(LIBW)

# VP/Makefile 与 vp/tools/gen_mixed.sh 都按 `make -C $(WB) BUILD=build lib prog-lib`
# 取库，目标名与库名必须保持不变。
lib: $(LIBW)

prog-lib: $(LIBAPP)

# ------------------------------------------------------------------ golden
# result 级锚点：固定 preset/slots/seed 的 309 字结果，防止后续改动静默漂移。
# 文件首行注释标明来源；算法/行为预期变化后用 `make golden` 重算。
GOLDEN_DIR     := testbench/golden
GOLDEN_DEFAULT := $(GOLDEN_DIR)/default_s20_seed1.txt
GOLDEN_COMBO   := $(GOLDEN_DIR)/combo-s_s20_seed1.txt
GOLDEN_MIMO    := $(GOLDEN_DIR)/mimo-4x4_s20_seed1.txt
GOLDEN_LITE    := $(GOLDEN_DIR)/lite_s2_seed1.txt
GOLDEN_SMOKE   := $(GOLDEN_DIR)/smoke_s1_seed1.txt
GOLDEN_SCHEMA  := $(shell cd $(CURDIR) && $(PY) -c \
    "import sys; sys.path.insert(0, 'testbench'); import result_spec as S; print(S.C.SCHEMA)")

golden: $(HOST)
	@mkdir -p $(GOLDEN_DIR)
	@for spec in default:20 combo-s:20 mimo-4x4:20 lite:2 smoke:1; do \
	  p=$${spec%%:*}; s=$${spec##*:}; \
	  case $$p in lite) args="--lite" ;; smoke) args="--smoke" ;; \
	    *) args="--preset $$p --slots $$s" ;; esac; \
	  $(HOST) $$args --seed 1 --quiet \
	      --result $(BUILD)/golden_$$p.txt || exit 1; \
	  { echo "# wlbench result golden: preset=$$p slots=$$s seed=1 schema=$(GOLDEN_SCHEMA)"; \
	    grep -v '^#' $(BUILD)/golden_$$p.txt; } > $(GOLDEN_DIR)/$${p}_s$${s}_seed1.txt; \
	done
	@echo "golden 已重算：$(GOLDEN_DIR)"

golden-check: $(HOST)
	$(PY) testbench/check.py --host $(HOST) \
	    --args "--preset default --slots 20 --seed 1" --against $(GOLDEN_DEFAULT)
	$(PY) testbench/check.py --host $(HOST) \
	    --args "--preset combo-s --slots 20 --seed 1" --against $(GOLDEN_COMBO)
	$(PY) testbench/check.py --host $(HOST) \
	    --args "--preset mimo-4x4 --slots 20 --seed 1" --against $(GOLDEN_MIMO)
	$(PY) testbench/check.py --host $(HOST) \
	    --args "--lite" --against $(GOLDEN_LITE)
	$(PY) testbench/check.py --host $(HOST) \
	    --args "--smoke" --against $(GOLDEN_SMOKE)

# ---------------------------------------------------------------- v5 preset 门禁
# 每个真实化维度至少一个代表 preset；combo-s/m/l 覆盖全维度组合（规模递增）。
# slots 只求正确性与不变量（与时长无关）：combo-l 维度乘法最重，用 10 slot。
GATE_PRESETS := default traffic-mix channel-tdl-c interference-mild \
                ca-3cc multi-cell-3 mimo-4x4 qos-mix rlc-pdcp fronthaul \
                combo-s combo-m combo-l

gate-presets: $(HOST)
	@mkdir -p $(BUILD)/presets
	@for p in $(GATE_PRESETS); do \
	  case $$p in combo-l) slots=10 ;; *) slots=20 ;; esac; \
	  echo "== preset $$p (slots=$$slots) =="; \
	  $(HOST) --preset $$p --slots $$slots --seed 1 --quiet \
	      --result $(BUILD)/presets/$$p.txt || exit 1; \
	  $(PY) testbench/check.py --host $(HOST) \
	      --args "--preset $$p --slots $$slots --seed 1" || exit 1; \
	  $(PY) testbench/ref_model.py --result $(BUILD)/presets/$$p.txt || exit 1; \
	done

# 分层对账：整数/定点核逐字，浮点核按声明容差（FFT/MMSE 2e-3，16/64QAM 5e-3）。
# 默认比对变体 golden（块核路径）；要对比 WL_CGRA_LEAF=0 的浮点参考，
# 传 REF=/path/ref.txt 启用“块核路径 vs 参考路径”容差比对。
check: $(HOST) golden-check
	$(PY) tools/check_layered.py --host $(HOST) \
	    --args "--preset default --slots $(SLOTS) --seed $(SEED)" $(if $(REF),--ref $(REF))

# 轻量门禁：v5 preset 网格（check+ref_model）+ result golden。
gate: $(HOST) gate-presets golden-check

# 灵敏度/稳定性自检（meta-validation）：多 seed 方差 + 两档配置区分度。
meta: $(HOST)
	$(PY) eval/sensitivity.py --host $(HOST)

# ------------------------------------------------------------------ CGRA 混合构建
cgra:
	ROOT=$(ROOT) VP=$(VP_ROOT) ARCH=$(ARCH) bash tools/cgra_build.sh

# 需要 tools/run_vp_cgra.sh（VP 跑通 + mixed_check + 利用率报告）。
vp-check: $(HOST)
	bash tools/run_vp_cgra.sh

clean:
	rm -rf $(BUILD)

.PHONY: all lib prog-lib golden golden-check gate-presets check gate meta \
        cgra vp-check clean