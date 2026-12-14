# Errata：CGRA run 边界导致的 `crc24b_step` 计算错误

> 状态：**FIXED（2026-12-12）**。真实根因不是 run 边界时序，而是 **IMEM 主机写
> 译码把 spad 主机窗口一起罩住**：CPU 写 spad 的同时把输入数据写进了 IMEM 的
> 微码行，下一次不重装 IMEM 的 run 就执行错指令。修复见 §5，`crc24b_step` /
> `crc24b_tail` 已重新下沉（`CGRACC_WEAK` 回 5 个），验收阶梯全部 PASS（§6）。
>
> 本文档从"known-bug 止血记录"转为 **FIXED 回归守卫**：`run-wl-crc-errata`
> 现在期望 8+8 次 `crc24b_step` **全对**（退出码 0）；一旦再出现
> `840121, 460100×7` 即报"bug 复发"（退出码 1）。判定器
> `tools/checks/check_wl_crc_resink.py`（原 `check_wl_crc_errata.py`，已改名）。

## 1. 真实机制（一句话）

`cgra_top.sv` 的 IMEM 主机写分支用 `(wr_addr >= REG_IMEM_BASE) &&
(wr_addr - REG_IMEM_BASE) < IMEM_HOST_BYTES` 判窗口，而
`REG_IMEM_BASE=0x2000`、`IMEM_HOST_BYTES=64 KiB` ⇒ 窗口 `[0x2000, 0x11FFF)`
**几何上覆盖了 spad 主机窗口 `0xA000..0xBFFF`**。CPU 经 MMIO 写 spad（桩的
2 字输入上传就落在 `0xA000/0xA004`）时，同一拍写译码命中两个目标：

- spad 收到数据（功能上"正确"，所以 upload 一直看起来正常）；
- **IMEM 也被写入**：`0xA004-0x2000=0x8004` → 行 = `imem_load_rowoff + 256`、
  lane = `(0x8004>>3)&0xF = 0`（= PE0）。且 SoC 对 32-bit 写的转发是
  `{2{wdata[31:0]}}`（`gpcp_soc.sv` 的 `cgra_wr_data` 半字复制），64-bit 指令槽
  的上下两半被同一个 32-bit 值填满——被污染的"指令"就是输入数据的两份拷贝。

`crc24b_step(0,2)` 的输入字 `word=2` 恰好把 row 256 / lane 0 覆盖成
`0x0000000200000002`（低 34 位 = `SHL r0,r0,2`），而该行原本是
`SHR r2,ZERO→r0,31`（`0x1c540001f`）。

## 2. 为什么"第 1 次对、第 2~8 次错"（以及其它全部旁证）

| 观察 | 解释 |
|---|---|
| 第 1 次调用对、第 2~8 次恒错 | 第 1 次调用内部顺序是 prime(upload 42 字) → upload(2 字，**污染 row256/lane0**) → `load_segment`（DMA 把 rows 0..522 **重写回正确微码**，自愈）→ run。第 2 次起 `imem_owner` 命中，跳过重装 → 污染固化 |
| 换固件镜像连第 1 次也错 | 污染行 = rowoff+256（rowoff 来自 `REG_IMEM_BANK[15:4]`），是否落在该镜像**实际重装的行区间**内决定第 1 次是否被自愈 |
| 每次调用前插 20k 拍忙等仍错 | IMEM 是**持久性损伤**，与任何竞争/时序无关 |
| `(0,1)` 输入每次都对 | `word=1` 污染成 `0x0000000100000001`（低 34 位 = NOP），替代的指令碰巧不影响该输入的 CRC 结果 |
| perf 的 `spad_bank/word_conflict = 0` | 冲突根本不在 spad，在 IMEM 写路径 |
| imemsim / 独立解释器全部对拍通过 | 它们根本没有 IMEM 写译码这一层 |
| 逐拍 co-sim（DUT vs VP，rf/acc/link/spad 全字段）PASS | VP 的程序镜像**直接从 `imem[]` 读**，DUT 与 VP 拿到的是同一份被污染的微码 ⇒ DUT 忠实执行了错误微码——分歧在 IMEM 内容，不在执行 |

## 3. 定位路径（复盘，含被证伪的假设）

1. **S1（start 握手/done 清除）证伪**：`CTRL.clear_done` 前置后现象一字不变；
   探针扩展后 post-STATUS 恒为 `done=1, cyc=522` —— run 完整跑满，不是握手问题。
2. **S2 初版（>512 行 L2 旁路取指错位）证伪**：给 `cgra_top.sv` 加
   `+DBG_FETCH=1` per-cycle 取指 trace（现已保留在 RTL 里），与静态调度逐拍
   对拍：**除一个点外全对** —— runs 1..N 在 cycle 256 / pe0 执行
   `0x200000002` 而非 `0x1c540001f`，`fetch_row_q`/bank/l1/fill 全部正常 ⇒
   地址对、**数据错**。
3. **spad 残留假设证伪**：`run-wl-spad-probe` 四对照（桩首调 / HAL 干净 /
   HAL 脏 `0xFFFFFFFF` 填充 / `(0,1)`）**全部正确**；微码 ST 目标
   `[2, 48..159]` 与 LD 常量区 `[4..42]` 无交叠。
4. **rf/acc/link 残留假设证伪**：rf trace 的 run0-vs-run1 首个"计算性分歧"
   在 cycle 256（`SHR r2→r0` 相同输入却得到不同输出）——数学上不可能，
   只能是**执行的指令不同**。
5. **决定性一击**：错指令 `0x0000000200000002` = 输入字 `2` 的两份拷贝，
   地址反推 `0xA004 → row 256 / lane 0` 与观测完全吻合。

## 4. 影响面（机制修正后仍然有效的部分）

- 任何"CPU 会经 MMIO 写 spad 的内核 + 之后不重装 IMEM 就 run"的调用序列，
  若污染行落在该镜像微码区间内，都会执行错指令。`crc24b_step`（523 行，
  输入字落在 row 256 的 lane 0）是现役唯一中招的核；≤98 拍的核因每次调用
  都重装（或污染行不在其区间）而幸免。
- 编译器自带验证（imemsim）与整链 host 侧都看不见它：前者没有 MMIO 写译码层，
  后者只见"结果错"。

## 5. 修复（最小 diff）

`GPCP_RTL/rtl/cgra/cgra_top.sv`，两处（行为级 + 综合宏路径），写译码排除
spad 窗口：

```systemverilog
// array sequencer 内 IMEM 主机写分支（现为 cgra_top.sv:1332-1347）
end else if ((wr_addr >= REG_IMEM_BASE) &&
             ((wr_addr - REG_IMEM_BASE) < 17'(IMEM_HOST_BYTES)) &&
             // spad 主机窗口（REG_SPAD_BASE..+SPAD_BYTES）几何上落在
             // 64 KiB 的 IMEM patch 窗口内。不排除的话，CPU 写 spad
             // （如桩的 2 字输入上传）会同时把 {2{wdata[31:0]}} 写进
             // IMEM 的 (row = rowoff + 256, lane 0)：DMA 预装在该行
             // 上的微码被输入数据覆盖，下一次不重装 IMEM 的 run 就
             // 执行错指令（errata-cgra-run-boundary.md 的真实机制）。
             !((wr_addr >= REG_SPAD_BASE) &&
               ((wr_addr - REG_SPAD_BASE) < 17'(SPAD_BYTES)))) begin
```

综合路径 `IMEM_MACRO` 的 `imem_mwe` 译码（cgra_top.sv:1392-1397）加同一排除
条件。另保留 `+DBG_FETCH=1` per-cycle 取指 trace（cgra_top.sv:1188-1205，
plusarg 门控，关闭时零开销）。

副作用评估：该分支原先被 spad 写误触发时还会顺带 `l1_valid[imem_wbank]<=0`
（无意义失效），修复后 spad 写不再进此分支，无其它行为变化；DMA 写 spad
走拷贝引擎专用端口，本来就不经过这条译码，不受影响。

## 6. 重新下沉与验收阶梯（全部真跑，2026-12-12）

重发命令固化在 `tmp/gen_wbmixed.sh`（**不带任何 --exclude**，防止以后漂移）：

```
bash tmp/gen_wbmixed.sh
grep CGRACC_WEAK cgracc/build/wb_mixed/partition.mk
# CGRACC_WEAK := crc24_parity crc24_step crc24_tail crc24b_step crc24b_tail
```

- 契约：`python3 cgracc/tools/check_stub_contract.py cgracc/build/wb_mixed`
  → PASS（5 个内核；crc24b_step 段=1 行=523）。
- 5 个核的微码与 5 核快照 `cgracc/build/wb_cgra_errata/kernels.h`
  **逐 token 相同**（384 / 1568 / 1056 / 8368 / 5520）。
- `run-wl-crc-errata`（哨兵，现语义）→ **PASS**：A 段 8/8 + B 段 8/8 全为
  `0x00840121`，post-STATUS 全部 `done=1, cyc=522`。
- `run-wl-crc-probe` → 全 OK（真 CPU-vs-CGRA：seq/sweep/chain 逐值一致，
  bit1 扫描 56/56 相同）。
- `run-wlbench-smoke` → 309/309 PASS（5 核下沉口径）。
- `run-wlbench-cgra` / `run-wlbench-cgra-smoke` → PASS（15840 / 9792）。
- `run-soc-suite` → 全 PASS（改了 RTL，必须跑）。
- `cd wlbench && python3 testbench/check.py --host build/wlbench_host --smoke`
  → PASS（host 侧不漂移）。

## 7. 哨兵（FIXED 回归守卫）

```
make -C GPCP_RTL/sim/soc run-wl-crc-errata
```

- 镜像：仍用 5 核快照 `cgracc/build/wb_cgra_errata` 独立构建
  （`BUILD=build/sw_errata`，不覆盖产品产物）。
- **PASS（退出码 0）**：A 段（o[32..39]）8 次 + B 段（o[8..15]）8 次
  `crc24b_step(0,2)` 全为 `0x00840121`，且 A 段每次的 post-STATUS
  （o[40..47]）都是 `done=1 / cyc=522`（证明 CGRA 真的跑了，防"CPU 路径假象"）。
- **FAIL（退出码 1）**：出现 `840121, 460100×7` 历史形状 ⇒ "run 边界 bug 复发"，
  首查 §5 的窗口排除是否被回退。
- **FAIL（退出码 2）**：其它形状（含 post-STATUS 不符）⇒ 形状漂移，人工复核。
- 判定器：`tools/checks/check_wl_crc_resink.py`（原 `check_wl_crc_errata.py`
  已删除；dump `--nwords 24`）。

## 8. 证据与诊断件（保留）

| 路径 | 用途 |
|---|---|
| `run-wl-crc-errata`（`tmp/wl_cgra_hist_probe.c` + `tools/checks/check_wl_crc_resink.py`） | **哨兵入口**：5 核快照独立构建，A/B 段 16 次调用全对 + post-STATUS 校验 |
| `tmp/wl_cgra_hist_probe.c` + `run-wl-hist-probe` | §3 的 pre/post-STATUS 证据来源（8 次调用表 + 20k 忙等对照） |
| `tmp/wl_cgra_word_probe.c` + `run-wl-word-probe` | 单字 MMIO 读回 spad（尾段差异取证） |
| `tmp/wl_cgra_spad_probe.c` + `run-wl-spad-probe` | 整片 spad 快照（桩路径 vs HAL 路径；§3.3 证伪 spad 残留） |
| `tmp/wl_crc_probe.c` + `run-wl-crc-probe` + `tools/checks/check_wl_crc_probe.py` | CPU vs CGRA 逐值对照（seq/sweep/bit1/chain），现在是真 CGRA 对比 |
| `tmp/diag_fetch.py`（+ `+DBG_FETCH=1`） | 取指 trace 与静态调度逐拍对拍（§3.2 定位错指令） |
| `tmp/diag_r2.py`（+ `--trace rf --trace-file=...`） | run0-vs-run1 rf 逐拍 diff（§3.4 定位首个计算性分歧） |
| `tmp/wl_diag.c` + `run-wl-diag`（`WLDIAG_STUB`/`WLDIAG_REC` 旋钮） | 端到端复现三字 |
| `cgracc/build/diag_crc24b.py` / `diag_crc24b_state.py` / `diag_crc24b_init.py` | 微码级对拍 / 状态解释器 / 初始化审计（与 RTL 无关） |
