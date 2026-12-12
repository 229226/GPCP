#!/bin/sh
# run_type_exp.sh —— 类型精度实验驱动（契约 C-EXPIO@1 / C-REPORT@1）
#
# 作用：编译 testbench/type_exp 下现有 exp_*.c，遍历 "算子 × 数据类型" 运行，
#       把每个 (op,dtype) 的 metric 集合聚合为 results/type_exp_raw.json
#       （report_type_exp.py 的输入）。
#
# 可覆盖环境变量：CC / N / N_CRC / N_DEC / DTYPES / OPS / OUT
set -u

DIR=$(cd "$(dirname "$0")" && pwd)
BUILD="$DIR/build"
OUT=${OUT:-"$DIR/results"}
CC=${CC:-gcc}
CFLAGS=${CFLAGS:--O2 -std=c11 -Wall}
LDLIBS=${LDLIBS:--lm}
N=${N:-200000}
N_CRC=${N_CRC:-50000}
N_DEC=${N_DEC:-20000}
DTYPES=${DTYPES:-"double f32 bf16 f16 q8 q10 q12 q14 q16 q18 q20 q24 bfp16"}
OPS=${OPS:-"mmse demap fft channel ldpc viterbi crc"}

mkdir -p "$BUILD" "$OUT"
RAW="$OUT/type_exp_raw.json"
ITEMS="$OUT/.items.jsonl"
LIST="$OUT/.ops.txt"
: > "$ITEMS"
: > "$LIST"

# ---- 1) 编译现有的 exp_*.c ----
for op in $OPS; do
    src="$DIR/exp_$op.c"
    [ -f "$src" ] || continue
    echo "build: exp_$op"
    if ! $CC $CFLAGS -o "$BUILD/exp_$op" "$src" $LDLIBS; then
        echo "FAIL: compile exp_$op" >&2
        exit 1
    fi
    echo "$op" >> "$LIST"
done

if [ ! -s "$LIST" ]; then
    echo "FAIL: no exp_*.c found in $DIR" >&2
    exit 1
fi

# ---- 2) 运行 算子 × 数据类型 ----
for op in $(cat "$LIST"); do
    case "$op" in
        crc)            nsamp=$N_CRC ;;
        ldpc|viterbi)   nsamp=$N_DEC ;;
        *)              nsamp=$N ;;
    esac
    for dt in $DTYPES; do
        raw="$OUT/raw_${op}_${dt}.txt"
        "$BUILD/exp_$op" --dtype "$dt" --n "$nsamp" > "$raw" 2>"$OUT/raw_${op}_${dt}.err"
        rc=$?
        if [ $rc -ne 0 ]; then
            echo "WARN: exp_$op --dtype $dt exited $rc" >&2
        fi
        awk -v op="$op" -v dt="$dt" -v st="$rc" '
            BEGIN { printf "{\"op\":\"%s\",\"dtype\":\"%s\",\"status\":%d,\"metrics\":{", op, dt, st; n = 0 }
            /^metric / {
                k = $2; v = $3;
                if (v != "nan" && v != "inf" && v != "-inf") {
                    if (n++) printf ",";
                    printf "\"%s\":%s", k, v;
                }
            }
            END { printf "}}" }
        ' "$raw" >> "$ITEMS"
        printf "\n" >> "$ITEMS"
    done
done

# ---- 3) 聚合为 JSON 中间件 ----
{
    printf '{"runs":[\n'
    first=1
    while IFS= read -r line; do
        [ -n "$line" ] || continue
        if [ $first -eq 1 ]; then
            printf '%s' "$line"
            first=0
        else
            printf ',\n%s' "$line"
        fi
    done < "$ITEMS"
    printf '\n]}\n'
} > "$RAW"

rm -f "$ITEMS"
echo "raw metrics -> $RAW"

# ---- 4) 生成总表 ----
python3 "$DIR/report_type_exp.py" --raw "$RAW" --out-dir "$OUT"