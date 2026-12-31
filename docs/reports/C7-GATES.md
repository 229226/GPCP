# S6 统一门禁报告

- tag: `c7`；总计 3：PASS 3 / FAIL 0 / ERROR 0 / dry-run 0；all_pass=True

| gate | kind | status | 关键指标 |
|---|---|---|---|
| wifi_11be | rtl | **PASS** | cycles=1784439 exit=0x600d timeout=0 |
| wifi_ldpc | rtl | **PASS** | cycles=6050948 exit=0x600d timeout=0 |
| wifi_ldpc_rtdesc | rtl | **PASS** | cycles=20800487 exit=0x600d timeout=0 |

## 门禁明细

### wifi_11be（rtl，PASS）

- 说明：WiFi 11be 整链门禁（bit-exact，magic 0x600d，iters=1）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-11be`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt`

### wifi_ldpc（rtl，PASS）

- 说明：WiFi LDPC 块核差分门（N648_R12 12 层 + 1/2/3 迭代逐位）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-ldpc`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_ldpc_dump.txt`

### wifi_ldpc_rtdesc（rtl，PASS）

- 说明：WiFi LDPC 描述符运行时多 shape 单镜像门禁（3 码长 × iter 1/2/3，bit-exact）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-ldpc-rtdesc`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_ldpc_rtdesc_dump.txt`

