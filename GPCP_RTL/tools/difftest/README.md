# difftest — DUT / VP 结构化 trace

DUT（`sim/soc` Verilator 模型 + CGRA RTL）和 VP（`vp/`）都能在运行期输出**统一格式**
的事件 trace，`difftest.py` 按事件逐条对齐、报首个不一致点。

## 1. 事件行格式（C-TRACE@1 / C-RFTRACE@1）

每事件一行，字段以单个空格分隔，`key=value`；数值统一十六进制 `0x...`（`cyc`/`run`/`toff`/
`page`/`pe`/`addr`/`nwords`/`cycles` 用十进制）。字段顺序固定如下，key 名不可变：

```
TRACE kind=run_begin cyc=<dec> run=<dec> page=<dec> cycles=<dec>
TRACE kind=run_end   cyc=<dec> run=<dec> page=<dec>
TRACE kind=spad_wr   cyc=<dec> run=<dec> page=<dec> pe=<dec> addr=<dec> data=0x<32bit>
TRACE kind=spad_rd   cyc=<dec> run=<dec> page=<dec> pe=<dec> addr=<dec> data=0x<32bit>
TRACE kind=dma       cyc=<dec> run=<dec> dir=in|out addr=<dec> nwords=<dec>
TRACE kind=reg_wr    cyc=<dec> reg=0x<addr> data=0x<32bit>
TRACE kind=commit    cyc=<dec> pc=0x<64bit> inst=0x<32bit> valid=1
TRACE kind=rf        run=<dec> toff=<dec> pe=<dec> r0=0x<32bit> r1=0x<32bit> ... r15=0x<32bit>
```

字段语义：

| 字段 | 含义 |
|---|---|
| `cyc` | DUT/VP 的周期计数（从复位释放为 0；`--trace-from/--trace-to` 的窗口按它过滤；`rf` 事件不带 `cyc`，不参与周期窗口） |
| `run` | 阵列 run 的 0-based 编号；`run_begin`/`run_end` 与同一次 run 内的 spad/dma/rf 事件相同，`run_end` 后 +1 |
| `toff` | `rf` 事件：run 内拍号（0-based），`run_begin` 后的首个执行拍为 `toff=0`，每个 run 重置；是 `rf` 的对齐键，不使用全局 `cyc` |
| `page` | spad 页（`REG_BUF_PAGE` 的 0/1）；`spad_*` 用该次访问的实际页 |
| `pe` | PE 编号（行优先，`row*N+col`） |
| `addr` | spad 页相对逻辑字地址（`bank*32+word`，0..1023）；`dma` 的 `addr` 是 spad 侧首字 |
| `data` | 32-bit 数据 |
| `nwords` | DMA 传输的 32-bit 字数（`REG_DMA_LEN`） |
| `reg`/`data` | CGRA 主机寄存器写的 16-bit 偏移 / 32-bit 写入值 |
| `pc`/`inst` | RVFI commit 的 PC / 指令字（`inst` 来自 RVFI 取指槽，双 commit 槽共用，仅作参考） |
| `r0`..`r15` | `rf` 事件：该拍该 PE 指令**执行后**的 16×32bit 寄存器堆（`r0`..`r15` 各为一个 32-bit `0x` 十六进制值） |

`run_begin.cycles` 是启动时编程的 `REG_NUM_CYCLES` 值；ring 描述符启动的 run 不再写
该寄存器，因此上报最近一次编程值（spad/run 边界仍准确）。

## 2. DUT 侧开关（`tb_soc`）

```
--trace <mask>      逗号列表：run | spad | dma | reg | commit | rf | all | <数值>；空=关
--trace-file <path> 覆盖写该文件；缺省写 stderr
--trace-from <cyc>  起始周期（含，默认 0）
--trace-to <cyc>    结束周期（含，默认无上限）
```

例：

```
sim/soc/build/Vgpcp_soc --load build/sw/fft_bm.bin@0x80000000 \
    --trace run,spad --trace-file /tmp/dut.trace
```

实现：RTL 通过 `import "DPI-C"` 回调 `tb_trace_*`（`gpcp_soc.sv` 的 run/dma/reg/commit，
`cgra_array.sv` 的 spad/rf；均在 `` `ifndef SYNTHESIS`` 内，不产生 `$display`）。
mask/窗口/文件句柄都在 testbench 里，**trace 未开启时 mask=0，除空函数调用外无任何
输出，仿真结果与开启前逐字节一致**。

`rf` 事件（C-DUTRF@1）：`cgra_pe.sv` 通过 `dbg_rf` 端口暴露各 PE 的 `rf[0..15]`；
`cgra_array.sv` 在每次执行拍结束后（`en` 有效拍），按 PE 升序对每个 PE 调一次
`tb_trace_rf(run, toff, pe, r0..r15)`，值为该拍指令执行后的寄存器堆。`run` 为 0-based
run 编号、`toff` 为该 run 内首个执行拍起的拍号（每 run 从 0 重置）。`--trace rf` 默认关，
关闭时不产生任何 `rf` 行，`run-overhead` dump 与基线逐字节一致。

## 3. VP 侧开关

VP（`gpcp_vp`）使用相同参数名与相同事件格式，`spad` 值为行为模型金标，供 difftest 作
`expected`。VP 在同一 `run` 计数（0 起）上输出 `run_begin/run_end`，`dma` 事件在同一
DMA 启动点输出；`rf` 事件在每个执行拍后按 PE 输出 `rf[0..15]`，`toff` 语义与 DUT 一致。

## 4. difftest

```
python3 tools/difftest/difftest.py --dut dut.trace --ref ref.trace \
        [--kinds run,spad,dma,reg,commit,rf] [--run A] [--addr-from X --addr-to Y] \
        [--max-report N]
```

一致时 `[DIFF] PASS (n events)`，否则报首个不一致
`[DIFF] first mismatch event#=.. kind=.. run=.. cyc=.. pe=.. addr=.. exp=0x.. got=0x..`；
退出码 0 一致 / 1 有差异 / 2 输入错误（缺文件、空文件）。

`rf` 类型按 `(run, toff, pe)` 对齐，逐 PE 比较 `r0..r15`，报首个不一致寄存器。
## 5. 同进程 lockstep co-sim（C-COSIM@1 / C-COSIMMIRROR@1）

上面的 `difftest.py` 是**离线**对拍（DUT/VP 各自落 trace 再比）。co-sim 是**同进程
在线**对拍：VP 作为参考模型直接链接进 `Vgpcp_soc`，DUT 每执行一拍就与 VP 同步推进一步、
逐字段比较，**首个差异立即 abort**。默认关闭，关闭时与既有仿真逐字节一致。

### 5.1 开关（`tb_soc`）

```
--co-sim <mask>          比较项，逗号列表：rf | acc | spad | dma | commit | all；空=关（默认关）
--co-sim-context <N>     mismatch 时打印最近 N 拍的 DUT 状态上下文（默认 4）
--co-sim-mirror <bench>  兼容开关：RTL 未提供 run 边界镜像时，用旧的 tb 硬编码注入（cgracc_dot）
--co-sim-selftest <mode> 合成自测（无需 RTL/VP）：pass | mismatch
```

正常情况下 VP 由 RTL 的 **run 边界镜像**驱动（见 5.5），不再需要 `--co-sim-mirror`。

`rf` 比较每 PE 的 `rf[0..15]`；`acc` 比较 `acc/link/flags`；`spad` 比较 DUT 每拍访问的
`addr/data` 与 VP spad 内容（需 VP 提供 `co_sim_get_spad`）。`dma`/`commit` 当前仅用于
事件记录——MVP 的 VP 无 DMA/ISA-commit 参考，故这两项暂不逐值比较。默认只开 `rf`。

### 5.2 每拍流程

RTL（C-DUTDBG2@1，`cgra_array.sv` / `gpcp_soc.sv`）在每个 CGRA 执行拍按 `toff`
调用 `tb_cosim_*`（`ifndef SYNTHESIS` 内，mask=0 时 tb 立即返回、零格式化开销）：

```
tb_cosim_run_setup(run, page, cycles, prog, spad_page, rf, acc, link)
                                               // C-COSIMMIRROR@1：run 边界快照（见 5.5）
tb_cosim_run_begin(run, page, cycles)          // run 起始：复位该 run 的逐拍收集状态
tb_cosim_pe(run, toff, pe, r0..r15, acc, link, flags)   // 每 PE 该拍执行后状态
tb_cosim_spad(run, toff, is_wr, pe, addr, data)         // 该拍 spad 读写
tb_cosim_cycle_end(run, toff)                  // 一拍照齐：tb 调 co_sim_step，逐字段比较
tb_cosim_run_end(run)                          // run 结束
tb_cosim_dma(run, dir_in, addr, nwords)        // DMA 事件（C-DUTDBG2@1）
tb_cosim_commit(cyc, pc, inst)                 // RVFI commit 事件
```

tb 侧顺序：收到 `tb_cosim_run_setup` 即用该快照 `co_sim_begin`/`co_sim_init_spad`/
`co_sim_init_regs` 注入 VP；随后收齐该拍 `tb_cosim_pe`/`tb_cosim_spad` →
`tb_cosim_cycle_end` 里调一次 `co_sim_step()`（C-VPSTEP@1）→ `co_sim_get_pe()` 取 VP
该 PE 状态 → 按 mask 比较。

### 5.3 输出与退出码

```
# 不一致（立即 abort，退出码 1）：
[COSIM] mismatch run=<..> ct=<..> pe=<..> field=<rf|acc|link|flags|spad|dma|commit> idx/addr=<..> exp=0x<..> got=0x<..>
[COSIM] context: last N cycle(s)
[COSIM]   ctx run=.. ct=.. pe=.. rf=0x..,0x..,... acc=0x.. link=0x.. flags=0x..
# 全部一致（退出码 0）：
[COSIM] PASS runs=<..> cycles=<..>
```

`exp` 为 VP 参考值、`got` 为 DUT 实测值；`ct` 为该 run 内拍号（与 `rf` 的 `toff` 同义）。

### 5.4 目标

```
make -C sim/soc run-cgracc-dot-cosim      # 真实 e2e：DUT+VP 逐拍比 cgracc_dot（默认 mask=rf）
make -C sim/soc run-cgracc-dot-cosim COSIM_MASK=rf,acc COSIM_CONTEXT=8
make -C sim/soc run-fft-cosim             # 未改动的 fft_bm + 镜像驱动逐拍 co-sim
make -C sim/soc run-fft-cosim COSIM_MASK=rf,spad
make -C sim/soc cosim-selftest            # 合成自测，期望 [COSIM] PASS
make -C sim/soc cosim-selftest MODE=mismatch   # 注入差异，期望 [COSIM] mismatch ...（退出码 1）
```

`run-cgracc-dot-cosim` 与 `run-cgracc-dot` 用同一 `cgracc_dot_bm.bin`，VP 由 run 边界镜像
注入（同一 prog、run 起始 rf r0=3/r1=5、spad page 全量快照），与 DUT 固件装载一致，从而
逐拍可比；该目标在镜像机制下仍须 `[COSIM] PASS`，用来证明镜像与 DUT 同源。
`COSIM_MIRROR=cgracc_dot` 可退回旧硬编码注入（仅用于不带镜像的旧 RTL）。

### 5.5 run 边界镜像（C-COSIMMIRROR@1）

每个 run 开始时，RTL 通过 DPI `tb_cosim_run_setup` 把该 run 的快照一次性交给 tb：

- `prog`：该 run 要执行的 `cycles*16` 条 IMEM 字（每拍每 PE 一字，按 IMEM 当前内容；
  已含 `buf_page` 解析到指令 `imm[10]`），供 `co_sim_begin(page,cycles,prog,words)`。
- `spad_page`：该 run 所属 page 的 1024 字全量（`bank*32+word`，页相对）。tb 写入 VP 对应
  page 槽（`co_sim_init_spad(page*1024,1024,spad_page)`；VP 逻辑空间 4×1024 平铺）。
- `rf/acc/link`：各 PE 的 run 起始状态（`rf` 为 16×16 行主序），供 `co_sim_init_regs`。

因此 DMA/MMIO 装载型 bench（FFT 的 stage/tail 多 run、双页轮转）无需 tb 预知 prog 或输入。
若某个 run 既没有镜像、也没有 `--co-sim-mirror`，tb 在首拍比较时报
`[COSIM] ERROR: no run-boundary mirror for run=..` 并退出 1。
镜像机制实测（本机）：`run-cgracc-dot-cosim` -> `[COSIM] PASS runs=1 cycles=3`；
`run-fft-cosim`（mask=rf 及 rf,spad）-> `[COSIM] PASS runs=141 cycles=53760`，
且其 `--dump` 与不加 co-sim 的 `run-fft` 逐字相同（co-sim 未改变 DUT 行为）。