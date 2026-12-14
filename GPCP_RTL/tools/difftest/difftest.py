#!/usr/bin/env python3
"""difftest: compare DUT and reference C-TRACE@1 event streams.

Both files are streams of lines in the C-TRACE@1 format (see
``design.md`` §2.2), e.g.::

    TRACE kind=spad_wr cyc=12 run=0 page=1 pe=3 addr=42 data=0xdeadbeef
    TRACE kind=rf run=57 toff=4 pe=7 r0=0x....... ... r15=0x.......

Events are aligned per-side, in stream order, by their identity key
``(kind, run, pe, addr)`` -- ``commit`` uses ``(pc,)`` as its ordered key.
Because alignment is by position, the comparison is order sensitive: the
reported event index is the ordinal of the first differing event.

``rf`` events (C-DIFFRF@1) are aligned by ``(run, toff, pe)`` and compare the
16 register fields ``r0..r15`` one by one, reporting the first differing
register.

Exit codes: 0 = identical, 1 = difference, 2 = bad input (missing/empty file,
malformed line, or a filter that leaves no events).
"""

import argparse
import sys

EXIT_PASS = 0
EXIT_DIFF = 1
EXIT_INPUT = 2

# Register fields carried by a kind=rf event (C-RFTRACE@1).
RF_FIELDS = tuple("r%d" % i for i in range(16))

# A --kinds token may name a logical group (run/spad/dma/reg/commit/rf) or a
# concrete kind (e.g. spad_rd).  Values are the concrete kinds they expand to.
KIND_GROUPS = {
    "run": frozenset({"run_begin", "run_end"}),
    "spad": frozenset({"spad_wr", "spad_rd"}),
    "dma": frozenset({"dma"}),
    "reg": frozenset({"reg_wr"}),
    "commit": frozenset({"commit"}),
    "rf": frozenset({"rf"}),
}

# Fields that carry a value to compare, per kind.  cyc is intentionally *not*
# compared: the DUT and the VP have independent cycle models, so comparing cyc
# would drown every real data difference.  cyc is still reported as context.
VALUE_FIELDS = {
    "spad_wr": ("data",),
    "spad_rd": ("data",),
    "reg_wr": ("data",),
    "dma": ("nwords",),
    "commit": ("inst",),
    "run_begin": ("cycles",),
    "run_end": (),
    "rf": RF_FIELDS,
}

# Everything except these (and unknown string fields) is parsed as a number.
STRING_FIELDS = frozenset({"kind", "dir"})


class InputError(Exception):
    """Raised for any condition that must map to exit code 2."""


def parse_number(token):
    """Parse a decimal or 0x-hex token.  Raises InputError on malformed input."""
    text = token.strip()
    try:
        lowered = text.lower()
        if lowered.startswith("-0x"):
            return -int(text[3:], 16)
        if lowered.startswith("0x"):
            return int(text, 16)
        return int(text, 10)
    except ValueError as exc:
        raise InputError(f"malformed numeric value {token!r}") from exc


def parse_line(line, lineno, path):
    """Parse one trace line into an event dict, or None if it is not a TRACE line."""
    tokens = line.split()
    if not tokens or tokens[0] != "TRACE":
        return None
    event = {}
    for token in tokens[1:]:
        if "=" not in token:
            raise InputError(f"{path}:{lineno}: field without '=': {token!r}")
        key, value = token.split("=", 1)
        if key in STRING_FIELDS:
            event[key] = value
        else:
            event[key] = parse_number(value)
    if "kind" not in event:
        raise InputError(f"{path}:{lineno}: TRACE line missing 'kind'")
    return event


def load_events(path):
    """Read a trace file into an ordered list of events."""
    try:
        with open(path, encoding="utf-8", errors="replace") as handle:
            lines = handle.read().splitlines()
    except OSError as exc:
        raise InputError(f"cannot open {path}: {exc}") from exc

    events = []
    for lineno, raw in enumerate(lines, 1):
        text = raw.strip()
        if not text or text.startswith("#"):
            continue
        event = parse_line(text, lineno, path)
        if event is not None:
            events.append(event)
    if not events:
        raise InputError(f"no TRACE events in {path}")
    return events


def resolve_kinds(kinds_arg):
    """Expand a --kinds argument into a set of concrete kinds (None = all)."""
    if not kinds_arg:
        return None
    allowed = set()
    for piece in kinds_arg.split(","):
        name = piece.strip()
        if not name:
            continue
        if name in KIND_GROUPS:
            allowed.update(KIND_GROUPS[name])
        else:
            allowed.add(name)
    if not allowed:
        raise InputError(f"--kinds {kinds_arg!r} names no kind")
    return allowed


def filter_events(events, allowed, run, addr_from, addr_to):
    """Apply kind/run/address filters, preserving stream order."""
    selected = []
    for event in events:
        if allowed is not None and event.get("kind") not in allowed:
            continue
        if run is not None and event.get("run") != run:
            continue
        if addr_from is not None or addr_to is not None:
            addr = event.get("addr")
            if addr is None:
                continue
            if addr_from is not None and addr < addr_from:
                continue
            if addr_to is not None and addr > addr_to:
                continue
        selected.append(event)
    return selected


def event_key(event):
    """Identity key used for alignment."""
    kind = event.get("kind")
    if kind == "commit":
        return ("commit", event.get("pc"))
    if kind == "rf":
        return ("rf", event.get("run"), event.get("toff"), event.get("pe"))
    return (kind, event.get("run"), event.get("pe"), event.get("addr"))


def value_fields(event):
    """Value fields to compare for this event."""
    kind = event.get("kind")
    if kind in VALUE_FIELDS:
        return VALUE_FIELDS[kind]
    # Unknown kind: compare any recognised value field that is present.
    return tuple(field for field in ("data", "nwords", "inst") if field in event)


def pick_value(event, fields):
    """First present value field (as int); 0 when the event carries no value."""
    if event is None:
        return 0
    for field in fields:
        value = event.get(field)
        if isinstance(value, int):
            return value
    return 0


def rf_key(event):
    """Alignment key for an rf event: (run, toff, pe)."""
    return (event.get("run"), event.get("toff"), event.get("pe"))


def rf_records(index, dut_event, ref_event, reason="value"):
    """One mismatch record per differing register of an rf event pair.

    A missing side (None) is treated as all-zero, so every register of an
    unmatched event is reported.
    """
    records = []
    for reg, field in enumerate(RF_FIELDS):
        exp = ref_event.get(field) if ref_event is not None else None
        got = dut_event.get(field) if dut_event is not None else None
        exp = exp if isinstance(exp, int) else 0
        got = got if isinstance(got, int) else 0
        if ref_event is None or dut_event is None or exp != got:
            anchor = ref_event if ref_event is not None else dut_event
            records.append(
                {
                    "index": index,
                    "kind": "rf",
                    "run": anchor.get("run", 0),
                    "toff": anchor.get("toff", 0),
                    "pe": anchor.get("pe", 0),
                    "reg": reg,
                    "exp": exp,
                    "got": got,
                    "reason": reason,
                }
            )
    return records


def make_mismatch(index, dut_event, ref_event, reason):
    """Build a report record for a differing event pair (one side may be None)."""
    source = ref_event if ref_event is not None else dut_event
    fields = value_fields(source)
    return {
        "index": index,
        "kind": source.get("kind", "?"),
        "run": source.get("run", 0),
        "cyc": source.get("cyc", 0),
        "pe": source.get("pe", 0),
        "addr": source.get("addr", 0),
        "exp": pick_value(ref_event, fields),
        "got": pick_value(dut_event, fields),
        "reason": reason,
    }


def compare(dut_events, ref_events, max_report):
    """Return (mismatches, matched_count).  Stops collecting at max_report.

    Non-rf events are compared positionally; rf events appearing in a mixed
    stream are compared register by register via ``rf_records``.
    """
    mismatches = []
    common = min(len(dut_events), len(ref_events))

    for idx in range(common):
        dut_event = dut_events[idx]
        ref_event = ref_events[idx]
        if event_key(dut_event) != event_key(ref_event):
            if ref_event.get("kind") == "rf" or dut_event.get("kind") == "rf":
                mismatches.extend(rf_records(idx + 1, dut_event, ref_event, "key"))
            else:
                mismatches.append(make_mismatch(idx + 1, dut_event, ref_event, "key"))
        elif ref_event.get("kind") == "rf":
            mismatches.extend(rf_records(idx + 1, dut_event, ref_event))
        else:
            fields = value_fields(ref_event)
            if any(dut_event.get(f) != ref_event.get(f) for f in fields):
                mismatches.append(make_mismatch(idx + 1, dut_event, ref_event, "value"))
        if len(mismatches) >= max_report:
            return mismatches[:max_report], common

    if len(dut_events) != len(ref_events):
        # One side ran out of events first: report the first unmatched event.
        if len(dut_events) > common:
            extra = dut_events[common]
            if extra.get("kind") == "rf":
                mismatches.extend(rf_records(common + 1, extra, None, "extra-dut"))
            else:
                mismatches.append(make_mismatch(common + 1, extra, None, "extra-dut"))
        else:
            missing = ref_events[common]
            if missing.get("kind") == "rf":
                mismatches.extend(rf_records(common + 1, None, missing, "missing-dut"))
            else:
                mismatches.append(make_mismatch(common + 1, None, missing, "missing-dut"))
        mismatches = mismatches[:max_report]

    return mismatches, common


def compare_rf(dut_events, ref_events, max_report):
    """Compare rf streams aligned by (run, toff, pe) and report the first
    register divergence in stream order.  Returns (mismatches, matched)."""
    ref_index = {}
    for event in ref_events:
        ref_index.setdefault(rf_key(event), []).append(event)
    dut_index = {}
    for event in dut_events:
        dut_index.setdefault(rf_key(event), []).append(event)

    ordered_keys = []
    seen = set()
    for event in list(ref_events) + list(dut_events):
        key = rf_key(event)
        if key not in seen:
            seen.add(key)
            ordered_keys.append(key)

    mismatches = []
    matched = 0
    for key in ordered_keys:
        dut_list = dut_index.get(key, [])
        ref_list = ref_index.get(key, [])
        shared = min(len(dut_list), len(ref_list))
        for pos in range(shared):
            matched += 1
            for record in rf_records(matched, dut_list[pos], ref_list[pos]):
                mismatches.append(record)
                if len(mismatches) >= max_report:
                    return mismatches[:max_report], matched
        for event in dut_list[shared:]:
            for record in rf_records(matched + 1, event, None, "extra-dut"):
                mismatches.append(record)
                if len(mismatches) >= max_report:
                    return mismatches[:max_report], matched
        for event in ref_list[shared:]:
            for record in rf_records(matched + 1, None, event, "missing-dut"):
                mismatches.append(record)
                if len(mismatches) >= max_report:
                    return mismatches[:max_report], matched

    return mismatches, matched


def format_mismatch(record, first):
    label = "first mismatch" if first else "mismatch"
    if record.get("kind") == "rf":
        text = (
            f"[DIFF] {label} kind=rf run={record['run']} toff={record['toff']} "
            f"pe={record['pe']} reg={record['reg']} "
            f"exp=0x{record['exp']:x} got=0x{record['got']:x}"
        )
        if record.get("reason") not in ("value", None):
            text += f" ({record['reason']})"
        return text
    suffix = "" if record["reason"] in ("key", "value") else f" ({record['reason']})"
    return (
        f"[DIFF] {label} event#={record['index']} kind={record['kind']} "
        f"run={record['run']} cyc={record['cyc']} pe={record['pe']} "
        f"addr={record['addr']} exp=0x{record['exp']:x} got=0x{record['got']:x}{suffix}"
    )


def build_arg_parser():
    parser = argparse.ArgumentParser(
        description="Diff two C-TRACE@1 event streams and report the first mismatch.",
    )
    parser.add_argument("--dut", required=True, help="DUT trace file")
    parser.add_argument("--ref", required=True, help="reference (golden) trace file")
    parser.add_argument(
        "--kinds",
        default=None,
        help="comma list of run,spad,dma,reg,commit,rf (default: all)",
    )
    parser.add_argument("--run", type=int, default=None, help="only this run index")
    parser.add_argument("--addr-from", type=parse_number, default=None, dest="addr_from")
    parser.add_argument("--addr-to", type=parse_number, default=None, dest="addr_to")
    parser.add_argument(
        "--max-report",
        type=int,
        default=10,
        dest="max_report",
        help="maximum number of mismatches to report (default: 10)",
    )
    return parser


def main(argv=None):
    args = build_arg_parser().parse_args(argv)
    if args.max_report < 1:
        print("[DIFF] error: --max-report must be >= 1", file=sys.stderr)
        return EXIT_INPUT

    try:
        allowed = resolve_kinds(args.kinds)
        dut_events = filter_events(
            load_events(args.dut), allowed, args.run, args.addr_from, args.addr_to
        )
        ref_events = filter_events(
            load_events(args.ref), allowed, args.run, args.addr_from, args.addr_to
        )
        if not dut_events or not ref_events:
            side = "dut" if not dut_events else "ref"
            raise InputError(f"no {side} events left after filtering")
    except InputError as exc:
        print(f"[DIFF] error: {exc}", file=sys.stderr)
        return EXIT_INPUT

    rf_only = allowed == {"rf"} or all(
        event.get("kind") == "rf" for event in dut_events + ref_events
    )
    if rf_only:
        mismatches, matched = compare_rf(dut_events, ref_events, args.max_report)
    else:
        mismatches, matched = compare(dut_events, ref_events, args.max_report)

    if not mismatches:
        if rf_only:
            print(f"[DIFF] PASS ({matched} rf events)")
        else:
            print(f"[DIFF] PASS ({matched} events)")
        return EXIT_PASS

    for position, record in enumerate(mismatches):
        print(format_mismatch(record, first=(position == 0)))
    return EXIT_DIFF


if __name__ == "__main__":
    sys.exit(main())