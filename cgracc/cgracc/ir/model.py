"""机器模型：架构方提供给编译器的唯一描述。

五段契约（docs/porting.md）：
  time_model  时间怎么推进、单次运行多长
  compute     有哪些算子、几位宽、几拍、每拍能发几条
  store       存储容量 / 银行 / 端口 / 读写时序
  move        搬运引擎的粒度、并发、同步方式
  （发射器单独提供：<target-root>/<name>/emitter.py）

这里的字段有两个义务：要么被生成器查询，要么被检查器验证。做不到的字段不要加。
"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import yaml

API_VERSION = 1


class ModelError(ValueError):
    """模型文件不合法（比"生成的调度不合法"更早，属于接入错误）。"""


@dataclass(frozen=True)
class Op:
    name: str
    inputs: int
    latency: int
    writes: tuple[str, ...] = ()
    reads: tuple[str, ...] = ()


@dataclass(frozen=True)
class Compute:
    units: int
    issue_per_unit_per_cycle: int
    registers: int
    acc: bool
    link: bool
    ops: dict[str, Op]
    private_registers: bool = False   # 每个 unit 有私有寄存器堆：寄存器依赖必须同 unit

    def op(self, name: str) -> Op:
        if name not in self.ops:
            raise ModelError(f"算子 '{name}' 不在模型里（可用：{', '.join(sorted(self.ops))}）")
        return self.ops[name]


@dataclass(frozen=True)
class Space:
    name: str
    banks: int
    words_per_bank: int
    pages: int
    read_ports_per_bank: int
    write_ports_per_bank: int
    read_timing: str
    write_timing: str
    broadcast: str
    layout: str = "linear"            # linear | transposed_hash | tiled_private
    hash: tuple[int, ...] = ()        # transposed_hash 的 GF(2) 行（5 项）
    indirect: bool = False            # 该空间支持 ISA 间接寻址（imm[13]）
    tiles: int = 1                    # >1：空间按 tile 切分，每 tile 有独立的 bank 组
    private: bool = False             # True：一个 PE 只能访问自己 tile 的那一段
    # private 空间的编址语义：
    #   partition — 逻辑地址按 tile 切分，addr // words_per_tile 就是所属 tile，
    #               编译期必须把访存节点绑到该 PE（旧行为）
    #   replicate — 每个 tile 存全量副本，任意 PE 可读任意偏移（< words_per_tile），
    #               主机把整幅数据复制进每个 tile；空间调度不绑 PE
    addressing: str = "partition"

    def _logical(self, addr: int) -> tuple[int, int]:
        return addr // self.words_per_bank, addr % self.words_per_bank

    @property
    def words_per_tile(self) -> int:
        """私有切分时每个 tile 的字数（总容量 / tiles）。"""
        return (self.banks // max(self.tiles, 1)) * self.words_per_bank

    def tile_of(self, addr: int) -> int:
        """平坦地址落在哪个 tile。私有空间里这必须等于访问它的 PE 号。"""
        return addr // self.words_per_tile

    def tile_local(self, addr: int) -> int:
        """平坦地址在所属 tile 内的偏移。"""
        return addr % self.words_per_tile

    def phys_bank(self, addr: int) -> int:
        """物理 bank 号（端口按它计）。linear = 逻辑 bank；transposed_hash
        = 字 ^ M(逻辑 bank)，与 rtl/cgra/cgra_array.sv 的 spad_swz 一致。

        跨页地址（bit10=page）必须计入物理 bank：64 bank = 2 页 × 32，页内的
        逻辑 bank 只取低 5 位。旧实现把 page 位一起喂给 5 行 hash、又丢弃页号，
        会把 page0/page1 的同号 bank 误判成同一物理 bank（大层列并行时假冲突）。
        """
        lb, lw = self._logical(addr)
        if self.layout == "linear":
            return lb
        per_page = self.banks // max(self.pages, 1)
        page = lb // per_page
        lb5 = lb % per_page
        m = 0
        for i, row in enumerate(self.hash or (0, 0, 0, 0, 0)):
            if (lb5 >> i) & 1:
                m ^= row
        return page * per_page + ((lw ^ m) % per_page)

    def phys_word(self, addr: int) -> int:
        lb, lw = self._logical(addr)
        if self.layout != "transposed_hash":
            return lw
        per_page = self.banks // max(self.pages, 1)
        return lb % per_page

    # 兼容旧调用：原先 bank_of 就是物理 bank
    def bank_of(self, addr: int) -> int:
        return self.phys_bank(addr)


@dataclass(frozen=True)
class Engine:
    name: str
    beat_bits: int
    max_burst_beats: int
    overlap_compute: bool
    targets: tuple[str, ...]
    sync: str
    # S3（可选，目标能力；缺省表示同步/无异步原语）：
    upload_async: bool = False      # 有 upload_async（DDR→SPAD 非阻塞发起）
    download_async: bool = False    # 有 download_async（SPAD→DDR 非阻塞发起）
    issue_cycles: float = 0.0       # 异步 DMA 的 CPU 侧发起开销（拍）


@dataclass(frozen=True)
class TimeModel:
    kind: str
    max_run_cycles: int
    run_overhead_cycles: int = 0      # 一次 run 的固定启动开销（软/硬启动 + DMA 编排）
    async_launch: bool = False        # S3：阵列可非阻塞启动（run_row_async + array_wait）


@dataclass(frozen=True)
class Interconnect:
    """PE 之间的互连：跨 PE 读的是邻居的寄存器输出（1 拍），不允许组合直通。

    没有这段契约，"路由"就无从谈起：调度器不知道哪些 unit 能直接交换数据、
    每次跨 PE 要付几拍。
    """
    topology: str                     # mesh / full / bus
    rows: int
    cols: int
    ports: tuple[str, ...]            # 可读的邻居方向（mesh）
    hop_latency: int = 1
    source: str = "register_only"     # 跨 PE 的源必须是寄存器输出
    out_ports: int = 1
    link_writer: str = ""             # 写 link 寄存器的算子（如 macl）
    link_latency: int = 1

    def neighbors(self, unit: int) -> dict[str, int]:
        """行优先编号 unit = r*cols + c，越界方向返回 -1。"""
        if self.topology != "mesh" or self.cols <= 0:
            return {}
        r, c = divmod(unit, self.cols)
        out: dict[str, int] = {}
        for p in self.ports:
            if p == "north" and r > 0:
                out[p] = unit - self.cols
            elif p == "south" and r + 1 < self.rows:
                out[p] = unit + self.cols
            elif p == "east" and c + 1 < self.cols:
                out[p] = unit + 1
            elif p == "west" and c > 0:
                out[p] = unit - 1
        return out


@dataclass(frozen=True)
class MachineModel:
    api_version: int
    name: str
    time: TimeModel
    compute: Compute
    store: dict[str, Space] = field(default_factory=dict)
    move: dict[str, Engine] = field(default_factory=dict)
    interconnect: Interconnect | None = None
    datapath: str = "int"             # "int"(默认, Q 定点) / "float32"(位型直传)
    branch: bool = False              # ISA 有逐 tile PC 的 jmp/jtgt（分支循环能力）

    def space(self, name: str) -> Space:
        if name not in self.store:
            raise ModelError(f"存储空间 '{name}' 不在模型里（可用：{', '.join(sorted(self.store))}）")
        return self.store[name]

    def summary(self) -> str:
        lines = [
            f"arch      : {self.name} (api v{self.api_version})",
            f"time      : {self.time.kind}, max_run_cycles={self.time.max_run_cycles}",
            f"compute   : {self.compute.units} units x {self.compute.issue_per_unit_per_cycle} op/cycle, "
            f"rf={self.compute.registers}, acc={self.compute.acc}, link={self.compute.link}",
            f"ops       : {', '.join(sorted(self.compute.ops))}",
        ]
        for s in self.store.values():
            lines.append(
                f"store     : {s.name} {s.banks}x{s.words_per_bank} words, pages={s.pages}, "
                f"ports R{s.read_ports_per_bank}/W{s.write_ports_per_bank}, "
                f"R={s.read_timing}, W={s.write_timing}, broadcast={s.broadcast}"
            )
        for e in self.move.values():
            lines.append(
                f"move      : {e.name} {e.beat_bits}bit x {e.max_burst_beats} beats, "
                f"overlap={e.overlap_compute}, sync={e.sync}, targets={','.join(e.targets)}"
            )
        if self.interconnect:
            ic = self.interconnect
            lines.append(
                f"interconn : {ic.topology} {ic.rows}x{ic.cols}, ports={','.join(ic.ports)}, "
                f"hop={ic.hop_latency} cyc, source={ic.source}, out={ic.out_ports}"
                + (f", link={ic.link_writer}@{ic.link_latency}" if ic.link_writer else "")
            )
        return "\n".join(lines)


def _need(d: dict[str, Any], key: str, where: str) -> Any:
    if key not in d:
        raise ModelError(f"{where} 缺少字段 '{key}'")
    return d[key]


def load_model(path: str | Path) -> MachineModel:
    raw = yaml.safe_load(Path(path).read_text(encoding="utf-8"))
    if not isinstance(raw, dict):
        raise ModelError(f"{path}: 顶层必须是映射")

    ver = int(_need(raw, "api_version", "顶层"))
    if ver != API_VERSION:
        raise ModelError(f"api_version={ver}，编译器只支持 {API_VERSION}")

    tm = _need(raw, "time_model", "顶层")
    time = TimeModel(
        kind=str(_need(tm, "kind", "time_model")),
        max_run_cycles=int(_need(tm, "max_run_cycles", "time_model")),
        run_overhead_cycles=int(tm.get("run_overhead_cycles", 0)),
        async_launch=bool(tm.get("async_launch", False)),
    )
    if time.max_run_cycles <= 0:
        raise ModelError("time_model.max_run_cycles 必须 > 0")

    c = _need(raw, "compute", "顶层")
    ops_raw = _need(c, "ops", "compute")
    ops: dict[str, Op] = {}
    for name, spec in ops_raw.items():
        spec = spec or {}
        ops[name] = Op(
            name=name,
            inputs=int(spec.get("inputs", 0)),
            latency=int(spec.get("latency", 1)),
            writes=tuple(spec.get("writes", ())),
            reads=tuple(spec.get("reads", ())),
        )
    if not ops:
        raise ModelError("compute.ops 不能为空")
    compute = Compute(
        units=int(_need(c, "units", "compute")),
        issue_per_unit_per_cycle=int(c.get("issue_per_unit_per_cycle", 1)),
        registers=int(_need(c, "registers", "compute")),
        acc=bool(c.get("acc", False)),
        link=bool(c.get("link", False)),
        ops=ops,
        private_registers=bool(c.get("private_registers", False)),
    )
    if compute.units <= 0 or compute.registers <= 0:
        raise ModelError("compute.units / registers 必须 > 0")

    store: dict[str, Space] = {}
    for name, s in _need(raw, "store", "顶层").get("spaces", {}).items():
        store[name] = Space(
            name=name,
            banks=int(_need(s, "banks", f"store.{name}")),
            words_per_bank=int(_need(s, "words_per_bank", f"store.{name}")),
            pages=int(s.get("pages", 1)),
            read_ports_per_bank=int(s.get("read_ports_per_bank", 1)),
            write_ports_per_bank=int(s.get("write_ports_per_bank", 1)),
            read_timing=str(s.get("read_timing", "combinational")),
            write_timing=str(s.get("write_timing", "next_cycle")),
            broadcast=str(s.get("broadcast", "none")),
            layout=str(s.get("layout", "linear")),
            hash=tuple(int(x) for x in s.get("hash", ())),
            indirect=bool(s.get("indirect", False)),
            tiles=int(s.get("tiles", 1)),
            private=bool(s.get("private", False)),
            addressing=str(s.get("addressing", "partition")),
        )
        if store[name].banks <= 0 or store[name].words_per_bank <= 0:
            raise ModelError(f"store.{name} 的 banks / words_per_bank 必须 > 0")
        if store[name].tiles <= 0:
            raise ModelError(f"store.{name} 的 tiles 必须 > 0")
        if store[name].banks % store[name].tiles:
            raise ModelError(
                f"store.{name}: banks={store[name].banks} 必须能被 tiles={store[name].tiles} 整除")
        if store[name].private and store[name].tiles != compute.units:
            raise ModelError(
                f"store.{name}: private 空间要求 tiles({store[name].tiles}) == compute.units({compute.units})")

    move: dict[str, Engine] = {}
    for name, e in _need(raw, "move", "顶层").get("engines", {}).items():
        move[name] = Engine(
            name=name,
            beat_bits=int(_need(e, "beat_bits", f"move.{name}")),
            max_burst_beats=int(e.get("max_burst_beats", 1)),
            overlap_compute=bool(e.get("overlap_compute", False)),
            targets=tuple(e.get("targets", ())),
            sync=str(e.get("sync", "polling")),
            upload_async=bool(e.get("upload_async", False)),
            download_async=bool(e.get("download_async", False)),
            issue_cycles=float(e.get("issue_cycles", 0.0)),
        )

    ic: Interconnect | None = None
    ic_raw = raw.get("interconnect")
    if ic_raw:
        link = ic_raw.get("link", {}) or {}
        ic = Interconnect(
            topology=str(ic_raw.get("topology", "mesh")),
            rows=int(ic_raw.get("rows", 0)),
            cols=int(ic_raw.get("cols", 0)),
            ports=tuple(ic_raw.get("ports", ())),
            hop_latency=int(ic_raw.get("hop_latency", 1)),
            source=str(ic_raw.get("source", "register_only")),
            out_ports=int(ic_raw.get("out_ports", 1)),
            link_writer=str(link.get("writer", "")),
            link_latency=int(link.get("latency", 1)),
        )
        if ic.topology == "mesh":
            if ic.rows * ic.cols != compute.units:
                raise ModelError(
                    f"interconnect {ic.rows}x{ic.cols} 与 compute.units={compute.units} 不一致")
            if not ic.ports:
                raise ModelError("interconnect.ports 不能为空（mesh 需要方向列表）")

    return MachineModel(ver, str(_need(raw, "name", "顶层")), time, compute, store, move, ic,
                        datapath=str(raw.get("datapath", "int")),
                        branch=bool(raw.get("branch", False)))
