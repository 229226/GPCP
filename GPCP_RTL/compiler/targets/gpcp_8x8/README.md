# gpcp_8x8：仅模型的目标

8×8 扩展阵列的接口验证模型，没有对应 RTL。只有 `model.yaml`，因此 `cgracc`
会自动回退到通用 listing 发射器，用来验证“同族架构只改模型、不改编译器”。

```bash
python -m cgracc conformance --arch gpcp_8x8 --target-path d:/Data/GPCP/GPCP_RTL/compiler/targets
```
