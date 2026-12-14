#!/usr/bin/env python3
"""「基线 vs 下沉」回归门禁 —— 一键对比任意 target / 内核集。

思想：在**同一 WB 树、同一 config（工作点）**下：
  - 纯 C 基线：gen_mixed 空内核 + async_begin 桩返回非0（回退同步 C 叶核）；
  - 下沉版：gen_mixed 实际 KERNEL_JSON（LDPC/CRC 或未来 fp32 叶核走 CGRA）。
两者各跑 wlbench `--result`，逐字对比前 309 个 result words；**差异必须为 0**
即“下沉不改变正确性”。同 config 是前提（否则工作点不同，逐字对比无意义）。

用法（在 WSL/Linux 下运行，需 gcc/g++/python3）：
  # 完整构建 + 判定
  python3 vp/tools/check_sink_vs_baseline.py \
      --arch gpcp_4x4 --kernel-json vp/tools/selected_sinkable.json --slots 10
  # 仅复判（复用已有二进制，秒级）：
  python3 vp/tools/check_sink_vs_baseline.py \
      --base-bin vp/build_v5_base/gpcp-vp-cgra \
      --sink-bin vp/build_v5/gpcp-vp-cgra --slots 10

退出码：0=PASS（309/309），1=FAIL，2=构建/输入错误。
"""
import argparse
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RESULT_WORDS = 309


def _run(cmd, **kw):
    return subprocess.run(cmd, **kw)


def build_baseline(a):
    """构建纯 C 基线：空内核 gen_mixed（链接会因缺 async 符号失败，忽略）+
    加 async_begin 回退桩手动重链接。返回基线二进制路径。"""
    env = os.environ.copy()
    env.update({"WB": a.wb, "ARCH": a.arch, "BUILD": a.base_build,
                "KERNEL_JSON": a._empty})
    # 空内核：产出 objects；链接阶段会因缺 async 符号失败 → 忽略，随后补桩重链
    _run(["bash", f"{ROOT}/vp/tools/gen_mixed.sh"], env=env, cwd=ROOT,
         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    b = f"{ROOT}/vp/{a.base_build}"
    o = f"{b}/cgra-gen/obj"
    stub_o = f"{b}/async_stub.o"
    subprocess.run(["gcc", "-O2", "-c",
                    f"{ROOT}/vp/tools/async_begin_fallback_stub.c", "-o", stub_o],
                   check=True)
    cpuo = f"{b}/am_vp_cpu_cgra.o"
    if not os.path.exists(cpuo):
        cpuo = f"{b}/am_vp_cpu.o"
    objs = [f"{b}/gpcp_vp.o", cpuo, f"{b}/calib_table.o", f"{b}/am_sink.o", stub_o]
    objs += [os.path.join(o, x) for x in sorted(os.listdir(o)) if x.endswith(".o")]
    objs += [f"{a.wb}/build/libwlbench_prog.a"]
    out = f"{b}/gpcp-vp-cgra"
    subprocess.run(["g++", "-std=c++17", "-O2", "-o", out] + objs, check=True)
    return out


def build_sink(a):
    env = os.environ.copy()
    env.update({"WB": a.wb, "ARCH": a.arch, "BUILD": a.sink_build,
                "KERNEL_JSON": a.kernel_json})
    r = _run(["bash", f"{ROOT}/vp/tools/gen_mixed.sh"], env=env, cwd=ROOT,
             stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    if r.returncode != 0:
        sys.stderr.write(r.stderr.decode("utf-8", "replace")[-900:])
        sys.exit("[FAIL] 下沉版构建失败")
    return f"{ROOT}/vp/{a.sink_build}/gpcp-vp-cgra"


def run_result(binp, slots, seed, out):
    if os.path.exists(out):
        os.remove(out)
    cmd = [binp, "--slots", str(slots)]
    if seed is not None:
        cmd += ["--seed", str(seed)]
    cmd += ["--result", out]
    _run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return out


def load_words(path):
    d = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            s = line.strip()
            if not s or s.startswith("#"):
                continue
            t = s.split()
            if len(t) >= 2:
                try:
                    d[int(t[0])] = int(t[1]) & 0xFFFFFFFF
                except ValueError:
                    pass
    return d


def main():
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--arch", default="gpcp_4x4", help="cgracc target 架构")
    ap.add_argument("--wb", default=f"{ROOT}/wlbench_cgra", help="wlbench 变体树")
    ap.add_argument("--kernel-json", default=f"{ROOT}/vp/tools/selected_sinkable.json",
                    help="下沉内核清单（C-SELECT）")
    ap.add_argument("--slots", type=int, default=10)
    ap.add_argument("--seed", type=int, default=None)
    ap.add_argument("--base-build", default="build_gate_base")
    ap.add_argument("--sink-build", default="build_gate_sink")
    ap.add_argument("--base-bin", default="", help="复用已有基线二进制（跳过构建）")
    ap.add_argument("--sink-bin", default="", help="复用已有下沉二进制（跳过构建）")
    a = ap.parse_args()

    if not a.base_bin or not a.sink_bin:
        tmp = tempfile.NamedTemporaryFile("w", suffix=".json", delete=False)
        tmp.write('{"kernels": []}')
        tmp.close()
        a._empty = tmp.name

    base_bin = a.base_bin or build_baseline(a)
    sink_bin = a.sink_bin or build_sink(a)

    bt = run_result(base_bin, a.slots, a.seed, "/tmp/gate_base.txt")
    st = run_result(sink_bin, a.slots, a.seed, "/tmp/gate_sink.txt")
    b, s = load_words(bt), load_words(st)
    if len(b) < RESULT_WORDS or len(s) < RESULT_WORDS:
        sys.exit(f"[FAIL] result 不足：base={len(b)} sink={len(s)}（需 {RESULT_WORDS}）")

    print(f"baseline config_hash={b.get(4, 0):#010x}  "
          f"sink config_hash={s.get(4, 0):#010x}")
    if b.get(4) != s.get(4):
        print("[WARN] 基线/下沉 config_hash 不同——工作点不一致，逐字对比无意义")

    diff = [i for i in range(RESULT_WORDS) if b[i] != s[i]]
    if diff:
        print(f"[FAIL] baseline vs sink：{RESULT_WORDS - len(diff)}/{RESULT_WORDS} 一致，"
              f"{len(diff)} 处不同")
        for i in diff[:8]:
            print(f"  word[{i}] base=0x{b[i]:08x} sink=0x{s[i]:08x}")
        return 1
    print(f"[PASS] baseline vs sink：{RESULT_WORDS}/{RESULT_WORDS} 逐字一致（下沉=基线，bit-exact）")
    return 0


if __name__ == "__main__":
    sys.exit(main())