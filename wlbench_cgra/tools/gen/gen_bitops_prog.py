#!/usr/bin/env python3
# gen_bitops_prog.py —— 从 cgracc 发射产物生成 llr_clip_512 / scr_xor_p1024 的 prog 头
# 用法: python3 gen_bitops_prog.py <emit_dir> [out_file]
import os, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
_a = sys.argv[1:]
emit = _a[0] if _a else os.path.join(ROOT, "tmp", "blkgen")
out_path = _a[1] if len(_a) > 1 else os.path.join(ROOT, "wlbench_cgra", "include", "wl_blkops_prog.h")
h = open(os.path.join(emit, "kernels.h")).read()
st = open(os.path.join(emit, "host_stubs.c")).read()

def grab_prog(name):
    pi = h.find(name + "_prog[")
    pj = h.find("};", pi)
    arr = [int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]+)", h[pi:pj])]
    cyc = int(re.search(name + r"_seg_cycles\[1\] = \{(\d+)\}", h).group(1))
    return arr, cyc

def grab_const(name):
    m = re.search(r"cgracc_const_" + name + r"\[(\d+)\][^=]*=\s*\{(.*?)\};", st, re.S)
    n = int(m.group(1))
    vals = [int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]+)u?", m.group(2))]
    u = re.search(r"upload\(CGRA_TARGET_BASE,\s*(\d+),\s*cgracc_const_" + name + r",\s*(\d+)\)", st)
    base = int(u.group(1)); ln = int(u.group(2))
    return vals, base, ln

out = [
    "/* 自动生成：prog + 常量区（来自 cgracc 发射产物，勿手改） */",
    "#ifndef WL_BLKOPS_PROG_H",
    "#define WL_BLKOPS_PROG_H",
    "#include <stdint.h>",
    "",
]
for nm in ("llr_clip_512_blk", "scr_xor_p1024_blk"):
    arr, cyc = grab_prog(nm)
    assert len(arr) == cyc * 16, (nm, len(arr), cyc)
    U = nm.upper()
    out.append("#define %s_CYCLES %d" % (U, cyc))
    out.append("static const uint64_t %s_prog[%d] = {" % (nm, len(arr)))
    for i in range(0, len(arr), 8):
        out.append("  " + ", ".join("0x%09xULL" % v for v in arr[i:i+8]) + ",")
    out.append("};")
    cv, cb, cl = grab_const(nm)
    assert len(cv) == cl, (nm, len(cv), cl)
    out.append("#define %s_CONST_BASE %d" % (U, cb))
    out.append("#define %s_CONST_LEN %d" % (U, cl))
    out.append("static const uint32_t %s_const[%d] = {" % (nm, cl))
    for i in range(0, cl, 8):
        out.append("  " + ", ".join("0x%08xu" % v for v in cv[i:i+8]) + ",")
    out.append("};")
    out.append("")
out.append("#endif")
open(out_path, "w", newline="\n").write("\n".join(out))
print("generated ok")
