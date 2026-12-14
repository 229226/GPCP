#!/usr/bin/env bash
# CGRA 混合构建（C-HAL@1）：把 wlbench 选定 kernel 经 cgracc 下沉为微码，
# 由 host_stubs.c 的同名强符号接管，链接 VP 自身的 cgracc_target_* HAL，
# 产出 <BUILD>/gpcp-vp-cgra（命令行与 gpcp-vp 完全一致）。
#
# 支持 C-SELECT 中出现的每个不同 file（多源文件）：每个源文件各跑一次
# cgracc compile-c --auto 等价扫描，再合并成单一 host_stubs.c/kernels.h/
# partition.mk 供一次链接（运行时骨架只保留一份，避免属主状态分裂）。
#
# wlbench 源树零改动：只编译 build/ 下的 core 副本，weak 也只作用在副本对象上。
#
# 环境变量入参：
#   ARCH        目标架构（默认 gpcp_4x4），对应 compiler/targets/<ARCH>
#   CONFIG_MK   可选，含 -D VP_* 配置的 make 片段（来自架构扫描工具）
#   KERNEL_JSON 可选，C-SELECT 清单（默认 <BUILD>/cgra-gen/selected_kernels.json）
#   FFT_SINK    可选，=1 时额外下沉 wl_fft8x2_blk（16 点块一 run，512->256 runs，opt-in）
#   ROOT/WB/VP/BUILD  可选，覆盖默认路径
set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
VP=${VP:-$(cd "$SCRIPT_DIR/.." && pwd)}
ROOT=${ROOT:-$(cd "$VP/.." && pwd)}
WB=${WB:-$ROOT/wlbench}
BUILD=${BUILD:-build}
ARCH=${ARCH:-gpcp_4x4}
CONFIG_MK=${CONFIG_MK:-}
# 默认可沉清单：优先用受版本管理的“全部可沉算子”清单（LDPC 层 + CRC24A/B）；
# 显式传 KERNEL_JSON 可覆盖。策略：能下沉的都下沉（净亏/门限不达标的 FFT 仍 opt-in）。
if [ -z "${KERNEL_JSON:-}" ]; then
  if [ -f "$VP/tools/selected_sinkable.json" ]; then
    KERNEL_JSON="$VP/tools/selected_sinkable.json"
  else
    KERNEL_JSON="$VP/$BUILD/cgra-gen/selected_kernels.json"
  fi
fi

CC=${CC:-gcc}
CXX=${CXX:-g++}
NM=${NM:-nm}
OBJCOPY=${OBJCOPY:-objcopy}
PYTHON=${PYTHON:-python3}
WBBUILD=${WBBUILD:-build}

BUILDDIR=$VP/$BUILD
GEN=$BUILDDIR/cgra-gen
OBJ=$GEN/obj
OUT=$BUILDDIR/gpcp-vp-cgra
TARGETS=$ROOT/GPCP_RTL/compiler/targets
CGRA_REPO=$ROOT/cgracc
MERGEGEN=$SCRIPT_DIR/gen_mixed_merge.py

WB_DEFS=${WB_DEFS:-}
# wlbench_cgra 变体：WL_CGRA_LEAF=1 让主链路 decode 走叶核入口
# （wl_ldpc_decode → wl_ldpc_decode_cgra），再由 build 副本的 shim 接管为混合 42 层。
LDPC_MIXED=0
if [ -f "$WB/core/wl_ldpc_cgra_decode42.c" ] && [ -f "$WB/core/wl_ldpc_cgra.c" ]; then
  LDPC_MIXED=1
  if [ "${WL_CGRA_LEAF:-1}" = "0" ]; then
    # 显式要求纯 CPU 基线（关闭 MMSE/demap/解码叶核入口，全走 CPU）。
    WB_DEFS="$WB_DEFS -DWL_CGRA_LEAF=0"
  else
    case " $WB_DEFS " in
      *" -DWL_CGRA_LEAF=1 "*) ;;
      *) WB_DEFS="$WB_DEFS -DWL_CGRA_LEAF=1" ;;
    esac
  fi
fi
CORE_CFLAGS="-O2 -std=c11 -Wall -Wextra -ffp-contract=off -I$WB/include -I$WB/core $WB_DEFS"

mkdir -p "$OBJ"

# ---------- 0. 架构 -D 配置 ----------
VP_DEFS=""
if [ -n "$CONFIG_MK" ]; then
  [ -f "$CONFIG_MK" ] || { echo "gen_mixed: CONFIG_MK 不存在: $CONFIG_MK" >&2; exit 2; }
  VP_DEFS=$(grep -oE -- '-D[A-Za-z_][A-Za-z0-9_]*(=[^[:space:]]+)?' "$CONFIG_MK" | tr '\n' ' ')
fi
echo "[gen_mixed] arch=$ARCH build=$BUILD defs='$VP_DEFS'"

# ---------- 0b. FFT 下沉注入（T14，opt-in） ----------
# FFT_SINK=1 时把 8 点叶核 wl_fft8_blk 追加进混合下沉，配合 WL_CGRA_LEAF 下
# wl_phy_fft(n==4096) -> ph_cgra_fft -> wl_fft4096_blk 的末 3 级调用。
# 4096 点 host 编排（wl_fft4096_blk/wl_ifft4096_blk，cgracc 判 host）显式 exclude，
# 避免整文件扫描把编排也下沉。默认关闭，选型不变。
FFT_SINK=${FFT_SINK:-0}
# T17: FFT_SINK=1 且 FFT_BATCH_K>1 时，用 hw-loop 批量块核 wl_fft_batch_blk
# （每 run K 个 16 点块，转置布局 + 硬件循环）。默认 1 = T16 旧 2 块/run 路径。
FFT_BATCH_K=${FFT_BATCH_K:-1}
FFT_BATCH_SHIM=""

# ---------- 1. 选定 kernel 源（每个 file 一份）与排除集（C-SELECT@1） ----------
DEFAULT_SRC="$WB/core/wl_crc.c"
SRCS=()
EXCLUDES=()
REQ_KERNELS=()
FILE_EXTRA=()
MERGE_ROUTE=0
MERGE_HWLOOP=0

if [ -f "$KERNEL_JSON" ]; then
  while IFS=$'\t' read -r tag val arg2; do
    val=${val%$'\r'}
    arg2=${arg2%$'\r'}
    case "$tag" in
      SRC)     if [ -n "$val" ]; then SRCS+=("$val"); fi ;;
      REQUEST) if [ -n "$val" ]; then REQ_KERNELS+=("$val"); fi ;;
      EXCLUDE) if [ -n "$val" ]; then EXCLUDES+=("$val"); fi ;;
      EXTRA)   if [ -n "$val" ] && [ -n "$arg2" ]; then FILE_EXTRA+=("$val"$'\t'"$arg2"); fi ;;
      ROUTE)   MERGE_ROUTE=1 ;;
      HWLOOP)  MERGE_HWLOOP=1 ;;
    esac
  done < <("$PYTHON" - "$KERNEL_JSON" "$WB" <<'PY'
import json, os, sys
path, wb = sys.argv[1], sys.argv[2]
try:
    j = json.load(open(path, encoding="utf-8"))
except Exception as exc:
    sys.stderr.write("[gen_mixed] 警告: 无法解析 C-SELECT %s：%s\n" % (path, exc))
    sys.exit(0)
kernels = j.get("kernels", []) if isinstance(j, dict) else (j or [])


def _falseish(v):
    if isinstance(v, bool):
        return not v
    if isinstance(v, str):
        return v.strip().lower() in ("false", "0", "no", "")
    if isinstance(v, (int, float)):
        return v == 0
    return v is None


def _as_list(v):
    if isinstance(v, str):
        return [t for t in v.replace(",", " ").split() if t]
    return list(v or [])


files, seen, excl, req = [], set(), [], []
for k in kernels:
    if not isinstance(k, dict):
        continue
    name = str(k.get("name", "") or "").strip()
    f = str(k.get("file", "") or "").strip()
    p = None
    # 源文件收集与 kernel 归类相互独立：file 缺失也不影响 compilable/exclude 生效。
    if f:
        p = f if os.path.isabs(f) else os.path.join(wb, f)
        if p not in seen:
            seen.add(p)
            files.append(p)
    if not name:
        continue
    if "compilable" in k and _falseish(k.get("compilable")):
        excl.append(name)
    else:
        req.append(name)
    for e in _as_list(k.get("exclude")):
        e = str(e).strip()
        if e:
            excl.append(e)
    # per-kernel extra_args：对可扫描源文件逐项透传给 merge（outline/cases 等）。
    if p:
        for a in _as_list(k.get("extra_args")):
            a = str(a)
            if a:
                print("EXTRA\t" + p + "\t" + a)
# 顶层 exclude 兜底（C-SELECT 也可能把排除名集中放在顶层）。
if isinstance(j, dict):
    for e in _as_list(j.get("exclude")):
        e = str(e).strip()
        if e:
            excl.append(e)

for p in files:
    print("SRC\t" + p)
for n in dict.fromkeys(req):
    print("REQUEST\t" + n)
for n in dict.fromkeys(excl):
    print("EXCLUDE\t" + n)
# 顶层调度开关：route（跨 PE 粗映射）与 hw-loop（单轮微码 + 硬件回跳）。
if isinstance(j, dict):
    if not _falseish(j.get("route")):
        print("ROUTE\t1")
    if not _falseish(j.get("hw_loop")):
        print("HWLOOP\t1")
PY
  )
fi

if [ "$FFT_SINK" -ge 1 ] 2>/dev/null; then
  fft_src="$WB/core/wl_fft_blk.c"
  [ -f "$fft_src" ] || { echo "gen_mixed: FFT_SINK=$FFT_SINK 但缺少 $fft_src" >&2; exit 2; }
  mkdir -p "$GEN"
  if [ "$FFT_SINK" = 2 ]; then
    # T21 全段：16 点 radix-16 三点编排，shim 注入 WL_FFT_SINK=2（cgracc 无 -D 通道）。
    FFT16_SHIM="$GEN/wl_fft16_inst.c"
    {
      echo "#define WL_FFT_SINK 2"
      echo '#include "wl_fft_blk.c"'
    } > "$FFT16_SHIM"
    fft_seen=0
    for s in ${SRCS[@]+"${SRCS[@]}"}; do
      [ "$s" = "$FFT16_SHIM" ] && { fft_seen=1; break; }
    done
    if [ "$fft_seen" = 0 ]; then
      SRCS+=("$FFT16_SHIM")
      REQ_KERNELS+=("wl_fft16_blk")
      EXCLUDES+=("wl_fft4096_blk" "wl_ifft4096_blk" "wl_fft8_blk" "wl_fft8x2_blk" "wl_fft_batch_blk")
      case " $WB_DEFS " in
        *" -DWL_FFT_SINK=2 "*) ;;
        *) WB_DEFS="$WB_DEFS -DWL_FFT_SINK=2" ;;
      esac
      CORE_CFLAGS="-O2 -std=c11 -Wall -Wextra -ffp-contract=off -I$WB/include -I$WB/core $WB_DEFS"
      echo "[gen_mixed] FFT_SINK=2: 全段 16 点编排注入 wl_fft16_blk（$FFT16_SHIM）"
    fi
  elif [ "$FFT_BATCH_K" -gt 1 ] 2>/dev/null; then
    # 生成带 -D 常量的实例源：cgracc 的 clang 前端没有 --define 通道，
    # 用 #include 包裹原源，既让内核看到 WL_FFT_BATCH_K，又保持写集不变。
    FFT_BATCH_SHIM="$GEN/wl_fft_batch_inst.c"
    {
      echo "#define WL_FFT_SINK 1"
      echo "#define WL_FFT_BATCH_K $FFT_BATCH_K"
      echo '#include "wl_fft_blk.c"'
    } > "$FFT_BATCH_SHIM"
    fft_seen=0
    for s in ${SRCS[@]+"${SRCS[@]}"}; do
      [ "$s" = "$FFT_BATCH_SHIM" ] && { fft_seen=1; break; }
    done
    if [ "$fft_seen" = 0 ]; then
      SRCS+=("$FFT_BATCH_SHIM")
      REQ_KERNELS+=("wl_fft_batch_blk")
      EXCLUDES+=("wl_fft4096_blk" "wl_ifft4096_blk" "wl_fft8_blk" "wl_fft8x2_blk")
      # 输入区显式定长：转置布局下 clang 的跨度推断会少算 (K-1) 字。
      FILE_EXTRA+=("$FFT_BATCH_SHIM"$'\t'"--outline-inwords")
      FILE_EXTRA+=("$FFT_BATCH_SHIM"$'\t'"wl_fft_batch_blk:%0=$((16 * FFT_BATCH_K))")
      FILE_EXTRA+=("$FFT_BATCH_SHIM"$'\t'"--outline-inwords")
      FILE_EXTRA+=("$FFT_BATCH_SHIM"$'\t'"wl_fft_batch_blk:%1=$((16 * FFT_BATCH_K))")
      case " $WB_DEFS " in
        *" -DWL_FFT_SINK=1 "*) ;;
        *) WB_DEFS="$WB_DEFS -DWL_FFT_SINK=1" ;;
      esac
      WB_DEFS="$WB_DEFS -DWL_FFT_BATCH_K=$FFT_BATCH_K"
      CORE_CFLAGS="-O2 -std=c11 -Wall -Wextra -ffp-contract=off -I$WB/include -I$WB/core $WB_DEFS"
      echo "[gen_mixed] FFT_SINK=1 FFT_BATCH_K=$FFT_BATCH_K: 注入 wl_fft_batch_blk（$FFT_BATCH_SHIM）"
    fi
  else
    fft_seen=0
    for s in ${SRCS[@]+"${SRCS[@]}"}; do
      [ "$s" = "$fft_src" ] && { fft_seen=1; break; }
    done
    if [ "$fft_seen" = 0 ]; then
      SRCS+=("$fft_src")
      REQ_KERNELS+=("wl_fft8x2_blk")
      EXCLUDES+=("wl_fft4096_blk" "wl_ifft4096_blk" "wl_fft8_blk")
      case " $WB_DEFS " in
        *" -DWL_FFT_SINK=1 "*) ;;
        *) WB_DEFS="$WB_DEFS -DWL_FFT_SINK=1" ;;
      esac
      CORE_CFLAGS="-O2 -std=c11 -Wall -Wextra -ffp-contract=off -I$WB/include -I$WB/core $WB_DEFS"
      echo "[gen_mixed] FFT_SINK=1: 注入 wl_fft8x2_blk（$fft_src，-DWL_FFT_SINK=1）"
    fi
  fi
fi

[ ${#SRCS[@]} -gt 0 ] || SRCS=("$DEFAULT_SRC")
for _f in "${SRCS[@]}"; do
  [ -f "$_f" ] || { echo "gen_mixed: kernel 源不存在: $_f" >&2; exit 2; }
done
echo "[gen_mixed] kernel 源(${#SRCS[@]}): ${SRCS[*]}"

# ---------- 2. 合并生成 kernels.h / host_stubs.c / partition.mk / manifest.json ----------
run_merge() {
  local -a args=(--arch "$ARCH" --out "$GEN")
  if [ -n "$TARGETS" ]; then args+=(--target-path "$TARGETS"); fi
  local s e d
  for s in "${SRCS[@]}"; do args+=(--src "$s"); done
  if [ ${#EXCLUDES[@]} -gt 0 ]; then
    echo "[gen_mixed] exclude(${#EXCLUDES[@]}): ${EXCLUDES[*]}"
    for e in "${EXCLUDES[@]}"; do
      if [ -n "$e" ]; then args+=(--exclude "$e"); fi
    done
  fi
  if [ ${#FILE_EXTRA[@]} -gt 0 ]; then
    echo "[gen_mixed] file-args(${#FILE_EXTRA[@]})"
    local fa
    for fa in "${FILE_EXTRA[@]}"; do args+=(--file-arg "$fa"); done
  fi
  for d in "$WB/include" "$WB/core"; do args+=(--include "$d"); done
  [ "$MERGE_ROUTE" = 1 ] && args+=(--route)
  [ "$MERGE_HWLOOP" = 1 ] && args+=(--hw-loop)
  echo "[gen_mixed] merge ${args[*]}"
  PYTHONPATH="$CGRA_REPO${PYTHONPATH:+:$PYTHONPATH}" \
    CGRACC_IMEM_PARTITION=1 \
    CGRACC_IMEM_ROWS_PER_BANK=${CGRACC_IMEM_ROWS_PER_BANK:-2048} \
    env -u LD_LIBRARY_PATH "$PYTHON" "$MERGEGEN" "${args[@]}"
}

run_merge

built_names() {
  "$PYTHON" - "$GEN/manifest.json" <<'PY'
import json, sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    sys.exit(0)
print("\n".join(e.get("name", "") for e in data if e.get("name")))
PY
}

# 请求下沉但未产出桩的内核：并入 --exclude 重试并告警（有界循环）。
if [ -f "$GEN/manifest.json" ] && [ ${#REQ_KERNELS[@]} -gt 0 ]; then
  tries=0
  max=$(( ${#REQ_KERNELS[@]} + 1 ))
  while [ "$tries" -lt "$max" ]; do
    mapfile -t built < <(built_names)
    missing=()
    for k in "${REQ_KERNELS[@]}"; do
      found=0
      for bn in "${built[@]}"; do
        [ "$bn" = "$k" ] && { found=1; break; }
      done
      [ "$found" -eq 0 ] && missing+=("$k")
    done
    [ ${#missing[@]} -eq 0 ] && break
    if [ "${CGRACC_STRICT_FALLBACK:-}" = "1" ]; then
      for m in "${missing[@]}"; do
        echo "[gen_mixed] STRICT FAIL: kernel '$m' 未生成微码/桩（请求下沉但 cgracc 未产出）" >&2
      done
      exit 3
    fi
    for m in "${missing[@]}"; do
      echo "[gen_mixed] 警告: kernel '$m' 未生成微码/桩，并入 --exclude 保留纯 C" >&2
      EXCLUDES+=("$m")
    done
    run_merge
    tries=$(( tries + 1 ))
  done
fi

# ---------- 3. 编译 wlbench core 副本，并按 manifest 对各对象 weaken ----------
declare -A WEAK_BY_STEM=()
if [ -f "$GEN/manifest.json" ]; then
  while IFS=$'\t' read -r fname kname; do
    [ -n "$kname" ] || continue
    stem=$(basename "$fname" .c)
    # T17 批量 FFT 走 $GEN 的实例源，其符号实现在 wl_fft_blk.o，按原作者映射 weaken。
    [ "$stem" = "wl_fft_batch_inst" ] && stem=wl_fft_blk
    [ "$stem" = "wl_fft16_inst" ] && stem=wl_fft_blk
    WEAK_BY_STEM[$stem]+=" $kname"
  done < <("$PYTHON" - "$GEN/manifest.json" <<'PY'
import json, sys
try:
    data = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    sys.exit(0)
for e in data:
    print("%s\t%s" % (e.get("file", ""), e.get("name", "")))
PY
  )
fi

CORE_SRC="wl_config wl_rng wl_channel wl_mac wl_result wl_bench wl_crc wl_ldpc wl_phy wl_heavy wl_map_blk wl_bitops wl_viterbi"
# 变体可选源（wlbench_cgra 的定点/块核实现 + 42 层 LDPC 打包/集成）：
# 存在则编译并参与 weaken，缺失则跳过（兼容原 wlbench）。
OPT_CORE_SRC="wl_fixed wl_fft_blk wl_scalar_blk wl_fft_cgra wl_mmse_cgra wl_demap_cgra wl_ldpc_cgra wl_ldpc_cgra_compact42 wl_ldpc_cgra_compact42_host wl_ldpc_cgra_decode42"
CORE_OBJS=()
for b in $CORE_SRC $OPT_CORE_SRC; do
  f=$WB/core/$b.c
  if [ ! -f "$f" ]; then
    case " $OPT_CORE_SRC " in *" $b "*) continue ;; esac
    echo "gen_mixed: 缺少 core 源: $f" >&2; exit 2
  fi
  o=$OBJ/$b.o
  if [ -n "${WEAK_BY_STEM[$b]:-}" ]; then
    # -fno-inline 保证内核有独立定义，weak 才有实际对象可降级。
    $CC $CORE_CFLAGS -fno-inline -c "$f" -o "$o"
  else
    $CC $CORE_CFLAGS -c "$f" -o "$o"
  fi
  if [ -n "${WEAK_BY_STEM[$b]:-}" ]; then
    for s in ${WEAK_BY_STEM[$b]}; do
      if $NM "$o" | grep -qE " [TtDdBb] $s\$"; then
        $OBJCOPY --globalize-symbol="$s" "$o"
        $OBJCOPY --weaken-symbol="$s" "$o"
      fi
    done
    echo "[gen_mixed] weaken($b.o):${WEAK_BY_STEM[$b]}"
  fi
  # 混合 42 层 decode：把整链入口降为 weak，由 build 副本 shim 接管到
  # wl_ldpc_decode_cgra_mixed；同文件的逐层 host 黄金版保持强符号供回退。
  if [ "$b" = "wl_ldpc_cgra" ] && [ "$LDPC_MIXED" = 1 ]; then
    $OBJCOPY --weaken-symbol=wl_ldpc_decode_cgra "$o"
    echo "[gen_mixed] weaken($b.o): wl_ldpc_decode_cgra（mixed 42 层 shim）"
  fi
  CORE_OBJS+=("$o")
done

# 有下沉内核但源文件不在本次 core 编译清单（如 q16 变体）：提示但不失败。
for stem in "${!WEAK_BY_STEM[@]}"; do
  case " $CORE_SRC $OPT_CORE_SRC " in
    *" $stem "*) ;;
    *) echo "[gen_mixed] 警告: manifest 源 $stem.c 不在 core 编译清单，未 weaken" >&2 ;;
  esac
done

# ---------- 4. host 强符号桩 ----------
STUBS_OBJ=()
if [ -f "$GEN/host_stubs.c" ]; then
  # 混合构建打开内核 busy 归账；纯 C baseline 不定义该宏（桩行为等价旧版）。
  $CC $CORE_CFLAGS -DCGRA_KERNEL_PROFILE -I"$GEN" -c "$GEN/host_stubs.c" -o "$OBJ/host_stubs.o"
  STUBS_OBJ=("$OBJ/host_stubs.o")
else
  echo "[gen_mixed] 警告: 未生成 host_stubs.c（无可下沉内核），本次为纯 C 混合构建" >&2
fi

# 混合 42 层 shim（build 副本，不改源树）：wl_ldpc_decode_cgra 的强符号
# 转为带 use_cgra[42]=1 的 wl_ldpc_decode_cgra_mixed。各层的 compact 内核
# 由 host_stubs 的强桩接管；未下沉层在 mixed 内自动回退 host 黄金版。
if [ "$LDPC_MIXED" = 1 ]; then
  {
    echo '#include <stdint.h>'
    echo '#include "wl_ldpc_cgra.h"'
    echo '#include "wl_ldpc_cgra_decode42.h"'
    echo 'int wl_ldpc_decode_cgra(const int32_t *llr, int max_iter, uint8_t *cw)'
    echo '{'
    printf '    static const int use[WL_LDPC_CGRA_MB] = {'
    for ((L = 0; L < 42; L++)); do printf '1,'; done
    echo '};'
    echo '    return wl_ldpc_decode_cgra_mixed(llr, max_iter, cw, use);'
    echo '}'
  } > "$GEN/ldpc_mixed_shim.c"
  $CC $CORE_CFLAGS -I"$GEN" -c "$GEN/ldpc_mixed_shim.c" -o "$OBJ/ldpc_mixed_shim.o"
  STUBS_OBJ+=("$OBJ/ldpc_mixed_shim.o")
  echo "[gen_mixed] LDPC 混合 42 层 shim: $GEN/ldpc_mixed_shim.c"
fi

# ---------- 5. wlbench 程序库 + VP 模型对象 ----------
# 下沉名单来自本次 manifest（真正生成了桩、被 host_stubs 接管的内核）：
# am_vp_cpu 运行时把这些内核的 CPU self 指令从标定总量扣掉（见 am_vp_cpu.c）。
# 不用 partition.mk 的 CGRACC_WEAK：它可能包含被 C-SELECT exclude 掉的内核。
WEAK_KERNELS=""
if [ -f "$GEN/manifest.json" ]; then
  WEAK_KERNELS=$(built_names | tr '\n' ' ' | xargs || true)
fi
echo "[gen_mixed] offload kernels: ${WEAK_KERNELS:-<none>}"
CPU_OBJ=am_vp_cpu
[ -n "$WEAK_KERNELS" ] && CPU_OBJ=am_vp_cpu_cgra

make -C "$WB" BUILD="$WBBUILD" lib prog-lib
# -B：名单/标定表是命令行宏，make 无法感知其变化，必须强制重编，避免陈旧对象。
make -C "$VP" ROOT="$ROOT" WB="$WB" BUILD="$BUILD" EXTRA_DEFS="$VP_DEFS" \
     CGRA_WEAK_KERNELS="$WEAK_KERNELS" -B "$BUILD/$CPU_OBJ.o"
make -C "$VP" ROOT="$ROOT" WB="$WB" BUILD="$BUILD" EXTRA_DEFS="$VP_DEFS" \
     -B "$BUILD/calib_table.o"
# -B：vp_config.h/gpcp_vp.h 的 C-ISA40 配置变更（如 VP_REGS）改动 make 无法感知
# （无头依赖），必须强制重编 gpcp_vp.o，避免用到陈旧的 VP 模型对象。
make -C "$VP" ROOT="$ROOT" WB="$WB" BUILD="$BUILD" EXTRA_DEFS="$VP_DEFS" \
     -B "$BUILD/gpcp_vp.o" "$BUILD/am_sink.o"

# ---------- 6. 链接 ----------
$CXX -std=c++17 -O2 -o "$OUT" \
  "$BUILDDIR/gpcp_vp.o" "$BUILDDIR/$CPU_OBJ.o" \
  "$BUILDDIR/calib_table.o" "$BUILDDIR/am_sink.o" \
  "${CORE_OBJS[@]}" "${STUBS_OBJ[@]}" \
  "$WB/$WBBUILD/libwlbench_prog.a"

N_KERNELS=0
[ -f "$GEN/manifest.json" ] && N_KERNELS=$("$PYTHON" -c \
  'import json,sys; print(len(json.load(open(sys.argv[1]))))' "$GEN/manifest.json" 2>/dev/null || echo 0)
echo "[gen_mixed] 完成: $OUT（下沉内核 $N_KERNELS 个）"