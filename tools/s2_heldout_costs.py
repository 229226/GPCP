#!/usr/bin/env python3
"""S2：对冻结 held-out 48 函数重新采集「编译结果 + 代价字段」，冻结为代价划分的输入集。

在 P2.G0/G4 通用性审计（`tools/p2g0_generality_audit.py`）基础上，额外记录：
每个函数在 `cgracc compile-c --auto` 下的 `nodes` / `segments`（微码拍数）/
`stub`，以及 emit 的 `manifest.json` 里的输入/输出字数、标量数。

输出：
  docs/reports/data/S2-heldout-48-costs.json   （冻结数据集：逐函数代价/blocker）
  cgracc/workloads/heldout_48.json              （S0 workload schema 1，可直接给 partition 用）
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import p2g0_generality_audit as audit  # noqa: E402

WB = audit.WB
CGRA = audit.CGRA
TARGETS = audit.TARGETS


def run_file(rel: str) -> dict:
    src = WB / rel
    stem = Path(rel).stem
    d = WB / "build" / "s2" / "heldout" / stem
    d.mkdir(parents=True, exist_ok=True)
    part, emit, log = d / "partition.json", d / "emit", d / "cgracc.log"
    if part.exists():
        part.unlink()
    cmd = [
        sys.executable, "-m", "cgracc", "compile-c", "--auto",
        "--arch", "gpcp_4x4_tiled", "--target-path", str(TARGETS),
        "-I", str(WB / "include"), "-I", str(WB / "core"),
        "--src", str(src),
        "--spad-addressing", "replicate", "--route",
        "--max-prog-words", "16384",
    ] + sum((["--shape", x] for x in audit.SHAPES), []) + [
        "--partition", str(part), "--emit-build", str(emit),
    ]
    for fn, rng in audit.OUTLINE:
        cmd += ["--outline-bound", f"{fn}:%0={rng}"]
    env = dict(os.environ)
    env["PYTHONPATH"] = str(CGRA) + ((":" + env["PYTHONPATH"]) if env.get("PYTHONPATH") else "")
    env.update({
        "CGRA_CUT_BUDGET_S": "20",
        "CGRACC_EMIT_ASYNC": "0",
        "CGRA_ROUTE_LINK_ONLY": "1",
        "CGRA_LINK_ROUTE_CAP": "16",
        "CGRA_CUT_FINE": "1",
    })
    t0 = time.time()
    print(f"[s2] {rel} ...", flush=True)
    try:
        with open(log, "w", encoding="utf-8", errors="replace") as fh:
            rc = subprocess.run(cmd, cwd=str(CGRA), env=env, stdout=fh,
                                stderr=subprocess.STDOUT, timeout=300).returncode
    except subprocess.TimeoutExpired:
        return {"file": rel, "rc": None, "error": "timeout>300s",
                "seconds": round(time.time() - t0, 1), "records": {}}
    secs = round(time.time() - t0, 1)
    print(f"[s2] {rel} rc={rc} {secs}s", flush=True)

    # manifest.json（emit 产物）：name -> input_words/output_words/scalars
    man = {}
    mf = emit / "manifest.json"
    if mf.is_file():
        try:
            for item in json.loads(mf.read_text(encoding="utf-8")):
                man[item.get("name")] = item
        except (json.JSONDecodeError, OSError):
            pass

    records = {}
    if part.is_file():
        data = json.loads(part.read_text(encoding="utf-8"))
        for f in data.get("functions", []):
            name = f.get("name")
            blockers = list(f.get("blockers") or [])
            if not blockers and f.get("reason"):
                blockers = [f["reason"]]
            rec = {
                "kind": f.get("kind", "unknown"),
                "compilable": bool(f.get("kind") == "kernel"),
                "blockers": blockers,
                "reason": f.get("reason") or "",
                "features": f.get("features") or [],
                "nodes": int(f.get("nodes") or 0),
                "segments": [float(x) for x in (f.get("segments") or [])],
                "stub": bool(f.get("stub")),
            }
            rec["micro_cycles"] = sum(rec["segments"])
            m = man.get(name)
            if m:
                iw = m.get("input_words") or {}
                ow = m.get("output_words") or {}
                rec["input_words"] = int(sum(iw.values())) if isinstance(iw, dict) else int(iw)
                rec["output_words"] = int(sum(ow.values())) if isinstance(ow, dict) else int(ow)
                rec["n_scalars"] = len(m.get("scalars") or {})
                rec["sig"] = m.get("sig", "")
            else:
                rec["input_words"] = 0
                rec["output_words"] = 0
                rec["n_scalars"] = 0
            records[name] = rec
    return {"file": rel, "rc": rc, "error": "", "seconds": secs,
            "emit_ok": bool(rc == 0 and (emit / "host_stubs.c").is_file()),
            "records": records}


def main() -> int:
    rows = []
    files = []
    for rel, (category, funcs) in audit.SUITE.items():
        r = run_file(rel)
        files.append({k: r[k] for k in ("file", "rc", "error", "seconds", "emit_ok")})
        for fn in funcs:
            rec = r["records"].get(fn)
            if rec is None:
                rows.append({"category": category,
                             "source": "existing" if rel.startswith("core/") else "new",
                             "file": rel, "function": fn, "kind": "not-found",
                             "compilable": False, "blocker_class": "OTHER",
                             "blocker_tags": "", "blockers": "未在 partition 中出现",
                             "reason": r.get("error") or "",
                             "nodes": 0, "segments": [], "micro_cycles": 0.0,
                             "stub": False, "input_words": 0, "output_words": 0,
                             "n_scalars": 0})
                continue
            if rec["compilable"]:
                tags, cls = [], "OK"
            else:
                tags = audit.classify_all(rec["blockers"], rec["reason"])
                cls = tags[0] if tags else "OTHER"
            rows.append({
                "category": category,
                "source": "existing" if rel.startswith("core/") else "new",
                "file": rel, "function": fn,
                "kind": rec["kind"], "compilable": rec["compilable"],
                "blocker_class": cls, "blocker_tags": " | ".join(tags),
                "blockers": " | ".join(rec["blockers"]), "reason": rec["reason"],
                "features": rec["features"],
                "nodes": rec["nodes"], "segments": rec["segments"],
                "micro_cycles": rec["micro_cycles"], "stub": rec["stub"],
                "input_words": rec["input_words"],
                "output_words": rec["output_words"],
                "n_scalars": rec["n_scalars"],
            })

    passed = sum(1 for r in rows if r["compilable"])
    payload = {
        "schema": "gpcp.s2-heldout-costs/1",
        "suite_size": len(rows), "passed": passed,
        "compile_rate": round(passed / len(rows), 4) if rows else 0.0,
        "files": files, "rows": rows,
    }
    out = ROOT / "docs" / "reports" / "data" / "S2-heldout-48-costs.json"
    out.write_text(json.dumps(payload, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"[s2] wrote {out}: {passed}/{len(rows)} compilable")

    # 冻结为 S0 workload schema 1（供 cgracc workload --offload 使用）
    ops = []
    for r in rows:
        op = {
            "id": r["function"],
            "engine": "cgra" if r["compilable"] else "cpu",
            "cycles": r["micro_cycles"] if r["compilable"] else 0.0,
            "runs": 1,
            "io_included": False,
            "ddr_in_words": r["input_words"],
            "ddr_out_words": r["output_words"],
            "features": r.get("features") or [],
            "blockers": ([] if r["compilable"]
                         else ([r["blocker_class"]] if r["blocker_class"] not in ("OK", "") else [])),
            "reason": "" if r["compilable"] else (r["reason"] or r["blocker_class"]),
            "note": f"{r['category']} | {r['source']} | {r['file']} | "
                    f"nodes={r['nodes']} blocker_tags={r['blocker_tags']}"
                    + (f" | {r['reason']}" if not r["compilable"] and r["reason"] else ""),
        }
        if r["compilable"]:
            op["cgra_cycles"] = r["micro_cycles"]
        ops.append(op)
    wl = {
        "schema": 1, "name": "heldout_48", "target": "gpcp_4x4_tiled",
        "meta": {
            "source": "docs/reports/data/S2-heldout-48-costs.json（tools/s2_heldout_costs.py 重新采集）",
            "note": "冻结 held-out 48 函数（17 既有 + 31 新增）；cycles=CGRA 微码拍数（segments 和），"
                    "ddr_in/out_words 来自 emit manifest.json；CPU 侧代价未实测（由 partition 先验标定）。",
            "protocol": "P2.G0/G4 generality audit（compile-c --auto --arch gpcp_4x4_tiled）",
        },
        "tensors": [], "ops": ops,
    }
    wq = ROOT / "cgracc" / "workloads" / "heldout_48.json"
    wq.write_text(json.dumps(wl, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"[s2] wrote {wq}: {len(ops)} ops")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
