# 契约目录（Contracts v0.3.0）

四份契约是 P0 的"地基"，所有 RTL / 编译器 / benchmark 改动都必须先对齐这里：

| 文件 | 内容 | 机器校验 |
|---|---|---|
| `arch.yaml` | 目标几何、SPAD/IMEM、指令格式、微任务、描述符、时钟 | `tools/check_contracts.py` |
| `abi.md` | C 内核 ↔ 主机桩 ↔ HAL 的参数/量化/布局/端序约定 | 同上 |
| `bench.md` | wlbench v5 结果字、结果区协议、golden、E0–E4 标注规则 | 同上 |
| `compiler.md` | cgracc C 子集、blocker 分类、产物格式、target 插件 | 同上 |

```bash
python3 tools/check_contracts.py
```

当前状态：**v0.3.0（2026-12-25，P2.R1d-0/R1d-1）**。`arch.yaml` 的 `agu.addr_modes["2"]` 从"保留"改为 **SPAD shuffle（tile→tile，无 AXI）**，`agu.shuffle` 定义 8×8 复转置 **66 拍**（dual_bank=1 时 1 复点/拍，RTL 实测）；lane 表保持 32 项，FFT 描述符 0x0700 / 16×32-bit uop 不变。`abi/bench/compiler` 同步版本号，接口约定不变。`arch.yaml` 仍登记 `target_tiled.yaml isa.op_bits` 与 `model.yaml max_run_cycles` 两条已知配置不一致项。

> 契约不是"写完就结束"：任何字段/布局变更必须 bump 版本并重跑校验、相关 E0/E1 门禁与覆盖账本。
