"""GPCP 4x4 的真实 IMEM 编码发射器。

把 Schedule 变成可以写进 IMEM 的 40-bit 指令字（每拍 16 个 PE，PE0 在 64-bit 槽低 40 位），
输出成 GPCP 仓库 `sw/soc/gen/*_prog.h` 同一格式的 C 头文件。

编码（`rtl/cgra/cgra_pkg.sv` 的 pack_inst）：
  [39:34] rsvd | [33:30] op | [29:25] src_a | [24:20] src_b | [19:16] dst | [15:0] imm

关于循环：GPCP 的 run 是从第 0 行顺序执行，非循环路径下 modulo 调度的
II < 跨度时必须**展开**：第 k 次迭代的操作放在 k*II + cycle，
微码长度 = (trip-1)*II + span。展开后同一 (cycle, unit) 不允许两条指令。
硬件循环（`--hw-loop`，默认关）例外：DFG 带 `trip_count > 1` 时微码只填一轮，
被 `loop_idx` 标记的 LD/ST 置 imm[14]，由 RTL 用 loop_idx 平移地址。
"""
from __future__ import annotations

from cgracc.emit.base import EmitError, Emitter
from cgracc.frontend.lower import RUNTIME_TRIPS
from cgracc.ir.dfg import DFG, Node
from cgracc.ir.model import MachineModel
from cgracc.ir.schedule import Schedule

# 与 cgra_pkg.sv 的 OP_* 一一对应（ISA v2：16..21 为 5-bit 扩展半区）
OPS = {
    "nop": 0x0, "mov": 0x1, "add": 0x2, "sub": 0x3, "mul": 0x4, "mac": 0x5,
    "lacc": 0x6, "shr": 0x7, "shl": 0x8, "and": 0x9, "xor": 0xA, "max": 0xB,
    "min": 0xC, "macl": 0xD, "ld": 0xE, "st": 0xF,
    "abs": 0x10, "shlv": 0x11, "shrv": 0x12, "clz": 0x13, "popc": 0x14,
    "bswap": 0x15, "or": 0x16,
}
# 操作数选择器（SRC_*）
SRC = {
    "r0": 0, "r1": 1, "r2": 2, "r3": 3, "r4": 4, "r5": 5, "r6": 6, "r7": 7,
    "r8": 8, "r9": 9, "r10": 10, "r11": 11, "r12": 12, "r13": 13,
    "r14": 14, "r15": 15,
    "n": 16, "e": 17, "s": 18, "w": 19, "zero": 20, "imm": 21, "acc": 22,
    "link": 23,
}
NOP_WORD = 0
# imm[14]=1：RTL 按 (imm[9:0] + loop_idx) & 0x3FF 计算有效地址，微码里是第 0 轮地址
LOOP_IMM_FLAG = 0x4000
# imm[13]=1：间接寻址（LD 地址取 src_a，ST 地址取 src_b 的低 11 位）；与 loop-idx 互斥
IND_IMM_FLAG = 0x2000


def _indirect(node: Node) -> bool:
    """间接 ld/st：显式标记，或切段/路由中转只搬 inputs/imm 时按唯一形状推导。"""
    return node.indirect_mem


def loop_ctrl_word(ctrl: dict | None) -> int:
    """段循环控制字 (count<<18)|(end<<9)|start；非循环段为 0。

    RTL 的 count 是 wr32[31:18]（14 位），trip 上限 16384。
    """
    if not ctrl:
        return 0
    return (((ctrl["count"] & 0x3FFF) << 18) | ((ctrl["end"] & 0x1FF) << 9)
            | (ctrl["start"] & 0x1FF))


def _runtime_trip(dfg_name: str) -> str | None:
    """运行期 trip 的 host 表达式（lower 阶段按函数名登记）。

    DFG 名由 clic 加 `_c`/`_sN` 后缀，所以按函数名前缀匹配。
    """
    for fn, expr in RUNTIME_TRIPS.items():
        if dfg_name == fn or dfg_name.startswith(fn + "_"):
            return expr
    return None


def _sym(name: str) -> str:
    return "".join(c if c.isalnum() else "_" for c in name).lower()


def _ptag(key: str) -> str:
    """参数名 %0 → P0（IR 里 -O2 后只剩序号）。"""
    d = "".join(c for c in key if c.isdigit())
    return "P" + (d or "0")


def _abi_order(d: dict):
    """按 spad 地址排序，保证导出顺序与参数顺序一致。"""
    return sorted(d.items(), key=lambda kv: (kv[1], kv[0]))


def pack_inst(op: int, src_a: int, src_b: int, dst: int, imm: int,
              jmp: bool = False, jtgt: int = 0) -> int:
    # op 5-bit：低 4 位在 [33:30]，最高位在空闲的 [46]（ISA v2/G2）。
    # 旧 4-bit op 的高位恒 0，编码与历史微码逐位一致。
    w = (((op & 0xF) << 30) | (((op >> 4) & 0x1) << 46)
         | ((src_a & 0x1F) << 25) | ((src_b & 0x1F) << 20)
         | ((dst & 0xF) << 16) | (imm & 0xFFFF))
    if jmp:
        w |= 1 << 34
        w |= (jtgt & 0x7FF) << 35
    return w


def unpack_inst(word: int) -> dict:
    """反向解码（测试与调试用）。"""
    return {
        "op": ((word >> 30) & 0xF) | (((word >> 46) & 0x1) << 4),
        "src_a": (word >> 25) & 0x1F,
        "src_b": (word >> 20) & 0x1F,
        "dst": (word >> 16) & 0xF,
        "imm": word & 0xFFFF,
    }


class Gpcp4x4Emitter(Emitter):
    # 最近一次 _build 的段循环控制（trip_count==1 时 None），emit_segments 逐段取用
    loop_ctrl: dict | None = None

    def emit(self, schedule: Schedule, dfg: DFG, model: MachineModel) -> str:
        grid, total, units, mem_pts, trip, runs = self._build(schedule, dfg, model)
        return self._header(dfg, schedule, total, units, grid, model, mem_pts,
                            trip, runs, self.loop_ctrl)

    def _build(self, schedule: Schedule, dfg: DFG, model: MachineModel):
        units = model.compute.units
        span = schedule.cycles()
        rt_trip = _runtime_trip(dfg.name)
        loop = dfg.trip_count > 1 or rt_trip is not None
        if loop:
            step = 0
            # 运行期 trip：微码就是一轮，count 由主机按实参写（这里置 0 占位）
            trip = max(dfg.trip_count, 1) if rt_trip is None else 1
            runs = max(schedule.runs, 1) if rt_trip is None else 1
            # 微码只放一轮（span 行）；硬件循环靠 loop_ctrl 回跳重复 trip 次，
            # RTL 的 num_cycles 是"总执行行数"，由主机按 span*trip 传入。
            total = span
        else:
            step = schedule.ii or span
            trip = schedule.trips_per_run or max(dfg.trip_count, 1)
            runs = max(schedule.runs, 1)
            total = schedule.per_run_cycles(dfg.trip_count)
        if total > model.time.max_run_cycles:
            raise EmitError(
                f"单次 run 需要 {total} 拍，超过上限 {model.time.max_run_cycles}")
        if units != 16:
            raise EmitError(f"GPCP 4x4 的 IMEM 一行是 16 个 PE，模型里是 {units}")

        by_id = {n.id: n for n in dfg.nodes}
        grid = [[NOP_WORD] * units for _ in range(total)]

        # 存储访问点：把编译器选定的坐标作为宏导出，C 侧不再写死数字
        mem_pts: list[tuple[str, str, int]] = []
        for n in dfg.nodes:
            if n.space is not None and n.imm is not None:
                mem_pts.append((n.id, n.space, n.imm))

        self.loop_ctrl = ({"start": 0, "end": total - 1,
                           "count": trip - 1 if rt_trip is None else 0,
                           "runtime": rt_trip is not None}
                          if (loop and total > 0
                              and not getattr(dfg, "jump", False)) else None)

        for it in range(1 if loop else trip):
            for slot in schedule.slots:
                t = it * step + slot.cycle
                if t >= total:
                    raise EmitError(f"节点 '{slot.node}' 展开到第 {t} 拍，超出 {total}")
                if grid[t][slot.unit] != NOP_WORD:
                    raise EmitError(
                        f"(cycle {t}, unit {slot.unit}) 被两条指令占用（展开后冲突）")
                node = by_id[slot.node]
                # 展开路径（无硬件循环，如 tiled）：带 loop_idx 的 ld/st 第 it 轮
                # 地址 +it（软件物化），否则所有轮读同一地址。
                _ia = 0
                if (not loop and it > 0 and node.op in ("ld", "st")
                        and getattr(node, "loop_idx", False) and not _indirect(node)):
                    _ia = it
                word = self._encode(node, by_id, schedule, slot.unit, model,
                                    imm_add=_ia)
                if (loop and node.op in ("ld", "st")
                        and getattr(node, "loop_idx", False)
                        and not _indirect(node)):
                    # IND 与 loop-idx 互斥：间接访问的地址完全来自操作数
                    word |= LOOP_IMM_FLAG
                grid[t][slot.unit] = word
        # 分支循环：最后一行每个 tile 都打 jmp，目标回 0（阵列 lockstep 跳）
        if getattr(dfg, "jump", False) and total > 0:
            for _u in range(units):
                # 只置 jmp 位、jtgt=0；保留该行原有指令（最后一条指令与跳转同拍）
                grid[total - 1][_u] = (grid[total - 1][_u]
                                       & ~(0x7FF << 35)) | (1 << 34)
        return grid, total, units, mem_pts, trip, runs

    def emit_segments(self, parts, model: MachineModel, name: str = "prog") -> str:
        """多段 run 序列：图超过一次 run 上限时，每段一条独立微码。

        段间数据走 spad，spad/寄存器跨 run 保持，所以主机只要按顺序装载、
        启动每一段即可。`parts` 是 [(DFG, Schedule), ...]（已做寄存器分配）。
        """
        grids: list[list[list[int]]] = []
        rows: list[int] = []          # 每段 IMEM 行数（装载量）
        cycles: list[int] = []        # 每段运行拍数（num_cycles）
        loop_ctrls: list[dict | None] = []
        units = 0
        mem_pts: list[tuple[int, str, str, int]] = []
        for i, (dfg, sched) in enumerate(parts):
            grid, total, units, pts, _trip, _runs = self._build(sched, dfg, model)
            grids.append(grid)
            rows.append(total)
            lc = self.loop_ctrl
            if getattr(dfg, "jump", False):
                # 分支循环：每轮回跳有 1 拍取指气泡，故 trip*(rows+1)
                run = (total + 1) * max(int(dfg.trip_count), 1)
            else:
                run = (total * (lc["count"] + 1)
                       if (lc and not lc.get("runtime")) else total)
            cycles.append(run)
            loop_ctrls.append(lc)
            mem_pts += [(i, nid, space, addr) for nid, space, addr in pts]

        sym = "".join(c if c.isalnum() else "_" for c in name).lower()
        macro = sym.upper()
        offsets, acc = [], 0
        for r in rows:
            offsets.append(acc)
            acc += r * units
        n = len(grids)

        lines = [
            "/* 由 cgracc 生成，勿手改。",
            f" * {name}：关键路径超过单次 run 上限，切成 {n} 段顺序执行。",
            f" * 每段拍数 {cycles}，共 {sum(cycles)} 拍；段间数据经 spad 传递。",
            f" * 主机：for (s = 0; s < {macro}_PROG_SEGMENTS; s++) {{",
            f" *         imem_load(base, &{sym}_prog[{sym}_seg_offset[s]],",
            f" *                   {sym}_seg_rows[s] * {units});",
            f" *         run(base, {sym}_seg_cycles[s]);",
            " *       }",
            " * 编码：pack_inst(op, src_a, src_b, dst, imm)；PE0 在每行 64-bit 槽低 40 位。 */",
            f"#ifndef {macro}_PROG_H",
            f"#define {macro}_PROG_H",
            "",
            "#include <stdint.h>",
            "",
            f"#define {macro}_PROG_SEGMENTS {n}",
            f"#define {macro}_PROG_CYCLES_TOTAL {sum(cycles)}",
            f"#define {macro}_PROG_PES {units}",
            "",
            f"static const unsigned int {sym}_seg_rows[{n}] = {{"
            + ", ".join(str(r) for r in rows) + "};",
            f"static const unsigned int {sym}_seg_cycles[{n}] = {{"
            + ", ".join(str(c) for c in cycles) + "};",
            f"static const unsigned int {sym}_seg_offset[{n}] = {{"
            + ", ".join(str(o) for o in offsets) + "};",
        ]
        if any(c is not None for c in loop_ctrls):
            lines += [
                f"#define {macro}_PROG_HW_LOOP 1",
                f"static const unsigned int {sym}_seg_loop_ctrl[{n}] = {{"
                + ", ".join(str(loop_ctrl_word(c)) for c in loop_ctrls) + "};",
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
            f"static const uint64_t {sym}_prog[{acc}]",
            "    __attribute__((aligned(8))) = {",
        ]
        for grid in grids:
            for row in grid:
                lines.append(",".join(f"0x{w:010x}u" for w in row) + ",")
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
            "#include <stdint.h>",
            "",
        ]
        lines += blocks
        lines += [f"#endif /* {sym_file}_KERNELS_H */", ""]
        return "\n".join(lines)

    def _multi_one(self, k: dict, model: MachineModel) -> list[str]:
        lang = k["lang"]
        sym = _sym(k["name"])
        macro = sym.upper()
        grids, rows, cycles = [], [], []
        loop_ctrls: list[dict | None] = []
        units = 0
        mem_pts: list[tuple[int, str, str, int]] = []
        for i, (dfg, sched) in enumerate(k["parts"]):
            grid, total, units, pts, _trip, _runs = self._build(sched, dfg, model)
            grids.append(grid)
            rows.append(total)
            lc = self.loop_ctrl
            if getattr(dfg, "jump", False):
                cycles.append((total + 1) * max(int(dfg.trip_count), 1))
            else:
                cycles.append(total * (lc["count"] + 1)
                              if (lc and not lc.get("runtime")) else total)
            loop_ctrls.append(lc)
            mem_pts += [(i, nid, space, addr) for nid, space, addr in pts]

        offsets, acc = [], 0
        for r in rows:
            offsets.append(acc)
            acc += r * units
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
        if any(c is not None for c in loop_ctrls):
            lines.append(f"#define {macro}_PROG_HW_LOOP 1")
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
            f"static const unsigned int {sym}_seg_rows[{n}] = {{"
            + ", ".join(str(r) for r in rows) + "};",
            f"static const unsigned int {sym}_seg_cycles[{n}] = {{"
            + ", ".join(str(c) for c in cycles) + "};",
            f"static const unsigned int {sym}_seg_offset[{n}] = {{"
            + ", ".join(str(o) for o in offsets) + "};",
        ]
        if any(c is not None for c in loop_ctrls):
            lines.append(
                f"static const unsigned int {sym}_seg_loop_ctrl[{n}] = {{"
                + ", ".join(str(loop_ctrl_word(c)) for c in loop_ctrls) + "};")
        lines += [
            "",
            f"static const uint64_t {sym}_prog[{acc}]",
            "    __attribute__((aligned(8))) = {",
        ]
        for grid in grids:
            for row in grid:
                lines.append(",".join(f"0x{w:010x}u" for w in row) + ",")
        lines += ["};", ""]
        return lines

    # ---------------- 单条指令 ----------------
    def _encode(self, node: Node, by_id: dict[str, Node], schedule: Schedule,
                cons_unit: int, model: MachineModel, imm_add: int = 0) -> int:
        op = OPS.get(node.op)
        if op is None:
            raise EmitError(f"算子 '{node.op}' 不在 GPCP ISA 里（{', '.join(sorted(OPS))}）")

        ins = list(node.inputs)
        indirect = _indirect(node)
        if node.op == "ld" and not indirect:
            # ld 从 spad 读，inputs 里的 st 只是调度依赖，不参与操作数编码
            src_a = src_b = SRC["zero"]
        elif indirect:
            if not ins or (node.op == "st" and len(ins) < 2):
                raise EmitError(f"间接 {node.op} 节点 '{node.id}' 缺少地址操作数")
            # LD：地址取操作数 A；ST：写数据取 A、地址取 B（与 cgra_pe 一致）
            src_a = self._sel(ins[0], by_id, schedule, cons_unit, model)
            src_b = (SRC["zero"] if node.op == "ld"
                     else self._sel(ins[1], by_id, schedule, cons_unit, model))
        else:
            src_a = self._sel(ins[0], by_id, schedule, cons_unit, model) if len(ins) > 0 else SRC["zero"]
            src_b = self._sel(ins[1], by_id, schedule, cons_unit, model) if len(ins) > 1 else SRC["zero"]

        dst = 0
        if node.dst:
            if not (node.dst.startswith("r") and node.dst[1:].isdigit()):
                raise EmitError(f"节点 '{node.id}' 的 dst='{node.dst}' 不是 r0..r15")
            dst = int(node.dst[1:])
            if dst > 15:
                raise EmitError(f"节点 '{node.id}' 的 dst={node.dst} 超出 r0..r15")

        imm = IND_IMM_FLAG if indirect else ((node.imm or 0) + int(imm_add)) & 0xFFFF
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
                if idx <= 15:
                    return idx
            if producer.op == "macl":        # macl 的用途就是把结果发到 link
                return SRC["link"]
            if producer.op in ("mac", "lacc"):
                return SRC["acc"]
            raise EmitError(
                f"操作数 '{name}' 由节点 '{producer.id}'（{producer.op}）产生，"
                f"但它没有写 r0..r15，无法作为源")
        raise EmitError(
            f"操作数 '{name}' 无法编码：只支持 r0..r15 / n / e / s / w / zero / imm / acc / link 或节点 id")

    # ---------------- 输出 ----------------
    @staticmethod
    def _header(dfg: DFG, schedule: Schedule, total: int, units: int,
                grid: list[list[int]], model: MachineModel,
                mem_pts: list[tuple[str, str, int]], trip: int, runs: int,
                loop_ctrl: dict | None = None) -> str:
        sym = "".join(c if c.isalnum() else "_" for c in dfg.name).lower()
        macro = sym.upper()
        lines = [
            "/* 由 cgracc 生成，勿手改。",
            f" * DFG {dfg.name}：{len(dfg.nodes)} 个算子，"
            f"span {schedule.cycles()}，II {schedule.ii or '-'}，"
            f"迭代 {dfg.trip_count} 次 → 每次 run 展开 {trip} 次、共 {runs} 次 run，"
            f"单次 {total} 拍 x {units} PE。",
            " * 编码：pack_inst(op, src_a, src_b, dst, imm)；PE0 在每行 64-bit 槽低 40 位。"
            " 寄存器/spad 跨 run 保持，主机重复 RUNS 次即可。 */",
            f"#ifndef {macro}_PROG_H",
            f"#define {macro}_PROG_H",
            "",
            "#include <stdint.h>",
            "",
            f"#define {macro}_PROG_ROWS {total}",
            f"#define {macro}_PROG_CYCLES "
            f"{total * (loop_ctrl['count'] + 1) if (loop_ctrl and not loop_ctrl.get('runtime')) else total}",
            f"#define {macro}_PROG_RUNS {runs}",
            f"#define {macro}_PROG_TRIPS_PER_RUN {trip}",
            f"#define {macro}_PROG_PES {units}",
        ]
        if loop_ctrl:
            lines += [
                f"#define {macro}_PROG_HW_LOOP 1",
                f"static const unsigned int {sym}_seg_loop_ctrl[1] = "
                f"{{ {loop_ctrl_word(loop_ctrl)} }};",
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
            f"static const uint64_t {sym}_prog[{total * units}]",
            "    __attribute__((aligned(8))) = {",
        ]
        for row in grid:
            lines.append(",".join(f"0x{w:010x}u" for w in row) + ",")
        lines += ["};", "", f"#endif /* {macro}_PROG_H */", ""]
        return "\n".join(lines)
