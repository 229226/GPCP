# 变更说明 · 2026-12-14 · CGRA spad 布局修复、并行回归与 Viterbi 下沉

本文记录本次工作的全部改动、实测证据与遗留项。

> ⚠ **提交范围说明**：当前工作区有 235+ 个改动文件，其中一部分是**本次工作之前**就存在的在途改动。
> 首个提交（405bb35）只含完全属于本次的文件；随后按确认把承载本次修复的 5 个**混合文件**也一并提交
> （见 §8）——它们除本次改动外还含此前在途改动（`cgracc_target.c` 的 async/2D/view HAL、
> `hostgen.py` 的 profile 支持、`sw/soc/Makefile` 与 `wlbench_cgra/Makefile` 的构建调整）。
> 一并提交是为了让 commit 自洽：布局修复与按页重叠开关的代码正是落在这些文件里。
> 提交前已验证：42 层 LDPC 42/42 PASS、CRC 通道 PASS、Viterbi 台架 0 mismatch。

## 1. 概述

本次解决三件事：

1. **CGRA 双页语义 bug**：`buf_page` 无条件覆盖微码 `imm[10]`，导致 compact42 的 page1 操作数被别名回 page0
   （16 个工作集跨 1024 字的层全错、spad 读写口冲突）。
2. **cgracc spad 布局两处 bug**：输出区被常量区压住，in/out 分离的内核会静默算错。
3. **工程效率与验证手段**：42 层 LDPC 回归并行化（4.7×）；Viterbi 补齐 host 参考 + in/out 分离下沉内核 +
   RTL 台架；实现并实测 DMA/阵列按页重叠。

## 2. 变更一：CGRA 页位语义（`GPCP_RTL/rtl/cgra/cgra_top.sv`）

**问题**：spad 逻辑地址的 bit10 是页选择。微码有两种约定：

- ① 页相对（双缓冲用）：生成器只产 0..1023（imm[10]=0），物理页由运行时 `buf_page` 决定；
- ② 绝对 11 位（compact42 LDPC）：工作集 >1024，生成器直接发射 page 位到 imm[10]。

旧实现无条件用 `buf_page` **覆盖** bit10 → ②的 page1 操作数全被别名回 page0（如 imm=1066 变成 42），
与 page0 数据撞同一物理 bank → spad 读写口冲突、结果全错。DEG≤4 的层工作集 <1024，碰不到，所以长期"看起来正常"。

**改法**：改为按位 OR —— `imm[10]=1` 时保留绝对页，`imm[10]=0` 时仍注入 `buf_page`。两种约定各自成立。

**验证**：42 层 LDPC 逐字对账全绿（修复前 16 个跨 1024 字的层挂）。

## 3. 变更二：cgracc spad 布局两处 bug

### 3.1 `cgracc/cgracc/frontend/llvm.py`：布局前常量下标 GEP 未登记

布局（§5）在主遍历之前执行，而参数跨度（`max_idx`）要到主遍历才登记。于是"只被常量下标写"的输出参数
跨度算成 0 字 → `addr` 不前进 → 常量区落在输出区上。

**改法**：布局前预扫 `blocks`，把参数上的常量 GEP 偏移先登记进 `max_idx`（用 `resolve()` 回溯 alloca）。

### 3.2 `cgracc/cgracc/hostgen.py`：`_layout()` 的 `dyn_end` 漏算输出

`dyn_end` 只遍历 `lang.inputs`，没有遍历 `lang.outputs` → `split`（常量区起点）= 输入末尾，正好压在输出区上。

**改法**：`dyn_end` 同时取 `b + output_words[k]` 的最大值。

### 3.3 效果（Viterbi acs0 实测）

| 指标 | 修复前 | 修复后 |
|---|---:|---:|
| 常量区基址 | 66（与 out 同址） | 131（acs1 为 132） |
| `const_span` | 70（把输出区误当常量区） | 6（acs1 为 8） |
| 页1 常量副本 | 1090（压 out 1090–1155） | 1156（≥ out 末端） |

**回归**：42 层 LDPC **42/42 PASS**（串行 + PAR=10 + PAR=14 三次），CRC 通道 PASS。

> 注：acs0 只写 `out[0..64]`（65 字），acs1 写到 `out[65]`，两者常量基址差 1 字（131/132）。
> 由于 const 按内核 owner 切换重传，实际运行无冲突；若要彻底一致，需让发射器按"共享该 spad 区的所有内核
> 的并集"定常量基址（见 §7 遗留项）。

## 4. 变更三：比特域算子补齐并接线（`wlbench_cgra`）

新增 `core/wl_bitops.c` + `include/wl_bitops.h`，实现 smoke 链路原先缺失的段：

| 算子 | 语义 | 状态 |
|---|---|---|
| `wl_rm_select_blk` / `wl_rm_combine_i16_blk` | 38.212 §5.4.2.1 环形缓冲位选择（j0=rv·N_cb/4、NULL 跳过）及其逆映射软合并 | 已接线 |
| `wl_scr_bits_mask_blk` / `wl_scr_llr_mask_blk` / `wl_scr_c_init` | 38.211 §5.2.1 Gold 加扰/解扰；`c_init = RNTI·2^15 + q·2^13 + n_ID` | 已接线 |
| `wl_harq_combine_blk` | HARQ 软合并（饱和 ±4M） | 已实现，smoke 无重传路径 |
| `wl_llr_clip_blk` | 译码前限幅 | 已接线 |

**接线方式**：`core/wl_phy.c` 里 4 处内联实现替换为上述算子（TX 打孔/重复、TX Gold、RX 软合并、RX 解扰、±32000 钳位）。

**验证**：替换前后完整输出 `diff` 为空 —— **逐字一致**，309 字对账契约不变。

## 5. 变更四：Viterbi host 参考 + in/out 分离下沉内核

- `core/wl_viterbi.c` / `include/wl_viterbi.h`：`wl_viterbi_ref()`（64 状态 K=7，逐位复刻 `fx_viterbi`/`fx_trellis`）+
  `wl_viterbi_tables()`。
- `core/wl_viterbi_blk.c`（生成器 `tmp/gen_vblk_io.py`）：2×32 状态子内核，**in/out 分离**：
  `in[0..63]=pm, in[64]=l0, in[65]=l1`；`out[0..63]=npm, out[64]=declo, out[65]=dechi`。
  **trellis 表烤成 ±l0/±l1**，内核无表加载；判决位用纯算术（无 compare/select）。

**自检**（`tmp/vitio_selftest.c`）：N=200 随机软值，2 核拼接的 dec 与回溯输出与 host 参考**逐位一致**。

**编译**：acs0 单段 108 拍；acs1 两段 39+65（合计 104）。

## 6. 变更五：DMA/阵列按页重叠开关（`cgracc_target.c`）

物理 bank = `{page, swz}`，两页 bank 全不相交 ⇒ DMA 写 page1 与阵列跑 page0 **不会**撞同一 bank。
原 HAL 在 `run_row_page_bank_async` 里无条件 `rt_dma_wait()`，把 cgracc 已生成的 `*_stream()`
双页 ping-pong 重叠完全串行化（VP 上看到的重叠是假异步）。

**改法**：新增 `g_dma_pages` 记录在飞 DMA 触及的页；跑阵列前**仅当同页才等**；默认关闭
（宏 `CGRACC_DMA_OVERLAP=0`），并提供 `__attribute__((weak)) int g_cgracc_dma_overlap`
供台架运行期 A/B。

## 7. 变更六：42 层回归并行化

新增 `GPCP_RTL/tools/sweep_ldpc_layers_par.sh`：每层独立 BUILD/日志/dump，天然可并行；
唯一共享的 golden 输出路径用 `flock` 串行（几秒），RTL 仿真并行。

| 配置 | 耗时 | 加速 |
|---|---:|---:|
| 串行 | 47m28s | 1.0× |
| **PAR=10** | **10m03s** | **4.7×** |
| PAR=14 | 11m39s | 4.1× |

PAR>10 后 gcc/cache/IO 争用反超（user 91m→145m），因此脚本默认 `PAR=10`。

## 8. 一并提交的混合文件（含本次之外的本地改动）

以下 5 个文件同时含**本次改动**与**在途改动**，已按确认一并提交（第二个提交）。
本次属于它们的内容如下，便于 review 时区分责任：

### 8.1 `cgracc/cgracc/frontend/llvm.py`（约 14 行）

在 `addr = BASE_IN` 之前插入"布局前预扫"：

```python
_param_keys = {"%" + str(_i) for _ty, _i in ptr_params}
_gep_re = re.compile(r"getelementptr inbounds (?:double|i32), "
                     r"(?:double|i32)\* (%[\w.]+), i64 (\d+)")
for _blk_lines in blocks.values():
    for _ln in _blk_lines:
        _m = _gep_re.search(_ln)
        if _m is None:
            continue
        _pk, _off = _m.group(1), int(_m.group(2))
        _root = resolve(_pk)
        if _root in _param_keys:
            max_idx[_root] = max(max_idx.get(_root, 0), _off)
```

（调试打印用 `CGRA_DBG_LAYOUT` 门控，可不提交。）

### 8.2 `cgracc/cgracc/hostgen.py`（约 4 行）

`_layout()` 中，在 inputs 循环之后补：

```python
for k, b in lang.outputs.items():
    dyn_end = max(dyn_end, b + lang.output_words.get(k, 0))
```

### 8.3 `GPCP_RTL/compiler/targets/gpcp_4x4/runtime/cgracc_target.c`（约 11 行）

```c
static uint32_t g_dma_pages;
#ifndef CGRACC_DMA_OVERLAP
#define CGRACC_DMA_OVERLAP 0
#endif
__attribute__((weak)) int g_cgracc_dma_overlap = CGRACC_DMA_OVERLAP;
static int dma_overlap_enabled(void) { return g_cgracc_dma_overlap; }
```

`dma_linear_async()` 成功后：`g_dma_pages |= (1u << page);`
`cgracc_target_dma_wait()` 成功后：`g_dma_pages = 0;`
`run_row_page_bank_async()` 的等待改为：

```c
if (!(dma_overlap_enabled() && (g_dma_pages & (1u << (page & 1u))) == 0u)) {
    if (rt_dma_wait(base) != 0) { HAL_TRACE(1003); return -1; }
    g_dma_pages = 0;
}
```

### 8.4 `wlbench_cgra/Makefile`（2 行）

```make
            core/wl_bitops.c core/wl_bitops_blk.c core/wl_viterbi.c core/wl_viterbi_blk.c
       include/wl_bitops.h include/wl_viterbi.h \
```

（同文件里还有 `GOLDEN_LITE`/`GOLDEN_SMOKE`/`check.py` 等**非本次**改动，一并提交。）

## 9. RTL 实测：Viterbi serial vs overlap

台架 `GPCP_RTL/sw/soc/bench/wl_vitovl_bm.c`（16 批独立输入，65 字/批，同一二进制切 `g_cgracc_dma_overlap`）：

| 模式 | 总拍 | 每批 | 正确性 |
|---|---:|---:|---|
| serial | 19 928 | 1 245 | — |
| overlap（异页 ping-pong） | 27 989 | 1 749 | 0 mismatch |

**结论**：重叠正确但**慢 40%**。每批 HAL 调用开销约 1 200 拍，远超阵列 108 拍与 66 字 DMA；
重叠最多省 66 拍，抵不过 async 起停与换页开销。按 §4.2④ 净收益门，**该粒度不应重叠**。

## 10. 遗留项与下一步

1. **常量基址应按"共享 spad 区的内核并集"确定**（当前按单内核，acs0/acs1 差 1 字，靠 const 重传规避）。
2. **Viterbi 摊薄 HAL 开销**：唯一可能正收益的路径是"一次 run 跑 T 步"（内核内 hw-loop over t + pm 双缓冲），
   但 64 状态单步已接近寄存器上限，T 步合一的 DFG 风险高。
3. 若要吃到 DMA/阵列重叠收益，批尺寸需 ≥1 KB 字量级（当前 66 字太小）。
4. ~~`wl_viterbi_blk.c` 的生成器需另行归档~~ → 已迁入 `wlbench_cgra/tools/gen/`（见该目录 README），
   三个生成器均已参数化并验证可逐字复现现有产物。
