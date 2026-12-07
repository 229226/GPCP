# VP 上让真实 PHY 算子跑 CGRA —— 现状、可运行闭环与根因

> 关联：`.codeartsdoer/plans/cgracc-phy-frontend/design.md` / `task.md`。
> 本文记录"用 wlbench 真实 PHY 负载在 VP 上跑 CGRA"的当前状态、可运行用法与"为什么多数算子难下沉"的根因。

## 1. 可运行闭环（已端到端验证）

```bash
# WSL 内：
python3 vp/tools/verify_phy_cgra.py            # 默认使用 build/cgra-gen/selected_kernels.json(CRC24A)
```
- 构建：`make -C vp cgra` → `vp/build/gpcp-vp-cgra`
- 对账：`mixed_check.py --kind int`（CRC24A 逐字 244/244 一致）
- 利用率：`report_cgra_util.py`（4x4：时间利用率 ≈66.86%、总算力 ≈25.81%，阵列运行 28020 次）
- 纯 C 基线：`vp/build/gpcp-vp`

当前 `selected_kernels.json` 选型 = CRC24A（`crc24_parity/step/tail`，int；`crc24b_*` 因量化缺陷排除）。

## 2. 各 PHY 算子下沉状态

| 算子 | 状态 | 依据 |
|---|---|---|
| CRC24A (`crc24_step` 等) | ✅ 端到端下沉 + 逐字一致 + 利用率 | VP 混合构建实测 |
| `wl_phy_map` | ✅ 单核可下沉且数值正确（69 节点，误差 1.4e-5） | cgracc DFG-vs-C 自检；整链 VP 构建受 wl_phy 多源构建性能限制，尚未端到端 |
| FFT 蝶形 (`sub_wl_phy_fft_5/6`) | ⚠️ 可下沉但仅小 n（n≤2 可调度；n≥4 超路由中转槽预算） | cgracc 报告；受 4x4 容量限制 |
| `wl_phy_demap` | ❌ 未达标（LLR=0），默认回滚（不静默错算） | 6 轮深修未收口：建表 once 守卫 / 多位表/多重循环结构 |
| `ph_conv_channel` | ❌ 未做 | i64 区间 + `ph_gauss` 分支 |
| `wl_ldpc_decode/encode` | ❌ 编不出 | 变长 alloca（动态内存）+ 定点范围未知 |

## 3. 为什么这么多算子难下沉（根因）

"算得出 DFG"不等于"能映射到这块 CGRA"。CGRA 是**静态空间数据流阵列**：无 PC、无分支、
无 cache、**spad 访存是固定立即数地址（`ld imm`，无寄存器间接寻址）**，微码一次 run 是无分支
的静态直线（`synchronous_static`，`max_run_cycles 512`，IMEM 8192 字）。因此 DFG 里每一处
**运行期自由度都必须提前固化成静态微码**，否则退化成巨大选择网络或直接放弃：

1. **控制流 → 无分支微码**：循环须**完全展开**、if 须**谓词化**；循环次数须编译期可定（`--cases`/`--outline-bound`）。
2. **动态下标 → 选择链化（最硬）**：`a[i]`/`s_tw[k]`/`yv[k]` 运行期下标，只能展开成"逐字 ld + mux 选择树"；范围大→节点爆炸，范围未知→编不出。（`RT_WINDOW_WORDS=64` 即窗口上限）
3. **定点定标**：每个中间值要 Q 格式，需区间分析；浮点宽动态范围（`1e30` 哨兵）难定标。
4. **聚合/全局表 → 拍平 + 主机预上传**：struct、局部数组、运行期初始化全局表（`s_tw`/`s_ginv`）要展平并由主机上传到 spad。
5. **微码规模/硬件资源**：展开+选择链化后受 IMEM(8192)/单 run(512 拍)/路由中转槽/16 PE 并行度限制。

**成功梯度**：越像"规整 DSP 核"（map、小 FFT）越易；越像"通用程序"（demap 四重循环+动态大表+建表守卫，LDPC 动态内存）越难。要根本根治，靠**架构侧**：spad 索引寻址/间接 ld、更大阵列(8x8+)、循环硬件，而非单纯磨编译器。

## 4. 已知限制 / 后续
- `demap`/`channel` 编译器深改未收口（见 task.md TC5–TC9 记录），默认回滚，严禁在构建中启用错误 kernel。
- `map` 端到端 VP 整链构建受 `gen_mixed` 的 wl_phy 多源构建性能限制（需工程化：拆分构建/缓存），当前以 CRC24A 为可运行基线。
- 8x8 架构被 cgracc `gpcp_8x8` 路由缺陷（`neighbors None`）阻塞，需先修才能扩大容量。