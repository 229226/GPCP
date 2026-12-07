# arch/ 已不再是 target 的存放位置

编译器不再内置任何芯片的几何、ISA 或运行时 ABI。硬件相关内容由硬件项目提供：

```
<target-root>/<name>/
  model.yaml
  emitter.py          # 可选
```

用 `--target-path <target-root>` 或环境变量 `CGRA_TARGET_PATH` 指向它。
测试用的参考目标在 `tests/fixtures/targets/`；GPCP_RTL 的真实目标在硬件仓库的
`compiler/targets/gpcp_4x4/`。

详见 `docs/targets.md`。
