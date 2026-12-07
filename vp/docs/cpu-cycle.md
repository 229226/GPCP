# VP CPU 指令周期折算使用文档

## 它解决什么问题

VP 的周期账本原本只记 CGRA 事务（阵列 run / DMA / AXI-Lite / D$），CPU 侧
执行（wlbench core 调度、SW 前后处理、AM 协议逻辑）不产生周期 → 端到端
周期被系统性低估。本特性把 CPU 侧折算为 **RV64 动态指令数 / IPC** 的周期，
以"标定一次 + 查表运行"的零开销方式追加进账本。

- 标定（分钟级，一次性）：RV64 `--coverage` 编译 wlbench → qemu-riscv64 跑
  3 锚点 slots → gcov 行计数 × objdump 静态指令数 → 线性拟合
  `insn(S) = C0 + C1·S` → 写 `vp/calib/cpu_insn_table.json`。
- 运行（零开销）：`am_vp_cpu` 从 argv 提取 (preset, seed, slots, ues) → 查表
  （指纹必须匹配）→ cleanup 时 `advance(insn/IPC, cpu=true)` 追加 CPU 账。

## 构建

```bash
cd /mnt/d/Data/GPCP/vp && make
```

Makefile 编译期计算 wlbench 源指纹 digest 并注入 `-DWB_CALIB_DIGEST`；
表内 digest 与二进制不一致即判未命中（表过期检测）。

## 标定（wlbench 代码演进后按需重跑）

```bash
make calibrate                      # PRESET=default SEED=1
make calibrate PRESET=nr-full
# 直接调用等价形式：
bash tools/calibrate_cpu.sh --preset default --seed 1 [--ues 8] [--out FILE]
```

- 幂等：workdir 先删再建；同 (preset, seed, n_ue) 表项整体替换，其余不动。
- 失败即报错（set -e），产出表可用 `git diff` 审阅。
- 耗时：qemu TCG 减速 8~13× + gcov 1.5~3×，default 约 1 分钟、nr-full 约 10 分钟。

## 运行

```bash
./build/gpcp-vp --preset default --slots 50 --seed 1 --cycles out.txt
./build/gpcp-vp --preset nr-full  --slots 6  --seed 1 --cycles out.txt --ipc 1.5
./build/gpcp-vp --preset default --slots 50 --seed 1 --cycles out.txt --gate   # CI
```

新增平台参数（从 argv 摘除，程序层看不到；`--am-help` 查看全部）：

| 参数 | 默认 | 说明 |
|---|---|---|
| `--ipc F` | 1.0 | CPU 折算 IPC；0/负值 = 参数错误。只影响折算除法，不需重标定 |
| `--gate` | 关 | 查表未命中硬失败 exit 3（CI 门禁）；环境变量 `GPCP_VP_GATE=1` 等效 |
| `--calib FILE` | `calib/cpu_insn_table.json` | 标定表路径 |

## 账本格式（--cycles 落点，只增行不改旧行）

```text
# GPCP virtual prototype report
cycles 8123456789        ← 汇总 = CGRA 事务 + CPU 折算（Q1/G1）
errors 0
cpu_insn 8089118406      ← 命中时 = C0 + C1·slots；缺失时 0
cpu_cycles 8089118406    ← = cpu_insn / IPC（IPC 默认 1.0）
calib_status ok          ← ok | missing(no-table) | missing(fingerprint) |
                            missing(no-entry) | missing(low-confidence-S)
perf 0 8123456789
...                      ← 原 64 计数器与逐 run 记录，一字不动
```

- 未命中策略（Q3）：`--gate` → stderr 报错 + exit 3；交互运行 → stderr
  `WARN: cpu calib miss: …`，CPU 项记 0，`calib_status=missing(...)` 显式标记。
  **禁止静默 0**。
- `--repeat N != 1` 按未命中处理（折算模型只覆盖单遍）。

## 键提取语义（与 wl_cli 一致）

last-wins 扫描 `--preset/--seed/--slots/--ues`；`--preset` 出现时立即套用其
隐含 n_ue（default/其余=8，overload=16，nr-full=1），后续显式 `--ues` 可覆盖。
缺省值 = `wl_config_default`（seed 1 / slots 500 / n_ue 8）。

## 确定性（G2/A2）

查表路径无任何随机源：同参数两次运行，dump 逐值 diff = 0（含 CPU 项）。
验证：`python3 tests/test_calib.py --fast`（A2/A7），全量 A1 需重跑标定两次。

## 测试

```bash
make check                      # 原有 ISA/计数器/wlbench 对拍（不依赖标定表）
python3 tests/test_calib.py --fast      # A2 查表确定性 + A7 IPC 线性 + 未命中双策略
python3 tests/test_calib.py             # 追加 A1 标定复现（重跑标定两次，分钟级）
```

## 边界与已知限制

- 只统计 wlbench 源码文件（core/programs/am）的行；libc/crt 不计（方向性
  低估 1–5%，见架构 §1.4 误差预算，合计 ≤10% ≪ ±30% 目标）。
- 行级合并近似（一行多 BB）、-O2 行归属歧义各 <3%。
- 超出锚点范围 [1,16] 的 slots 同公式外推，置信度声明为低。
- `am_vp_cpu.c` 是 wlbench `am/vp/am_vp.c`（@2c696fa）的 fork；漂移检查由
  `tests/test_calib.py --fork-drift` 覆盖（wlbench 仓零改动，A6）。
