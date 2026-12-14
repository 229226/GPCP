# 内核生成器（cgracc 发射产物 → 可编译的 prog 头 / 内核源码）

这三个脚本把 **cgracc 的发射产物**（一个含 `kernels.h` + `host_stubs.c` 的目录）
转成仓库里可直接 `#include` 的形式。它们不是编译器的一部分，只是"搬运 + 裁剪"。

## 前置条件：先拿到发射产物

发射产物由 `vp/tools/gen_mixed_merge.py` 生成：

```bash
cd <repo-root>
python3 vp/tools/gen_mixed_merge.py \
    --arch gpcp_4x4 \
    --target-path GPCP_RTL/compiler/targets \
    --out <emit_dir> \
    --src wlbench_cgra/core/wl_viterbi_blk.c \
    --include wlbench_cgra/include --include wlbench_cgra/core \
    --hw-loop --route --scheduler list
```

`<emit_dir>` 里必须有 `kernels.h`（prog/常量区/拍数）与 `host_stubs.c`（常量上传地址）。
注意：单核调度约 10 分钟，`CGRA_CUT_BUDGET_S` 建议 ≥300。

## 用法

| 脚本 | 作用 | 输出（默认） |
|---|---|---|
| `gen_bitops_prog.py <emit_dir> [out]` | 生成 `llr_clip_512` / `scr_xor_p1024` 的 prog + 常量区 | `wlbench_cgra/include/wl_blkops_prog.h` |
| `gen_viterbi_prog.py <emit_dir> [out]` | 生成 `viterbi_acs0_blk` 的 prog + 常量区 | `wlbench_cgra/include/wl_vitovl_prog.h` |
| `gen_viterbi_kernel.py [out]` | 生成 2×32 状态、in/out 分离的 Viterbi ACS 内核 | `wlbench_cgra/core/wl_viterbi_blk.c` |

示例：

```bash
python3 wlbench_cgra/tools/gen/gen_viterbi_prog.py /tmp/vifix5
python3 wlbench_cgra/tools/gen/gen_viterbi_kernel.py
```

## 两个容易踩的点

1. **换行必须是 LF**。脚本用 `newline="\n"` 写文件；在 Windows 上直接 `open(...,"w")`
   会写成 CRLF，与仓库里的产物产生整文件 diff。改动脚本时别去掉这个参数。
2. **SoC 台架用的是副本**。`GPCP_RTL/sw/soc/bench/` 下的 `wl_*_prog.h` 是上面产物的
   **拷贝**（台架的 include 路径与变体不同）。重新生成后要手动同步：

   ```bash
   cp wlbench_cgra/include/wl_vitovl_prog.h GPCP_RTL/sw/soc/bench/
   ```

## 与内核源码的关系

`gen_viterbi_kernel.py` 生成的是**内核源码**（`wl_viterbi_blk.c`），其中的 trellis 表
已按 `fx_trellis` 的构造烤成 `±l0/±l1`，所以内核里没有表加载。改内核结构（拆分份数、
状态划分、decision 编码）要改这个生成器，不要直接改生成物。
