# CPU 指令数标定表 schema（v1）

| 项目 | 内容 |
|---|---|
| 文件 | `vp/calib/cpu_insn_table.json`（随 git 入库，Q4 拍板） |
| 生成方 | `tools/calibrate_cpu.sh` → `tools/gcda2insn.py merge` |
| 消费方 | `src/calib_table.c`（VP 运行时查表） |
| 状态 | 与 architecture-cpu-cycle.md §3 一致 |

## 顶层结构

```json
{
  "schema_version": 1,
  "meta":        { "generated_at_utc": "…", "tool_versions": { "gcc": "…", "gcov": "…", "objdump": "…", "qemu": "…", "python": "…" } },
  "wlbench_fingerprint": { "git_commit": "…", "dirty": false, "digest": "…", "files": { "core/wl_bench.c": "<sha256>", "…": "…" } },
  "calib":       { "argv_template": "…", "default_seed": 1, "default_n_ue": 8, "anchor_slots": [1,4,16], "validation_slots": [8], "ipc_default": 1.0 },
  "entries": [ { … } ]
}
```

## 指纹（wlbench_fingerprint）

- `files`：指纹清单 = `core/*.{c,h}`、`include/*.h`、`programs/*.{c,h}`（不含
  `programs/selftests/`）、`am/common/*.{c,h}`、`am/host/*.c`，路径相对 wlbench
  根、`/` 分隔、按路径排序。
- `digest = sha256( 按路径排序拼接 "path:hash\n" )`。
- **单一实现**：标定与 `vp/Makefile` 编译期注入（`-DWB_CALIB_DIGEST`）都调用
  `python3 tools/gcda2insn.py --fingerprint --wb <WL> --digest-only`，避免双实现漂移。
- 运行期表内 digest ≠ 二进制内 digest → 查表未命中（表过期检测免费获得，P1-3）。

## 表项（entries[]）

```json
{
  "key":      { "preset": "nr-full", "seed": 42, "n_ue": 8 },
  "model":    { "c0": 1234567.0, "c1": 7890123.0, "r_squared": 0.999997,
                "max_residual_pct": 1.2, "low_confidence": false },
  "anchors":  { "1": 9124567, "4": 32735045, "16": 127958527 },
  "validation": { "8": { "measured": 65470210, "predicted": 65465551, "residual_pct": 0.007 } },
  "expected_total_cycles_range": [null, null],
  "per_function_top10": [ { "fn": "wl_ldpc_decode", "insn": 42067497116 } ],
  "per_kernel_insn": [ { "fn": "crc24_step", "c0": 0.0, "c1": 732269208.0,
                         "anchors": { "1": 732269208, "4": 2929076832 } } ]
}
```

- **主键** `key(preset, seed, n_ue)`；slots 由线性模型覆盖任意整数（D1）。
- **模型** `insn(S) = C0 + C1·S`（insn = cycles，IPC 默认 1.0 时二者同值）。
  C0 = 启动/CLI/config/收尾报告；C1 = 每 slot 线性项（per_link 已折叠，§1.2）。
- **拟合** 锚点 {1,4,16} 三点最小二乘；门槛 `r_squared ≥ 0.9999` 且
  内点 S=8 残差 ≤ 5%，不满足 → `low_confidence: true`（运行时只允许精确
  命中锚点 slots，其余按未命中处理）。
- **A1 复现对比规则**：忽略 `meta` 整块；按 `entries[].key + model + anchors +
  validation` 逐值比较。`expected_total_cycles_range` 与 `per_function_top10`
  属派生信息，A1 亦忽略（首跑回填会改变它们）。
- `expected_total_cycles_range`：A3 数量级门禁 `[下限, 上限]`（cycles，IPC=1.0），
  由首跑结果回填（T03）；null 表示尚未设定。
- `per_kernel_insn`（v1 可选段）：被 CGRA 接管的内核（名单由 `calibrate_cpu.sh`
  的 `--kernel-names` 给定，缺省取 `cgracc/build/wb_mixed/partition.mk` 的
  `CGRACC_WEAK`）的 **self（独占）动态指令数**，每项 `insn(S) = c0 + c1·S`。
  self 只计该函数体内的指令实例（objdump 函数归属 × 该行执行计数，含
  `name.constprop.*` 克隆），不含其调用的子函数 —— 因此可从 CPU 总量里直接扣减。
  运行时：混合构建（`am_vp_cpu_cgra.o`，带 `-DWB_CGRA_WEAK_KERNELS`）把名单内
  内核的 self 指令从标定总量扣掉，阵列周期照常另行累加，账本写
  `cpu_offload_insn` / `cpu_insn_effective`；纯 C baseline 不定义该宏，行为不变。
  缺该段时扣减量为 0（混合版退化为"阵列周期额外加"，并打印 WARN）。

## 首跑结果（default，seed 1，n_ue 8）

| 项 | 值 |
|---|---|
| c0 | 129,339,683 insn |
| c1 | 181,067,067 insn/slot |
| R² | 0.999973（≥ 0.9999 ✅） |
| S=8 内点残差 | 2.27%（≤ 5% ✅，low_confidence = false） |
| 热点 top1 | wl_ldpc_decode（LDPC 译码，符合"混合业务重 LDPC"预期） |

> 解析器含 `N*` 星号行（QA 第 1 轮发现旧版静默丢弃 → 低估 4~10%）后的数值；
> 星号行计数取 N（行块计数下界），自检断言宽松 ≥ 严格解析（见 GCOV_DATA 注释）。

## 数量级参考（IPC = 1.0）

- default：S=8 实测 1.54×10⁹ insn；S=16 实测 3.03×10⁹ insn。
- nr-full：S=16 实测 2.25×10¹⁰ insn。nr-full 每 slot 开销仍随进度超线性增长，
  线性拟合 R²=0.999716（< 0.9999 门槛）→ low_confidence=true（S=8 残差
  3.91% 已在 5% 内，但 R² 未达门槛），运行时仅锚点 slots 可查、命中时回退
  实测锚点值。

## 刷新流程（wlbench 代码演进后）

```bash
cd /mnt/d/Data/GPCP/vp
make calibrate PRESET=default   # 幂等：同 key 表项整体替换，其余不动
make calibrate PRESET=nr-full
```

表刷新后需重新构建 `gpcp-vp`（digest 注入在编译期）：`make`。

注意：merge 按表项整体替换，会把 `expected_total_cycles_range` 重置为
`[null, null]`（属派生信息），刷新后需按首跑结果重新回填（A1 对比不受影响，
该字段本就在对比视图之外）。
