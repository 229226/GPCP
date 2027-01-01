# C13a：Turbo LLR kernel 下沉（pair-bank 修复后门禁 PASS，LTE −265k / −7.5%）

> 日期：2027-01-01（C13 第一阶段）。方案：C12d 评估可行 → 实施「bwd 全部完成后
> 分批批处理 LLR」的 kernel 下沉。**编译器优先**：新核走 cgracc emit、搬运表由
> `cgracc.turbo_llr_xfer` 生成、驱动不写死任何布局参数。
> 证据 `data/C13-lte-llr-dump.txt`、`logs/C13-lte-llr.log`（门禁同款跑法）。

## 1. 交付物（编译器能力项）

| 层 | 内容 |
|---|---|
| kernel | `wl_tslice_turbo_llr`（gen_turbo_tslice.py 生成 → wl_tslice.c include → cgracc emit）：**116 节点 146 拍 3 段 [33,53,60]**，Q0…Q0，输入 87 字/tile；每 tile K=2 个 k |
| 搬运 | `cgracc/cgracc/turbo_llr_xfer.py`（新模块）：`plan_batches()`（k∈[3,106] → 4 批 16/16/16/4 tile；`cpu_ks=[0,1,2]`）+ `batch_plans()`（强制 tburst、断言 beat≤16）+ `emit_inc_text()` → `wl_turbo_llr_xfer_gen.inc`（lane 表 + `wl_llr_batch_t` 结构表 + cpu_ks） |
| 驱动 | wl_turbo_cgra.c：bwd 删 CPU llr_range（3 处）→ `llr_batch_all`（按 `wl_llr_batches[]` 4 批：alpha/beta/scalar×3 gather → kernel → post scatter → 线性 `s_llr_post[k-3]` 收集）；CPU 只算 k<3（DEAD 路径） |
| Makefile | outline-bound `wl_tslice_turbo_llr:%0=±2147483647`（post 全宽） |

布局（**tburst 8B beat = 低字 bank0 / 高字 bank1 同 word**；逻辑地址 bank0 word w → w、
bank1 word w → 64+w；每 tile span 87 字）：

    alpha word 0..7   K=2 行 × 4 beat（行 j 状态 s：bank word 4j+s//2，s 奇 +64）
    beta  word 8..15  镜像行 i=K-1-j（RAM r=N-1-k 升序）
    sys/apr/par word 16/18/20（对齐窗口 [even(k0),+1]，k0 奇 → 槽 +1）
    post  word 22：槽 j 偶 @22+j//2、奇 @64+22+j//2（beat 1 = 2 槽）

## 2. 性能（RTL 同二进制 A/B，门禁同款跑法，DDR-M）

| 口径 | 拍数 | Δ |
|---|---:|---|
| 基线（C12d 门禁复跑，同树） | 3,555,110 | — |
| **C13a（本轮）** | **3,289,973** | **−265,137（−7.46%）** |
| vs C4 基准 3,536,504 | — | −246,531（−6.97%） |

- 门禁：`[ OK ] LTE PDSCH full chain + tiled CGRA Turbo: crc_ok=1 tb_ok=1 stub_err=0 cycles=3289973`；`exit_code 600d`；`rx_info` 104 bit 全对（BER=0）。
- perf dump（整链）：CYCLES 3,297,625；ARRAY_BUSY 373,952（11.3%）/ DMA 122,738（3.7%）/ CPU 2,800,385（84.9%）；AGU_BUSY 436,628（13.2%）；BUS_BUSY 557,982（16.92%）；dma_starts 452 / words 47,304 / beats 202,504 / bursts 19,848（均 10.2 beat）；U_slot 99.3%、runs 1,056 / 均 354.1 拍。
- 未达 C12d 预期 −700~900k 的原因：pair 布局把每 tile k 数从 4 降到 2 → 批次 4（原 2）；AGU 事务量增加（dma_bursts 14,748→19,848）；`[3]` CPU 驱动开销 ~300k 未动（C13b）；fwd 段同步 run_row（333.9k）未动。

## 3. 修复过程（两个真根因 + 一个误判）

1. **tburst 8B beat 是 bank 配对写入**（RTL：`b0_wdata=m_axi_rdata[31:0]`、`b1_wdata=m_axi_rdata[63:32]`、`b0_waddr=b1_waddr=host_word`）：v1 kernel 按连续 `data[i]` 索引 → 全错位（57 bit 错）。
2. **`N_TURBO=108` vs 驱动 `N=107`**：beta 行号 `r=N-1-k` 偏 1。
3. 误判：「k=95 差 1 bit」是解码脚本变量泄漏（`k` 复用），实际是 57 bit；imemsim 证明三目微码 = 真值 max（溢出域与 CPU tmax32 差 1402/400，但真实数据域无差，修布局后 BER=0）。

## 4. 过程坑（登记）

1. **dump 参数**：LTE 门禁必须 `--results 0x80070000` + 4 个加载文件（sim/soc/Makefile）；误用 0x80002000 读到 .text（5 轮假「崩溃」）。
2. **emit spad 预算**两种「保留主机（资源不足）」：数据 span 大 → 路由中转区挤占；段间传递区 <8 字。pair 布局 K=2 → 87 字通过。
3. **tburst 硬约束**：单笔 beat ≤16（`g_dp_beat_q[3:0]`）、DSTB ≤63（8B word）、lane 表项 src_off 16 位、SPAD word=8B。
4. **WL_BSS_CLEAR=0**：LTE 门禁构建必带。
5. **cgracc 符号差 max/min 识别**：bitmask 形式 `x - (d & (d>>31))` 被 clang 降成 `select(icmp slt d,0, y, x)` 后，cgracc 符号差模式识别成 **min**（探针实测）；三目 `x>y?x:y` 走 OP_MAX 正确。本链只用三目。

## 5. 下一步

1. **C13b**：`[3]` CPU 驱动开销压缩（批量 download/upload 重排，−150~300k）+ fwd async 化（候选 3）。
2. WiFi Viterbi npm tburst（RTL lane 表扩容 32→48）备选。
