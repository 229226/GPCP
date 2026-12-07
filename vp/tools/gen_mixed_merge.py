#!/usr/bin/env python3
"""多源文件 kernel 下沉的合并产物生成器（C-HAL@1 / C-SELECT@1）。

对每个 `--src` 源文件各跑一次与 `cgracc compile-c --auto` 等价的扫描+调度，
把**所有文件中可下沉的内核**收集起来，一次性发射：
  kernels.h / host_stubs.c / cgracc_target.h / manifest.json / partition.mk

性能：cgracc 内部 clangfe.gen_ll 对 wl_phy.c 这类大文件会因强制展开长时间卡死。
这里先用外部 clang 生成优化 IR（.ll），再作为 compile_c_scan 的第二参传入；
`_ir_text` 见到已存在的 .ll 会直接读，跳过内部 clang。

产物合并策略：host_stubs.c 的运行时骨架（全局计数、spad/IMEM 属主、量化辅助）
必须只有一份——按文件分多次生成会各自持有一份 static 属主状态，交替调用
不同文件的内核时会互相踩 IMEM/spad。因此合并内核列表后只 render 一次。

C-SELECT 每个 kernel 的 extra_args 由 gen_mixed.sh 以 --file-arg "<path>\t<arg>"
传入，这里按源文件聚合后透传给 compile_c_scan：--outline / --outline-region /
--outline-bound / --outline-inwords / --cases / --limit。
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys


def _eligible(lang) -> tuple[bool, str]:
    """能否为内核生成可链接的主机桩（与 cgracc _compile_c_auto 判定一致）。"""
    from cgracc.frontend.llvm import _params, _sig_return

    if "%struct." in lang.sig:
        fname = lang.sig.split("@", 1)[1].split("(", 1)[0]
        keys = (set(getattr(lang, "struct_params", {}))
                | set(getattr(lang, "struct_fields", {})))
        bad = [pi for ptype, pi in _params(lang.sig, fname)
               if ptype.startswith("%struct.") and ("%" + str(pi)) not in keys]
        if bad:
            return False, "结构体参数含不支持的字段，主机搬运暂不支持"
    if _sig_return(lang.sig) not in ("void", "double", "float", "i32"):
        return False, "返回值类型暂不支持（%s）" % _sig_return(lang.sig)
    if not lang.nodes:
        return False, "没有可执行节点（常量/空函数）"
    return True, ""


def _group_file_args(items) -> dict:
    """把 ["<path>\\t<arg>", ...] 聚合成 {abspath: [arg, ...]}。"""
    out: dict[str, list[str]] = {}
    for item in items:
        if "\t" not in item:
            continue
        p, a = item.split("\t", 1)
        if not p:
            continue
        out.setdefault(os.path.abspath(p), []).append(a)
    return out


def _parse_extra_args(extras) -> dict:
    """解析单个源文件的 extra_args（flag 与值成对出现）。"""
    opt = {"outline": False, "regions": [], "bounds": [], "inwords": [],
           "cases": "", "limit": 200, "route": False, "hw_loop": False,
           "dma2d": []}
    i = 0
    n = len(extras)
    while i < n:
        a = extras[i]
        if a == "--outline":
            opt["outline"] = True
            i += 1
        elif a == "--route":
            opt["route"] = True
            i += 1
        elif a == "--hw-loop":
            opt["hw_loop"] = True
            i += 1
        elif a == "--dma2d":
            opt["dma2d"].append(extras[i + 1] if i + 1 < n else "")
            i += 2
        elif a in ("--outline-region", "--outline-bound", "--outline-inwords",
                   "--cases", "--limit"):
            val = extras[i + 1] if i + 1 < n else ""
            if a == "--outline-region":
                opt["regions"].append(val)
            elif a == "--outline-bound":
                opt["bounds"].append(val)
            elif a == "--outline-inwords":
                opt["inwords"].append(val)
            elif a == "--cases":
                opt["cases"] = val
            else:
                try:
                    opt["limit"] = int(val, 0)
                except ValueError:
                    pass
            i += 2
        else:
            i += 1
    return opt


def _gen_ll(src, includes, clang, opt_level, out_dir):
    """外部 clang 生成优化 IR；失败返回 ""（退回 cgracc 内部 clang）。"""
    stem = os.path.splitext(os.path.basename(src))[0]
    d = os.path.join(out_dir, "cgra-ll")
    os.makedirs(d, exist_ok=True)
    ll = os.path.join(d, stem + ".ll")
    incs = [os.path.dirname(os.path.abspath(src))] + list(includes)
    cmd = [clang, "-S", "-emit-llvm", "-O%s" % opt_level,
           "-fno-vectorize", "-fno-slp-vectorize"]
    for inc in incs:
        cmd += ["-I", inc]
    cmd += [src, "-o", ll]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace",
                           timeout=60)
    except subprocess.TimeoutExpired:
        sys.stderr.write("[gen_mixed_merge] 警告: clang 生成 IR 超时(%s)，退回内部前端\n" % src)
        return ""
    except Exception as exc:
        sys.stderr.write("[gen_mixed_merge] 警告: 生成 IR 失败(%s)：%s\n" % (src, exc))
        return ""
    if r.returncode != 0:
        sys.stderr.write("[gen_mixed_merge] 警告: clang 失败，退回内部前端(%s)：%s\n"
                         % (src, (r.stderr or r.stdout)[:400]))
        return ""
    return ll


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="gen_mixed_merge")
    ap.add_argument("--arch", required=True)
    ap.add_argument("--target-path", action="append", default=[])
    ap.add_argument("--out", required=True)
    ap.add_argument("--include", action="append", default=[])
    ap.add_argument("--src", action="append", default=[])
    ap.add_argument("--exclude", action="append", default=[])
    ap.add_argument("--file-arg", action="append", default=[],
                    help="C-SELECT 某 kernel 的 extra_arg，格式 <path>\\t<arg>")
    ap.add_argument("--clang", default=os.environ.get("CGRA_CLANG", "clang"))
    ap.add_argument("--clang-opt", default=os.environ.get("CGRA_CLANG_OPT", "1"))
    ap.add_argument("--scheduler", default="list")
    ap.add_argument("--max-unroll", type=int, default=64)
    ap.add_argument("--route", action="store_true",
                    help="所有源文件启用两阶段路由（跨 PE 粗映射）")
    ap.add_argument("--hw-loop", action="store_true", dest="hw_loop",
                    help="所有源文件启用硬件循环（单轮微码 + 硬件回跳）")
    args = ap.parse_args(argv)

    from cgracc.archreg import load_arch
    from cgracc.frontend.llvm import compile_c_scan
    from cgracc.frontend.regalloc import allocate
    from cgracc.clic import (_split_runs, _lower_with_cases,
                             _parse_region, _parse_bound, _split_func_bound,
                             _hwloop_over_limit)
    from cgracc.ir.dfg import DFG, Node
    from cgracc import hostgen

    out = args.out
    os.makedirs(out, exist_ok=True)

    model, emitter = load_arch(args.arch, args.target_path or None)
    excluded = {x.strip() for item in args.exclude for x in item.split(",") if x.strip()}
    if excluded:
        sys.stderr.write("[gen_mixed_merge] exclude 名单(%d)：%s\n"
                         % (len(excluded), ", ".join(sorted(excluded))))

    file_args = _group_file_args(args.file_arg)

    built: list[dict] = []
    seen: set[str] = set()
    for src in args.src:
        extras = file_args.get(os.path.abspath(src), [])
        opt = _parse_extra_args(extras)
        if args.route:
            opt["route"] = True
        if args.hw_loop:
            opt["hw_loop"] = True

        # 预生成 IR，绕过 cgracc 内部 clangfe 卡点。
        # 默认关闭（仅 GEN_MIXED_USE_LL=1 启用）：小文件（如 wl_crc.c）走内部
        # clang 又快又稳；预生成仅用于确实需要的大文件，避免 clang 子进程拖垮构建。
        ll = (_gen_ll(src, args.include, args.clang, args.clang_opt, out)
              if os.environ.get("GEN_MIXED_USE_LL") == "1" else "")

        # outline 参数 -> compile_c_scan 的 kwargs（与 _compile_c_auto 同构）。
        global_bounds, func_ranges = {}, {}
        for spec in opt["bounds"]:
            try:
                fn, body = _split_func_bound(spec)
                k, v = _parse_bound(body)
            except Exception:
                sys.stderr.write("[gen_mixed_merge] 忽略非法 --outline-bound：%s\n" % spec)
                continue
            if fn is None:
                global_bounds["%" + k] = v
            else:
                func_ranges.setdefault(fn, {})["%" + k] = v
        func_inwords: dict[str, dict[str, int]] = {}
        for spec in opt["inwords"]:
            try:
                fn, body = _split_func_bound(spec)
                if fn is None or "=" not in body:
                    raise ValueError
                pk, nv = body.split("=", 1)
                if not pk.startswith("%"):
                    pk = "%" + pk
                func_inwords.setdefault(fn, {})[pk] = int(nv, 0)
            except Exception:
                sys.stderr.write("[gen_mixed_merge] 忽略非法 --outline-inwords：%s\n" % spec)
        # 2D DMA 规格：<kernel>:<row_words>:<stride>:<views>（LDPC stride=96 视图）
        dma2d_map: dict[str, tuple] = {}
        for spec in opt["dma2d"]:
            try:
                fn, rw, st, vw = spec.rsplit(":", 3)
                dma2d_map[fn] = (int(rw, 0), int(st, 0), int(vw, 0))
            except Exception:
                sys.stderr.write("[gen_mixed_merge] 忽略非法 --dma2d：%s\n" % spec)
        try:
            regions = [_parse_region(x) for x in opt["regions"]]
        except Exception as exc:
            sys.stderr.write("[gen_mixed_merge] 忽略非法 --outline-region：%s\n" % exc)
            regions = []

        data = None
        if opt["cases"]:
            try:
                with open(opt["cases"], encoding="utf-8") as fh:
                    data = json.load(fh)
            except Exception as exc:
                sys.stderr.write("[gen_mixed_merge] 警告: 读取 --cases 失败 %s：%s\n"
                                 % (opt["cases"], exc))
        focus = data.get("kernel", "") if isinstance(data, dict) else ""

        try:
            kernels, hosts, _meta = compile_c_scan(
                src, ll or "", args.include,
                max_unroll=args.max_unroll,
                outline=opt["outline"],
                outline_ranges=(global_bounds or None),
                outline_regions=regions,
                func_ranges=(func_ranges or None),
                func_inwords=(func_inwords or None),
                hw_loop=opt["hw_loop"])
        except Exception as exc:  # 整文件前端失败：该文件全部保留纯 C
            sys.stderr.write("[gen_mixed_merge] 警告: %s 扫描失败，保留纯 C：%s\n"
                             % (src, exc))
            continue

        for name, lang in kernels:
            if name in excluded:
                sys.stderr.write("[gen_mixed_merge] 保留主机（--exclude）：%s\n" % name)
                continue
            if name in seen:
                sys.stderr.write("[gen_mixed_merge] 警告: 内核 %s 重名，跳过后出现者\n"
                                 % name)
                continue
            # 有测试向量时按向量区间二次定标（与 CLI 的 focus 内核一致）。
            if data is not None and focus and name == focus:
                try:
                    lang = _lower_with_cases(
                        src, name, ll or "", data, opt["limit"],
                        opt["cases"], includes=args.include,
                        max_unroll=args.max_unroll)
                except Exception as exc:
                    sys.stderr.write("[gen_mixed_merge] 警告: %s 按 cases 定标失败：%s\n"
                                     % (name, exc))
            ok, why = _eligible(lang)
            if not ok:
                sys.stderr.write("[gen_mixed_merge] 保留主机（%s）：%s\n" % (why, name))
                continue
            try:
                trip = int(getattr(lang, "trip_count", 1) or 1) \
                    if opt["hw_loop"] else 1
                parts, _route = _split_runs(
                    lang.nodes, model, opt["route"], args.scheduler,
                    "%s_c" % name, const_addrs=lang.consts, trip_count=trip)
                if trip > 1:
                    reason = _hwloop_over_limit(parts, model)
                    if reason:
                        sys.stderr.write(
                            "[gen_mixed_merge] 保留主机（hw-loop %s）：%s\n"
                            % (reason, name))
                        continue
            except RuntimeError as exc:
                sys.stderr.write("[gen_mixed_merge] 保留主机（调度失败 %s）：%s\n"
                                 % (name, exc))
                continue
            seen.add(name)
            built.append({"name": name, "file": os.path.abspath(src),
                          "lang": lang, "parts": parts,
                          "dma2d": dma2d_map.get(name)})

    # 防御性：被排除的内核绝不进入发射集合（即便上游过滤有漏）。
    if excluded:
        built = [b for b in built if b["name"] not in excluded]

    # 合并 manifest（含 file，供 gen_mixed 按对象 weaken）
    manifest = [{
        "name": b["name"],
        "file": b["file"],
        "sig": b["lang"].sig,
        "segments": [p.cycles for p in b["parts"]],
        "inputs": b["lang"].inputs,
        "input_words": b["lang"].input_words,
        "outputs": b["lang"].outputs,
        "output_words": b["lang"].output_words,
        "scalars": b["lang"].scalars,
    } for b in built]

    # partition.mk：汇总所有源文件的弱化符号（每文件一组），便于人读/兜底。
    per_file: dict[str, list[str]] = {}
    for b in built:
        per_file.setdefault(b["file"], []).append(b["name"])
    mk = ["# 由 cgracc 合并生成，勿手改：多源文件混合编译片段。",
          "# 需要外部提供 CC / OBJCOPY / CFLAGS / BUILD。",
          "CGRACC_SRC := " + " ".join(args.src),
          "CGRACC_WEAK := " + " ".join(b["name"] for b in built)]
    for f, names in per_file.items():
        stem = os.path.splitext(os.path.basename(f))[0]
        mk.append("CGRACC_WEAK_%s := %s" % (stem, " ".join(names)))
    mk.append("")
    with open(os.path.join(out, "partition.mk"), "w", encoding="utf-8") as fh:
        fh.write("\n".join(mk))

    with open(os.path.join(out, "manifest.json"), "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, indent=1)

    if not built:
        sys.stderr.write("[gen_mixed_merge] 无下沉内核，未生成 kernels.h/host_stubs.c\n")
        return 0

    # kernels.h（合并所有内核）
    for b in built:
        prepared = []
        for p in b["parts"]:
            dst = allocate(p.dfg, p.sched, model)
            prepared.append(DFG(
                name=p.dfg.name,
                nodes=tuple(Node(id=n.id, op=n.op, inputs=n.inputs, imm=n.imm,
                                 dst=dst.get(n.id), space=n.space,
                                 loop_idx=n.loop_idx)
                            for n in p.dfg.nodes),
                trip_count=p.dfg.trip_count))
        b["prepared"] = prepared

    text = emitter.emit_multi(
        [{"name": b["name"], "lang": b["lang"],
          "parts": [(b["prepared"][i], b["parts"][i].sched)
                    for i in range(len(b["parts"]))]}
         for b in built],
        model, name="kernels")
    with open(os.path.join(out, "kernels.h"), "w", encoding="utf-8") as fh:
        fh.write(text)

    # host_stubs.c（单一运行时骨架 + 所有内核桩）
    spad = model.store.get("spad") or next(iter(model.store.values()), None)
    spad_words = (spad.banks * spad.words_per_bank) if spad else 2048
    stubs = hostgen.render(
        [{"name": b["name"], "lang": b["lang"], "parts": b["parts"],
          "dma2d": b.get("dma2d")} for b in built],
        spad_words=spad_words)
    with open(os.path.join(out, "host_stubs.c"), "w", encoding="utf-8") as fh:
        fh.write(stubs)

    with open(os.path.join(out, hostgen.RUNTIME_HEADER), "w", encoding="utf-8") as fh:
        fh.write(hostgen.runtime_header())

    print("[gen_mixed_merge] 下沉内核 %d 个：%s"
          % (len(built), ", ".join(b["name"] for b in built)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())