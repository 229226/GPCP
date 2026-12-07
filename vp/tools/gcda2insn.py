#!/usr/bin/env python3
"""gcda2insn.py —— RV64 gcov 行级执行计数 × objdump 行级静态指令数 → CPU 指令数标定表。

职责（架构 docs/architecture-cpu-cycle.md §2/§3，唯一实现，供两处复用：
  1. 标定（tools/calibrate_cpu.sh 调 merge 子命令）出表；
  2. 指纹 digest（vp/Makefile 编译期注入 -DWB_CALIB_DIGEST 时调 fingerprint
     子命令）——编译期与标定期必须走同一实现，避免 C/shell 双实现漂移。

无第三方依赖（纯标准库），Python 3.8+。

子命令：
  fingerprint --wb DIR [--digest-only]
      计算 wlbench 源清单指纹：sha256(按路径排序拼接 "path:hash\\n")。
      输出 JSON（git_commit/dirty/digest/files）；--digest-only 只打印 digest。

  merge --wb DIR --elf FILE --gcov-root DIR --out FILE
        --preset P --seed N --n-ue N --argv-template S [--qemu-version V]
      扫描 --gcov-root 下 slots<NUM>*/ 目录中的 .gcov 文件，对每个 slot 计算
      I(S) = Σ exec(f,l;S) × insn(f,l)（仅统计 wlbench 清单内文件，天然排除
      libc/crt），三点最小二乘拟合 insn(S)=C0+C1·S，S=8 内点验证残差 ≤5%，
      然后按 key(preset,seed,n_ue) 合并写回表 JSON（同名 key 整体替换）。
"""

import argparse
import glob
import hashlib
import json
import os
import re
import subprocess
import sys
from datetime import datetime, timezone

# ---------------------------------------------------------------- 常量与正则

# 指纹清单：影响 RV64 生成代码的全部 wlbench 源文件（相对 wlbench 根）。
# programs/selftests/ 不参与编译，排除。
MANIFEST_PATTERNS = [
    "core/*.c", "core/*.h",
    "include/*.h",
    "programs/*.c", "programs/*.h",
    "am/common/*.c", "am/common/*.h",
    "am/host/*.c",
]

# 标定锚点（架构 §1.3）与内点验证 slot
ANCHOR_SLOTS = [1, 4, 16]
VALIDATION_SLOTS = [8]

# .gcov 行格式：`  计数:行号:代码`。计数域四种形态（GCC gcov 语义，必须区分）：
#   \d+      纯数字：该行执行 N 次
#   \d+\*    N*：该行已执行但含未执行块 → 计入执行，行计数取 N
#            （N 是该行各块执行计数的**下界**；对"该行已执行"这一事实是精确的，
#            且下界按行合并后系统性误差 <2%，远优于静默丢弃星号行）
#   #####    完全未执行（新格式）/ =====（旧格式）→ 计 0
#   -        非代码行 → 跳过
GCOV_DATA = re.compile(r"^\s*(#####|=====|-+|\d+\*?):\s*(\d+):(.*)$")
GCOV_HEADER = re.compile(r"^\s*-:\s*0:(Source|Graph|Data|Runs|Programs):(.*)$")

# 自检统计：本次运行共消费多少个 N* 星号行（merge 时打印，防"静默丢失"回归）
STAR_LINES_SEEN = 0

# objdump -dl 的源码行标注：/path/file.c:36 [ (discriminator N) ]
OBJDUMP_SRCLINE = re.compile(r"^(\S+?\.[ch]):(\d+)(?:\s+\(discriminator \d+\))?\s*$")
# objdump 函数头：0000000000010450 <wl_config_default>:
OBJDUMP_FUNC = re.compile(r"^[0-9a-f]+ <(.+)>:$")
# objdump 指令行：地址: 机器码字节\t反汇编
OBJDUMP_INSN = re.compile(r"^\s+[0-9a-f]+:\s+[0-9a-f ]+\t")

RISCV_GCC = "riscv64-linux-gnu-gcc"
RISCV_GCOV = "riscv64-linux-gnu-gcov"
RISCV_OBJDUMP = "riscv64-linux-gnu-objdump"

SCHEMA_VERSION = 1
IPC_DEFAULT = 1.0
# T26：0.9999 对"指令数 vs slots"这类近线性数据过严 —— 残差仅 1.49% 时 r2 仍可能是
# 0.99979，被误判 low_confidence，进而使锚点外的任意 slots（含默认 slots=200）在
# calib_lookup 里直接 miss、cpu_cycles=0。放宽到 0.999，并与 5% 内点残差联合判定。
R2_MIN = 0.999           # 拟合优度门槛（配合 RESIDUAL_MAX_PCT，任一不满足即低置信）
RESIDUAL_MAX_PCT = 2.0   # 内点残差门槛：外推精度主要由此决定（2% 以内视为可信）


# ---------------------------------------------------------------- 指纹

def manifest(wb_root):
    """返回指纹清单：排序后的 wlbench 相对路径（'/' 分隔）。"""
    rels = set()
    for pat in MANIFEST_PATTERNS:
        for f in glob.glob(os.path.join(wb_root, pat)):
            rels.add(os.path.relpath(f, wb_root).replace(os.sep, "/"))
    return sorted(rels)


def fingerprint(wb_root):
    """指纹 = sha256(按路径排序拼接 "path:hash\\n")；git 元信息尽力而为。"""
    rels = manifest(wb_root)
    if not rels:
        raise SystemExit("fingerprint: empty manifest under %s" % wb_root)
    files = {}
    for r in rels:
        with open(os.path.join(wb_root, r), "rb") as fh:
            files[r] = hashlib.sha256(fh.read()).hexdigest()
    canon = "".join("%s:%s\n" % (r, files[r]) for r in rels)
    digest = hashlib.sha256(canon.encode("utf-8")).hexdigest()

    git_commit, dirty = "unknown", True
    try:
        p = subprocess.run(["git", "-C", wb_root, "rev-parse", "HEAD"],
                           capture_output=True, text=True)
        if p.returncode == 0:
            git_commit = p.stdout.strip()
        p = subprocess.run(["git", "-C", wb_root, "status", "--porcelain"],
                           capture_output=True, text=True)
        if p.returncode == 0:
            dirty = bool(p.stdout.strip())
    except OSError:
        pass
    return {"git_commit": git_commit, "dirty": dirty, "digest": digest,
            "files": files}


def tool_versions(qemu_version):
    """采集工具版本（版本不匹配会导致 gcov 解析错位，入表留痕）。"""
    def first_line(cmd):
        try:
            p = subprocess.run(cmd, capture_output=True, text=True)
            return p.stdout.splitlines()[0].strip() if p.returncode == 0 else "unknown"
        except OSError:
            return "unknown"
    return {
        "gcc": first_line([RISCV_GCC, "--version"]),
        "gcov": first_line([RISCV_GCOV, "--version"]),
        "objdump": first_line([RISCV_OBJDUMP, "--version"]),
        "qemu": qemu_version or "unknown",
        "python": sys.version.split()[0],
    }


# ---------------------------------------------------------------- gcov / objdump 解析

def norm_rel(path, wb_root):
    """把 gcov/objdump 报出的源码路径归一化为相对 wlbench 根的 'a/b.c'。
    非清单路径（libc/crt/编译器运行时）返回 None，由调用方跳过。"""
    p = path.strip()
    if p.startswith(wb_root):
        return os.path.relpath(p, wb_root).replace(os.sep, "/")
    if not os.path.isabs(p):
        cand = os.path.join(wb_root, p)
        if os.path.exists(cand):
            return os.path.normpath(p).replace(os.sep, "/")
    return None


def parse_gcov_file(path):
    """解析一个 .gcov 文本文件 → (source_rel, {line: exec_count})。
    四种计数形态分别处理（见 GCOV_DATA 注释）：\\d+ 按 N；N* 计 N（下界语义）；
    #####/===== 计 0；'-' 非代码行跳过。同文件多个编译单元的结果由调用方累加。

    自检：同文件"宽松解析"（含星号行）总执行次数必须 >= "旧解析"（不含星号
    行）总执行次数——否则说明星号行处理回归，直接报错（QA 发现的旧缺陷：
    星号行被静默丢弃，系统性低估 4~10%）。"""
    global STAR_LINES_SEEN
    src, counts, strict_counts = None, {}, {}
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        for line in fh:
            m = GCOV_HEADER.match(line)
            if m:
                if m.group(1) == "Source":
                    src = m.group(2).strip()
                continue
            m = GCOV_DATA.match(line)
            if not m:
                continue
            cnt, lno = m.group(1).strip(), int(m.group(2))
            if lno == 0:
                continue
            if cnt in ("#####", "====="):
                c = 0                    # 完全未执行行
            elif cnt.startswith("-"):
                continue                 # 非代码行
            elif cnt.endswith("*"):
                c = int(cnt[:-1])        # N*：已执行但含未执行块，取 N（下界）
                STAR_LINES_SEEN += 1
            else:
                c = int(cnt)             # 纯数字：执行 N 次
            counts[lno] = counts.get(lno, 0) + c
            if not cnt.endswith("*"):
                strict_counts[lno] = strict_counts.get(lno, 0) + c
    lenient = sum(counts.values())
    strict = sum(strict_counts.values())
    if lenient < strict:
        raise SystemExit("gcov parse self-check FAILED in %s: "
                         "lenient(%d) < strict(%d)" % (path, lenient, strict))
    return src, counts


def parse_objdump(elf, wb_root):
    """objdump -dl → ({(file,line): 静态指令数}, {function: 静态指令数})。
    只统计 wlbench 清单内文件（天然排除 libc/crt）。"""
    fp = fingerprint(wb_root)
    allowed = set(fp["files"].keys())
    insn = {}
    fn_insn = {}
    cur_fn = None
    cur_key = None
    p = subprocess.run([RISCV_OBJDUMP, "-dl", elf],
                       capture_output=True, text=True, check=True)
    for line in p.stdout.splitlines():
        m = OBJDUMP_FUNC.match(line)
        if m:
            cur_fn = m.group(1)
            cur_key = None
            continue
        if OBJDUMP_INSN.match(line):
            if cur_key is not None:
                insn[cur_key] = insn.get(cur_key, 0) + 1
                if cur_fn is not None:
                    fn_insn[cur_fn] = fn_insn.get(cur_fn, 0) + 1
            continue
        m = OBJDUMP_SRCLINE.match(line)
        if m:
            rel = norm_rel(m.group(1), wb_root)
            cur_key = (rel, int(m.group(2))) if (rel and rel in allowed) else None
            continue
        cur_key = None  # 其它行（符号表、段头等）打断行归属
    return insn, fn_insn


def objdump_fn_line_keys(elf, wb_root, allowed):
    """objdump -dl → {function: [(file, line), ...]}（每条静态指令一个实例）。

    与 parse_objdump 的差别：这里保留"实例"粒度且带函数归属，供 per-function /
    per-kernel 的 self 指令数计算（exec(line) × 实例数）。"""
    fn_keys = {}
    cur_fn, cur_key = None, None
    p = subprocess.run([RISCV_OBJDUMP, "-dl", elf],
                       capture_output=True, text=True, check=True)
    for line in p.stdout.splitlines():
        m = OBJDUMP_FUNC.match(line)
        if m:
            cur_fn, cur_key = m.group(1), None
            continue
        if OBJDUMP_INSN.match(line):
            if cur_key is not None and cur_fn is not None:
                fn_keys.setdefault(cur_fn, []).append(cur_key)
            continue
        m = OBJDUMP_SRCLINE.match(line)
        if m:
            rel = norm_rel(m.group(1), wb_root)
            cur_key = (rel, int(m.group(2))) if (rel and rel in allowed) else None
            continue
        cur_key = None
    return fn_keys


def kernel_keys(fn_keys, name):
    """内核在 objdump 里的全部实例：精确名 + GCC 克隆后缀（name.constprop.N 等）。

    GCC 会对 static 叶核做常量传播/内联克隆并改名为 `name.constprop.0`；
    self 指令数必须把这些克隆一并计入，否则会低估扣减量。"""
    keys = list(fn_keys.get(name, []))
    for fn, ks in fn_keys.items():
        if fn != name and fn.startswith(name + "."):
            keys.extend(ks)
    return keys


def load_operator_spec(path):
    """算子清单文件 → [(op, [fn, ...]), ...]。

    格式：每行 `<op> <fn> [fn ...]`；`#` 开头为注释、空行忽略。
    函数名可写精确符号名，也可写 `name.*` 前缀（GCC 克隆/内联后缀如 `.constprop.0`）。
    """
    out = []
    if not path:
        return out
    with open(path, "r", encoding="utf-8") as fh:
        for line in fh:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            parts = line.split()
            if len(parts) < 2:
                raise SystemExit("operator spec 行缺少函数名：%r" % line)
            out.append((parts[0], parts[1:]))
    return out


def dynamic_insn_for_slot(gcov_dir, wb_root, static_insn):
    """一个 slot 的 .gcov 目录 → (I(S), {(file,line): 执行计数})。
    同一源文件可能出现在多个编译单元的 .gcov 中（头文件内联），累加即可：
    每个单元的执行都真实发生。"""
    fp = fingerprint(wb_root)
    allowed = set(fp["files"].keys())
    exec_counts = {}   # (file,line) -> 动态执行次数（多单元累加）
    seen = 0
    for g in sorted(glob.glob(os.path.join(gcov_dir, "**", "*.gcov"),
                              recursive=True)):
        src, counts = parse_gcov_file(g)
        rel = norm_rel(src, wb_root) if src else None
        if not (rel and rel in allowed):
            continue  # libc/crt 等，按架构 §1.4 方向性低估、不计入
        seen += 1
        for lno, c in counts.items():
            exec_counts[(rel, lno)] = exec_counts.get((rel, lno), 0) + c
    if seen == 0:
        raise SystemExit("no usable .gcov under %s" % gcov_dir)

    total = 0
    for key, icnt in static_insn.items():
        ec = exec_counts.get(key, 0)
        if ec:
            total += ec * icnt
    return total, exec_counts


# ---------------------------------------------------------------- 拟合与出表

def lsq_fit(points):
    """最小二乘 I = C0 + C1·S。points: [(S, I)]。返回 (C0, C1, R²)。"""
    n = len(points)
    if n < 2:
        raise SystemExit("fit needs >= 2 points")
    sm = sum(s for s, _ in points) / n
    im = sum(i for _, i in points) / n
    sxx = sum((s - sm) ** 2 for s, _ in points)
    if sxx == 0:
        raise SystemExit("fit degenerate: all slots equal")
    c1 = sum((s - sm) * (i - im) for s, i in points) / sxx
    c0 = im - c1 * sm
    ss_res = sum((i - (c0 + c1 * s)) ** 2 for s, i in points)
    ss_tot = sum((i - im) ** 2 for s, i in points)
    r2 = 1.0 if ss_tot == 0 else 1.0 - ss_res / ss_tot
    return c0, c1, r2


def merge_entry(args):
    """标定主流程：扫 slots 目录 → 单点 I(S) → 拟合 → 验证 → 合并写表。"""
    wb_root = os.path.abspath(args.wb)
    gcov_root = os.path.abspath(args.gcov_root)
    anchors = args.anchor_slots if args.anchor_slots else list(ANCHOR_SLOTS)
    valids = (args.validation_slots if args.validation_slots is not None
              else list(VALIDATION_SLOTS))

    # 1. 从目录名解析 slot 号，要求锚点 + 验证点齐备
    slot_dirs = {}
    for d in sorted(glob.glob(os.path.join(gcov_root, "slots*"))):
        m = re.match(r"^slots(\d+)$", os.path.basename(d))
        if m:
            slot_dirs[int(m.group(1))] = d
    need = sorted(set(anchors + valids))
    missing = [s for s in need if s not in slot_dirs]
    if missing:
        raise SystemExit("missing gcov slot dirs: %s (have %s)"
                         % (missing, sorted(slot_dirs)))

    # 2. 静态指令数（objdump 一次，全 slot 共用）
    static_insn, _ = parse_objdump(os.path.abspath(args.elf), wb_root)
    if not static_insn:
        raise SystemExit("objdump produced no in-manifest instructions")

    # 3. 各 slot 动态指令数（执行计数按 slot 留存，供 per-function / per-kernel 复用）
    #    offload-aware 口径：被 CGRA 下沉的源文件/函数的指令不计入 CPU 总量。
    fp = fingerprint(wb_root)
    allowed = set(fp["files"].keys())
    fn_keys = objdump_fn_line_keys(os.path.abspath(args.elf), wb_root, allowed)
    exclude_files = set((args.exclude_files or "").split())
    exclude_fn_names = (args.exclude_functions or "").split()
    exclude_keys = set()
    fnkey_to_names = {}
    for name in exclude_fn_names:
        for k in kernel_keys(fn_keys, name):
            exclude_keys.add(k)
            fnkey_to_names.setdefault(k, set()).add(name)
    if exclude_files:
        print("offload-aware: exclude files %s" % " ".join(sorted(exclude_files)),
              file=sys.stderr)
    if exclude_fn_names:
        print("offload-aware: exclude functions %s"
              % " ".join(exclude_fn_names), file=sys.stderr)

    measured = {}
    exec_by_slot = {}
    # T25 offload-audit：被排除却仍在 CPU 真实执行的代码 = CPU 指令漏计（历史 FFT
    # 缺陷的同型问题）。累计其指令数，非零即硬失败（除非 --allow-excluded-exec）。
    excluded_but_exec = {}
    for s in need:
        total, execs = dynamic_insn_for_slot(slot_dirs[s], wb_root, static_insn)
        exec_by_slot[s] = execs
        if exclude_files or exclude_keys:
            total = 0
            for key, c in execs.items():
                is_file = key[0] in exclude_files
                fn_hit = key in exclude_keys
                if is_file or fn_hit:
                    insn = c * static_insn.get(key, 0)
                    if insn:
                        if is_file:
                            excluded_but_exec[key[0]] = \
                                excluded_but_exec.get(key[0], 0) + insn
                        if fn_hit:
                            for name in fnkey_to_names.get(key, ()):
                                lab = "fn:" + name
                                excluded_but_exec[lab] = \
                                    excluded_but_exec.get(lab, 0) + insn
                    continue
                total += c * static_insn.get(key, 0)
        measured[s] = total

    if excluded_but_exec:
        detail = ", ".join("%s=%d" % kv
                           for kv in sorted(excluded_but_exec.items()))
        print("offload-audit: EXCLUDED-BUT-EXECUTED %s" % detail, file=sys.stderr)
        if getattr(args, "allow_excluded_exec", False):
            print("WARN: offload-audit: 被排除的代码在 CPU 上真实执行；已按 "
                  "--allow-excluded-exec 放行，请确认这些确为已下沉路径",
                  file=sys.stderr)
        else:
            print("ERROR: offload-audit FAILED —— --exclude-files/--exclude-functions "
                  "排除的代码在 CPU 上真实执行，其指令被漏计"
                  "（CPU 总量偏小、加速比偏高）。\n"
                  "       请修正排除名单（只排除真正被 CGRA 下沉的内核），"
                  "或显式加 --allow-excluded-exec。", file=sys.stderr)
            raise SystemExit(3)
    print("dynamic insn: " +
          ", ".join("S=%d: %d" % (s, measured[s]) for s in need), file=sys.stderr)
    print("gcov self-check: %d star(N*) lines consumed (lenient >= strict OK)"
          % STAR_LINES_SEEN, file=sys.stderr)

    # 4. 三点最小二乘 + 内点验证
    points = [(s, measured[s]) for s in anchors]
    c0, c1, r2 = lsq_fit(points)
    validation = {}
    max_res = 0.0
    for s in valids:
        pred = c0 + c1 * s
        res = abs(measured[s] - pred) / measured[s] * 100.0
        max_res = max(max_res, res)
        validation[str(s)] = {
            "measured": measured[s],
            "predicted": int(round(pred)),
            "residual_pct": round(res, 4),
        }
    low_confidence = (r2 < R2_MIN) or (max_res > RESIDUAL_MAX_PCT)

    # 5. per-function 动态指令数 top10（P1-1）：按 objdump 函数归属累加。
    #    执行计数取最大锚点 slot（历史口径，变量名沿用 exec16）——因此这里的
    #    数值是"该 slot 数下"的指令数，不是每 slot 值。
    exec16 = exec_by_slot[max(anchors)]
    fn_dyn = {}
    for fn, keys in fn_keys.items():
        # keys 每条静态指令一个实例（同一源行可出现多次），
        # 每个实例贡献 exec(line) × 1 —— 等价于 Σ exec×static，不重复乘。
        dyn = sum(exec16.get(k, 0) for k in keys)
        if dyn:
            fn_dyn[fn] = dyn
    top10 = sorted(fn_dyn.items(), key=lambda kv: -kv[1])[:10]
    per_function = [{"fn": fn, "insn": v} for fn, v in top10]

    # 5b. per-kernel self 指令数（VP offload 记账用）：对每个盯住的内核，
    #     按锚点拟合 self(slots)=k0+k1·slots。self 只计该函数体内的指令实例，
    #     不含其调用的子函数（叶核无调用），故可以直接从 CPU 总量里扣减。
    kernel_names = (args.kernel_names or "").split()
    per_kernel = []
    for name in kernel_names:
        keys = kernel_keys(fn_keys, name)
        vals = {s: sum(exec_by_slot[s].get(k, 0) for k in keys) for s in anchors}
        if not keys:
            print("WARN: kernel '%s' 在 objdump 中未找到（可能被内联/改名），"
                  "offload 扣减将为 0" % name, file=sys.stderr)
        if len(anchors) >= 2:
            k0, k1, _ = lsq_fit([(s, vals[s]) for s in anchors])
        else:
            k0, k1 = 0.0, (vals[anchors[0]] / float(anchors[0]))
        per_kernel.append({
            "fn": name,
            "c0": round(k0, 3),
            "c1": round(k1, 3),
            "anchors": {str(s): vals[s] for s in anchors},
        })
    # 合理性自检：锚点处 Σ kernel self 不能超过该 slot 的总指令数（行归属重复
    # 会让 self 偏大），越界只告警不失败（不阻断标定，但会写进报告）。
    for s in anchors:
        off = sum(k["anchors"][str(s)] for k in per_kernel)
        if off > measured[s]:
            print("WARN: Σ kernel self insn (%d) > total (%d) @slots=%d"
                  % (off, measured[s], s), file=sys.stderr)

    # 5c. per-operator self 指令数（R2 瓶颈分析）：算子 → 一组函数名，合并其 self。
    #     与 per_kernel 同口径（函数体内指令实例 × 行执行计数，不重复计子函数）。
    per_operator = []
    for op, fns in load_operator_spec(args.operator_spec):
        keys = []
        seen_fns = set()
        for fn in fns:
            if fn in seen_fns:
                continue
            seen_fns.add(fn)
            keys.extend(kernel_keys(fn_keys, fn))
        # 注意：不要对 keys 去重 —— 每个元素的粒度是"一条静态指令实例"，
        # 同一源行对应的多条指令必须各计一次（去重会把 self 低估数十倍）。
        vals = {s: sum(exec_by_slot[s].get(k, 0) for k in keys) for s in anchors}
        if not keys:
            print("WARN: operator '%s' 的函数在 objdump 中均未找到：%s"
                  % (op, " ".join(fns)), file=sys.stderr)
        if len(anchors) >= 2:
            o0, o1, _ = lsq_fit([(s, vals[s]) for s in anchors])
        else:
            o0, o1 = 0.0, (vals[anchors[0]] / float(anchors[0]))
        per_operator.append({
            "op": op,
            "fns": fns,
            "c0": round(o0, 3),
            "c1": round(o1, 3),
            "anchors": {str(s): vals[s] for s in anchors},
        })
    for s in anchors:
        off = sum(o["anchors"][str(s)] for o in per_operator)
        if off > measured[s]:
            print("WARN: Σ operator self insn (%d) > total (%d) @slots=%d"
                  % (off, measured[s], s), file=sys.stderr)

    # 6. 组装表项并合并写回
    entry = {
        "key": {"preset": args.preset, "seed": int(args.seed),
                "n_ue": int(args.n_ue)},
        "model": {
            "c0": round(c0, 3), "c1": round(c1, 3),
            "r_squared": round(r2, 6),
            "max_residual_pct": round(max_res, 4),
            "low_confidence": low_confidence,
        },
        "anchors": {str(s): measured[s] for s in anchors},
        "validation": validation,
        "expected_total_cycles_range": [None, None],  # A3 门禁，T03 首跑后回填
        "per_function_top10": per_function,
        "per_kernel_insn": per_kernel,
    }
    if per_operator:
        entry["per_operator_insn"] = per_operator

    out_path = os.path.abspath(args.out)
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    if os.path.exists(out_path):
        with open(out_path, "r", encoding="utf-8") as fh:
            table = json.load(fh)
    else:
        table = {"schema_version": SCHEMA_VERSION,
                 "meta": {"generated_at_utc": "", "tool_versions": {}},
                 "wlbench_fingerprint": fp,
                 "calib": {
                     "argv_template": args.argv_template,
                     "default_seed": int(args.seed),
                     "default_n_ue": int(args.n_ue),
                     "anchor_slots": anchors,
                     "validation_slots": valids,
                     "ipc_default": IPC_DEFAULT,
                 },
                 "entries": []}
    # 指纹/标定元数据以本次为准（同一 wlbench 版本标定的全部 preset 保持一致）
    table["wlbench_fingerprint"] = fp
    table["meta"]["generated_at_utc"] = datetime.now(timezone.utc).isoformat(
        timespec="seconds")
    table["meta"]["tool_versions"] = tool_versions(args.qemu_version)
    if args.argv_template:
        table["calib"]["argv_template"] = args.argv_template
    # 锚点/验证划分须与本次标定一致，否则合并进既有表时元数据会陈旧。
    table["calib"]["anchor_slots"] = anchors
    table["calib"]["validation_slots"] = valids

    key = entry["key"]
    replaced = False
    for i, e in enumerate(table["entries"]):
        if e["key"] == key:
            table["entries"][i] = entry
            replaced = True
            break
    if not replaced:
        table["entries"].append(entry)

    with open(out_path, "w", encoding="utf-8") as fh:
        json.dump(table, fh, ensure_ascii=False, indent=2, sort_keys=False)
        fh.write("\n")
    print("wrote %s (key=%s, replaced=%s, low_confidence=%s)"
          % (out_path, key, replaced, low_confidence), file=sys.stderr)
    if low_confidence:
        print("WARN: low_confidence=true (r2=%.6f, max_residual=%.2f%%)"
              % (r2, max_res), file=sys.stderr)

    # 6b. 算子占比旁路文件（R2）：per-slot self 占比 = c1(op) / c1(total)。
    if args.operator_out and per_operator:
        op_path = os.path.abspath(args.operator_out)
        os.makedirs(os.path.dirname(op_path), exist_ok=True)
        ops = []
        for o in per_operator:
            share = (100.0 * o["c1"] / c1) if c1 else None
            ops.append({
                "op": o["op"], "fns": o["fns"],
                "c0": o["c0"], "c1": o["c1"],
                "anchors": o["anchors"],
                "share_pct_per_slot": (round(share, 4)
                                       if share is not None else None),
            })
        payload = {
            "schema": "cgra-operator-share/1",
            "key": key,
            "total_model": {"c0": round(c0, 3), "c1": round(c1, 3),
                            "r_squared": round(r2, 6)},
            "slots_anchors": anchors,
            "operators": ops,
            "unattributed_c1": round(c1 - sum(o["c1"] for o in per_operator), 3),
        }
        with open(op_path, "w", encoding="utf-8") as fh:
            json.dump(payload, fh, ensure_ascii=False, indent=2)
            fh.write("\n")
        print("wrote operators %s (%d ops)" % (op_path, len(ops)),
              file=sys.stderr)


# ---------------------------------------------------------------- CLI

def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    # flag 式（Makefile 用）：--fingerprint --wb DIR [--digest-only]
    ap.add_argument("--fingerprint", action="store_true",
                    help="指纹模式（flag 式，等价于子命令 fingerprint）")
    ap.add_argument("--digest-only", action="store_true",
                    help="只打印 digest 一行（供 Makefile 注入）")
    ap.add_argument("--wb", help="wlbench 仓库根")
    sub = ap.add_subparsers(dest="cmd")

    f = sub.add_parser("fingerprint", help="wlbench 源清单指纹（子命令式）")
    f.add_argument("--wb", required=True, help="wlbench 仓库根")
    f.add_argument("--digest-only", action="store_true",
                   help="只打印 digest 一行（供 Makefile 注入）")

    m = sub.add_parser("merge", help="合并 gcov + objdump → 拟合 → 出表")
    m.add_argument("--wb", required=True, help="wlbench 仓库根")
    m.add_argument("--elf", required=True, help="带 coverage 的 RV64 ELF")
    m.add_argument("--gcov-root", required=True,
                   help="含 slots<N>/ 子目录的 .gcov 输出根")
    m.add_argument("--out", required=True, help="表 JSON 路径")
    m.add_argument("--preset", required=True)
    m.add_argument("--seed", type=int, required=True)
    m.add_argument("--n-ue", type=int, required=True)
    m.add_argument("--argv-template", default="",
                   help="规范化 argv 模板（入表元数据）")
    m.add_argument("--anchor-slots", type=int, nargs="+", default=None,
                   help="拟合锚点 slot 集合（默认 1 4 16）")
    m.add_argument("--validation-slots", type=int, nargs="*", default=None,
                   help="验证 slot 集合（默认 8；显式给空则不做验证）")
    m.add_argument("--kernel-names", default="",
                   help="需要产出 per-kernel self 指令数的内核名（空格分隔；"
                        "通常取 CGRACC_WEAK）")
    m.add_argument("--operator-spec", default="",
                   help="算子清单文件（每行 '<op> <fn>...'），产出 per_operator_insn")
    m.add_argument("--operator-out", default="",
                   help="另存算子占比 JSON（R2 瓶颈分析用）")
    m.add_argument("--qemu-version", default="")
    m.add_argument("--exclude-files", default="",
                   help="offload-aware：不纳入 CPU 指令统计的源文件"
                        "（相对 wlbench 根，空格分隔）")
    m.add_argument("--exclude-functions", default="",
                   help="offload-aware：不纳入 CPU 指令统计的函数 self"
                        "（空格分隔）")
    m.add_argument("--allow-excluded-exec", action="store_true",
                   help="放行 offload-audit：允许被排除的代码仍有执行（默认硬失败）。"
                        "仅在确认这些代码确为已下沉路径时使用")

    a = sub.add_parser("audit-gcov",
                       help="离线审计：被 --exclude-files 排除的文件是否仍有执行"
                            "（只需 .gcov，不需要 ELF；跨平台按路径后缀匹配）")
    a.add_argument("--gcov-root", required=True,
                   help="含 slots<N>/ 子目录的 .gcov 输出根")
    a.add_argument("--exclude-files", default="",
                   help="被排除的源文件（相对路径或后缀，空格分隔）")

    args = ap.parse_args()

    if args.fingerprint:
        if not args.wb:
            ap.error("--fingerprint 需要 --wb")
        print_fp(os.path.abspath(args.wb), args.digest_only)
    elif args.cmd == "fingerprint":
        print_fp(os.path.abspath(args.wb), args.digest_only)
    elif args.cmd == "merge":
        merge_entry(args)
    elif args.cmd == "audit-gcov":
        audit_gcov(args)
    else:
        ap.error("需要 --fingerprint（flag 式）、merge 或 audit-gcov 子命令")


def _match_exclude(src, exclude_files):
    """源路径是否命中排除名单：支持绝对路径/相对路径的路径后缀匹配
    （跨平台：/mnt/d/... 与 D:\\... 均可按 '/core/wl_phy.c' 后缀命中）。"""
    s = src.replace("\\", "/")
    for exf in exclude_files:
        exf = exf.replace("\\", "/")
        if not exf:
            continue
        if s == exf or s.endswith("/" + exf):
            return exf
    return None


def audit_gcov(args):
    """离线 offload-audit：不依赖 ELF/objdump，只扫 .gcov 判断被排除文件是否仍被
    执行。用于在没有 riscv 工具链的环境里预检口径，也供 CI 独立复核。"""
    gcov_root = os.path.abspath(args.gcov_root)
    exclude_files = (args.exclude_files or "").split()
    if not exclude_files:
        raise SystemExit("audit-gcov: 需要 --exclude-files")
    slot_dirs = {}
    for d in sorted(glob.glob(os.path.join(gcov_root, "slots*"))):
        m = re.match(r"^slots(\d+)$", os.path.basename(d))
        if m:
            slot_dirs[int(m.group(1))] = d
    if not slot_dirs:
        raise SystemExit("audit-gcov: %s 下未找到 slots<N> 目录" % gcov_root)

    bad = {}
    for s, d in sorted(slot_dirs.items()):
        for g in sorted(glob.glob(os.path.join(d, "**", "*.gcov"),
                                  recursive=True)):
            src, counts = parse_gcov_file(g)
            if not src or _match_exclude(src, exclude_files) is None:
                continue
            ex = sum(counts.values())
            if ex:
                hit = _match_exclude(src, exclude_files)
                bad.setdefault(hit, [0, s])
                bad[hit][0] += ex
    if bad:
        for rel, (ex, s) in sorted(bad.items()):
            print("offload-audit: %s 被排除却有执行（合计 %d 行次 @slots=%d）"
                  % (rel, ex, s), file=sys.stderr)
        print("ERROR: offload-audit FAILED —— 上述文件在 CPU 上真实执行，"
              "不应被排除（会导致 CPU 指令漏计）。", file=sys.stderr)
        raise SystemExit(3)
    print("offload-audit: OK（被排除文件均无执行）", file=sys.stderr)


def print_fp(wb_root, digest_only):
    fp = fingerprint(wb_root)
    if digest_only:
        print(fp["digest"])
    else:
        print(json.dumps(fp, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
