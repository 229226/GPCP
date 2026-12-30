# S6 统一门禁报告

- tag: `s6`；总计 4：PASS 4 / FAIL 0 / ERROR 0 / dry-run 0；all_pass=True

| gate | kind | status | 关键指标 |
|---|---|---|---|
| wifi_11be | rtl | **PASS** | cycles=2309224 exit=0x600d timeout=0 |
| wifi_ldpc_rtdesc | rtl | **PASS** | cycles=29519303 exit=0x600d timeout=0 |
| ab_samebin_tiled | ab | **PASS** | same_binary: cycles 1345111 → 7667147（×5.700），diff=0/309，fp f4a54ed7764ddf88/f4a54ed7764ddf88 |
| ppa_cgra_top_tiled | ppa | **PASS** | cells=242,048 area=364,492.1 µm² (+0.800% vs base，+0.487% vs prev) fmax=529.66 MHz WNS=+0.1120 ns |

## 门禁明细

### wifi_11be（rtl，PASS）

- 说明：WiFi 11be 整链门禁（bit-exact，magic 0x600d，iters=1）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-11be`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt`

### wifi_ldpc_rtdesc（rtl，PASS）

- 说明：WiFi LDPC 描述符运行时多 shape 单镜像门禁（3 码长 × iter 1/2/3，bit-exact）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-ldpc-rtdesc`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_ldpc_rtdesc_dump.txt`

### ab_samebin_tiled（ab，PASS）

- 说明：NR tiled 严格同二进制 A/B（同 ELF，仅运行期开关字 0x81E00800 不同）
- mode: `same_binary`；a=`GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_samebin_cgra_dump.txt`，b=`GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_samebin_cpu_dump.txt`
- 前 309 字逐字比较：diff=0（first_diff=None），exit=24589/24589，cycles=1345111/7667147（b/a=5.700010631092899）

### ppa_cgra_top_tiled（ppa，PASS）

- 说明：cgra_top_tiled 综合 + OpenSTA（PERF_EN=0，nangate45，2ns；面积≤+5% vs 基线，fmax≥500MHz）
- synth/sta 门限：面积增长 ≤ 5.0%（基线 361,599.07 µm²），fmax ≥ 500.0 MHz，WNS ≥ 0

