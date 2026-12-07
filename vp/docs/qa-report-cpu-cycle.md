# QA 独立验证报告 —— VP CPU 指令周期建模 + vp 独立成仓

- **验证人**：QA 工程师 Edward（严过关）
- **日期**：2026-11-28
- **验证对象**：第 1 轮 vp 仓 HEAD `9b48c44`（7 commits）× wlbench `2c696fa`；第 2 轮 vp 仓 HEAD `9f6a4cb`（+2 个 fix commits）
- **立场**：全新视角独立复验，不采信施工方自报数字；自报数字仅作对照。
- **轮次**：第 1 轮（全部用例一次执行完毕）＋ 第 2 轮回归（P1/P2 修复验证，见文末"第 2 轮回归"章节）

## 0. 环境与结论速览

| 项 | 结果 |
|---|---|
| 工具链 | qemu-riscv64 6.2.0 / riscv64-linux-gnu-gcc 11.4.0 / gcov 11.4.0 / objdump 2.38 / python 3.10.12 |
| 仓库规范 | PASS |
| A1 标定可复现 | PASS（数值逐值一致，1 个文档化字段差异） |
| A2 确定性 | PASS |
| A7 IPC 线性 | PASS（偶数 insn 精确减半；奇数 insn ±1 为规格内舍入） |
| 数表抽验 | PASS（系数反推锚点全在残差内；独立重算 per-function 逐值命中） |
| 独立手工核对 | **发现 P1 问题**：gcda2insn.py 丢弃 gcov `*` 计数行，系统化低估 |
| 未命中负例 | PASS（no-table / no-entry / fingerprint / low-confidence-S 四类全验证） |
| 指纹篡改 | PASS（强编后 missing(fingerprint) + gate exit 3，还原恢复）+ **发现 P2 构建依赖缺口** |
| nr-full low_confidence | PASS |
| fork 漂移 | PASS |
| 现有门禁 | PASS（make check / test_vp.py / test_calib.py 全 exit 0） |
| **第 1 轮总体判定** | **PASS（附 2 项问题路由 Engineer，见 §10）** |
| **第 2 轮回归（P1/P2 修复验证）** | **P1 收敛 0.0000%、P2 依赖修复生效、自检在位、门禁全过 → PASS / 路由 NoOne（详见文末第 2 轮章节）** |

---

## 1. 仓库规范 — PASS

- `git -C vp log --oneline`：7 commits，`9b48c44`（T05 清理）为 HEAD；结构含现状快照（191f0b6）→ 增量基础设施（85ee95b）→ 标定工具链（0c6c5b1）→ 出表（0705247）→ 查表运行时（7b4fa22）→ 确定性验证（e57e7e7）→ 全局清理（9b48c44），演进可回溯。
- `git -C vp status` 与 `git -C wlbench status` 验证结束时均为干净（wlbench 零改动声明核实：整个验证期间 `--porcelain` 始终为空；中途 QA 指纹测试的改动已 `git checkout` 还原）。
- `.gitignore` 覆盖：`build/`、`build.log`、`__pycache__/`、`*.pyc`、`*.o`、`*.rv`、`*.gcda`、`*.gcno`、`*.gcov`、`calib-work/` —— 覆盖完整。
- README §"对 wlbench 的路径依赖（仓库独立性声明）"存在（README.md:87 起），含构建前置（`make -C /mnt/d/Data/GPCP/wlbench`）说明。PASS。

## 2. A1 标定可复现 — PASS

操作：备份入库表 → 删除 default 表项 → `bash tools/calibrate_cpu.sh --preset default --seed 1 --keep-workdir`（exit 0，33s）→ 与备份 diff。

- 动态指令数四点逐值复现：S=1: 201,647,499 / S=4: 668,410,766 / S=8: 1,275,847,240 / S=16: 2,573,860,895。
- 重生成表项与入库表项 diff：`model`（c0=39,660,233.167 / c1=158,330,402.881 / R²=0.999989 / 残差 2.3871% / low_confidence=false）、`anchors`、`validation`、`per_function_top10`、`wlbench_fingerprint.digest` **全部逐值一致**。
- 仅 `expected_total_cycles_range` 由入库的 [2.6e9, 2.4e10] 重置为 [null, null]，`meta.generated_at_utc` 刷新——**均为文档化行为**（docs/calib-table-schema.md:52-54 明确 A1 对比视图忽略这两个字段；:83-85 明确 merge 会重置 range 需重新回填）。不判缺陷。
- nr-full：不重跑；表内 low_confidence=true 与残差 7.3012%（>5% 门槛）标记正确。PASS。
- 验证后已将表恢复为入库原状（`git status` 干净）。

## 3. A2 确定性 — PASS

- `./build/gpcp-vp --preset default --slots 50 --seed 1 --cycles` 连跑两次：`--cycles` dump `diff=0`，stdout `diff=0`，exit 均 0。
- dump 含三行：`cpu_insn 7956180377` / `cpu_cycles 7956180377` / `calib_status ok`。
- 数值与模型自洽：C0+C1×50 = 39,660,233.167 + 158,330,402.881×50 = 7,956,180,377.2 → 7,956,180,377 ✓。
- `tests/test_calib.py` 内置 A2（slots=8）：cpu_insn=1,306,303,456 两次一致，与工程师自报 A2 数字一致。PASS。

## 4. A7 IPC 线性 — PASS

| 配置 | insn 奇偶 | ipc=1.0 cycles | ipc=2.0 cycles | c1/2 | 精确减半 |
|---|---|---|---|---|---|
| default S=50 seed=1 | 奇 | 7,956,180,377 | 3,978,090,189 | 3,978,090,188.5 | 否（±1） |
| default S=4 seed=1 | 奇 | 672,981,845 | 336,490,923 | 336,490,922.5 | 否（±1） |
| default S=1 seed=1 | 偶 | 197,990,636 | 98,995,318 | 98,995,318.0 | **是** |
| default S=8（test_calib.py） | 偶 | 1,306,303,456 | 653,151,728 | 653,151,728 | **是** |

判定：`gpcp_vp.h:96-101` 规格为 `cpu_cycles = round(insn/IPC)`（`insn/ipc + 0.5` 截断，round-half-up）。insn 为偶数时精确减半成立；insn 为奇数时 ±1 是整数折算的固有舍入伪影，属规格内行为，非缺陷。PRD A7"按 insn/IPC 线性变化"满足。PASS（备注：若 CI 需要严格 `2×cycles(ipc=2)==cycles(ipc=1)`，应选偶数 insn 用例）。

## 5. 数表正确性抽验 — PASS（附 P1 发现）

### 5.1 系数反推锚点（负例式抽验）— PASS

C0=39,660,233.167，C1=158,330,402.881：

| S | C0+C1·S | 表锚点实测 | 偏差 | 判定 |
|---|---|---|---|---|
| 1 | 197,990,636 | 201,647,499 | 1.81% | ≤2.39% 残差内 ✓ |
| 4 | 672,981,845 | 668,410,766 | 0.68% | ✓ |
| 16 | 2,572,946,679 | 2,573,860,895 | 0.036% | ✓ |

三点均落在自报残差（2.39%）内，与对照值 {2.02e8, 6.68e8, 2.57e9} 吻合。

### 5.2 独立手工核对（不采信工具自算）— 发现 P1

QA 从零自行实现解析器（未复用 gcda2insn.py 代码），对 default/seed=1 的 qemu --coverage 产物（保留的 build/calib-work/default workdir）重算：

- **静态指令归属**：QA 与 gcda2insn 的 `(file,line)→静态指令数` 字典在 wlbench 清单内**完全一致**（仅 3 个 /usr 系统头 key 归属差异，双方均不计入）。
- **per-function 抽查**：`wl_ldpc_decode @S=16` QA 独立重算 = 2,234,119,958，与表 per_function_top10 **逐值命中**。
- **文件级抽查**：`wl_mac.c @S=1`：gcda2insn = 58,555；QA（含星号行）= 61,382（差 +2,827，见 P1）。
- **总数核对**：`I(S=1)` gcda2insn = 201,647,499；QA 独立重算 = **316,942,503**，差 +115,295,004。

**P1（Bug，路由 Engineer）：gcda2insn.py 的 gcov 计数正则静默丢弃 `*` 后缀行。**
- 位置：`vp/tools/gcda2insn.py:51` —— `GCOV_DATA = re.compile(r"^\s*(#####|=====|-+|\d+):\s*(\d+):(.*)$")` 对形如 `3556063*:   31: ...` 的计数行不匹配（`\d+:` 后要求冒号，实际是 `*`），该行被整体跳过；代码注释（:50"#####/===== = 0 次，- = 非代码行"）与架构文档均未提及 `*`，属**未意识到的静默丢数据**。
- 语义依据（GCC 11 gcov 官方语义，源码 gcov.c `accumulate_line_info`/`output_line_beginning` 已核）：行计数 = 行块图入边计数 + 行内环路转移计数（正确的"行执行次数"）；`*` 后缀 = 该行已执行但含未执行的基本块。
- 影响面（default/seed=1）：S=1 时 193 个星号行被计为 0 执行，其中含全表最热单行 `wl_phy.c:31`（ph_zero 清零循环，行计数 3,556,063 × 29 条静态指令，naive 上界 103M）及 `wl_phy.c:44/49`（ph_add/ph_mul，~2M/3M）等热点。
- 量级判定（诚实有界）：QA 的 naive 计法（行计数 × 全行静态指令）对多块行**高估**（未执行块的指令也被乘），故真值 ∈ (201.6M, 316.9M)。按 `gcov -a` 块级数据对 wl_phy.c:31 估计，该行真实动态指令约 7~15M（S=1），其余 192 行合计约 0.5~2M → **系统化低估约 4%~10%**，且方向恒定为低估。
- 为什么内部校验抓不到：S=8 残差、A1 复现、per-function 对比全部使用同一解析器，误差是确定性的、双向一致的，内部自洽无法暴露。
- 与架构文档冲突：docs/architecture-cpu-cycle.md §1.4 误差表声明"行级合并近似 < 2%"，该声明对 `*` 行不成立。
- 复现：`python3 -c` 载入 gcda2insn.parse_gcov_file 解析 `build/calib-work/default/gcov_out/slots1/wl_phy.c.gcov`，第 31 行计数 3556063 不进结果。
- 期望 vs 实际：期望 = 多块行以块级粒度计入（如 `gcov -a` 块计数 × objdump 块归属，或至少对 `N*` 行按行计数 × 执行块静态数近似）并修文档误差表；实际 = 整行计 0。
- 缓解因素：PRD 目标 ±30%，低估 4~10% 后仍有余量；且误差方向稳定（不会随机爆表）。**建议 Engineer 修复后在表中留痕处理策略**。

### 5.3 独立核对结论

锚点/系数/复现/命中逻辑全部自洽且可复现；唯一实质偏差是 P1（解析器系统性丢星号行）。注意：表内所有绝对值（含 anchors、per_function）均受 P1 影响，属同一根因。

## 6. 未命中负例 — PASS

| 用例 | 交互模式 | --gate | dump 标记 | 判定 |
|---|---|---|---|---|
| a) `--calib /nonexistent.json` | WARN `missing(no-table)`，exit 0 | exit **3** | `missing(no-table)`，cpu_insn/cpu_cycles=0（显式标记非静默） | PASS |
| b) 表 JSON 删 default.model.c1 | WARN `missing(no-entry)`，exit 0，不崩溃 | exit **3** | `missing(no-entry)` | PASS |
| c) 指纹：wlbench/core/wl_crc.c 追加一行 → 强制重编 | WARN `missing(fingerprint)`，exit 0 | exit **3** | `missing(fingerprint)` | PASS |
| c-还原) `git checkout` wl_crc.c → 强制重编 | hit，exit 0 | — | `calib_status ok`，insn=35,632,103（S=2） | PASS |

**P2（构建依赖缺口，路由 Engineer，严重度中低）**：指纹校验依赖编译期 `-DWB_CALIB_DIGEST` 注入（Makefile:41-45），但 `build/am_vp_cpu.o` 的 Makefile 依赖（Makefile:77-79）**不含 wlbench 源码与 digest 值**。wlbench 源码变更后直接 `make` 报 "Nothing to be done"（实测：篡改 wl_crc.c 后首次 make 未重编，二进制沿用旧 digest，`calib_status` 仍为 ok——陈旧二进制会**漏报**指纹过期）。test_calib.py 之所以通过，是因为其流程显式 `touch src/am_vp_cpu.c` 强制重编。建议：将 digest 写入生成头文件并作为 .o 的前置依赖（或 make 每次比较 digest 决定重编）。

## 7. nr-full low_confidence 行为 — PASS

| slots | 结果 | insn 值 | 判定 |
|---|---|---|---|
| 1 | hit ok | 729,441,313 | = 表锚点实测值（回退逻辑正确，非拟合值）✓ |
| 4 | hit ok | 2,761,283,538 | = 锚点 ✓ |
| 16 | hit ok | 12,623,505,234 | = 锚点 ✓ |
| 8 | WARN `missing(low-confidence-S)` | dump 显式标记 | ✓ |
| 50 | WARN `missing(low-confidence-S)` | dump 显式标记 | ✓ |

锚点命中走实测值（calib_table.c:289-297），非锚点拒绝外推。PASS。

## 8. fork 漂移 — PASS

`diff vp/src/am_vp_cpu.c wlbench/am/vp/am_vp.c`（206 行差异）逐段核对：
- 差异仅含：文件头注释（fork 基线声明）、`--ipc/--gate/--calib` 参数与查表键提取、`calib_resolve()`、cleanup CPU 折算、编译期 digest 宏 —— 全部为声明的 CPU 增量。
- 4 原语（`wl_am_putch/putstr/uptime_us/halt`）与 `main` 逐字一致（未出现在 diff 中）。
- 一处表面差异已核实非漂移：基线 `vp_args` 返回死变量 `bad`（`am_vp.c:89,112`，声明后从未置非零，恒返 0），fork 改 `return 0` 语义等价。
- `tests/test_calib.py` 的 fork-drift 用例（5 个共享函数逐字一致）PASS。无语义偷改。

## 9. 不破坏现有门禁 — PASS

- `make check` → exit 0：ISA 6 随机程序 bit-exact、计数器对账（cycles=3395, array=3, DMA=1584, wait=96, CPU=1808）、wlbench 245 结果字 bit-exact、cpu-ledger 降级显式标记（no silent zero）。
- `python3 tests/test_vp.py --runner build/gpcp-vp --probe build/libgpcp_vp.so` → exit 0。
- `python3 tests/test_calib.py` → exit 0（A1 双跑复现、A2、A7、fork-drift、miss/gate、指纹 gate 全 PASS）。
- CGRA 账本行（array/DMA/axilite/D$）在负例与命中场景下均未受影响（负例时 CPU 行为 0 但 calib_status 显式标记）。

## 10. 问题清单与智能路由

| # | 严重度 | 位置 | 问题 | 路由 |
|---|---|---|---|---|
| P1 | 中（系统性低估 4~10%，方向恒定；不破坏 ±30% 目标但违反架构文档 <2% 声明） | `vp/tools/gcda2insn.py:51`（正则）+ `docs/architecture-cpu-cycle.md` §1.4 误差表 | gcov `N*` 计数行（含未执行块的热点行，193 个/表）被静默丢弃；最热单行 wl_phy.c:31 被计 0 | **Engineer**（修复解析或文档化理由 + 块级粒度复核；修复后需重跑标定刷新全表） |
| P2 | 低-中（陈旧二进制漏报指纹过期） | `vp/Makefile:41-45,77-79` | WB_DIGEST 编译期注入但未进入 .o 的依赖图，wlbench 变更后 `make` 不重编 | **Engineer**（digest 生成头文件化/依赖化） |
| 备注 | 信息 | `vp/include/gpcp_vp.h:96-101` | 奇数 insn 时 IPC 翻倍 ±1（round-half-up 规格内），非缺陷 | NoOne |
| 备注 | 信息 | `vp/tools/gcda2insn.py:345` | 重跑标定会重置 expected_total_cycles_range 为 null（已在 schema 文档声明，属派生字段回填约定） | NoOne |

- QA 侧测试问题：无（QA 自研核对脚本首轮即正确产出对照数据；2 轮上限未用满，仅用 1 轮）。
- 总体判定：**PASS** —— 交付机制（标定→查表→折算→门禁）功能完整、确定性、可复现、负例行为全部符合 PRD/架构；P1 需 Engineer 修复后重标定一次（第 2 轮回归范围：仅 §5.2 项），P2 为构建健壮性改进。

## 附：QA 产物（全部在 vp/calib-work/ 下，已 gitignore，不入库）

- `cpu_insn_table.backup.json`：入库表备份（已用于恢复现场）
- `qa_independent_check.py` / `qa_cmp_static.py` / `qa_cmp_exec.py` / `qa_wlmac.py`：独立解析与差异定位
- `qa_exit.sh` / `qa_neg.sh` / `qa_fingerprint.sh` / `qa_star.sh`：exit code / 负例 / 指纹 / 星号行取证脚本

---

# 第 2 轮回归 —— P1/P2 修复验证

- **日期**：2026-11-28
- **验证对象**：vp 仓 HEAD `9f6a4cb`（`722a054` P1 解析修复 + 重标定；`9f6a4cb` P2 digest 头文件化）
- **范围**：仅第 1 轮 §5.2（P1）与 §6（P2）的修复验证项 + 回归不破坏，不重跑全量。
- **第 1 轮 QA 独立解析器原样复用**（qa_independent_check.py / qa_r2_conv.py，未按修复后工具改写口径）。

## R2-1 P1 收敛验证（核心）— PASS（收敛 0.0000%，优于 ≤2% 要求）

操作：`bash tools/calibrate_cpu.sh --preset default --seed 1 --keep-workdir --out /tmp/qa_r2_table.json`（exit 0；工具自检输出 `gcov self-check: 737 star(N*) lines consumed (lenient >= strict OK)`），保留的 workdir 用 QA 第 1 轮独立解析器重算。

| 指标 | QA 独立重算 | 修复后工具（入库表） | 差距 |
|---|---|---|---|
| I(S=1)，default/seed=1 | **316,942,503** | 316,942,503（新表 anchors["1"]） | **0.0000%** |
| I(S=8)，default/seed=1 | **1,542,782,475** | 1,542,782,475（新表 validation["8"].measured） | **0.0000%** |
| wl_mac.c @S=1 份额 | 61,382 | 61,382（同口径） | 0.0000% |
| wl_ldpc_decode @S=16（per_function） | 2,234,119,958 | 2,234,119,958 | 0.0000% |

- 收敛为**精确相等**而非"~2% 以内"：双方对四种计数形态（`\d+`→N、`N*`→N、`#####`/`=====`→0、`-`→跳过）语义一致后，第 1 轮的全部偏差（+115,295,004，即被丢弃的星号行贡献）已完整回归进表值——I(S=1) 从 201,647,499 修正为 316,942,503，与 QA 第 1 轮独立预告值**逐位一致**。
- 残余不确定性说明：行级合并对 `N*` 行取 N（下界）× 全行静态指令仍含多块行近似误差（第 1 轮已证该口径对多块行有高估成分，块级真值介于旧 201.6M 与 316.9M 之间）；这是行粒度方法的**已声明合法误差**（gcda2insn.py:48-51 注释明示"N 是下界"），属架构文档 §1.4 误差预算项，不再是静默丢数据。QA 认可该处理为合理的工程折中。

## R2-2 新表合理性 — PASS

- **default**：c0=129,339,683.333 / c1=181,067,066.524 / R²=0.999973 / 残差 2.2747% → low_confidence=false ✓。锚点反推：S=1 偏差 2.0621%、S=4 偏差 0.9663%、S=16 偏差 0.0540%，全部 ≤ 2.2747% 残差 ✓。查表命中 sanity：slots=2 insn=491,473,816（= C0+C1×2 精确吻合）。
- **nr-full**：c1=1,414,502,696.738 / 残差 3.9066%（≤5%）但 **R²=0.999716 < 0.9999 门槛** → low_confidence=true 维持（gcda2insn 的 OR 判定正确：任一门槛不满足即降置信）✓。锚点回退行为不变：slots 1/4/16 hit 且用实测锚点值（1,434,513,142 / 5,306,238,504 / 22,528,126,017 = 表锚点逐值一致）；slots 8/50 → `missing(low-confidence-S)` WARN + dump 显式标记 ✓。
- **超线性消失**：nr-full 残差 7.30% → 3.91% 的改善与 P1 解释自洽——第 1 轮的"超线性"部分源于星号行（热点多块行）在不同 slot 下的丢弃比例不同，修复后同口径计数，三点线性度回升。合理。

## R2-3 P2 make 依赖修复 — PASS（无陈旧二进制漏报路径）

- `build/wb_calib_digest.h` 生成头文件在位（内容 = 当前 wlbench digest 5d69d011…），`am_vp_cpu.o` 以 `-include build/wb_calib_digest.h` 编译且 digest 变化触发重编（cmp 保护）。
- 独立复现：向 `wlbench/core/wl_crc.c` 追加一行 → `make` **真实重编**（输出 cc 编译 am_vp_cpu.o + g++ 链接，非 "Nothing to be done"）→ `calib_status=missing(fingerprint)`，`--gate` exit 3 → `git checkout` 还原 → `make` 重编 → `calib_status=ok`。第 1 轮 P2 的陈旧二进制漏报路径已消除。

## R2-4 自检防回归 — PASS

- 源码在位：`gcda2insn.py:154-183` 宽松解析与严格解析并行累计，`lenient < strict` 时 `SystemExit` 报错（inspect 源码断言确认）；merge 输出 `gcov self-check: N star(N*) lines consumed` 留痕。
- 合成用例：构造只含星号行的 .gcov 片段（`3556063*: 2:` / `97*: 3:` / `#####: 1:` / `1234: 4:` / `-: 5:`）直接喂 `parse_gcov_file` → 解析为 {1:0, 2:3556063, 3:97, 4:1234}，星号行被计数（非丢弃），`STAR_LINES_SEEN=2`，断言未误触发。PASS。

## R2-5 回归不破坏 — PASS

- `make check` → exit 0（ISA/计数器/wlbench 对账/cpu-ledger 降级标记全过）。
- `python3 tests/test_vp.py` → exit 0。
- `python3 tests/test_calib.py` → exit 0，且在新表下 A2（cpu_insn=1,577,876,216 = C0+C1×8）与 A7（ipc 2.0 → 788,938,108 = insn/2 精确减半）全过，A1 双跑复现 PASS。
- 两仓 `git status`：vp 仅 `?? docs/qa-report-cpu-cycle.md`（本报告，按约定不提交），wlbench 干净。入库表 sha256 `c34e271b…` 含 default+nr-full 两表项，验证过程未污染。

## 第 2 轮结论

| 项 | 结果 |
|---|---|
| P1（星号行丢弃） | **已修复**：收敛 0.0000%，737 星号行计入并留痕自检，超线性伪象消除 |
| P2（digest 构建依赖） | **已修复**：真实重编，漏报路径消除 |
| 新表合理性 | PASS（default 反推全在残差内；nr-full R² 门槛判定正确、锚点回退不变） |
| 自检防回归 | PASS（断言在位 + 合成用例验证） |
| 门禁回归 | PASS（三项测试全 exit 0，两仓干净） |
| **总体判定** | **PASS / 路由 NoOne** —— 无 Known Issues，第 2 轮未发现新问题 |
