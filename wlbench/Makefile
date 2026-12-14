# wlbench —— AM 分层构建（core/ + programs/ + am/）
#
# 分层与依赖方向（严格单向，core 不反向依赖任何人）：
#
#     am/<platform>  ──>  programs  ──>  core
#     4 原语 + main      主流程/打印     纯计算
#
# 产物：
#   build/libwlbench.a          核心静态库（**无 main**，见 make am-audit）
#   build/wlbench_<PLATFORM>    可执行（默认 PLATFORM=host -> build/wlbench_host）
#   build/phy_selftest / heavy_selftest / perf_probe / ldpc_golden
#
# 变体隔离（必须）：Q16 与浮点的 SRC 与 CFLAGS 都不同但目标名相同。
# 若共用 build/，先浮点后 `make WL_PHY_Q16=1` 时 make 只比 mtime，会判定
# "Nothing to be done" 而静默复用浮点二进制 —— 门禁证据随之失真。
# 因此变体用独立输出目录（build/ vs build/q16/），切换即重建。
# 注意：`CC ?= gcc` 在本仓库里格式上不会生效 —— GNU make 预定义了 CC=cc，
# 而 `?=` 只在变量未定义时赋值。`cc` 在 Debian/Ubuntu 上是 gcc 的符号链接，
# 行为等价，故不改写（改 `CC := gcc` 会让交叉编译/指定编译器需要显式覆盖）。
# 需要指定编译器时直接用命令行变量：make CC=gcc-12 / make CC=riscv64-linux-gnu-gcc
CC       ?= gcc
CFLAGS   ?= -O2 -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off

PLATFORM    ?= host
WL_PHY_Q16  ?= 0
ifeq ($(WL_PHY_Q16),1)
CFLAGS      += -DWL_PHY_Q16=1
BUILD       := build/q16
else
BUILD       := build
endif

# 外部平台仓库（make vp 委托构建，单一所有者，避免两处链接规则漂移）
VP_ROOT     ?= ../vp

# ------------------------------------------------------------------ 源文件清单
CORE_SRC := core/wl_config.c core/wl_rng.c core/wl_channel.c core/wl_mac.c \
            core/wl_result.c core/wl_bench.c core/wl_crc.c core/wl_ldpc.c \
            core/wl_phy.c core/wl_heavy.c
ifeq ($(WL_PHY_Q16),1)
CORE_SRC += core/wl_phy_fixed.c
endif

# 程序层：跨平台一字不改（只经 4 原语输出）。
PROG_SRC := programs/wl_run.c programs/wl_cli.c programs/wl_report.c \
            programs/wl_emit.c programs/wl_fmt.c

# 平台层：换平台只换这一个变量。
AM_COMMON_SRC := am/common/am_sink.c
AM_SRC        := am/$(PLATFORM)/am_$(PLATFORM).c

HDR := include/wlbench.h include/wl_phy.h include/wl_phy_fixed.h \
       include/wl_heavy.h include/wl_ldpc.h include/wl_ldpc_bg2.h \
       include/wl_ldpc_golden.h include/wl_compat.h include/wl_am.h \
       include/wl_program.h core/wl_internal.h core/wl_math.h \
       programs/wl_cli.h programs/wl_report.h programs/wl_emit.h \
       programs/wl_fmt.h programs/wl_prog_internal.h programs/wl_emitf.h \
       am/common/am_sink.h

LIBW      := $(BUILD)/libwlbench.a
# 程序层静态库：核心库 + 程序库由平台自行组合。两者都**不含 main**
# （main 只在 am/<platform>/ 里），因此外部平台可以直接链接这两个库。
LIBAPP    := $(BUILD)/libwlbench_prog.a
HOST      := $(BUILD)/wlbench_$(PLATFORM)
PHYTEST   := $(BUILD)/phy_selftest
HEAVYTEST := $(BUILD)/heavy_selftest
PERF      := $(BUILD)/perf_probe
LDPCGEN   := $(BUILD)/ldpc_golden
AMCHECK   := $(BUILD)/am_smoke

CORE_OBJ      := $(CORE_SRC:%.c=$(BUILD)/%.o)
PROG_OBJ      := $(PROG_SRC:%.c=$(BUILD)/%.o)
AM_COMMON_OBJ := $(AM_COMMON_SRC:%.c=$(BUILD)/%.o)
AM_OBJ        := $(AM_SRC:%.c=$(BUILD)/%.o)

# 自检程序自己带 main，因此链接 am_host.c 的"无 main"变体（同一份实现）。
AM_NOMAIN  := $(BUILD)/am/host/am_host_nomain.o
EMITF_OBJ  := $(BUILD)/programs/wl_emitf.o
EMIT_LIB   := $(BUILD)/programs/wl_emit.o $(BUILD)/programs/wl_fmt.o
SELFTEST_AM := $(AM_COMMON_OBJ) $(AM_NOMAIN) $(EMITF_OBJ) $(EMIT_LIB)

INCS := -Iinclude -Icore -Iprograms -Iam/common

ARGS    ?= --scenario mixed --slots 200 --seed 1
REPEAT  ?= 1
CYCLES  ?=
SLOTS   ?= 200
CLOCK   ?= 500
CORRECT ?=
# 测速 harness 参数（见 docs/perf-baseline.md）
PROBE_RUNS  ?= 200
PROBE_WARM  ?= 20
PROBE_PRESET ?= nr-full
PROBE_OPT   ?= -O2

# ------------------------------------------------------------------ 构建规则
# 换平台只改 PLATFORM 一个变量。vp 的模型是 C++ 且住在外部仓库，
# 因此 PLATFORM=vp 的默认目标委托给 `make vp`（单一所有者），
# 而不是在本仓库里链接 am/vp/am_vp.o（会缺 gpcp_vp_* 符号）。
ifeq ($(PLATFORM),vp)
all: vp
else
all: $(HOST)
endif

$(BUILD):
	@mkdir -p $(BUILD)

$(BUILD)/%.o: %.c $(HDR) | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INCS) -c $< -o $@

# 自检程序带自己的 main，故 am_host.c 需要一个"无 main"变体对象（实现同一份）。
$(AM_NOMAIN): am/host/am_host.c $(HDR) | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DWL_AM_NO_MAIN $(INCS) -c $< -o $@

# 核心库：只含 core/*.o，绝不包含任何 main / I-O 符号。
$(LIBW): $(CORE_OBJ)
	@mkdir -p $(dir $@)
	ar rcs $@ $^

# 可执行：程序层 + 平台层在前，核心库放最后（库只被链接方）。
$(HOST): $(LIBW) $(PROG_OBJ) $(AM_COMMON_OBJ) $(AM_OBJ)
	$(CC) $(CFLAGS) -o $@ $(PROG_OBJ) $(AM_COMMON_OBJ) $(AM_OBJ) $(LIBW)

lib: $(LIBW)

# 程序层库：跨平台不变的 wl_run/wl_cli/wl_report/wl_emit/wl_fmt（无 main）。
$(LIBAPP): $(PROG_OBJ)
	@mkdir -p $(dir $@)
	ar rcs $@ $^

prog-lib: $(LIBAPP)

$(PHYTEST): $(LIBW) $(BUILD)/programs/phy_selftest.o $(SELFTEST_AM)
	$(CC) $(CFLAGS) -o $@ $(BUILD)/programs/phy_selftest.o $(SELFTEST_AM) $(LIBW)

$(HEAVYTEST): $(LIBW) $(BUILD)/programs/heavy_selftest.o $(SELFTEST_AM)
	$(CC) $(CFLAGS) -o $@ $(BUILD)/programs/heavy_selftest.o $(SELFTEST_AM) $(LIBW)

$(PERF): $(LIBW) $(BUILD)/programs/perf_probe.o $(SELFTEST_AM)
	$(CC) $(PROBE_OPT) -std=c11 -Wall -Wextra -ffp-contract=off -o $@ \
		$(BUILD)/programs/perf_probe.o $(SELFTEST_AM) $(LIBW)

$(LDPCGEN): tools/ldpc_golden.c core/wl_ldpc.c $(HDR) | $(BUILD)
	$(CC) -O2 -std=c11 -Wall -Wextra -Iinclude -Icore -o $@ \
		tools/ldpc_golden.c core/wl_ldpc.c

# AM 原语冒烟（P0-4/P1-5）：自己带 main，故链接 am_host 的"无 main"变体。
$(AMCHECK): programs/selftests/am_smoke.c $(AM_COMMON_OBJ) $(AM_NOMAIN) $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(INCS) -o $@ programs/selftests/am_smoke.c \
		$(AM_COMMON_OBJ) $(AM_NOMAIN)

# 格式化对拍（唯一允许用 snprintf 的程序，见其文件头说明）。
FMTTEST := $(BUILD)/fmt_selftest
$(FMTTEST): programs/selftests/fmt_selftest.c $(BUILD)/programs/wl_fmt.o $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(INCS) -o $@ programs/selftests/fmt_selftest.c \
		$(BUILD)/programs/wl_fmt.o

# 基线二进制：用 git worktree 检出重构前提交并原样构建。
# 这是 am-ab 的唯一可信参照（A/B 必须拿"改造前的同一份源码"编译，不能用历史产物）。
BASE_COMMIT ?= 30ecaf8
BASELINE    ?= $(BUILD)/baseline/wlbench_host_base
$(BASELINE):
	@echo "== 重建基线二进制：git worktree $(BASE_COMMIT) -> $@"
	rm -rf $(BUILD)/baseline-src
	@mkdir -p $(BUILD)/baseline
	git worktree add --detach $(BUILD)/baseline-src $(BASE_COMMIT)
	$(MAKE) -C $(BUILD)/baseline-src
	cp $(BUILD)/baseline-src/build/wlbench_host $@
	git worktree remove --force $(BUILD)/baseline-src
	@echo "   基线就绪: $@"

baseline: $(BASELINE)

# ------------------------------------------------------------------ 门禁：契约 / 数值 / 回归
# 契约单一来源门禁：重新生成并比对生成物。
contract-check:
	python3 tools/gen_contract.py --check

# PHY 数值自检：FFT 对拍、星座功率、AWGN BER、LDPC 回环、BLER 瀑布、满带宽。
phy: $(PHYTEST)
	$(PHYTEST)

# 重负载算子自检：8192 点 FFT 对拍、LDPC 双工作点回环、MIMO 无噪恢复。
heavy: $(HEAVYTEST)
	$(HEAVYTEST)

REF_RESULT := $(BUILD)/refcheck_result.txt

$(REF_RESULT): $(HOST) | $(BUILD)
	$(HOST) $(ARGS) --quiet --result $@

refcheck: $(REF_RESULT)
	python3 testbench/ref_model.py --result $(REF_RESULT) --selftest
	python3 testbench/ref_model.py --result $(REF_RESULT)

test: contract-check $(HOST) $(PHYTEST) $(HEAVYTEST) $(REF_RESULT)
	python3 testbench/check.py --host $(HOST) --selftest
	$(PHYTEST)
	$(HEAVYTEST)
	python3 testbench/heavy_check.py --host $(HOST)
	python3 testbench/ref_model.py --result $(REF_RESULT) --selftest
	python3 testbench/ref_model.py --result $(REF_RESULT)

check: contract-check $(HOST) $(REF_RESULT) golden-check
	python3 testbench/check.py --host $(HOST) --args "$(ARGS)"
	python3 testbench/ref_model.py --result $(REF_RESULT) --selftest
	python3 testbench/ref_model.py --result $(REF_RESULT)

score:
	python3 eval/score.py --cycles $(CYCLES) --slots $(SLOTS) \
		--clock-mhz $(CLOCK) $(if $(CORRECT),--correct $(CORRECT),)

names: contract-check $(HOST)
	python3 testbench/check.py --host $(HOST) --print-names

bg2:
	python3 tools/gen_ldpc_bg2.py

# LDPC golden 常量（Zc=80 / Zc=208 的编码与译码 FNV），改内核后重建。
ldpc-golden: $(LDPCGEN)
	$(LDPCGEN)

# 原型测速：单链路 prepare+RX 的每 slot 墙钟耗时（见 docs/perf-baseline.md）。
perf: $(PERF)
	$(PERF) --preset $(PROBE_PRESET) --runs $(PROBE_RUNS) --warm $(PROBE_WARM)

# 算法或编译方式变化后重建重负载校验和 golden。
heavy-golden: $(HOST)
	python3 testbench/heavy_check.py --host $(HOST) --write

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
	  python3 testbench/check.py --host $(HOST) \
	      --args "--preset $$p --slots $$slots --seed 1" || exit 1; \
	  python3 testbench/ref_model.py --result $(BUILD)/presets/$$p.txt || exit 1; \
	done

# ---------------------------------------------------------------- v5 result golden
# result 级锚点：固定 preset/slots/seed 的 309 字结果，防止后续改动静默漂移。
# 文件首行注释标明来源；算法/行为预期变化后用 `make golden` 重算。
GOLDEN_DIR     := testbench/golden
GOLDEN_DEFAULT := $(GOLDEN_DIR)/default_s20_seed1.txt
GOLDEN_COMBO   := $(GOLDEN_DIR)/combo-s_s20_seed1.txt
GOLDEN_MIMO    := $(GOLDEN_DIR)/mimo-4x4_s20_seed1.txt
GOLDEN_SMOKE   := $(GOLDEN_DIR)/smoke_s1_seed1.txt
GOLDEN_SCHEMA  := $(shell cd $(CURDIR) && python3 -c \
    "import sys; sys.path.insert(0, 'testbench'); import result_spec as S; print(S.C.SCHEMA)")

golden: $(HOST)
	@mkdir -p $(GOLDEN_DIR)
	@for spec in default:20 combo-s:20 mimo-4x4:20; do \
	  p=$${spec%%:*}; s=$${spec##*:}; \
	  $(HOST) --preset $$p --slots $$s --seed 1 --quiet \
	      --result $(BUILD)/golden_$$p.txt || exit 1; \
	  { echo "# wlbench result golden: preset=$$p slots=$$s seed=1 schema=$(GOLDEN_SCHEMA)"; \
	    grep -v '^#' $(BUILD)/golden_$$p.txt; } > $(GOLDEN_DIR)/$${p}_s$${s}_seed1.txt; \
	done
	@$(HOST) --smoke --quiet --result $(BUILD)/golden_smoke.txt || exit 1
	@{ echo "# wlbench result golden: smoke=1 slots=1 seed=1 schema=$(GOLDEN_SCHEMA)"; \
	   grep -v '^#' $(BUILD)/golden_smoke.txt; } > $(GOLDEN_SMOKE)
	@echo "golden 已重算：$(GOLDEN_DIR)"

golden-check: $(HOST)
	python3 testbench/check.py --host $(HOST) --args "--preset default --slots 20 --seed 1" --against $(GOLDEN_DEFAULT)
	python3 testbench/check.py --host $(HOST) --args "--preset combo-s --slots 20 --seed 1" --against $(GOLDEN_COMBO)
	python3 testbench/check.py --host $(HOST) --args "--preset mimo-4x4 --slots 20 --seed 1" --against $(GOLDEN_MIMO)
	python3 testbench/check.py --host $(HOST) --smoke --against $(GOLDEN_SMOKE)

# 轻量门禁：preset × seed 网格 + 重负载误码门禁，无需周期输入。
# 两段：(1) default/overload 的常规回归；(2) nr-full 满带宽工作点（273 PRB / 4096 FFT /
# LDPC）的短跑回归 —— 满带宽不能只靠 phy_selftest 的 2 条链路覆盖。
gate: $(HOST) gate-presets golden-check
	python3 eval/multiseed.py --host $(HOST) \
	    --base "--scenario nr-only" --presets default,overload \
	    --seeds 1,2 --slots 50 --heavy --gate --no-timing
	python3 eval/multiseed.py --host $(HOST) \
	    --base "--scenario nr-only" --presets nr-full \
	    --seeds 1 --slots 5 --heavy --gate --no-timing --repeat 2

# 灵敏度/稳定性自检（meta-validation）：多 seed 方差 + 两档配置区分度。
meta: $(HOST)
	python3 eval/sensitivity.py --host $(HOST)

smoke: $(HOST)
	$(HOST) $(ARGS) --repeat $(REPEAT)

# ---------------------------------------------------------------- AM 分层门禁
# 静态审计：核心库无 main、core/ 零 I/O、全仓无动态内存（A1 / A8 证据）
am-audit: lib
	@bash tools/am_audit.sh $(BUILD)

# 原语冒烟：putch 顺序 / putstr 等价 / halt 退出码 / uptime 单调（P1-5）
am-check: $(AMCHECK) $(HOST)
	@echo "== am-check: host 平台 4 原语冒烟 =="
	@$(AMCHECK)
	@$(AMCHECK) putch > $(BUILD)/am_putch.txt && \
	  [ "$$(cat $(BUILD)/am_putch.txt)" = "0123456789" ] && echo "  OK   putch 逐字符顺序"
	@$(AMCHECK) putstr > $(BUILD)/am_putstr.txt && \
	  [ "$$(cat $(BUILD)/am_putstr.txt)" = "putstr-ok" ] && echo "  OK   putstr 与 putch 等价"
	@$(AMCHECK) halt0; [ $$? -eq 0 ] && echo "  OK   halt(0) 退出码"
	@$(AMCHECK) halt7; [ $$? -eq 7 ] && echo "  OK   halt(7) 退出码"
	@echo "AM-CHECK PASS"

# 格式化对拍：自写 %.Nf / %.Ne / %g 与 glibc snprintf 逐字一致
fmt-selftest: $(FMTTEST)
	$(FMTTEST)

# 逐字 A/B：基线二进制（改造前）vs 当前 host（契约不漂移，A4 证据）
am-ab: $(HOST) $(BASELINE)
	bash tools/am_ab_diff.sh $(BASELINE) $(HOST) $(BUILD)/ab_diff

# 逐字 A/B（静默路径快速版，只跑 --quiet --result/--json/--heavy-result 网格）
am-ab-quiet: $(HOST) $(BASELINE)
	bash tools/am_ab_diff.sh $(BASELINE) $(HOST) $(BUILD)/ab_diff_quiet --quiet-only

# 跨平台对账：host vs vp（A3 证据）。产物由 `make vp` 落在 $(BUILD)/vp/（不污染
# vp 仓库），路径与 `vp:` 目标里 `BUILD=$(abspath $(BUILD)/vp)` 的产物一致：
#   相对形式 $(BUILD)/vp/gpcp-vp  ≡  绝对形式 $(abspath $(BUILD)/vp)/gpcp-vp
# 也可 VP_BIN=../vp/build/gpcp-vp 指向 vp 仓库自建的可执行。
VP_BIN ?= $(BUILD)/vp/gpcp-vp

# 让"一键门禁"真的是一键：am-cross 依赖 VP 可执行，缺了就自动委托构建，
# 不再要求调用方先手工 `make vp`。
$(VP_BIN): | $(BUILD)
	$(MAKE) vp

am-cross: $(HOST) $(VP_BIN)
	@if [ ! -x $(VP_BIN) ]; then \
		echo "缺少 VP 可执行: $(VP_BIN)（先 VP_ROOT=<path> make vp，或用 VP_BIN=<path> 指定）"; exit 2; fi
	bash tools/am_ab_diff.sh $(HOST) $(VP_BIN) $(BUILD)/am_cross

# make vp：委托 VP 仓库构建（单一所有者）。wlbench 侧只提供 am/vp/ 与 PLATFORM=vp 目标。
vp:
	@if [ ! -f $(VP_ROOT)/Makefile ]; then \
		echo "缺少 VP 仓库: $(VP_ROOT)（用 VP_ROOT=<path> 指定）"; exit 2; fi
	$(MAKE) -C $(VP_ROOT) WB=$(CURDIR) BUILD=$(abspath $(BUILD)/vp)

# AM 分层一键门禁：静态审计 + 原语冒烟 + 格式化对拍 + 逐字 A/B + 跨平台对账。
#
# am-cross 会自动 `make vp`（见上面的 $(VP_BIN) 规则），因此有 VP 仓库时
# `make gate-am` 真的是一条命令跑完五步。纯 host 环境（没有 ../vp）不把它做成
# 硬失败：跳过 am-cross 并**显式打印 SKIP 行**，其余四步照跑；需要跨平台证据时
# 再 `VP_ROOT=<path> make am-cross`。
gate-am: $(HOST)
	$(MAKE) am-audit
	$(MAKE) am-check
	$(MAKE) fmt-selftest
	$(MAKE) am-ab
	@if [ -f $(VP_ROOT)/Makefile ]; then \
		$(MAKE) am-cross; \
	else \
		echo "  SKIP am-cross：未找到 VP 仓库（VP_ROOT=$(VP_ROOT)）"; \
		echo "        跨平台对账需要 VP；纯 host 环境请用 make gate，或单独跑各目标"; \
	fi
	@echo "GATE-AM PASS（若上面出现 SKIP 行，该步骤未执行）"

# 清掉两个变体的输出目录（build/ 浮点、build/q16 定点）
clean:
	rm -rf build

.PHONY: all lib prog-lib vp test check score names smoke clean phy heavy refcheck bg2 \
        heavy-golden gate gate-am contract-check perf ldpc-golden \
        gate-presets golden golden-check meta \
        am-audit am-check fmt-selftest am-ab am-ab-quiet am-cross baseline
