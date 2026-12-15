# gpcp_4x4_tiled

对应 RTL：`rtl/cgra/cgra_top_tiled.sv`（16 个 tile，各自一份私有 SPAD）。

## 与 gpcp_4x4 的差别

指令集、PE 结构、IMEM 容量、互连拓扑都和共享 SPAD 版一致，只有 SPAD 变了：

| 项 | gpcp_4x4（共享） | gpcp_4x4_tiled（私有） |
|---|---|---|
| 总量 | 64 bank × 32 字 = 2048 | 16 tile × 2 bank × 64 字 = 2048 |
| 可见范围 | 任一 PE 可访问全部 64 bank | **一个 PE 只能访问自己 tile 的 128 字** |
| 同字多读 | 全阵列广播 | 只在同一 tile 内成立 |
| 读时序 | combinational | **registered**（load 结果下一拍可用） |
| 跨 PE 数据 | 可经 SPAD 共享 | 只能走 link（1 拍寄存） |

## 地址规则

编译器统一用 `addr = base + stride * instance`（instance = PE 号）。私有 SPAD
要求第 i 个实例落在第 i 个 tile，因此：

```
stride = words_per_tile = 128
0 <= base < 128
```

此时 `addr = base + 128*i` 的 `addr[10:7]` 正好等于 i，落在自己的 tile。

**不要手写这套换算**，用 `cgracc.sched.spad_private`：

```python
from cgracc.sched.spad_private import pack_private, dma_plan, check_layout

new_addrs, arrays = pack_private(global_addrs, model.store["spad"])
assert check_layout(new_addrs, model.store["spad"]) == []
ops = dma_plan(arrays, model.store["spad"])   # 每 tile 一段连续搬运
```

`pack_private` 把每个数组压到每 tile 的连续偏移上；`stride == 0` 的广播系数会
被标记为 `replicate`，由主机把同一个值写进全部 16 个 tile。

## 合法性规则

- **R11**：`LD/ST` 的地址必须属于执行它的 PE 的 tile，否则报错（`verify/legality.py`）。
- **R12**：`Node(unit=k)` 钉住的节点必须调度到 `PEk`；私有 SPAD 下地址与 PE 绑定，
  需要钉住时用这个字段。

## 发射器

`emitter.py` 复用 `gpcp_4x4` 的 40-bit 指令编码，只在 emit 前做一次静态校验：
遍历 Schedule 里所有 spad 访问，逐条核对 `tile_of(addr) == unit`，违规直接
`EmitError`，避免生成上板才发现的错误微码。

## 验收

```
python3 -m cgracc conformance --target-path GPCP_RTL/compiler/targets --arch gpcp_4x4_tiled
```

预期：8 passed, 0 failed, 4 skipped。

4 个 skip 都是共享 bank 拓扑专用的用例（fft8 / bank_split / neg_bank / neg_page），
私有阵列上不适用；私有语义由 `tile_private` 和 `neg_tile` 两个用例覆盖。
