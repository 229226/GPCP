# gpcp_4x4：cgracc 的 GPCP_RTL 硬件目标

本目录是**硬件项目提供给编译器**的全部硬件相关内容。`cgracc` 本身不含任何
GPCP_RTL 几何、寄存器名或 DMA 细节。

| 文件 | 作用 |
|---|---|
| `model.yaml` | 机器契约：4×4 mesh、每 PE 8 寄存器、spad 几何与散列、IMEM 大小、单次 run 上限、DMA 引擎 |
| `emitter.py` | `Schedule` → GPCP_RTL 32-bit IMEM 指令字（每拍 16 PE）与 C 头文件 |
| `runtime/cgracc_target.c` | 编译器生成的主机 HAL（`cgracc_target.h`）在 GPCP_RTL 裸机驱动上的实现 |

## 使用

依赖 `cgracc >= 0.2`（`Emitter` / `EmitError` 的插件接口在 0.2 定稿）。
在编译器仓库里（`d:/Data/GPCP/cgracc`）：

```bash
python -m cgracc info --arch gpcp_4x4 --target-path d:/Data/GPCP/GPCP_RTL/compiler/targets
python -m cgracc conformance --arch gpcp_4x4 --target-path d:/Data/GPCP/GPCP_RTL/compiler/targets
python -m cgracc compile-c --arch gpcp_4x4 \
    --target-path d:/Data/GPCP/GPCP_RTL/compiler/targets \
    --auto ../GPCP_RTL/sw/soc/bench/<kernel>.c --cases <cases.json> \
    --emit build/kernels.h --emit-host build/host
```

`--emit-host` 会同时写出 `host_stubs.c`、`kernels.h`、`cgracc_target.h` 和
`manifest.json`。把 `runtime/cgracc_target.c` 与 `host_stubs.c` 一起加入裸机
构建，并让 `GPCP_RTL/sw/include` 在头文件搜索路径里。

## 主机桩与 HAL 的配合

生成的桩把 spad 分成两段：

- **动态前缀**（输入数组/标量/alloca）：每次调用都要重传；
- **常驻区**（全局常量表/常量/返回字）：编译成 `static const` 数组，由
  `cgracc_prime_<K>()` 在第一次调用（或换内核）时上传一次，之后靠
  `cgracc_spad_owner` 复用。主机若绕过桩直接写 spad，调用
  `cgracc_spad_invalidate()` 让缓存失效。

HAL 按传输大小分两条路（`CGRACC_MMIO_UP_WORDS` / `CGRACC_MMIO_DOWN_WORDS`，
默认 16 / 128 字）：

| 传输 | 小传输 | 大传输 |
|---|---|---|
| upload | spad host 窗口（0xA000 + word*4）逐字写 + `fence`（≤16 字） | `rt_dma_run`（CPU 写穿，无需额外维护） |
| download | spad host 窗口逐字读（≤128 字） | `rt_dma_run` + **`rt_dcache_flush()`** |

小传输走 MMIO 的两个原因：一次 DMA 的配置/等待比 2 字搬运还贵；复制引擎
直接写 RAM 不会让 CVA6 的 D$ 失效，大传输必须 flush（整片约 4k 拍），
对 2 字的标量返回值完全不划算。

`run` 会记住上一次装进 IMEM 的微码指针/字数，同一段程序连续调用时跳过
`gpcp_cgra_imem_load`（`wl_exp` 单段 3088 字，重装比 193 拍计算还贵）。
前提是 `prog` 指向只读数组、且没有别的代码直接写 IMEM；主机若绕过 HAL
改过 IMEM，调用 `cgracc_target_forget_prog()`。

## 在 SoC 上跑 wlbench

编译器产出 **3 个内核**（`crc24_step` / `crc24_tail` / `wl_result_words`）
以及剩余的主机函数。`wl_exp` / `wl_default_config` 必须留在 CPU：它们的 Q 定点
会让 MAC 调度计数（word 7–19）偏离 host，4 内核版本是 175/232。
`wl_sqrt` 同样留在主机：13 段 316 KB 微码，48 次 Newton 展开是长串行链，
受 mesh 调度器放置与 PE 8 个私有寄存器限制，仍是负优化。SoC 侧接入已经落地：

- `sw/soc/bench/wlbench_bm.c`：`wl_state` 放 .bss，按
  `wl_default_config`（CPU）→ `wl_init` → `wl_run` → `wl_result` 执行，
  **232 个结果字**写 `0x80300000`；`WL_VIT_CGRA=1` 时 `ph_viterbi` 由
  CGRA 常驻内核接管。
- `sw/soc/link_wlbench.ld`：4 MB RAM。默认 512 KB 的 `link.ld` 装不下
  `wl_state`（约 300 KB）+ 微码 + 代码，而且描述符环窗口要求
  `.bss` 落在 0x80038000 之前。
- `sw/soc/Makefile` 的 `wlbench_bm` 目标：编译 wlbench（`-fno-inline`）、
  三个内核桩、Viterbi 驱动和 HAL，再用 `objcopy` 把内核符号先 globalize 再 weaken。
- `sim/soc/Makefile` 的 `run-wlbench` + `tools/checks/check_wlbench.py`：
  dump 150 个 64-bit 字（覆盖 232 个 32-bit 结果字 + 尾部元数据），与纯 CPU
  `wlbench_host` 逐字对比；跑前先过 `cgracc/tools/check_stub_contract.py`（L0）。
- `WL_VIT_CGRA=1` 把 `ph_viterbi` 换成 CGRA 常驻内核（ACS bank1）；`WL_PROFILE=1`
  开 `run-wlbench-profile` 的 20 字分项（TX/STIM/RX/MAC）。

验证顺序：先 `WL_BM_SLOTS=1` 跑通（当前约 30~50 分钟），再 20 slot 对账，
最后 500 slot。**当前 1 slot 的 SoC 实测**（`sim/soc/build/wlbench_dump.txt`，
ITER-13 口径）是 `PERF_CYCLES` **72,821,111** / `ARRAY_BUSY` **1,743,552**
（**2.39%**），232/232 PASS；这是 Viterbi 下沉前、CPU 版 ACS 的 dump。
`WL_VIT_CGRA=1`（现为默认）下沉 `ph_viterbi` 后，vp 验证 232/232 一致，
SoC 预期整链 −8%~−15%（见 `vp/docs/viterbi_offload.md` §4），需一次 SoC
复测刷新。早期文档里的 33.60 M / 51.14 M / 61.7% 是旧 wlbench/旧口径，已作废。
注意主体仿真仍在主机，CGRA 当前承担 CRC24A / Viterbi / result 三个计算函数；
这是编译器当前的能力边界。

## wlbench 的构建/运行入口（已落地）

- `sw/soc/bench/wlbench_bm.c`：`wl_state` 放 .bss，结果 **232 字**写到
  `0x80300000`，尾部 marker/slots/seed/0x600D；`WL_BM_SLOTS` 可覆盖。
- `sw/soc/link_wlbench.ld`：4 MB RAM，`.bss` 必须在结果区之前（有 ASSERT）。
- `sw/soc/Makefile` 的 `wlbench_bm` 目标：编译 wlbench + 三个内核桩 +
  Viterbi 驱动 + `cgracc_target.c`，用 `objcopy` 把内核降为弱符号。
- `sim/soc/Makefile` 的 `run-wlbench` 目标 + `tools/checks/check_wlbench.py`：
  dump 150 个 64-bit 字，和纯 CPU `wlbench_host` 逐字对比。
- `wl_phy_prepare/rx` 与 `wl_bench_record/run_mac/run_rx` 提供静态 stimulus
  分项：TX/STIM/RX/MAC 在 C 内完成，不依赖外部文件。

```bash
# 0) CPU 参考（对账用）
make -C wlbench

# 1) 生成编译器产物（3 个内核；wl_exp/wl_default_config 留 CPU）
cd cgracc && python -m cgracc compile-c --auto \
  --exclude wl_exp --exclude wl_default_config \
  --src ../wlbench/src/wlbench.c -I ../wlbench/include --arch gpcp_4x4 \
  --target-path ../GPCP_RTL/compiler/targets \
  --max-prog-words 16384 \
  --emit-host build/wb_mixed --emit-build build/wb_mixed

# 2) 构建 + 仿真 + 对账（默认 1 slot，约 30~50 分钟）
cd ../GPCP_RTL && make -C sim/soc run-wlbench WL_BM_SLOTS=1 WL_VIT_CGRA=1
```


## 约束

- `model.yaml` 的字段要么被编译器查询，要么被合法性检查器验证；改硬件时同步改这里。
- `emitter.py` 只做 `Schedule → 机器产物`，不允许改变调度。
- HAL 的 `upload`/`download` 必须保证数据对阵列可见（缓存与写缓冲由实现负责）。
- 目标实现与编译器之间只有 `model.yaml`、`Emitter` 子类、`cgracc_target.h` 三个契约。
