# S6 统一门禁报告

- tag: `c5`；总计 1：PASS 1 / FAIL 0 / ERROR 0 / dry-run 0；all_pass=True

| gate | kind | status | 关键指标 |
|---|---|---|---|
| wifi_11be | rtl | **PASS** | cycles=2005276 exit=0x600d timeout=0 |

## 门禁明细

### wifi_11be（rtl，PASS）

- 说明：WiFi 11be 整链门禁（bit-exact，magic 0x600d，iters=1）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-11be`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt`

