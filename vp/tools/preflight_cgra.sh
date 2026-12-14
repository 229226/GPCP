#!/usr/bin/env bash
# CGRA/VP 构建前置自检（contract C-PREFLIGHT@1）。
#
# 三项检查：架构一致性、calib 源指纹一致、build 目录干净重建签名一致。
# 全部通过 exit 0；任一检查失败 exit 1（所有失败项合并报告 + 修复命令）；
# 参数/必需文件错误 exit 2。除 <build>/.cgra_preflight.sig 外不写盘。
#
# 选项（均可由同名大写环境变量提供，命令行优先）：
#   --wb DIR            wlbench 根（必需）                WB
#   --arch NAME         目标架构（默认 gpcp_4x4）          ARCH
#   --root DIR          仓库根（默认由脚本位置推导 ../..）  ROOT
#   --calib FILE        calib 表（默认 $ROOT/vp/calib/cpu_insn_table.json）CALIB
#   --build DIR         VP build 目录（默认 $ROOT/vp/build）BUILD
#   --config-mk FILE    含 -D VP_* 覆盖的 make 片段         CONFIG_MK
#   --allow-dirty-build 构建签名失配降级 WARN（同 PREFLIGHT_ALLOW_DIRTY=1）

set -u
set -o pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
DEFAULT_ROOT=$(cd "$SCRIPT_DIR/../.." && pwd)

WB=${WB:-}
ARCH=${ARCH:-gpcp_4x4}
ROOT=${ROOT:-$DEFAULT_ROOT}
CALIB=${CALIB:-}
BUILD=${BUILD:-}
CONFIG_MK=${CONFIG_MK:-}
ALLOW_DIRTY=${PREFLIGHT_ALLOW_DIRTY:-0}
PYTHON=${PYTHON:-python3}

usage() {
    cat <<EOF
用法: bash $0 --wb <wlbench根> [选项]

  --wb DIR             wlbench 根（必需）
  --arch NAME          目标架构名（默认 gpcp_4x4）
  --root DIR           仓库根（默认脚本所在目录的 ../..）
  --calib FILE         calib 表（默认 \$ROOT/vp/calib/cpu_insn_table.json）
  --build DIR          VP build 目录（默认 \$ROOT/vp/build）
  --config-mk FILE     含 -D VP_* 覆盖的 make 片段（可选）
  --allow-dirty-build  构建签名失配只 WARN，不改变退出码
  -h, --help           打印本帮助

退出码: 0 全部通过；1 检查失败；2 参数/必需文件错误。
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --wb|--arch|--root|--calib|--build|--config-mk)
            if [ $# -lt 2 ]; then
                echo "[preflight] FAIL: 选项 $1 缺少参数" >&2
                exit 2
            fi
            case "$1" in
                --wb) WB=$2 ;;
                --arch) ARCH=$2 ;;
                --root) ROOT=$2 ;;
                --calib) CALIB=$2 ;;
                --build) BUILD=$2 ;;
                --config-mk) CONFIG_MK=$2 ;;
            esac
            shift 2
            ;;
        --allow-dirty-build)
            ALLOW_DIRTY=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "[preflight] FAIL: 未知选项 '$1'" >&2
            usage >&2
            exit 2
            ;;
    esac
done

if [ -z "$WB" ]; then
    echo "[preflight] FAIL: 缺少必需选项 --wb（wlbench 根）" >&2
    usage >&2
    exit 2
fi
if [ ! -d "$WB" ]; then
    echo "[preflight] FAIL: --wb 目录不存在: $WB" >&2
    exit 2
fi
WB=$(cd "$WB" && pwd)

if [ ! -d "$ROOT" ]; then
    echo "[preflight] FAIL: --root 目录不存在: $ROOT" >&2
    exit 2
fi
ROOT=$(cd "$ROOT" && pwd)
VP_DIR="$ROOT/vp"

CALIB=${CALIB:-$VP_DIR/calib/cpu_insn_table.json}
BUILD=${BUILD:-$VP_DIR/build}

if ! command -v "$PYTHON" >/dev/null 2>&1; then
    echo "[preflight] FAIL: 找不到 python3（可用 PYTHON 环境变量指定解释器）" >&2
    exit 2
fi

FAILS=()

# ---- 检查 1：架构一致性 --------------------------------------------------
out=$(PF_ROOT="$ROOT" PF_ARCH="$ARCH" PF_CONFIG_MK="$CONFIG_MK" "$PYTHON" - <<'PY'
import os
import re
import sys

root = os.environ["PF_ROOT"]
arch = os.environ["PF_ARCH"]
config_mk = os.environ["PF_CONFIG_MK"]
model = os.path.join(root, "GPCP_RTL", "compiler", "targets", arch, "model.yaml")
vp_cfg = os.path.join(root, "vp", "include", "vp_config.h")

if not os.path.isfile(model):
    print("[preflight] FAIL: 架构模型不存在: %s（--arch '%s' 是否正确？）" % (model, arch))
    sys.exit(1)


def parse_yaml_subset(path):
    """只取缩进 map 的标量叶子：足够读取 model.yaml 中被校验的字段。"""
    tree = {}
    stack = [(-1, tree)]
    with open(path, encoding="utf-8", errors="replace") as fh:
        for raw in fh:
            line = raw.split("#", 1)[0].rstrip()
            if not line.strip():
                continue
            indent = len(line) - len(line.lstrip(" "))
            key, sep, val = line.strip().partition(":")
            if not sep:
                continue
            while stack and indent <= stack[-1][0]:
                stack.pop()
            parent = stack[-1][1]
            if val.strip():
                parent[key] = val.strip()
            else:
                child = {}
                parent[key] = child
                stack.append((indent, child))
    return tree


def lookup(tree, *path):
    cur = tree
    for key in path:
        if not isinstance(cur, dict) or key not in cur:
            return None
        cur = cur[key]
    return cur


def as_int(value, what):
    try:
        return int(str(value).strip())
    except (TypeError, ValueError):
        print("[preflight] FAIL: model.yaml 字段 %s 缺失或非整数（取到 %r）" % (what, value))
        sys.exit(1)


# 有效值 = vp_config.h 默认值（文件不可读时用契约给定默认）叠加 --config-mk 覆盖
effective = {
    "VP_NPES": 16,
    "VP_NCOLS": 4,
    "VP_REGS": 16,
    "VP_IMEM_WORDS": 32768,
    "VP_SPAD_WORDS": 4096,
    "VP_SPAD_BANKS": 128,
}
if os.path.isfile(vp_cfg):
    define_re = re.compile(
        r"^\s*#\s*define\s+(VP_(?:NPES|NCOLS|REGS|IMEM_WORDS|SPAD_WORDS|SPAD_BANKS))"
        r"\s+(\d+)\s*$"
    )
    with open(vp_cfg, encoding="utf-8", errors="replace") as fh:
        for raw in fh:
            m = define_re.match(raw)
            if m:
                effective[m.group(1)] = int(m.group(2))

if config_mk and os.path.isfile(config_mk):
    with open(config_mk, encoding="utf-8", errors="replace") as fh:
        text = fh.read()
    # 同名宏以文件中最后一次出现为准
    override_re = re.compile(
        r"-D\s*(VP_(?:NPES|NCOLS|REGS|IMEM_WORDS|SPAD_WORDS|SPAD_BANKS))\s*=\s*(\d+)"
    )
    for m in override_re.finditer(text):
        effective[m.group(1)] = int(m.group(2))

tree = parse_yaml_subset(model)
units = as_int(lookup(tree, "compute", "units"), "compute.units")
regs = as_int(lookup(tree, "compute", "registers"), "compute.registers")
max_cycles = as_int(lookup(tree, "time_model", "max_run_cycles"), "time_model.max_run_cycles")
spad_banks = as_int(lookup(tree, "store", "spaces", "spad", "banks"),
                    "store.spaces.spad.banks")
spad_wpb = as_int(lookup(tree, "store", "spaces", "spad", "words_per_bank"),
                  "store.spaces.spad.words_per_bank")
spad_pages = as_int(lookup(tree, "store", "spaces", "spad", "pages"),
                    "store.spaces.spad.pages")

eff_npes = effective["VP_NPES"]
eff_ncols = effective["VP_NCOLS"]
eff_regs = effective["VP_REGS"]
eff_imem = effective["VP_IMEM_WORDS"]
eff_spad = effective["VP_SPAD_WORDS"]
eff_spad_banks = effective["VP_SPAD_BANKS"]

problems = []
if eff_npes <= 0:
    problems.append("有效 VP_NPES=%d 非法（检查 --config-mk 里的 -DVP_NPES）" % eff_npes)
if eff_spad_banks <= 0:
    problems.append("有效 VP_SPAD_BANKS=%d 非法（检查 --config-mk 里的 -DVP_SPAD_BANKS）" % eff_spad_banks)

if eff_npes != units:
    problems.append(
        "PE 数不一致: 有效 VP_NPES=%d, model.yaml compute.units=%d"
        "（对齐 --config-mk 的 -DVP_NPES，或确认 --arch %s 是否正确）"
        % (eff_npes, units, arch)
    )
elif eff_npes > 0 and eff_imem // eff_npes != max_cycles:
    problems.append(
        "IMEM 容量不一致: 有效 VP_IMEM_WORDS/VP_NPES=%d/%d=%d, "
        "model.yaml time_model.max_run_cycles=%d"
        "（对齐 --config-mk 的 -DVP_IMEM_WORDS 或 -DVP_NPES）"
        % (eff_imem, eff_npes, eff_imem // eff_npes, max_cycles)
    )

spad_total = spad_banks * spad_wpb * spad_pages
if eff_spad != spad_total:
    problems.append(
        "SPAD 容量不一致: 有效 VP_SPAD_WORDS=%d, "
        "model.yaml spad.banks*words_per_bank*pages=%d*%d*%d=%d"
        "（对齐 --config-mk 的 -DVP_SPAD_WORDS）"
        % (eff_spad, spad_banks, spad_wpb, spad_pages, spad_total)
    )
if eff_spad_banks > 0 and eff_spad // eff_spad_banks != spad_wpb:
    problems.append(
        "SPAD 每 bank 字数不一致: 有效 VP_SPAD_WORDS/VP_SPAD_BANKS=%d/%d=%d, "
        "model.yaml spad.words_per_bank=%d（同时对齐 -DVP_SPAD_WORDS 与 -DVP_SPAD_BANKS）"
        % (eff_spad, eff_spad_banks, eff_spad // eff_spad_banks, spad_wpb)
    )
if eff_regs != regs:
    problems.append(
        "寄存器数不一致: 有效 VP_REGS=%d, model.yaml compute.registers=%d"
        "（对齐 --config-mk 的 -DVP_REGS）" % (eff_regs, regs)
    )

if problems:
    for p in problems:
        print("[preflight] FAIL: 架构一致性: " + p)
    sys.exit(1)

print("[preflight] OK: 架构一致: arch=%s PEs=%d(%dx%d) REGS=%d IMEM_WORDS=%d "
      "SPAD_WORDS=%d SPAD_BANKS=%d vs model.yaml units=%d registers=%d max_run_cycles=%d"
      % (arch, eff_npes, eff_ncols, eff_npes // eff_ncols if eff_ncols else 0, eff_regs,
         eff_imem, eff_spad, eff_spad_banks, units, regs, max_cycles))
PY
)
rc=$?
if [ $rc -ne 0 ]; then
    FAILS+=("$out")
else
    printf '%s\n' "$out"
fi

# ---- 检查 2：calib 源指纹一致 --------------------------------------------
CALIB_HINT="make -C $VP_DIR calibrate WB=$WB CALIB_TABLE=$CALIB"
if [ ! -f "$CALIB" ]; then
    FAILS+=("[preflight] FAIL: calib 表不存在: $CALIB（先重标定: $CALIB_HINT）")
else
    cur=$( "$PYTHON" "$VP_DIR/tools/gcda2insn.py" --fingerprint --wb "$WB" --digest-only 2>&1 )
    rc=$?
    if [ $rc -ne 0 ]; then
        FAILS+=("[preflight] FAIL: 计算 wlbench 源指纹失败（gcda2insn.py 退出码 $rc）: $cur")
    else
        cur=$(printf '%s\n' "$cur" | tr -d '\r' | tail -n 1 | tr -d ' \t')
        exp=$( "$PYTHON" - "$CALIB" "$CALIB_HINT" <<'PY'
import json
import sys

path, hint = sys.argv[1], sys.argv[2]
try:
    with open(path, encoding="utf-8") as fh:
        digest = json.load(fh)["wlbench_fingerprint"]["digest"]
except (OSError, ValueError, KeyError, TypeError) as exc:
    print("[preflight] FAIL: calib 表缺少 wlbench_fingerprint.digest: %s（%s；先重标定: %s）"
          % (path, exc, hint))
    sys.exit(1)
print(digest)
PY
        )
        rc=$?
        if [ $rc -ne 0 ]; then
            FAILS+=("$exp")
        elif [ "$cur" != "$exp" ]; then
            FAILS+=("[preflight] FAIL: calib 指纹失配: wlbench_cgra 当前 digest=$cur,"\
                    " $CALIB 内 digest=$exp（先重标定: $CALIB_HINT）")
        else
            echo "[preflight] OK: calib 指纹一致（digest=$cur）"
        fi
    fi
fi

# ---- 检查 3：build 目录干净重建签名 --------------------------------------
out=$(PF_BUILD="$BUILD" PF_ARCH="$ARCH" PF_CONFIG_MK="$CONFIG_MK" \
      PF_VP_DIR="$VP_DIR" PF_ROOT="$ROOT" PF_ALLOW_DIRTY="$ALLOW_DIRTY" \
      PF_SIG_WRITE="$([ ${#FAILS[@]} -eq 0 ] && echo 1 || echo 0)" \
      "$PYTHON" - <<'PY'
import hashlib
import os
import sys

build = os.environ["PF_BUILD"]
arch = os.environ["PF_ARCH"]
root = os.environ["PF_ROOT"]
vp_dir = os.environ["PF_VP_DIR"]
config_mk = os.environ["PF_CONFIG_MK"]
allow_dirty = os.environ.get("PF_ALLOW_DIRTY", "0") == "1"
write_sig = os.environ.get("PF_SIG_WRITE", "0") == "1"

sig_path = os.path.join(build, ".cgra_preflight.sig")
obj = os.path.join(build, "gpcp_vp.o")
model = os.path.join(root, "GPCP_RTL", "compiler", "targets", arch, "model.yaml")
vp_cfg = os.path.join(root, "vp", "include", "vp_config.h")


def read_bytes(path):
    try:
        with open(path, "rb") as fh:
            return fh.read()
    except OSError:
        return b""


h = hashlib.sha256()
h.update(arch.encode("utf-8") + b"\n")
h.update(read_bytes(config_mk) + b"\n")
h.update(read_bytes(vp_cfg) + b"\n")
h.update(read_bytes(model) + b"\n")
sig = h.hexdigest()

if os.path.isfile(obj):
    prev = ""
    try:
        with open(sig_path, encoding="utf-8") as fh:
            prev = fh.read().strip()
    except OSError:
        prev = ""
    if prev != sig:
        if not allow_dirty:
            print("[preflight] FAIL: 构建对象已过期: %s 的签名 %s 与当前配置 %s 不一致"
                  "（执行 make -C %s clean 后重建，或确认 --arch/--config-mk 未变）"
                  % (obj, prev or "<无签名>", sig, vp_dir))
            sys.exit(1)
        print("[preflight] WARN: 构建对象签名已变: %s 当前 %s != 记录 %s"
              "（已按 --allow-dirty-build 降级）" % (obj, sig, prev or "<无签名>"))

if write_sig:
    try:
        os.makedirs(build, exist_ok=True)
        existing = ""
        try:
            with open(sig_path, encoding="utf-8") as fh:
                existing = fh.read().strip()
        except OSError:
            existing = ""
        # 同值不重写，保持幂等且不刷新 mtime
        if existing != sig:
            with open(sig_path, "w", encoding="utf-8") as fh:
                fh.write(sig + "\n")
    except OSError as exc:
        print("[preflight] FAIL: 无法写入签名文件 %s: %s" % (sig_path, exc))
        sys.exit(1)

if not os.path.isfile(obj):
    print("[preflight] OK: build 未见陈旧对象（%s），已记录签名 %s" % (obj, sig))
else:
    print("[preflight] OK: build 干净（%s 签名与当前配置一致: %s）" % (build, sig))
PY
)
rc=$?
if [ $rc -ne 0 ]; then
    FAILS+=("$out")
else
    printf '%s\n' "$out"
fi

if [ ${#FAILS[@]} -gt 0 ]; then
    printf '%s\n' "${FAILS[@]}" >&2
    exit 1
fi

exit 0