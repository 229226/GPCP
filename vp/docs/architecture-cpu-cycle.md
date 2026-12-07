# 目标架构设计：VP CPU 指令周期建模 + vp 独立成仓

| 项目 | 内容 |
|---|---|
| 文档类型 | 架构设计文档（对应增量 PRD `docs/prd-cpu-cycle.md`） |
| 作者 | 架构师（Bob/高见远） |
| 上游 | PRD P0-1..P0-6、验收 A1–A7、Q1–Q4 默认假设（主理人已拍板采纳） |
| 状态 | 定稿 → 待实施（任务 #3..#7） |

---

## 0. 设计总览（一页话）

标定侧（分钟级一次性成本，绝不进 VP 日常路径）：

> RV64 `--coverage` 编译 wlbench → qemu-riscv64 跑 3 个锚点 slots → `.gcov` 行级执行计数 × objdump 行级静态指令数 = 精确动态 RV64 指令数 → 对 slots 做**线性拟合** `insn(S) = C0 + C1·S` → 连同 wlbench 代码指纹写入 `vp/calib/cpu_insn_table.json`。

运行侧（零开销查表）：

> vp 自有平台层 `am_vp_cpu.c` 从 argv 提取 (preset, seed, slots, ues) → 查表（指纹必须匹配）→ `cpu_cycles = (C0 + C1·S) / IPC` → 经 `gpcp_vp_account_cpu()` 以 `cpu=true` 追加进账本（CPU 单行，CGRA 记账逻辑一字不动）。未命中：CI/`--gate` 硬失败；交互 WARN 降级并显式标记缺失。

两个关键架构决策（论证见 §1、§8）：

- **D1（表如何覆盖任意 --slots）**：不存逐点稀疏表，存**线性分解模型系数**（fixed + per-slot），3 锚点拟合 + 1 内点验证。
- **D2（gcda→指令数的合并粒度）**：用**行级（file:line）合并**而非 BB 级索引对齐——鲁棒性优先，误差远小于 ±30% 预算。

---

## Part A：系统设计

## 1. 标定数学模型（决定点：指令数表如何覆盖任意 --slots）

### 1.1 候选方案评估（主理人给出的两个备选）

| 方案 | 思路 | 评估结论 |
|---|---|---|
| a. 逐点标定表 (preset, seed, slots) | 每个 slots 值标定一次，未命中外推 | ❌ 表稀疏、标定次数随 slots 网格爆炸；外推无模型依据；`--slots` 是自由整数（wl_cli `--slots N` 不受限），无法枚举 |
| b. 函数级指令数表 + 运行时调用计数折算 | gcda 天然按函数给计数，但 VP 是宿主直接执行 C，无函数调用钩子 | ❌ 需要改 wlbench 加运行时计数器，违反 A6（vp 不影响 wlbench 任何文件） |
| **c.（采纳）可分解总量模型** | `insn(S) = C0 + C1·S`，从 3 个 slots 锚点最小二乘拟合 | ✅ 标定成本固定（3+1 次 qemu 运行），覆盖任意整数 slots，拟合质量可自检 |

### 1.2 模型定义

对固定 (preset, seed, n_ue)，RV64 动态指令数是 slots 的函数：

```
insn_total(preset, seed, n_ue; S) = C0 + C1 · S

  C0  —— 固定项：startup + libc 初始化之外的 CLI 解析 / config 构建 /
         收尾报告与输出（wl_report/wl_emit/wl_fmt）指令数。与 S 无关。
  C1  —— 线性项：每 slot 的动态指令数（调度 + 每链路 prepare/RX +
         heavy 内核调用 + AM 协议逻辑）。同 preset 同配置下每 slot 的
         控制流相同，只有数据内容随 RNG 变化（对 LDPC/FFT 等
         固定迭代次数内核，指令数与数据无关；数据相关分支的影响
         由锚点拟合残差兜底，见 1.4）。
```

**为什么把 per_link 折叠进 C1**：主理人备选模型中的 `per_link × links` 项，在"标定 argv 是规范化的"这一前提下退化为常数——同一 preset 标定时 `--ues` 固定（入表元数据），每 slot 处理的链路数恒定，故 `per_link × links` 已含于 C1。`n_ue` 作为表的**键的一部分**（preset+seed+n_ue 匹配才算命中，见 §4），若未来要覆盖任意 `--ues`，升级为 `C0 + C1·S + C2·U` 二元模型（P2 预留，schema 版本号支持）。

### 1.3 系数提取（从 gcda 到 C0/C1）

对每个锚点 S ∈ A = {1, 4, 16}（覆盖小/中/大杠杆，拟合外插最稳）：

```
exec(f, l; S)   ← .gcov 行级执行计数（文件 f 第 l 行）
insn(f, l)      ← objdump -dl 的行级静态 RV64 指令数
I(S) = Σ_{(f,l) ∈ wlbench 源码} exec(f, l; S) × insn(f, l)
```

三点最小二乘（自由度 1，可估残差）：

```
C1 = [ (S̄)(Ī) - n⁻¹Σ SᵢIᵢ·n ] 的标准 LS 解：
C1 = Σ(Sᵢ-S̄)(Iᵢ-Ī) / Σ(Sᵢ-S̄)² ;  C0 = Ī - C1·S̄
R² = 1 - SSres/SStot ，要求 R² ≥ 0.9999
```

### 1.4 验证与误差声明

- **内点验证**：额外跑 S=8（不参与拟合），要求 `|I(8) - (C0+C1·8)| / I(8) ≤ 5%`。
- **low_confidence 降级**：验证失败（R² 不足或残差 >5%）→ 表项标 `low_confidence: true`，运行时只允许精确命中锚点 slots，其他 slots 按未命中处理（§4.4）。
- **误差预算声明**（对着 ±30% 精度目标）：

| 误差源 | 量级 | 说明 |
|---|---|---|
| 行级合并近似（一行多个 BB 计数不同，如 for 头行） | < 2% | 行粒度合并的主要误差；BB 级对齐虽精确但脆弱（§8 风险） |
| libc / crt / 编译器运行时不计 | 1–5% | 只统计 wlbench 源码文件的行；真实 SoC 上 libc memcpy/strlen 等也耗指令，方向性低估、量级稳定 |
| -O2 行归属歧义（优化器重排） | < 3% | 加 `-g` 保留精确行表缓解 |
| slots 外推（锚点范围内插值） | ≤ 5%（验证门槛） | 超出锚点范围 [1,16] 的 S 同公式外推，声明为低置信 |
| 合计 | ≤ ~10% | 距 ±30% 上限有充分余量 |

---

## 2. gcda → 指令数转换流程（工具选型与合并脚本设计）

### 2.1 工具链选型

| 环节 | 工具 | 理由 |
|---|---|---|
| RV64 交叉编译 | `riscv64-linux-gnu-gcc -O2 -std=c11 -static -ffp-contract=off -march=rv64gc --coverage -g` | 与 `build_rv64_test.sh` 已验证链路完全一致，仅追加 `--coverage`（插桩）与 `-g`（objdump 行表需要）；**不改 wlbench 任何文件**，编译规则内嵌在标定脚本里 |
| 运行 | `qemu-riscv64`（6.2，TCG 插件不可用 → gcov 路线） | gcov 的 .gcda 在 `exit()` 时由 libgcov 直接 open/write 落盘，qemu 用户态透传这些 syscall，可行（已实测 qemu 能正确跑完 245 行结果） |
| .gcda 重定向 | `GCOV_PREFIX=<workdir>/gcda GCOV_PREFIX_STRIP=<k>` | libgcov 原生支持；把嵌入的绝对编译路径剥 k 层后落到 workdir，幂等可清理 |
| 计数导出 | `riscv64-linux-gnu-gcov`（**版本必须与 gcc 一致**） | 输出文本 `.gcov`：`  计数:行号:代码`，`#####` = 0 次 |
| 静态指令数 | `riscv64-linux-gnu-objdump -dl` | `-d` 反汇编 + `-l` 源码行标注，直接得到 (file:line) → 指令序列 |
| 合并/拟合/出表 | `vp/tools/gcda2insn.py`（Python3 纯标准库） | 无第三方依赖，CI 可跑 |

### 2.2 合并算法（gcda2insn.py）

```text
输入: 一组 .gcov 文件 + 链接产物 ELF
1. parse_gcov():
   对每个 foo.c.gcov，逐行匹配 ^\s*(#####|\d+|\-+):\s*(\d+):(.*)$
   → exec_count[(file, line)]（##### 视为 0；-行 为非代码，跳过）
2. parse_objdump(ELF):
   objdump -dl 输出按指令逐条扫描；`/path/foo.c:行号` 行更新当前 (file,line)；
   每条指令行使 insn_count[(file,line)] += 1
   过滤: file 必须属于标定源文件清单（core/*.c, programs/*.c, am/common, am/host）
         —— 天然排除 libc/crt（其行文件不在清单内）
3. total = Σ exec_count[(f,l)] × insn_count[(f,l)]
4. per_function 汇总（P1-1）：objdump -dl 的 `<symbol>:` 段内按行归属函数，
   得 per-function 动态指令数（表内存 top-N 热点即可）
5. 多锚点 → 最小二乘拟合 C0/C1 + 内点验证 → 写 JSON（§3）
```

### 2.3 标定流程（tools/calibrate_cpu.sh，幂等）

```text
calibrate_cpu.sh --preset P --seed 42 [--ues 8] [--out vp/calib/] [--keep-workdir]
1. 建 workdir=build/calib-work/<preset>（存在则先删 → 幂等）
2. 逐文件编译 wlbench 源集（build_rv64_test.sh 同款源集 + 同款 -I，含 am/common）
   → -c --coverage -g 产出 .o 与 .gcno；链接 -static --coverage → ELF
3. for S in 1 4 16 (+8 验证):
     GCOV_PREFIX=... GCOV_PREFIX_STRIP=... qemu-riscv64 ELF \
        --preset P --seed 42 --ues N --slots S --result /dev/null
     （规范化 argv 模板，模板本身入表元数据）
     任一步失败 → set -e 直接非零退出（P0-1 要求失败即报错）
4. gcov 导出 .gcov → gcda2insn.py 合并 → 单点 I(S)
5. 拟合 + 验证 + 计算指纹（§3.2）→ 合并写入 vp/calib/cpu_insn_table.json
   （同名 preset/seed/n_ue 表项整体替换，其余表项不动 → 可增量刷新、可 diff）
```

---

## 3. 表格式（JSON schema）与存放路径

### 3.1 路径

- 表：`vp/calib/cpu_insn_table.json`，**随 git 入库**（Q4 默认假设）。
- 中间产物（.gcda/.gcov/workdir）在 `build/`（.gitignore 排除）。

### 3.2 Schema（v1）

```json
{
  "schema_version": 1,
  "meta": {
    "generated_at_utc": "…",           // A1 对比工具忽略此字段
    "tool_versions": { "gcc": "…", "qemu": "…", "gcov": "…", "objdump": "…" }
  },
  "wlbench_fingerprint": {
    "git_commit": "<wlbench HEAD sha>",
    "dirty": false,
    "digest": "<sha256(canonical 文件清单哈希串)>",   // 运行时比对只看 digest
    "files": { "core/wl_bench.c": "<sha256>", "…": "…" }
  },
  "calib": {
    "argv_template": "--preset {preset} --seed {seed} --ues {n_ue} --slots {slots}",
    "default_seed": 42, "default_n_ue": 8,
    "anchor_slots": [1, 4, 16], "validation_slots": [8],
    "ipc_default": 1.0
  },
  "entries": [
    {
      "key": { "preset": "nr-full", "seed": 42, "n_ue": 8 },
      "model": { "c0": 1234567, "c1": 7890123,
                 "r_squared": 0.999997, "max_residual_pct": 1.2,
                 "low_confidence": false },
      "anchors":         { "1": 9124567, "4": 32735045, "16": 127958527 },
      "validation":      { "8": { "measured": 65470210, "predicted": 65465551,
                                  "residual_pct": 0.007 } },
      "expected_total_cycles_range": [null, null],   // A3 数量级门禁，T03 首跑后回填
      "per_function_top10": [ { "fn": "wl_phy_slot_rx", "insn": 1234567 } ]  // P1-1
    }
  ]
}
```

主键：`key(preset, seed, n_ue)`，slots 由 `model` 覆盖任意整数（D1 决策）。指纹（P0-2/主理人拍板 5）：digest = 对 `files` 的规范化排序清单再哈希一次；**指纹不匹配 = 未命中**（§4.4）。

---

## 4. VP 运行时折算机制

### 4.1 组件与职责

| 组件 | 位置 | 职责 |
|---|---|---|
| `Vp`（账本） | `include/gpcp_vp.h`, `src/gpcp_vp.cpp`（改） | 新增 `ipc_`、`account_cpu(insn)`：`advance(insn/IPC, cpu=true)`；dump 追加 `cpu_insn / cpu_cycles / calib_status` 三行。CGRA 记账（array/dma/axilite/D$）**一字不动** |
| CalibTable（查表） | `src/calib_table.c/.h`（新，纯 C） | 读 JSON（针对本 schema 的极小手写解析器，无第三方依赖）、校验 digest、按键取表项、按 S 算 insn |
| 平台层 | `src/am_vp_cpu.c`（新，fork 自 wlbench `am/vp/am_vp.c`） | 参数摘除增加 `--ipc F`、`--gate`、`--calib FILE`；从 argv 提取 (preset, seed, slots, ues)（last-wins，与 wl_cli 语义一致，preset 不改 slots/seed 已核实 wl_cli.c:35-76）；cleanup 时：查表 → `gpcp_vp_account_cpu` → dump |

> **为什么 fork am_vp.c 而不是改 wlbench 的**：A6 要求 vp 成仓不影响 wlbench 任何文件；`am/vp/am_vp.c` 属 wlbench。vp 用同名符号的替身平台层（`WL_AM_NO_MAIN` 机制不受影响，wlbench 自己的 `make vp && am-cross` 仍用原件），Makefile 改链 `src/am_vp_cpu.c`。fork 漂移风险见 §8，测试中加对比检查。

### 4.2 编译期指纹注入

`vp/Makefile` 构建时用 shell 算 wlbench 关键源文件 sha256 清单 digest → `-DWB_CALIB_DIGEST="\"…\""` 传给 `calib_table.c`。运行时比对：表内 `wlbench_fingerprint.digest` ≠ `WB_CALIB_DIGEST` → 未命中（防"表与所链 wlbench 代码不一致"，P1-3 的表过期检测由此免费获得）。

### 4.3 折算与账本合并

```text
wl_am_cleanup():
  insn = calib_lookup(preset, seed, n_ue, slots)     // 未命中路径见 4.4
  gpcp_vp_account_cpu(insn)                          // advance(insn/IPC, cpu=true)
  gpcp_vp_dump(--cycles 路径)
```

账本呈现（Q1 拍板：CPU 单行）：

```text
# gpcp_vp_dump 追加行
cpu_insn  127958527        ← 命中时；缺失时 0
cpu_cycles 127958527       ← = cpu_insn / IPC（IPC 默认 1.0）
calib_status ok            ← ok | missing(no-table) | missing(fingerprint) |
                              missing(no-entry) | missing(low-confidence-S)
```

`cycle_`（perf[P_CYCLES]）在 cleanup 追加 CPU 折算段 → **汇总 = CGRA 事务 + CPU**（G1），且全程确定性、无随机源（G2/A2）。`--ipc` 只影响折算除法，不需重标定（P0-4/A7）。

### 4.4 未命中策略（Q3 拍板）

| 条件 | `--gate` 或 `GPCP_VP_GATE=1`（CI） | 交互运行 |
|---|---|---|
| 表文件缺失 / JSON 解析失败 | **stderr 报错 + exit 3（硬失败）** | stderr `WARN: …`，CPU 项记 0，`calib_status missing(…)` 显式标记 |
| 指纹 digest 不匹配 | 同上 | 同上 |
| 键 (preset,seed,n_ue) 无表项 | 同上 | 同上 |
| `low_confidence=true` 且 S 非锚点 | 同上 | 同上 |
| 命中 | 正常折算 | 正常折算 |

**禁止静默 0**：任何缺失路径必须产出 WARN 或 exit 3，且账本里 `calib_status` 非 ok。

### 4.5 类图

```mermaid
classDiagram
    class Vp {
        +Timing cfg_
        +double ipc_ = 1.0
        +uint64_t cpu_insn_ = 0
        +advance(cycles, cpu)
        +account_cpu(insn)          «新增: advance(insn/ipc, cpu=true)»
        +set_ipc(p)                 «新增»
        +dump(path)                 «改: 追加 cpu_insn/cpu_cycles/calib_status»
    }
    class CalibTable {
        +load(path, expected_digest) int
        +lookup(preset, seed, n_ue, slots, &insn, &reason) int
        -parse_json_minimal()
        -verify_fingerprint()
    }
    class AmVpCpu {
        +wl_am_init(argc, argv)     «摘除 --ipc/--gate/--calib；提取 preset/seed/slots/ues»
        +wl_am_cleanup()            «查表 → account_cpu → dump»
    }
    AmVpCpu ..> CalibTable : 查表
    AmVpCpu ..> Vp : gpcp_vp_account_cpu / gpcp_vp_dump
    CalibTable ..> "vp/calib/cpu_insn_table.json" : 读取
```

### 4.6 时序图

```mermaid
sequenceDiagram
    participant User as 用户/CI
    participant AM as am_vp_cpu
    participant CT as CalibTable
    participant VP as Vp(gpcp_vp)
    participant WB as wlbench 程序层

    User->>AM: ./gpcp-vp --preset nr-full --slots 6 --seed 42 --ipc 1.5 --cycles cyc.txt [--gate]
    AM->>AM: 摘除平台参数, 记录 preset/seed/slots/ues/ipc
    AM->>VP: gpcp_vp_reset() / set_ipc(1.5)
    AM->>WB: wl_program_main(argc-平台参数)
    WB->>VP: HAL: upload/download/run_row_page…(CGRA 记账, 不变)
    WB-->>AM: 返回
    AM->>CT: lookup(preset, seed, n_ue, slots)
    alt 命中且指纹匹配
        CT-->>AM: insn = C0 + C1*6
        AM->>VP: account_cpu(insn)  // advance(insn/ipc, cpu=true)
        AM->>VP: dump(cyc.txt) → cpu_insn/cpu_cycles/calib_status=ok
    else 未命中
        AM->>AM: --gate ? exit(3) : WARN + calib_status=missing(…)
        AM->>VP: dump(cyc.txt) → cpu 项缺失标记
    end
```

---

## Part B：任务分解

## 5. 文件变更清单（old → new → 动作）

| # | 文件（相对 vp/） | old→new | 动作 | 任务 |
|---|---|---|---|---|
| 1 | `.gitignore` | ∅→new | 新建（`build/`、`build.log`、`__pycache__/`、`*.o`、`*.gcda`、`*.gcno`、`calib-work/`） | T01 |
| 2 | `README.md` | 修改 | 增补：对 wlbench 的路径依赖声明（`ROOT ?= /mnt/d/Data/GPCP`）、标定/查表用法、CPU 账本语义 | T01/T05 |
| 3 | `docs/architecture-cpu-cycle.md` | ∅→new | 本文档 | T01 入库、T05 定稿 |
| 4 | `tools/calibrate_cpu.sh` | ∅→new | 标定一键脚本（§2.3） | T02 |
| 5 | `tools/gcda2insn.py` | ∅→new | gcov+objdump 合并、拟合、JSON 出表（§2.2） | T02 |
| 6 | `calib/cpu_insn_table.json` | ∅→new | 标定产出（default + nr-full 起步，P1-2 再扩全 preset） | T03 |
| 7 | `docs/calib-table-schema.md` | ∅→new | schema v1 说明 + A3 数量级阈值记录 | T03 |
| 8 | `include/gpcp_vp.h` | 修改 | `ipc_`、`account_cpu()`、`set_ipc()`、dump 契约追加三行 | T04 |
| 9 | `src/gpcp_vp.cpp` | 修改 | 实现 account_cpu/set_ipc、dump 追加行 | T04 |
| 10 | `src/calib_table.c/.h` | ∅→new | 极小 JSON 读表器 + 指纹校验 + lookup | T04 |
| 11 | `src/am_vp_cpu.c` | ∅→new | 平台层 fork：`--ipc`、`--gate`、`--calib`、argv 键提取、cleanup 折算 | T04 |
| 12 | `Makefile` | 修改 | 链 `am_vp_cpu.o` 替代 `am_vp.o`；`-DWB_CALIB_DIGEST` 注入；`make calib` 目标 | T04（骨架）/T02（calib 目标） |
| 13 | `tests/test_calib.py` | ∅→new | A1 标定复现、A2 查表确定性、A7 IPC 线性、未命中双策略 | T05 |
| 14 | `tests/test_vp.py` | 修改 | 兼容 dump 新增三行；新增 CPU 账本用例 | T05 |

wlbench 仓库：**零文件改动**（A6）。标定编译规则自包含于 `calibrate_cpu.sh`。

## 6. 有序任务列表（文件级，≤5，含提交边界）

| ID | 任务 | 文件 | 依赖 | 优先级 | git commit |
|---|---|---|---|---|---|
| T01 | **vp 仓库化与基础设施**：`git init` → commit#1 现状完整快照（不含 build/）→ 增量文件入库 commit#2 | `.gitignore`、`README.md`、`docs/prd-cpu-cycle.md`、`docs/architecture-cpu-cycle.md`（本文件）、全部存量源码快照 | — | P0 | 2 个 |
| T02 | **标定工具链**：RV64 gcov 编译 + qemu 运行 + 行级合并 + 拟合出表脚本，自测单 preset 单 slots 冒烟 | `tools/calibrate_cpu.sh`、`tools/gcda2insn.py`、`Makefile`(calib 目标) | T01 | P0 | 1 个 |
| T03 | **指令数表生成与入库**：default、nr-full 两 preset 按 §1.3 锚点标定 → 写表 + schema 文档 + A3 数量级阈值回填 + 指纹 | `calib/cpu_insn_table.json`、`docs/calib-table-schema.md` | T02 | P0 | 1 个 |
| T04 | **VP 查表折算**：账本 CPU 单行 + IPC 配置 + 查表/指纹/未命中策略 + Makefile 接线 | `include/gpcp_vp.h`、`src/gpcp_vp.cpp`、`src/calib_table.c`、`src/calib_table.h`、`src/am_vp_cpu.c`、`Makefile` | T01（可与 T02/T03 并行，运行时需 T03 的表才能端到端验证） | P0 | 1 个 |
| T05 | **确定性验证与文档定稿**：A1/A2/A7 脚本化、A4 零开销确认、A5 仓库复用演练、README/docs 定稿 | `tests/test_calib.py`、`tests/test_vp.py`、`README.md`、`docs/architecture-cpu-cycle.md` | T03、T04 | P0 | 1 个 |

## 7. 任务依赖图

```mermaid
graph LR
    T01[T01 仓库化] --> T02[T02 标定工具链]
    T01 --> T04[T04 VP 查表折算]
    T02 --> T03[T03 表生成入库]
    T03 --> T05[T05 验证与文档]
    T04 --> T05
```

## 8. 共享知识（给工程师的横切约定）

- 表 JSON 的 `meta` 字段不参与 A1 逐值对比；比较工具按 `entries[].key + model + anchors + validation` 对比。
- 指纹 digest 的规范化：`sha256( 按路径排序拼接 "path:hash\n" )`，路径相对 wlbench 根、`/` 分隔；编译期注入与标定期计算必须走**同一实现**（建议都调 `tools/gcda2insn.py --fingerprint`，避免 C/shell 双实现漂移）。
- argv 键提取规则：last-wins 扫描 `--preset/--seed/--slots/--ues`；已核实 preset 不写 slots/seed（wl_cli.c:35-76），故与程序层语义一致。
- dump 文件只增行不改旧行（`cpu_insn/cpu_cycles/calib_status` 追加在 `errors` 行之后），下游 cgra_util/cycle_report 不感知。
- CPU 折算在 cleanup 时一次性追加，不参与 array/dma 的 max() 重叠语义——总账 = CGRA 时间线 + CPU 单行（Q1 拍板的直译）。
- IPC 默认 1.0；`--ipc` 接受任意正 double；`--ipc 0` 为参数错误。
- vp 的 C 平台层 fork 必须保持与 `wlbench/am/vp/am_vp.c` 的公共部分可机械 diff（文件头注明 fork 基线 commit）；T05 测试加漂移检查。

## 9. 风险与待明确

| # | 风险/待明确 | 影响 | 缓解/假设 |
|---|---|---|---|
| R1 | gcov 与 gcc 版本必须严格匹配（gcda 格式随主版本变）；qemu 6.2 下 libgcov 的 GCOV_PREFIX 行为 | 标定失败 | 统一用 `riscv64-linux-gnu-gcov`；T02 先做单点冒烟验证整链路 |
| R2 | `-static` + `--coverage` 的已知坑（重复注册 atexit、静态 libc 下 gcov 初始化顺序） | .gcda 不落盘/计数错 | 冒烟即暴露；备选：把 `--coverage` 限于 wlbench 源、libc 仍静态（即现状编译方式本身已如此，风险低） |
| R3 | qemu 下 .gcda 写出路径为编译时绝对路径 | 表项落错目录 | `GCOV_PREFIX` + `GCOV_PREFIX_STRIP` 显式重定向（libgcov 原生支持） |
| R4 | 行级合并的精度近似（§1.4） | 指令数偏差 | 误差预算 ≤10% ≪ ±30%；若 T03 实测超预算再升级 BB 级对齐（保留为后备，不进 P0） |
| R5 | `am_vp_cpu.c` fork 漂移 | 平台层行为分叉 | fork 头注明基线；T05 漂移检查 |
| R6 | 锚点拟合对某 preset 失效（数据相关分支随 seed 波动大） | low_confidence 大面积出现 | 拟合残差门槛自动降级；必要时升 4 锚点或按 seed 多点标定（P2-2 顺带验证 seed 敏感性） |
| R7 | 用户运行时改了 `--ues` 等非键参数 | 折算失真 | 键含 n_ue；其余 argv 覆盖（如 `--heavy-iter`）暂不校验 → **待明确①**：是否需要 config_hash 升级主键（P2 预留 schema_version=2） |
| R8 | A3 数量级区间需首跑后才能定 | T03 交付物含阈值 | T03 回填 `expected_total_cycles_range`，写入 docs/calib-table-schema.md |
| U1 | **待明确①**：主键是否升级为 config_hash（主理人提过"config_hash 更稳"） | 表 schema | 本期按 (preset, seed, n_ue) 落地；schema_version=2 预留，若 T05 发现 argv 覆盖场景常见再升级 |
| U2 | **待明确②**：vp 自带平台层 fork 是否需要向 wlbench 回流（长期单一所有者） | 维护成本 | 本期不回流（A6 硬约束）；列 P2 议题 |
