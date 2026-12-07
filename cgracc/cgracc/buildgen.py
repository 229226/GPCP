"""整文件混合编译的构建片段生成器。

编译器只负责划分和产物；这里生成一段可被硬件项目 Makefile include 的
`partition.mk`，把“主机目标文件里删掉内核定义、由 cgracc 桩接管”这一步
固化成可复现的规则。

约束（编译期已经筛过，构建期仍要保证）：
  - 内核必须是 external 链接、void 返回、可生成主机桩；
  - 源文件用 -fno-inline 编译，避免内核被内联进主函数；
  - 用 objcopy --weaken-symbol 把原内核定义降为弱符号；
  - host_stubs.c 提供同名强符号，链接器自然选择 CGRA 桩。
"""
from __future__ import annotations

from pathlib import Path


def _p(path) -> str:
    return str(Path(path).resolve()).replace("\\", "/")


def render(src: str,
           kernels: list[str],
           include_dirs: list[str],
           host_dir: str,
           build_var: str = "$(BUILD)") -> str:
    """返回 partition.mk 文本。`kernels` 只包含可替换内核的名字。"""
    stem = Path(src).stem
    incs = " ".join("-I%s" % _p(d) for d in include_dirs)
    weak = " ".join(kernels)
    obj = f"{build_var}/{stem}.o"
    host_obj = f"{build_var}/{stem}.host.o"
    stubs_obj = f"{build_var}/{stem}_stubs.o"
    stubs = f"{_p(host_dir)}/host_stubs.c"

    lines = [
        "# 由 cgracc 生成，勿手改：整文件混合编译片段。",
        "# 需要外部提供 CC / OBJCOPY / CFLAGS / BUILD。",
        f"CGRACC_SRC := {_p(src)}",
        f"CGRACC_OBJ := {obj}",
        f"CGRACC_HOST_OBJ := {host_obj}",
        f"CGRACC_INC := {incs}",
        f"CGRACC_WEAK := {weak}",
        "",
        ".DEFAULT_GOAL := all",
    ]
    if kernels:
        lines += [
            f"CGRACC_STUBS := {stubs}",
            f"CGRACC_STUBS_OBJ := {stubs_obj}",
        ]
    lines += [
        "",
        "# 源文件保留原样；-fno-inline 保证内核有独立定义。",
        "$(CGRACC_OBJ): $(CGRACC_SRC)",
        "\t$(CC) $(CFLAGS) -O2 -ffunction-sections -fdata-sections -fno-inline"
        " $(CGRACC_INC) -c $< -o $@",
        "",
        "# 主机目标文件：源码里存在的内核定义降为弱符号，由 host_stubs.c 的强符号接管。",
        "# static 内核在目标文件里是 local 符号，必须分两步：先 globalize 再 weaken。",
        "# outline 提取的 sub_* 内核在源码里没有定义（只有对它的 call），这样的符号",
        "# 天然是未定义引用，链接时直接绑到桩，无需（也不能）objcopy；故先检查存在性。",
        "$(CGRACC_HOST_OBJ): $(CGRACC_OBJ)",
        "\tcp $< $@",
        "\t@for s in $(CGRACC_WEAK); do \\",
        "\t   if $(NM) $@ | grep -qE ' [TtDdBb] '\"$$s\"'$$'; then \\",
        "\t     $(OBJCOPY) --globalize-symbol=$$s $@ || exit 1; \\",
        "\t     $(OBJCOPY) --weaken-symbol=$$s $@ || exit 1; \\",
        "\t   fi; \\",
        "\tdone",
        "",
    ]
    if kernels:
        lines += [
            "# 内核桩。",
            "$(CGRACC_STUBS_OBJ): $(CGRACC_STUBS)",
            "\t$(CC) $(CFLAGS) $(CGRACC_INC) -c $< -o $@",
            "",
            "CGRACC_HOST_OBJS := $(CGRACC_HOST_OBJ) $(CGRACC_STUBS_OBJ)",
        ]
    else:
        lines += ["CGRACC_HOST_OBJS := $(CGRACC_HOST_OBJ)"]
    lines += ["", ".PHONY: all", "all: $(CGRACC_HOST_OBJS)"]
    lines.append("")
    return "\n".join(lines)
