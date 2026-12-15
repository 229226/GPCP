#!/usr/bin/env python3
"""统一微码生成入口（开发计划书 L1）。

    python3 cgra/tools/gen_kernel_prog.py --spec cgra/kernels/bn_24.yaml --out /tmp/bn.h
    python3 cgra/tools/gen_kernel_prog.py --all            # 扫 cgra/kernels/*.yaml
    python3 cgra/tools/gen_kernel_prog.py --from-cgra kernel_zc_corr   # 兼容 path-A

调度分发（见 docs/compiler/README.md）：
  kind: bn  -> rule_map.schedule_bn_split + check_bn_split  （与仓库 pdsch_bn_prog.h 逐字节一致）
  kind: cn  -> rule_map.schedule_cn        + check_cn       （与仓库 pdsch_cn_prog.h 逐字节一致）
  kind: dfg -> kernel_spec.build_dfg + rule_map.schedule + check_dfg（新 kernel 走这里）

铁律：不改 RTL；生成文件带「勿手改」头；自检不过 exit 1；复用 cgra.enc/OPS。
"""
import argparse
import glob
import os
import random
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import cgra as cgra_mod                       # noqa: E402
from cgra import NPES, enc, spad_idx         # noqa: E402
import rule_map as rm                         # noqa: E402
import kernel_spec as ks                      # noqa: E402
import bank_alloc as ba                       # noqa: E402  L2-A：区间图着色 bank 分配器
import target as hw                           # noqa: E402  逻辑地址 lowering
import layout_contract as lc                  # noqa: E402  C 侧布局契约


# ---------------------------------------------------------------- 字格式化
def _fmt_words(words):
    out = []
    for i, w in enumerate(words):
        out.append(f"0x{w:08x}u,")
        if (i + 1) % 8 == 0:
            out.append("\n")
    return "".join(out)


def _fmt_words64(words):
    # DFG 指令 > 32 位（LD/ST 的 op 在 bit33:30）：必须 64 位字面量，
    # 否则头文件里的 unsigned int 会把高 2 位截掉。
    out = []
    for i, w in enumerate(words):
        out.append(f"0x{w:08x}ull,")
        if (i + 1) % 8 == 0:
            out.append("\n")
    return "".join(out)


def _s32(v):
    v &= 0xFFFFFFFF
    return v - 0x100000000 if v & 0x80000000 else v


def _sx16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


# ---------------------------------------------------------------- 头文件写入
def _write_bn(f, mc, nvals, rows):
    f.write("/* 由 cgra/tools/gen_bn_prog.py 生成，勿手改。\n"
            f" * 规则映射器（link 版）：每行 4 个 PE，{rows} 行 = {rows // 4} pass，"
            f"共 {mc.cycles} 拍 × {NPES} PE。\n"
            f" * 布局：bank k = 第 k 条消息（24 槽）、bank 24 = LLR、bank 25 = 硬判决，\n"
            f" *       word = 提升行号（0..{rows - 1}）。\n"
            f" * 自检：{nvals} 个 spad 值、0 差异（模型）；台架见 run-pdsch-bn1。 */\n")
    f.write("#ifndef PDSCH_BN_PROG_H\n#define PDSCH_BN_PROG_H\n\n")
    f.write(f"#define BN_PROG_CYCLES {mc.cycles}\n")
    f.write(f"#define BN_PROG_PES    {NPES}\n\n")
    f.write(f"static const unsigned long long bn_prog[{mc.cycles} * {NPES}]\n"
            f"    __attribute__((aligned(8))) = {{\n")
    f.write(_fmt_words64(mc.build()))
    f.write("\n};\n\n#endif\n")


def _write_bn_rot(f, mc, nvals, rows):
    f.write("/* 由 cgra/tools/gen_kernel_prog.py 生成，勿手改。\n"
            f" * BN（消息 bank 带循环旋转标志）：每行 4 个 PE，{rows} 行 = {rows // 4} pass，\n"
            f" * 共 {mc.cycles} 拍 × {NPES} PE。\n"
            f" * 消息 LD/ST 的 imm[15]=1，用硬件每 bank 旋转表把 CN 索引 word 换成\n"
            f" * 变量节点索引 (word - sh) mod ZC；LLR（24）/硬判决（25）不旋转。\n"
            f" * 自检：{nvals} 个 spad 值、0 差异（无旋转模型；RTL 旋转由协议门禁覆盖）。 */\n")
    f.write("#ifndef PDSCH_BN_ROT_PROG_H\n#define PDSCH_BN_ROT_PROG_H\n\n")
    f.write(f"#define BN_ROT_PROG_CYCLES {mc.cycles}\n")
    f.write(f"#define BN_ROT_PROG_PES    {NPES}\n\n")
    f.write(f"static const unsigned long long bn_rot_prog[{mc.cycles} * {NPES}]\n"
            f"    __attribute__((aligned(8))) = {{\n")
    f.write(_fmt_words64(mc.build()))
    f.write("\n};\n\n#endif\n")


def _write_cn(f, mc, nvals, edges=rm.CN_EDGES,
              sentinel_bank=rm.CN_SENTINEL_BANK, res_banks=(10, 11, 12)):
    f.write("/* 由 cgra/tools/gen_cn_prog.py 生成，勿手改。\n"
            f" * 规则映射器：每行 1 个 PE、20 个提升行一次跑完（16 + 4），"
            f"共 {mc.cycles} 拍 × {NPES} PE。\n"
            f" * 布局：bank 0..{edges - 1} = {edges} 条边（不足由 bank {sentinel_bank} 的 +32767 补齐）、\n"
            f" *       bank {res_banks[0]}/{res_banks[1]}/{res_banks[2]} = min1/min2/sign，"
            f"word = 提升行号。\n"
            f" * 自检：{nvals} 个 spad 值、0 差异（模型）；台架见 run-pdsch-bg2 / run-pdsch-bg1-zc64。 */\n")
    f.write("#ifndef PDSCH_CN_PROG_H\n#define PDSCH_CN_PROG_H\n\n")
    f.write(f"#define CN_PROG_CYCLES {mc.cycles}\n")
    f.write(f"#define CN_PROG_PES    {NPES}\n")
    f.write(f"#define CN_EDGES       {edges}\n")
    f.write(f"#define CN_SENTINEL_BANK {sentinel_bank}\n")
    f.write(f"#define CN_MIN1_BANK   {res_banks[0]}\n")
    f.write(f"#define CN_MIN2_BANK   {res_banks[1]}\n")
    f.write(f"#define CN_SIGN_BANK   {res_banks[2]}\n\n")
    f.write(f"static const unsigned long long cn_prog[{mc.cycles} * {NPES}]\n"
            f"    __attribute__((aligned(8))) = {{\n")
    f.write(_fmt_words64(mc.build()))
    f.write("\n};\n\n#endif\n")


def _write_cn_wb(f, mc, nvals, edges=rm.CN_EDGES,
                 sentinel_bank=rm.CN_SENTINEL_BANK, res_banks=(10, 11, 12)):
    f.write("/* 由 cgra/tools/gen_kernel_prog.py 生成，勿手改。\n"
            f" * CN + m' 回写：20 个提升行一次跑完（16 + 4），共 {mc.cycles} 拍 × {NPES} PE。\n"
            f" * 第一趟算 min1/min2/sign（bank {res_banks[0]}/{res_banks[1]}/{res_banks[2]}），\n"
            f" * 第二趟按边回写 m' 到 bank 0..{edges - 1}（ST 带旋转标志，硬件 keep 位\n"
            f" * 阻止覆盖哨兵边）。word = 提升行号。\n"
            f" * 自检：{nvals} 个 spad 值、0 差异（模型）。 */\n")
    f.write("#ifndef PDSCH_CN_WB_PROG_H\n#define PDSCH_CN_WB_PROG_H\n\n")
    f.write(f"#define CN_WB_PROG_CYCLES {mc.cycles}\n")
    f.write(f"#define CN_WB_PROG_PES    {NPES}\n")
    f.write(f"#define CN_WB_EDGES       {edges}\n\n")
    f.write(f"static const unsigned long long cn_wb_prog[{mc.cycles} * {NPES}]\n"
            f"    __attribute__((aligned(8))) = {{\n")
    f.write(_fmt_words64(mc.build()))
    f.write("\n};\n\n#endif\n")


def _sym(name):
    return re.sub(r"[^A-Za-z0-9]+", "_", name).upper()

def _write_dfg(f, spec, mc, nvals, nops, nleaves, nsinks, instances,
               leaf_banks=None, sink_banks=None, addrs=None, sink_flat=None,
               tile_plan=None):
    sym = _sym(spec.get("name", "kernel"))
    leaf_banks = leaf_banks or {}
    sink_banks = sink_banks or {}
    addrs = addrs or {}
    sink_flat = sink_flat or {}
    f.write("/* 由 cgra/tools/gen_kernel_prog.py 生成，勿手改。\n"
            f" * 通用 DFG 调度（rule_map.schedule）：{nops} 算子 / {nleaves} 叶子 / {nsinks} 汇，\n"
            f" * {instances} 个实例各占 1 PE，共 {mc.cycles} 拍 × {NPES} PE。\n"
            f" * 自检：{nvals} 个汇值、0 差异（模型）。\n"
            f" * 布局：bank 叶子/汇 -> word=实例号（BANK_*）；flat 叶子/汇 ->\n"
            f" *       spad 平坦下标 = BASE + STRIDE*实例号（ADDR_*）。 */\n")
    f.write(f"#ifndef {sym}_PROG_H\n#define {sym}_PROG_H\n\n")
    f.write(f"#define {sym}_PROG_CYCLES {mc.cycles}\n")
    f.write(f"#define {sym}_PROG_PES    {NPES}\n")
    # 数值契约：把 check_contract 静态证明出的上界导出，C 侧用它替代运行时扫描
    _ci = {}
    if not ks.check_contract(spec, info=_ci) and _ci.get("leaf_max_abs"):
        f.write(f"/* 数值契约：|leaf| <= {_ci['leaf_max_abs']} 时 mul 不截断、"
                f"中间值不回绕（kernel_spec.check_contract 静态证明）。 */\n")
        f.write(f"#define {sym}_HAS_CONTRACT  1\n")
        f.write(f"#define {sym}_LEAF_MAX_ABS  {_ci['leaf_max_abs']}\n")
        f.write(f"#define {sym}_SINK_MAX_ABS  {_ci['sink_max_abs']}\n")
    # 叶子/汇 → spad bank，供 C 基准按 bank 布局组织 DMA 缓冲
    for n in sorted(leaf_banks, key=lambda k: leaf_banks[k]):
        f.write(f"#define {sym}_BANK_{_sym(n)} {leaf_banks[n]}\n")
    for n in sorted(sink_banks, key=lambda k: sink_banks[k]):
        f.write(f"#define {sym}_BANK_{_sym(n)} {sink_banks[n]}\n")
    all_banks = list(leaf_banks.values()) + list(sink_banks.values())
    if all_banks:
        f.write(f"#define {sym}_BANK_LO {min(all_banks)}\n")
        f.write(f"#define {sym}_BANK_HI {max(all_banks)}\n")
    # flat 地址：spad 平坦下标 = BASE + STRIDE*instance
    for n in sorted(addrs):
        base, stride = addrs[n]
        f.write(f"#define {sym}_ADDR_{_sym(n)}_BASE {base}\n")
        f.write(f"#define {sym}_ADDR_{_sym(n)}_STRIDE {stride}\n")
    for n in sorted(sink_flat):
        base, stride = sink_flat[n]
        f.write(f"#define {sym}_ADDR_{_sym(n)}_BASE {base}\n")
        f.write(f"#define {sym}_ADDR_{_sym(n)}_STRIDE {stride}\n")
    # 私有 per-tile SPAD：主机按这张表把每个数组搬进各 tile
    if tile_plan:
        tgt = hw.load()
        f.write(f"#define {sym}_DMA_TILES {tgt.tiles}\n")
        f.write(f"#define {sym}_DMA_WORDS_PER_TILE {tgt.words_per_tile}\n")
        rows = []
        for _n, _off, _words, _sbase, _stride in tile_plan:
            if _stride == 0:
                # 广播项：每个 tile 一份相同值
                for _t in range(tgt.tiles):
                    rows.append((_t, _sbase, _t * tgt.words_per_tile + _off, 1))
            else:
                for _t in range(tgt.tiles):
                    rows.append((_t, _sbase + _stride * _t,
                                 _t * tgt.words_per_tile + _off, _words))
        f.write(f"#define {sym}_DMA_COPIES {len(rows)}\n")
        f.write(f"/* {{tile, src_word, dst_word, words}}：src 是 SoC RAM 的 32-bit 字下标，\n"
                f" * dst 是私有 SPAD 的平坦字下标（tile*{tgt.words_per_tile} + offset）。 */\n")
        f.write(f"static const unsigned int {sym.lower()}_dma_plan[{len(rows)}][4] = {{\n")
        f.write("".join("    {%d, %d, %d, %d},\n" % r for r in rows))
        f.write("};\n")
    f.write("\n")
    f.write(f"static const unsigned long long {sym.lower()}_prog[{mc.cycles} * {NPES}]\n"
            f"    __attribute__((aligned(8))) = {{\n")
    f.write(_fmt_words64(mc.build()))
    f.write("\n};\n\n#endif\n")


# ---------------------------------------------------------------- 通用 DFG 自检
def _sink_idx(sa, inst):
    """汇地址：int = bank（word=instance）；tuple = (base, stride) 平坦地址。"""
    return (sa[0] + sa[1] * inst) if isinstance(sa, tuple) else spad_idx(sa, inst)


def _leaf_idx(l, inst, banks, addrs):
    return (addrs[l][0] + addrs[l][1] * inst) if l in addrs else spad_idx(banks[l], inst)


def check_dfg(mc, dfg, banks, sink_addrs, instances, addrs=None):
    """随机叶子值 → 所有汇写回值与黄金模型逐一对账（镜像 rule_map.main 的通用模式）。

    先按 **spad 地址** 初始化（不是按「叶子×实例」）：stride=0 的广播叶子、以及
    地址重叠的叶子因此天然共享同一个随机值，和硬件上"预装一次"的语义一致。
    """
    addrs = addrs or {}
    rnd = random.Random(7)
    n_inst = min(instances, 16)
    spad, exp = {}, {}
    for inst in range(n_inst):
        for l in dfg.leaves():
            idx = _leaf_idx(l, inst, banks, addrs)
            if idx not in spad:
                spad[idx] = rnd.randint(-5000, 5000) & 0xFFFFFFFF
    for inst in range(n_inst):
        vals = {}
        for l in dfg.leaves():
            vals[l] = _s32(spad[_leaf_idx(l, inst, banks, addrs)])
        for n in dfg.topo():
            if not dfg.preds(n):
                continue
            op = dfg.opcode[n]
            srcs = [vals[s] for s, _o in sorted(dfg.preds(n), key=lambda t: t[1])]
            x, y = srcs[0], (srcs[1] if len(srcs) > 1 else 0)
            if op == "mov":
                vals[n] = x
            elif op == "add":
                vals[n] = _s32(x + y)
            elif op == "sub":
                vals[n] = _s32(x - y)
            elif op == "mul":
                vals[n] = _s32(_sx16(x) * _sx16(y))
            elif op == "and":
                vals[n] = x & y
            elif op == "xor":
                vals[n] = x ^ y
            elif op == "shr":
                _imm = dfg.imm.get(n, 0)        # 与 rule_map.schedule 一致：用节点 imm
                vals[n] = _s32(_s32(x) >> _imm)
            elif op == "shl":
                _imm = dfg.imm.get(n, 0)
                vals[n] = _s32(x << _imm)
            elif op == "max":
                vals[n] = x if _s32(x) > _s32(y) else y
            elif op == "min":
                vals[n] = x if _s32(x) < _s32(y) else y
            elif op == "neg":               # 伪算子：sub a=zero b=x
                vals[n] = _s32(-x)
            else:
                raise SystemExit(f"通用自检不支持 op {op}")
            if not dfg.succs(n):
                exp[_sink_idx(sink_addrs[n], inst)] = vals[n] & 0xFFFFFFFF
    rm.simulate(mc, spad)
    errs = [(i, spad.get(i), w) for i, w in exp.items() if spad.get(i) != w]
    return errs, len(exp)


# ---------------------------------------------------------------- 布局契约收集
def _spec_entries(spec, shift=0):
    """从 YAML 的 at 直接收集 (flat_base, stride)；image 的 parts 各自加前缀。"""
    T = hw.load()
    parts = spec.get("parts", []) if spec.get("kind") == "image" else [spec]
    out = {}
    for ps in parts:
        pref = _sym(ps.get("name")) if len(parts) > 1 else ""
        for role in ("leaves", "sinks"):
            for key, v in (ps.get(role, {}) or {}).items():
                if not isinstance(v, dict) or "at" not in v:
                    continue
                for i, n in enumerate(ks._expand_keys(key)):
                    b, st = T.lower(v["at"], k=i, extra={"SHIFT": shift})
                    k = (pref + "_" if pref else "") + role + "_" + n
                    out[k] = (b, st)
    return out


def _dfg_entries(leaf_addrs, leaf_banks, sink_flat, sink_banks):
    """编译后的最终布局：flat 地址 + bank 分配器结果（bank*W + 实例号）。"""
    W = hw.load().words
    out = {}
    for n, v in leaf_addrs.items():
        out["leaf_" + n] = v
    for n, b in leaf_banks.items():
        out["leaf_" + n] = (b * W, 1)
    for n, v in sink_flat.items():
        out["sink_" + n] = v
    for n, b in sink_banks.items():
        out["sink_" + n] = (b * W, 1)
    return out


# ---------------------------------------------------------------- 单 spec 生成
def run_spec(spec_path, out=None, rows=None, _variant=None):
    """一个 spec 可以声明 `variants: [...]`，每个变体覆盖若干 spec 字段并各自
    输出一份头文件。`name` 决定文件名（<name>_prog.h）与宏前缀；`base_offset`
    把所有 flat 叶子/汇地址整体平移（Zc=20 的 word_base=16、FFT 的分块轮次）。
    所有指令字仍由 rule_map.schedule + check_dfg 编译并逐值自检，C 里只剩编排。
    """
    spec = ks.load_spec(spec_path)
    variants = spec.get("variants")
    if variants and _variant is None:
        rc = 0
        for v in variants:
            rc = rc or run_spec(spec_path, rows=rows, _variant=v)
        return rc
    if _variant:
        spec.pop("variants", None)
        spec.update(_variant)
    if spec.get("kind") == "image":
        import image_spec
        lc.write_kernel(spec["name"], _spec_entries(spec, int(spec.get("shift", 0))),
                        hw.load(), note="kind: image，parts 的叶子/汇按段前缀展开")
        return image_spec.run_image(spec, out or ks.resolve_out(spec, spec_path, ROOT))
    if spec.get("kind") == "fft_image":
        import fft_image
        lc.write_kernel(spec["name"], {}, hw.load(),
                        note="蝶形布局由 fft_image.py 专用调度器管理")
        return fft_image.run(spec)
    if spec.get("kind") == "ldpc_enc":
        import ldpc_enc_sched as le
        bg, zc = int(spec["bg"]), int(spec["zc"])
        mc, lay = le.schedule(bg, zc)
        e, nvals = le.check(mc, bg, zc)
        if e:
            print(f"[{spec_path}] 自检失败：{e[:3]}，拒绝生成", file=sys.stderr)
            return 1
        le.write_header(out or ks.resolve_out(spec, spec_path, ROOT),
                        spec["name"], mc, lay)
        lc.write_kernel(spec["name"],
                        {"in": (lay["in_flat"], 1),
                         "cw": (lay["cw_flat"], lay["nb"]),
                         "syn": (lay["syn_flat"], 1)},
                        hw.load(),
                        note="kind: ldpc_enc，码字块 = 1~2 字（Zc<=31 / Zc=64）")
        print(f"wrote {out}: {mc.cycles} 拍 × {NPES} PE，"
              f"{len(mc.build())} 字，黄金模型自检 {nvals} 值 0 差异")
        return 0
    if rows is not None and spec.get("kind") == "bn":
        spec["rows"] = rows
    errs = ks.validate(spec)
    if errs:
        print(f"[{spec_path}] 校验失败：", file=sys.stderr)
        for e in errs:
            print(f"  - {e}", file=sys.stderr)
        return 1

    kind = spec.get("kind", "dfg")
    out = out or ks.resolve_out(spec, spec_path, ROOT)

    if kind == "bn":
        rows = spec.get("rows", 20)
        mc = rm.schedule_bn_split(rows=rows)
        e, nvals = rm.check_bn_split(mc, rows=rows)
        if e:
            print(f"[{spec_path}] 自检失败：{len(e)}/{nvals} 个值不同，拒绝生成", file=sys.stderr)
            return 1
        with open(out, "w", newline="\n") as f:
            _write_bn(f, mc, nvals, rows)
        lc.write_kernel(spec["name"], {}, hw.load(),
                        note="kind: bn，规则调度器布局见 gpcp_layout.h 命名区域")
        print(f"wrote {out}: {mc.cycles} 拍 × {NPES} PE，{len(mc.build())} 字，"
              f"自检 {nvals} 值 0 差异")
        return 0

    if kind == "cn":
        edges = int(spec.get("edges", rm.CN_EDGES))
        sentinel_bank = int(spec.get("sentinel_bank", rm.CN_SENTINEL_BANK))
        res_banks = tuple(spec.get("res_banks", (10, 11, 12)))
        mc = rm.schedule_cn(edges=edges, sentinel_bank=sentinel_bank,
                            res_banks=res_banks)
        e, nvals = rm.check_cn(mc, edges=edges, sentinel_bank=sentinel_bank,
                               res_banks=res_banks)
        if e:
            print(f"[{spec_path}] 自检失败：{len(e)}/{nvals} 个值不同，拒绝生成", file=sys.stderr)
            return 1
        with open(out, "w", newline="\n") as f:
            _write_cn(f, mc, nvals, edges, sentinel_bank, res_banks)
        lc.write_kernel(spec["name"], {}, hw.load(),
                        note="kind: cn，规则调度器布局见 gpcp_layout.h 命名区域")
        print(f"wrote {out}: {mc.cycles} 拍 × {NPES} PE，{len(mc.build())} 字，"
              f"自检 {nvals} 值 0 差异")
        return 0

    if kind == "cn_wb":
        edges = int(spec.get("edges", rm.CN_EDGES))
        sentinel_bank = int(spec.get("sentinel_bank", rm.CN_SENTINEL_BANK))
        res_banks = tuple(spec.get("res_banks", (10, 11, 12)))
        mc = rm.schedule_cn(edges=edges, sentinel_bank=sentinel_bank,
                            res_banks=res_banks, writeback=True)
        e, nvals = rm.check_cn_wb(mc, edges=edges, sentinel_bank=sentinel_bank,
                                  res_banks=res_banks)
        if e:
            print(f"[{spec_path}] 自检失败：{len(e)}/{nvals} 个值不同，拒绝生成", file=sys.stderr)
            return 1
        with open(out, "w", newline="\n") as f:
            _write_cn_wb(f, mc, nvals, edges, sentinel_bank, res_banks)
        lc.write_kernel(spec["name"], {}, hw.load(),
                        note="kind: cn_wb，min-sum + 逐边 m' 回写")
        print(f"wrote {out}: {mc.cycles} 拍 × {NPES} PE，{len(mc.build())} 字，"
              f"自检 {nvals} 值 0 差异")
        return 0

    if kind == "bn_rot":
        rows = spec.get("rows", 20)
        mc = rm.schedule_bn_split(rows=rows, rot=True)
        e, nvals = rm.check_bn_split(mc, rows=rows)
        if e:
            print(f"[{spec_path}] 自检失败：{len(e)}/{nvals} 个值不同，拒绝生成", file=sys.stderr)
            return 1
        with open(out, "w", newline="\n") as f:
            _write_bn_rot(f, mc, nvals, rows)
        lc.write_kernel(spec["name"], {}, hw.load(),
                        note="kind: bn_rot，消息 bank 走每 bank 循环旋转")
        print(f"wrote {out}: {mc.cycles} 拍 × {NPES} PE，{len(mc.build())} 字，"
              f"自检 {nvals} 值 0 差异")
        return 0

    # dfg
    dfg = ks.build_dfg(spec)
    par = spec.get("parallelism", spec.get("instances", "full"))
    instances = hw.load().npes if par in (None, "full", "all") else int(par)
    # 逻辑地址由 target lower 成 flat（base + stride*instance）；不参与 bank 分配
    shift = int(spec.get("shift", spec.get("base_offset", 0)))
    leaf_addrs = ks.expand_addr_mapping(spec.get("leaves", {}), shift=shift)
    sink_flat = ks.expand_addr_mapping(spec.get("sinks", {}), shift=shift)
    # 私有 per-tile SPAD：一个 PE 只能访问自己 tile 的 words_per_tile 字，
    # 所以把整组 (base, stride) 压成 offset + words_per_tile*i。叶子与汇一起打包，
    # 否则两边都从 offset 0 开始会互相覆盖。
    _tgt = hw.load()
    tile_plan = None
    if getattr(_tgt, "private", False):
        # 私有 tile 下「bank 号」没有意义（bank 属于某个 tile，PE 看不到别人的），
        # 必须用 at: 逻辑地址显式定位，否则布局无法按 tile 落位。
        _banked = []
        for _fld in ("leaves", "sinks"):
            for _n in ks.expand_mapping(spec.get(_fld, {})):
                if _n not in leaf_addrs and _n not in sink_flat:
                    _banked.append(f"{_fld}/{_n}")
        if _banked:
            raise SystemExit(
                f"[{spec_path}] 目标 {_tgt.name} 的 spad 是私有 per-tile 空间，"
                f"不支持 bank 式布局（{', '.join(_banked[:4])}..."
                f"）；请改用 at: 逻辑地址")
    if getattr(_tgt, "private", False):
        _union = dict(leaf_addrs)
        _union.update(sink_flat)
        _packed, tile_plan = ks.pack_private(_union, _tgt.tiles, _tgt.words_per_tile)
        leaf_addrs = {n: v for n, v in _packed.items() if n in leaf_addrs}
        sink_flat = {n: v for n, v in _packed.items() if n in sink_flat}
    flat = set(leaf_addrs) | set(sink_flat)
    # ---- L2-A：两阶段 bank 分配（淘汰 leaf_banks/sink_bank 硬编码的 6 上限）----
    plan_leaves, plan_sinks = _plan_assign(dfg, skip=flat)
    plan_sinks = dict(plan_sinks)
    plan_sinks.update(sink_flat)          # 规划期 flat 汇也要有地址（不参与分配）
    mc0, _lv, _sa, _b, liv, max_regs = rm.schedule(
        dfg, instances, banks=plan_leaves, sink_addrs=plan_sinks,
        addrs=leaf_addrs, return_liveness=True)
    end = mc0.cycles - 1
    # 叶子常驻 [0, end]（输入单次写入）；汇常驻 [st, end]（写回后由校验器读）。
    # 二者在着色意义下两两重叠 -> 强制分配不同 bank，匹配 spad 单次初始化模型。
    liv_alloc = {}
    for n in dfg.leaves():
        if n not in flat:
            liv_alloc[n] = (0, end)
    for n in dfg.sinks():
        if n not in flat:
            liv_alloc[n] = (liv.get(n, (0, end))[0], end)
    # hints = YAML 里显式写的 bank（强制绑定，复现固定布局）
    hints = {}
    for fld in ("leaves", "sinks"):
        for name, bank in ks.expand_mapping(spec.get(fld, {})).items():
            if bank is not None and name not in flat:
                hints[name] = bank
    alloc = ba.alloc_banks(liv_alloc, hints=hints)
    leaf_banks_final = {n: b for n, b in alloc.items() if n in set(dfg.leaves())}
    sink_banks_final = {n: b for n, b in alloc.items() if n in set(dfg.sinks())}
    sink_final = dict(sink_banks_final)
    sink_final.update(sink_flat)                  # 显式平坦地址优先
    # ---- 第二阶段：用分配好的 bank / 显式地址发射 ----
    mc, lv, sink_addrs, banks = rm.schedule(
        dfg, instances, banks=leaf_banks_final, sink_addrs=sink_final,
        addrs=leaf_addrs)
    # ---- L2-D：资源断言（铁律：不过就 exit 1）----
    _assert_resources(mc, leaf_banks_final, sink_banks_final, max_regs,
                      leaf_addrs=leaf_addrs, sink_flat=sink_flat, instances=instances)
    e, nvals = check_dfg(mc, dfg, banks, sink_addrs, instances, addrs=leaf_addrs)
    if e:
        print(f"[{spec_path}] 自检失败：{len(e)}/{nvals} 个值不同，拒绝生成", file=sys.stderr)
        return 1
    with open(out, "w", newline="\n") as f:
        # 算子数 = 总节点 - 叶子（叶子由消费者现场 LD，不算独立发射的算子）
        _write_dfg(f, spec, mc, nvals, len(dfg.order) - len(dfg.leaves()),
                   len(dfg.leaves()), len(dfg.sinks()), instances,
                   leaf_banks=leaf_banks_final, sink_banks=sink_banks_final,
                   addrs=leaf_addrs, sink_flat=sink_flat, tile_plan=tile_plan)
    lc.write_kernel(spec["name"],
                    _dfg_entries(leaf_addrs, leaf_banks_final, sink_flat,
                                 sink_banks_final),
                    hw.load(), note="编译后的最终 spad 布局（含自动 bank 分配）")
    print(f"wrote {out}: {mc.cycles} 拍 × {NPES} PE，{len(mc.build())} 字，"
          f"自检 {nvals} 值 0 差异")
    return 0


# ---------------------------------------------------------------- L2 辅助：规划期 bank / 资源断言
def _plan_assign(dfg, skip=()):
    """规划期临时 bank 分配：叶子与汇各给唯一 bank（不触发 6 上限），仅用于算生命区间。
    `skip` 里的名字（flat 地址）不参与。"""
    skip = set(skip)
    leaves = {n: i for i, n in enumerate(n for n in dfg.leaves() if n not in skip)}
    sinks = {n: 100 + i for i, n in enumerate(n for n in dfg.sinks() if n not in skip)}
    return leaves, sinks


def _assert_resources(mc, leaf_banks, sink_banks, max_regs,
                      leaf_addrs=None, sink_flat=None, instances=16):
    """L2-D：生成前硬断言，不过就 SystemExit。"""
    T = hw.load()
    if mc.cycles > T.max_cycles:
        raise SystemExit(f"微码 {mc.cycles} 拍超过 IMEM 上限 {T.max_cycles}"
                         f"（≈{T.max_cycles * T.npes} 字 / {T.npes} PE）")
    maxbank = 0
    for b in list(leaf_banks.values()) + list(sink_banks.values()):
        maxbank = max(maxbank, b)
    if maxbank >= T.banks:
        raise SystemExit(f"bank {maxbank} 越界（target 只有 {T.banks} 个 bank）")
    maxflat = 0
    for base, stride in list((leaf_addrs or {}).values()) + list((sink_flat or {}).values()):
        maxflat = max(maxflat, base + stride * (instances - 1))
    if maxflat > T.flat_max:
        raise SystemExit(f"flat 地址 {maxflat} 越界（target.flat_max={T.flat_max}）")
    if max_regs > T.regs:
        raise SystemExit(f"单 PE 活跃寄存器 {max_regs} 超过 {T.regs} 个（见 target.pe.regs）")
    return


def run_from_cgra(func, out=None):
    """兼容 path-A：调用 cgra.py 里的 kernel_* 函数，写通用头（L1 不强制迁移 prach）。"""
    if not hasattr(cgra_mod, func):
        print(f"cgra 没有函数 {func}", file=sys.stderr)
        return 1
    k = getattr(cgra_mod, func)()
    words = getattr(k, "words", None)
    cycles = getattr(k, "cycles", None)
    if words is None or cycles is None or len(words) != cycles * NPES:
        print(f"{func} 不是预期的 Kernel（words/cycles 不匹配），跳过", file=sys.stderr)
        return 1
    out = out or os.path.join(ROOT, "sw", "soc", "gen", f"{func}_prog.h")
    sym = _sym(func)
    with open(out, "w", newline="\n") as f:
        f.write(f"/* 由 cgra/tools/gen_kernel_prog.py --from-cgra {func} 生成，勿手改。 */\n")
        f.write(f"#ifndef {sym}_PROG_H\n#define {sym}_PROG_H\n\n")
        f.write(f"#define {sym}_PROG_CYCLES {cycles}\n")
        f.write(f"#define {sym}_PROG_PES    {NPES}\n\n")
        f.write(f"static const unsigned long long {sym.lower()}_prog[{cycles} * {NPES}]\n"
                f"    __attribute__((aligned(8))) = {{\n")
        f.write(_fmt_words64(words))
        f.write("\n};\n\n#endif\n")
    print(f"wrote {out}: {cycles} 拍 × {NPES} PE，{len(words)} 字（path-A 兼容）")
    return 0


# ---------------------------------------------------------------- CLI
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--spec", help="单个 YAML 配置")
    ap.add_argument("--out", help="输出头文件路径（覆盖 spec 里的 out）")
    ap.add_argument("--all", action="store_true", help="扫 cgra/kernels/*.yaml")
    ap.add_argument("--from-cgra", metavar="FUNC",
                    help="兼容 path-A：调用 cgra.<FUNC>() 生成")
    a = ap.parse_args()

    lc.write_global(hw.load())

    if a.from_cgra:
        return run_from_cgra(a.from_cgra, a.out)

    if a.all:
        # 规范布局：<repo>/cgra/kernels/*.yaml；扁平 checkout：与本脚本同目录的 *.yaml
        specs = sorted(glob.glob(os.path.join(ROOT, "cgra", "kernels", "*.yaml")))
        if not specs:
            specs = sorted(glob.glob(os.path.join(HERE, "*.yaml")))
        if not specs:
            print("cgra/kernels/ 与本脚本目录下都没有 YAML", file=sys.stderr)
            return 1
        rc = 0
        for s in specs:
            r = run_spec(s)
            rc = rc or r
        return rc

    if a.spec:
        return run_spec(a.spec, a.out)

    ap.error("需要 --spec / --all / --from-cgra")
    return 2


if __name__ == "__main__":
    sys.exit(main())
