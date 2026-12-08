# 各算子 CPU 周期占比 / 下沉前后对比 —— 固化流程

> 目标：给“谁最贵、下沉后谁还贵”一个**可复跑、精确**的量化口径，纳入每次架构/标定
> 迭代的固定步骤，避免再用零散、口径不一的手工数字下结论。

## 1. 判定口径（必须遵守）

- **周期 = 执行指令数**（VP 默认 `IPC=1` 指令模型），不是硅上实测周期。
- **按源文件聚合**：每个 `(file,line)` 唯一属于一个文件，`sum` 精确等于标定 total
  （已验证 `sum == 表 S<slots> anchor`）。**不要用函数级聚合**——共享/内联行会重复
  放大（曾把 FFT 抬到 8%，实际 ~1.3%）。
- **下沉前** = 默认 host 路径（`WL_LDPC_CGRA_COMPACT=0`、`FFT_SINK=0`），全部在 CPU。
- **下沉后** = 下沉前 − `--offload` 指定文件（这些算子被 CGRA 接管，CPU 周期移除，
  阵列时间另计）。
- 阵列侧另看 `vp_cycles.txt`：`array_busy / cycles`。注意当前 VP **未把已下沉算子的
  CPU 扣减到时间轴**（`per_kernel_insn` 未对齐），故下沉后 cycles 需用本工具
  “下沉后”列 + 阵列占比**联合**解读，不能只看 VP 的 `cycles`。

## 2. 运行（在 `vp/` 下、WSL）

前置：标定需 `--keep-workdir` 保留 `build/calib-work/<preset>/`（含 `obj/` ELF 与
`gcov_out/slots*/`）。

```
# 默认只沉 LDPC（现实路径）
python3 tools/op_cycle_profile.py \
  --wb ../wlbench_cgra \
  --elf build/calib-work/default/obj/wlbench_rv64_cov \
  --gcov-root build/calib-work/default/gcov_out --slots 16 \
  --offload core/wl_ldpc_cgra.c \
  --vp-cycles build/cgra-vp/vp_cycles.txt
```

“假设全部可沉”上限（LDPC+CRC+FFT）：
```
  --offload core/wl_ldpc_cgra.c --offload core/wl_crc.c --offload core/wl_fft_blk.c
```

## 3. 纳入开发流程（README §3 工作流的一步）

每次以下任一变化后，**必须**重跑本工具并把“下沉前/后”两表写进本轮 `RESULTS.md`：
1. 标定口径或 `cpu_insn_table_cgra.json` 更新；
2. `selected_kernels.json` / 下沉开关（`FFT_SINK`、`WL_LDPC_CGRA_COMPACT`）变化；
3. 新增/移除可下沉算子（改 `wl_*` 的 `WL_CGRA_LEAF` 分支）；
4. cgracc / VP 资源模型变化（如 `VP_IMEM_WORDS`、`VP_SPAD_WORDS`）。

产物字段：算子占比表、下沉算子合计%、下沉后 CPU 周期、阵列 `array_busy/cycles`。

## 4. 当前基线（参考，随迭代更新）

- 下沉前（default, slots=16, total≈223.58G）：LDPC 译码 ~52%、PHY(conv/built/slice) ~22%、
  CRC ~14.7%、内联数学 ~7%、FFT ~1.3%、MMSE/demap ~1%、map ~0.1%。
- 下沉后（扣 LDPC）：CPU≈111.7G；PHY 升至最大头，CRC 次之，FFT/map 仍小。
- 阵列侧（LDPC compact=1）：`array_busy≈0.588G / cycles≈224G ≈ 0.26%`。
- 结论：只有 LDPC 值得沉（52% 大头）；CRC(14.7%) 可沉中等；FFT(1.3%) 即便全沉对
  总周期影响极小且净亏。真正的周期收益还差“per_kernel 扣减对齐”这一环。