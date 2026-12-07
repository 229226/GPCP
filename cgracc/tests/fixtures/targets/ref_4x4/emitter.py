"""测试用参考目标的 IMEM 编码发射器。

把 Schedule 变成可以写进 IMEM 的 32-bit 指令字（每拍 16 个 PE，PE0 在低 32 位），
输出成 C 头文件。它与生产硬件无关，只固定编译器的编码契约。

编码（`rtl/cgra/cgra_pkg.sv` 的 pack_inst）：
  [31] rsvd | [30:27] op | [26:23] src_a | [22:19] src_b | [18:16] dst | [15:0] imm

关于循环：目标机器没有硬件循环计数器，一次 run 是从第 0 行顺序执行。因此
modulo 调度的 II < 跨度时必须**展开**：第 k 次迭代的操作放在 k*II + cycle，
微码长度 = (trip-1)*II + span。展开后同一 (cycle, unit) 不允许两条指令。
"""
from __future__ import annotations

from cgracc.emit.base import EmitError, Emitter
from cgracc.ir.dfg import DFG, Node
from cgracc.ir.model import MachineModel
from cgracc.ir.schedule import Schedule

# 与 cgra_pkg.sv 的 OP_* 一一对应
OPS = {
    "nop": 0x0, "mov": 0x1, "add": 0x2, "sub": 0x3, "mul": 0x4, "mac": 0x5,
    "lacc": 0x6, "shr": 0x7, "shl": 0x8, "and": 0x9, "xor": 0xA, "max": 0xB,
    "min": 0xC, "macl": 0xD, "ld": 0xE, "st": 0xF,
}
# 操作数选择器（SRC_*）
SRC = {
    "r0": 0, "r1": 1, "r2": 2, "r3": 3, "r4": 4, "r5": 5, "r6": 6, "r7": 7,
    "n": 8, "e": 9, "s": 10, "w": 11, "zero": 12, "imm": 13, "acc": 14, "link": 15,
}
NOP_WORD = 0


def _sym(name: str) -> str:
    return "".join(c if c.isalnum() else "_" for c in name).lower()


def _ptag(key: str) -> str:
    """参数名 %0 → P0（IR 里 -O2 后只剩序号）。"""
    d = "".join(c for c in key if c.isdigit())
    return "P" + (d or "0")


def _abi_order(d: dict):
    """按 spad 地址排序，保证导出顺序与参数顺序一致。"""
    return sorted(d.items(), key=lambda kv: (kv[1], kv[0]))


def pack_inst(op: int, src_a: int, src_b: int, dst: int, imm: int) -> int:
    return (((op & 0xF) << 27) | ((src_a & 0xF) << 23) | ((src_b & 0xF) << 19)
            | ((dst & 0x7) << 16) | (imm & 0xFFFF))


def unpack_inst(word: int) -> dict:
    """反向解码（测试与调试用）。"""
    return {
        "op": (word >> 27) & 0xF,
        "src_a": (word >> 23) & 0xF,
        "src_b": (word >> 19) & 0xF,
        "dst": (word >> 16) & 0x7,
        "imm": word & 0xFFFF,
    }


class Ref4x4Emitter(Emitter):
    def emit(self, schedule: Schedule, dfg: DFG, model: MachineModel) -> str:
        grid, total, units, mem_pts, trip, runs = self._build(schedule, dfg, model)
        return self._header(dfg, schedule, total, units, grid, model, mem_pts,
                            trip, runs)

    def _build(self, schedule: Schedule, dfg: DFG, model: MachineModel):
        units = model.compute.units
        span = schedule.cycles()
        step = schedule.ii or span
        trip = schedule.trips_per_run or max(dfg.trip_count, 1)
        runs = max(schedule.runs, 1)
        total = schedule.per_run_cycles(dfg.trip_count)
        if total > model.time.max_run_cycles:
            raise EmitError(
                f"单次 run 需要 {total} 拍，超过上限 {model.time.max_run_cycles}")
        if units != 16:
            raise EmitError(f"ref_4x4 的 IMEM 一行是 16 个 PE，模型里是 {units}")

        by_id = {n.id: n for n in dfg.nodes}
        grid = [[NOP_WORD] * units for _ in range(total)]

        # 存储访问点：把编译器选定的坐标作为宏导出，C 侧不再写死数字
        mem_pts: list[tuple[str, str, int]] = []
        for n in dfg.nodes:
            if n.space is not None and n.imm is not None:
                mem_pts.append((n.id, n.space, n.imm))

        for it in range(trip):
            for slot in schedule.slots:
                t = it * step + slot.cycle
                if t >= total:
                    raise EmitError(f"节点 '{slot.node}' 展开到第 {t} 拍，超出 {total}")
                if grid[t][slot.unit] != NOP_WORD:
                    raise EmitError(
                        f"(cycle {t}, unit {slot.unit}) 被两条指令占用（展开后冲突）")
                grid[t][slot.unit] = self._encode(by_id[slot.node], by_id,
                                                  schedule, slot.unit, model)
        return grid, total, units, mem_pts, trip, runs

    def emit_segments(self, parts, model: MachineModel, name: str = "prog") -> str:
        """多段 run 序列：图超过一次 run 上限时，每段一条独立微码。

        段间数据走 spad，spad/寄存器跨 run 保持，所以主机只要按顺序装载、
        启动每一段即可。`parts` 是 [(DFG, Schedule), ...]（已做寄存器分配）。
        """
        grids: list[list[list[int]]] = []
        cycles: list[int] = []
        units = 0
        mem_pts: list[tuple[int, str, str, int]] = []
        for i, (dfg, sched) in enumerate(parts):
            grid, total, units, pts, _trip, _runs = self._build(sched, dfg, model)
            grids.append(grid)
            cycles.append(total)
            mem_pts += [(i, nid, space, addr) for nid, space, addr in pts]

        sym = "".join(c if c.isalnum() else "_" for c in name).lower()
        macro = sym.upper()
        offsets, acc = [], 0
        for c in cycles:
            offsets.append(acc)
            acc += c * units
        n = len(grids)

        lines = [
            "/* 由 cgracc 生成，勿手改。",
            f" * {name}：关键路径超过单次 run 上限，切成 {n} 段顺序执行。",
            f" * 每段拍数 {cycles}，共 {sum(cycles)} 拍；段间数据经 spad 传递。",
            f" * 主机：for (s = 0; s < {macro}_PROG_SEGMENTS; s++) {{",
            f" *         imem_load(base, &{sym}_prog[{sym}_seg_offset[s]],",
            f" *                   {sym}_seg_cycles[s] * {units});",
            f" *         run(base, {sym}_seg_cycles[s]);",
            " *       }",
            " * 编码：pack_inst(op, src_a, src_b, dst, imm)；PE0 在每行低 32 位。 */",
            f"#ifndef {macro}_PROG_H",
            f"#define {macro}_PROG_H",
            "",
            f"#define {macro}_PROG_SEGMENTS {n}",
            f"#define {macro}_PROG_CYCLES_TOTAL {sum(cycles)}",
            f"#define {macro}_PROG_PES {units}",
            "",
            f"static const unsigned int {sym}_seg_cycles[{n}] = {{"
            + ", ".join(str(c) for c in cycles) + "};",
            f"static const unsigned int {sym}_seg_offset[{n}] = {{"
            + ", ".join(str(o) for o in offsets) + "};",
        ]
        for i, nid, space, addr in mem_pts:
            sp = model.store.get(space)
            if sp is None:
                continue
            tag = "".join(c if c.isalnum() else "_" for c in nid).upper()
            lines += [
                f"#define {macro}_S{i}_{tag}_SPACE \"{space}\"",
                f"#define {macro}_S{i}_{tag}_BANK {addr // sp.words_per_bank}",
                f"#define {macro}_S{i}_{tag}_WORD {addr % sp.words_per_bank}",
            ]
        lines += [
            "",
            f"static const unsigned int {sym}_prog[{acc}]",
            "    __attribute__((aligned(8))) = {",
        ]
        for grid in grids:
            for row in grid:
                lines.append(",".join(f"0x{w:08x}u" for w in row) + ",")
        lines += ["};", "", f"#endif /* {macro}_PROG_H */", ""]
        return "\n".join(lines)

    def emit_multi(self, kernels: list[dict], model: MachineModel,
                   name: str = "kernels") -> str:
        """M7：一个 C 文件里的多个内核 → 同一个头文件。

        `kernels` 每项 = {"name", "lang", "parts"}；parts 是已做寄存器分配的
        [(DFG, Schedule), ...]。每个内核自带前缀，符号互不冲突；每个内核都把
        自己的 spad 调用约定（输入/输出基址、字数、每个地址的 Q）导出成宏，
        主机不需要知道任何数字（更不写死坐标）。
        """
        sym_file = _sym(name).upper()
        blocks: list[str] = []
        for k in kernels:
            blocks += self._multi_one(k, model)

        lines = [
            "/* 由 cgracc 生成，勿手改。",
            f" * {name}：{len(kernels)} 个可下沉内核"
            + ("（%s）" % "、".join(k["name"] for k in kernels) if kernels else ""),
            " *",
            " * 调用约定（主机 → 内核，全部经 spad）:",
            " *   1. 输入按 2^-Q 量化后写进 <K>_IN_P<n>_BASE 起的 <K>_IN_P<n>_WORDS 个字；",
            " *   2. 标量参数写进 <K>_SCALAR_BASE（共 <K>_SCALAR_WORDS 个）；",
            " *   3. 按 <K>_seg_offset / <K>_seg_cycles 依次装载、启动每段（spad 跨段保持）；",
            " *   4. 从 <K>_OUT_P<n>_BASE 读回，按 <K>_OUT_P<n>_Q 还原。",
            " *   每个内核只用自己那组地址；两次调用之间主机自行搬运输入输出。 */",
            f"#ifndef {sym_file}_KERNELS_H",
            f"#define {sym_file}_KERNELS_H",
            "",
        ]
        lines += blocks
        lines += [f"#endif /* {sym_file}_KERNELS_H */", ""]
        return "\n".join(lines)

    def _multi_one(self, k: dict, model: MachineModel) -> list[str]:
        lang = k["lang"]
        sym = _sym(k["name"])
        macro = sym.upper()
        grids, cycles = [], []
        units = 0
        mem_pts: list[tuple[int, str, str, int]] = []
        for i, (dfg, sched) in enumerate(k["parts"]):
            grid, total, units, pts, _trip, _runs = self._build(sched, dfg, model)
            grids.append(grid)
            cycles.append(total)
            mem_pts += [(i, nid, space, addr) for nid, space, addr in pts]

        offsets, acc = [], 0
        for c in cycles:
            offsets.append(acc)
            acc += c * units
        n = len(grids)

        def words(d: dict) -> int:
            return sum(d.values())

        in_base = min(lang.inputs.values()) if lang.inputs else 0
        out_base = min(lang.outputs.values()) if lang.outputs else 0
        sbase = min(lang.scalars.values()) if lang.scalars else 0

        lines = [
            f"/* ---- 内核 {k['name']}：{n} 段，共 {sum(cycles)} 拍 ---- */",
            f"#define {macro}_PES {units}",
            f"#define {macro}_SEGMENTS {n}",
            f"#define {macro}_CYCLES_TOTAL {sum(cycles)}",
            f"#define {macro}_IN_BASE {in_base}",
            f"#define {macro}_IN_WORDS {words(lang.input_words)}",
            f"#define {macro}_OUT_BASE {out_base}",
            f"#define {macro}_OUT_WORDS {words(lang.output_words)}",
            f"#define {macro}_SCALAR_BASE {sbase}",
            f"#define {macro}_SCALAR_WORDS {len(lang.scalars)}",
        ]
        for key, base in _abi_order(lang.inputs):
            tag = _ptag(key)
            cnt = lang.input_words.get(key, 0)
            lines += [
                f"#define {macro}_IN_{tag}_BASE {base}",
                f"#define {macro}_IN_{tag}_WORDS {cnt}",
                f"static const signed char {sym}_in_{tag.lower()}_q[{cnt}] = {{"
                + ", ".join(str(lang.scales.get(base + i, 15)) for i in range(cnt)) + "};",
            ]
        for key, base in _abi_order(lang.outputs):
            tag = _ptag(key)
            cnt = lang.output_words.get(key, 0)
            lines += [
                f"#define {macro}_OUT_{tag}_BASE {base}",
                f"#define {macro}_OUT_{tag}_WORDS {cnt}",
                f"static const signed char {sym}_out_{tag.lower()}_q[{cnt}] = {{"
                + ", ".join(str(lang.scales.get(base + i, 15)) for i in range(cnt)) + "};",
            ]
        if lang.scalars:
            addrs = list(lang.scalars.values())
            lines.append(
                f"static const signed char {sym}_scalar_q[{len(addrs)}] = {{"
                + ", ".join(str(lang.scales.get(a, 15)) for a in addrs) + "};")

        for i, nid, space, addr in mem_pts:
            sp = model.store.get(space)
            if sp is None:
                continue
            tag = "".join(c if c.isalnum() else "_" for c in nid).upper()
            lines += [
                f"#define {macro}_S{i}_{tag}_SPACE \"{space}\"",
                f"#define {macro}_S{i}_{tag}_BANK {addr // sp.words_per_bank}",
                f"#define {macro}_S{i}_{tag}_WORD {addr % sp.words_per_bank}",
            ]

        lines += [
            f"static const unsigned int {sym}_seg_cycles[{n}] = {{"
            + ", ".join(str(c) for c in cycles) + "};",
            f"static const unsigned int {sym}_seg_offset[{n}] = {{"
            + ", ".join(str(o) for o in offsets) + "};",
            "",
            f"static const unsigned int {sym}_prog[{acc}]",
            "    __attribute__((aligned(8))) = {",
        ]
        for grid in grids:
            for row in grid:
                lines.append(",".join(f"0x{w:08x}u" for w in row) + ",")
        lines += ["};", ""]
        return lines

    # ---------------- 单条指令 ----------------
    def _encode(self, node: Node, by_id: dict[str, Node], schedule: Schedule,
                cons_unit: int, model: MachineModel) -> int:
        op = OPS.get(node.op)
        if op is None:
            raise EmitError(f"算子 '{node.op}' 不在目标 ISA 里（{', '.join(sorted(OPS))}）")

        ins = list(node.inputs)
        if node.op == "ld":
            # ld 从 spad 读，inputs 里的 st 只是调度依赖，不参与操作数编码
            src_a = src_b = SRC["zero"]
        else:
            src_a = self._sel(ins[0], by_id, schedule, cons_unit, model) if len(ins) > 0 else SRC["zero"]
            src_b = self._sel(ins[1], by_id, schedule, cons_unit, model) if len(ins) > 1 else SRC["zero"]

        dst = 0
        if node.dst:
            if not (node.dst.startswith("r") and node.dst[1:].isdigit()):
                raise EmitError(f"节点 '{node.id}' 的 dst='{node.dst}' 不是 r0..r7")
            dst = int(node.dst[1:])
            if dst > 7:
                raise EmitError(f"节点 '{node.id}' 的 dst={node.dst} 超出 r0..r7")

        imm = (node.imm or 0) & 0xFFFF
        return pack_inst(op, src_a, src_b, dst, imm)

    @staticmethod
    def _sel(name: str, by_id: dict[str, Node], schedule: Schedule | None = None,
             cons_unit: int | None = None, model: MachineModel | None = None) -> int:
        if name in SRC:
            return SRC[name]
        if name in by_id:
            producer = by_id[name]
            if producer.dst and producer.dst.startswith("r") and producer.dst[1:].isdigit():
                idx = int(producer.dst[1:])
                if not (producer.op == "ld"):
                    pass
                if schedule is not None and cons_unit is not None and model is not None:
                    try:
                        pu = schedule.slot(producer.id).unit
                    except KeyError:
                        pu = cons_unit
                    if pu != cons_unit:
                        ic = model.interconnect
                        if ic is None:
                            raise EmitError(
                                f"'{producer.id}' 与消费者跨 PE，但架构没有 interconnect 契约")
                        if pu == cons_unit - ic.cols:
                            return SRC["n"]
                        if pu == cons_unit + ic.cols:
                            return SRC["s"]
                        if pu == cons_unit - 1:
                            return SRC["w"]      # 生产者在西边 → 用 w 端口读
                        if pu == cons_unit + 1:
                            return SRC["e"]      # 生产者在东边 → 用 e 端口读
                        raise EmitError(
                            f"'{producer.id}'（unit {pu}）到 unit {cons_unit} 不相邻，"
                            f"无法用单跳寄存器编码")
                if idx <= 7:
                    return idx
            if producer.op == "macl":        # macl 的用途就是把结果发到 link
                return SRC["link"]
            if producer.op in ("mac", "lacc"):
                return SRC["acc"]
            raise EmitError(
                f"操作数 '{name}' 由节点 '{producer.id}'（{producer.op}）产生，"
                f"但它没有写 r0..r7，无法作为源")
        raise EmitError(
            f"操作数 '{name}' 无法编码：只支持 r0..r7 / n / e / s / w / zero / imm / acc / link 或节点 id")

    # ---------------- 输出 ----------------
    @staticmethod
    def _header(dfg: DFG, schedule: Schedule, total: int, units: int,
                grid: list[list[int]], model: MachineModel,
                mem_pts: list[tuple[str, str, int]], trip: int, runs: int) -> str:
        sym = "".join(c if c.isalnum() else "_" for c in dfg.name).lower()
        macro = sym.upper()
        lines = [
            "/* 由 cgracc 生成，勿手改。",
            f" * DFG {dfg.name}：{len(dfg.nodes)} 个算子，"
            f"span {schedule.cycles()}，II {schedule.ii or '-'}，"
            f"迭代 {dfg.trip_count} 次 → 每次 run 展开 {trip} 次、共 {runs} 次 run，"
            f"单次 {total} 拍 x {units} PE。",
            " * 编码：pack_inst(op, src_a, src_b, dst, imm)；PE0 在每行低 32 位。"
            " 寄存器/spad 跨 run 保持，主机重复 RUNS 次即可。 */",
            f"#ifndef {macro}_PROG_H",
            f"#define {macro}_PROG_H",
            "",
            f"#define {macro}_PROG_CYCLES {total}",
            f"#define {macro}_PROG_RUNS {runs}",
            f"#define {macro}_PROG_TRIPS_PER_RUN {trip}",
            f"#define {macro}_PROG_PES {units}",
        ]
        for nid, space, addr in mem_pts:
            sp = model.store.get(space)
            if sp is None:
                continue
            tag = "".join(c if c.isalnum() else "_" for c in nid).upper()
            # 导出的是**逻辑** bank/word（主机窗口/软件 ABI 的坐标）；
            # 物理映射由 RTL 的 spad_swz 在访问时完成。
            lines += [
                f"#define {macro}_{tag}_SPACE \"{space}\"",
                f"#define {macro}_{tag}_BANK {addr // sp.words_per_bank}",
                f"#define {macro}_{tag}_WORD {addr % sp.words_per_bank}",
            ]
        lines += [
            "",
            f"static const unsigned int {sym}_prog[{total * units}]",
            "    __attribute__((aligned(8))) = {",
        ]
        for row in grid:
            lines.append(",".join(f"0x{w:08x}u" for w in row) + ",")
        lines += ["};", "", f"#endif /* {macro}_PROG_H */", ""]
        return "\n".join(lines)
