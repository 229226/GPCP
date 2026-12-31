# S6 统一门禁报告

- tag: `c6`；总计 2：PASS 2 / FAIL 0 / ERROR 0 / dry-run 0；all_pass=True

| gate | kind | status | 关键指标 |
|---|---|---|---|
| wifi_11be | rtl | **PASS** | cycles=1905496 exit=0x600d timeout=0 |
| wifi_ldpc_rtdesc | rtl | **PASS** | cycles=23519159 exit=0x600d timeout=0 |

## 门禁明细

### wifi_11be（rtl，PASS）

- 说明：WiFi 11be 整链门禁（bit-exact，magic 0x600d，iters=1）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-11be`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt`

### wifi_ldpc_rtdesc（rtl，PASS）

- 说明：WiFi LDPC 描述符运行时多 shape 单镜像门禁（3 码长 × iter 1/2/3，bit-exact）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-ldpc-rtdesc`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_ldpc_rtdesc_dump.txt`

