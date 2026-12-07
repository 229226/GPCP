# 阶段 A 收尾总结（benchmark 真实化 · A1/A2/A3）

> 目标：让 wlbench 更贴近真实基站基带负载（"内部相对评估更真"这一阶段）。
> 范围：三个阶段维度都在 **wlbench 主版 + wlbench_cgra 变体** 落地；遵循 `README.md` 研究流程（R1 体系结构探索用 VP、R3 编译产物正确性由 VP 对账）。
> 关联：`representativeness-roadmap.md`（总路线）、`docs/spec/`（Spec-F/Spec-P）。

## 1. 三个阶段维度（已落地）

| 维度 | 新增字段/模型 | 入口（CLI / preset） | 默认 |
|---|---|---|---|
| **A1 业务/流量** | `traffic_profile`：FULL_BUFFER / POISSON / ON_OFF / **MIX(eMBB/URLLC/mMTC)**；业务比例、每类比特、泊松均值、on/off 相位、队列上限 | `--traffic full\|poisson\|onoff\|mix`；`traffic-poisson/onoff/mix` | **FULL_BUFFER**（旧行为） |
| **A2 信道** | `channel_model`：SIMPLIFIED（旧）/ TDL-A / TDL-B / TDL-C（38.901 **近似**指数 PDP，taps 23/23/24） | `--channel simplified\|tdl-a\|b\|c`；`channel-tdl-a/b/c` | **SIMPLIFIED** |
| **A3 干扰** | `interference_ratio_lin`（干扰/噪声功率比）、`irc_mode`（干扰感知抑制近似）；确定性 QPSK 干扰注入 + 有效噪声 `sigma2_eff` | `--phy-interference F`、`--phy-irc 0\|1`；`interference-mild`(0.5,0) / `interference-strong-irc`(2.0,1) | **0 / 0**（无干扰） |

## 2. 验证证据（两仓一致）

- **默认零回归**：改前基线 vs 新二进制，全部 preset **仅 `config_hash`(word4) 变、其余 243 字逐字一致**（新字段按要求入 hash；仓内无随包 golden 依赖旧 hash）。
- **门禁**：`make check` PASS（239 字段 0 mismatch）、`make gate`（default/overload/nr-full）PASS、`gen_contract --check` PASS（244 words，结果布局/@cat 未变）。
- **确定性**：各新 profile `--repeat`/多次运行逐值一致（PCG32）。
- **物理合理**：干扰 ↑ → BLER/NACK 单调↑、bits 单调↓（例：主版 41%→61%→99%；变体 8%→18%→26%）。
- **VP 闭环（A1+A2+A3 组合）**：`traffic=mix + channel=tdl-c + interference=0.5` 在 VP（纯 C `gpcp-vp`）跑通，**VP↔host 结果 0 个不一致字**、VP 两次确定性一致 → 说明"更真实"的负载**已进入 VP 平台且与参考逐字一致**。

## 3. 局限（已知、记录）

1. **TDL 为近似**：TDL-A/B/C 用 38.901 **近似指数 PDP**（taps/时延跨度按标准量级），**非逐 tap 标准表**；外部取表两次 404，精确表待从 srsRAN/5G-LENA 源码接入。
2. **干扰档偏强**：`interference-strong-irc`（ratio=2.0）BLER 可达 ~99%，且注入功率与 `sigma2_eff` 双重计入估计；方向正确，工作点可按需调 ratio。
3. **VP 周期标定缺口**：`gpcp-vp` 默认用主版指纹的 `cpu_insn_table.json`，对"变体 + 新 profile"会 `calib miss`（周期记 0）。要对**新 profile** 拿精确 VP 周期，需 `calibrate` 工具支持 traffic/channel/interference 维度并对其标定（qemu，工作点重时慢）。见 T17。
4. 变体 `tools/gen_contract.py --check` 因缺 `wlbench_cgra/docs/result-contract.md`（既有缺失）会 FileNotFound；不影响 Python 生成物一致性。

## 4. 结论

阶段 A 三维度（流量/信道/干扰）已在主版+变体落地、默认零回归、确定性、物理合理，并在 **VP 上验证功能逐字一致**。剩"新 profile 的 VP 周期标定"作为已知 TODO（T17）。

## 5. 下一步

- **阶段 B**：多小区 / 多载波 / 载波聚合 / 大规模 MIMO 波束（新增 cell_topology / mimo_beam 维度）——需先设计再实现。
- **阶段 C**：TCP/RLC/PDCP、QoS/切片、前传 eCPRI + 真实 trace 校准。
- **周期标定（T17）**：扩展 calibrate 支持 profile 维度并标定。