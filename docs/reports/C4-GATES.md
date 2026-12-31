# S6 统一门禁报告

- tag: `c4`；总计 2：PASS 2 / FAIL 0 / ERROR 0 / dry-run 0；all_pass=True

| gate | kind | status | 关键指标 |
|---|---|---|---|
| wifi_11be | rtl | **PASS** | cycles=2330868 exit=0x600d timeout=0 |
| lte_pdsch | rtl | **PASS** | cycles=3545701 exit=0x600d timeout=0 |

## 门禁明细

### wifi_11be（rtl，PASS）

- 说明：WiFi 11be 整链门禁（bit-exact，magic 0x600d，iters=1）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-wifi-11be`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt`

### lte_pdsch（rtl，PASS）

- 说明：LTE PDSCH 整链门禁（crc_ok=1 / tb_ok=1）
- cmd: `bash -lc cd /mnt/d/Data/GPCP/GPCP_RTL/sim/soc && make run-wlbench-lte-pdsch-cgra`（replayed：复判已有 dump，未重跑）
- dump: `GPCP_RTL/sim/soc/build_tiled/wlbench_lte_pdsch_cgra_dump.txt`

