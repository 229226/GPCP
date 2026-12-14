#!/usr/bin/env python3
# gen_viterbi_prog.py —— 从 cgracc 发射产物生成 viterbi_acs0 的 prog 头
# 用法: python3 gen_viterbi_prog.py <emit_dir> [out_file]
import os, re, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
_a = sys.argv[1:]
emit = _a[0] if _a else os.path.join(ROOT, "tmp", "vifix5")
out_path = _a[1] if len(_a) > 1 else os.path.join(ROOT, "wlbench_cgra", "include", "wl_vitovl_prog.h")
h = open(os.path.join(emit, "kernels.h")).read()
st = open(os.path.join(emit, "host_stubs.c")).read()
name = "viterbi_acs0_blk"

pi = h.find(name + "_prog[")
pj = h.find("};", pi)
prog = [int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]+)", h[pi:pj])]
cyc = int(re.search(name + r"_seg_cycles\[1\] = \{(\d+)\}", h).group(1))
assert len(prog) == cyc * 16, (len(prog), cyc)

m = re.search(r"cgracc_const_" + name + r"\[(\d+)\][^=]*=\s*\{(.*?)\};", st, re.S)
cn = int(m.group(1))
cv = [int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]+)u?", m.group(2))]
u = re.search(r"upload\(CGRA_TARGET_BASE,\s*(\d+),\s*cgracc_const_" + name + r",\s*(\d+)\)", st)
cbase, clen = int(u.group(1)), int(u.group(2))
assert clen == cn and len(cv) == clen

out = [
    "/* 自动生成（tmp/gen_vit_ovl_h.py）：viterbi_acs0_blk 的 prog + 常量区 */",
    "#ifndef WL_VITOVL_PROG_H",
    "#define WL_VITOVL_PROG_H",
    "#include <stdint.h>",
    "#define VIT_ACS0_CYCLES %d" % cyc,
    "#define VIT_ACS0_CONST_BASE %d" % cbase,
    "#define VIT_ACS0_CONST_LEN %d" % clen,
    "static const uint64_t vit_acs0_prog[%d] = {" % len(prog),
]
for i in range(0, len(prog), 8):
    out.append("  " + ", ".join("0x%09xULL" % v for v in prog[i:i+8]) + ",")
out.append("};")
out.append("static const uint32_t vit_acs0_const[%d] = {" % clen)
for i in range(0, clen, 8):
    out.append("  " + ", ".join("0x%08xu" % v for v in cv[i:i+8]) + ",")
out.append("};")
out.append("#endif")
open(out_path, "w", newline="\n").write("\n".join(out))
print("generated: cycles=%d const_base=%d const_len=%d" % (cyc, cbase, clen))
