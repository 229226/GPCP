"""M2 第二步：类型化 IR → 目标无关 DFG。

降低规则全部由编译器决定，源码里没有任何位宽、指令或存储信息：
  - complex → (实部, 虚部) 两路；
  - real(float) → 定点，乘法后按需插算术右移；
  - x / y → x * recip(y)，recip 用切线初值 + 两次 Newton（纯乘加）；
  - abs()**2 → re²+im²；conjugate → 虚部取负。
除法前会插入下钳位（数值合法化），钳位值由编译器选定，原因写进 manifest。

M6 自动定标
-----------
每个值都带 (node, q, lo, hi)：q 是小数位（Q 格式），lo/hi 是由输入区间逐算子
传播出来的实值范围。改动只在编译器里，源码依旧只写 double。

  - 常量/载入值：在 32 位装得下的前提下取最高 q（精度最好）；
  - 乘法：硬件只取操作数的低 16 位有符号（cgra_pe.sv 的 sx16），所以操作数
    先用区间算出可用的最高 q，超了就右移；乘积（q=qa+qb）再用区间检查是否
    放得下 32 位，超了整体右移；
  - 加减/选择：两侧先对齐到同一个 q，若结果区间会溢出就整体降 q；
  - 每个落 spad 的地址记录自己的 q，主机按 2^-q 解释（不再假设统一 Q15）。
"""
from __future__ import annotations

import math
import os
from dataclasses import dataclass, field

from .build import Expr, FunctionIR

Q = 15                  # 旧统一格式，仅作为缺省/打印参考
Q_MAX = 30              # 32 位寄存器的最大小数位
INT32_MAX = (1 << 31) - 1
SAFE = 1 << 30          # 中间值留一位符号余量
MUL_MAX = (1 << 15) - 1  # sx16：乘法操作数只能是有符号 16 位
BOOL_Q = Q              # 布尔结果（1.0/0.0）的定点
FLOOR = 0.0625          # 倒数初值公式的有效下界，编译器的数值约定
DEFAULT_SPAD_WORDS = 2048  # GPCP 4x4 spad 逻辑地址容量（64 bank × 32 字，11 位）


def q(x: float) -> int:
    """旧接口：按统一 Q15 量化（仅测试/兼容用）。"""
    return int(round(x * (1 << Q)))


def quant(x: float, qq: int) -> int:
    return int(round(x * (1 << qq)))


def _q_fit(bound: float, cap: int) -> int:
    """让 |bound| * 2^q ≤ cap 的最大 q。bound<=0 表示零，直接给最高精度。"""
    if bound <= 0:
        return Q_MAX
    if not math.isfinite(bound):
        return 0
    return max(0, min(Q_MAX, math.floor(math.log2(cap / bound))))


def _fits(lo: float, hi: float, qq: int) -> bool:
    return max(abs(lo), abs(hi)) * (1 << qq) <= INT32_MAX


def _q_value(bound: float) -> int:
    """载入值/常量的 Q：能当乘法操作数就不再升 Q。

    超过 16 位的位对乘法没用（sx16 会截掉），还会让下游每次乘法都多一条
    shr；所以默认按"乘法操作数放得下"来定标，只有本身就超过 16 位量程的
    大常量才用 32 位量程。
    """
    return _q_fit(bound, MUL_MAX if bound <= MUL_MAX else SAFE)


@dataclass
class V:
    node: str
    q: int = Q
    lo: float = -math.inf
    hi: float = math.inf
    site: int = 0            # 语义算子编号：两遍定标时用来对齐 profile
    kconst: bool = False     # 编译期真常量（const/raw/loaded_const）：br 可短路
    # 位掩码上界：可能为 1 的比特集合（32 位，None = 未知）。位级抽象域，
    # 只对 Q0 位运算维护；用来判断两个操作数是否**不重叠**，从而把
    # `a|b`（硬件要 add+and+sub 三条）退化成 `a+b`（一条）。
    mask: int | None = None
    # 值只可能是 0 或 -1（cmp 的全宽掩码）：select 可以退化成一次 `and`
    m01: bool = False


@dataclass
class Lang:
    nodes: list = field(default_factory=list)
    consts: dict = field(default_factory=dict)      # addr -> float
    inputs: dict = field(default_factory=dict)      # 名 -> addr
    outputs: dict = field(default_factory=dict)     # 名 -> addr
    input_words: dict = field(default_factory=dict) # 名 -> 字数（调用约定导出用）
    output_words: dict = field(default_factory=dict)
    scalars: dict = field(default_factory=dict)     # 名 -> addr（标量参数）
    scales: dict = field(default_factory=dict)      # addr -> Q（输入/常量/输出）
    node_site: dict = field(default_factory=dict)   # 节点 -> 语义算子编号
    node_q: dict = field(default_factory=dict)      # 节点 -> Q（profile 用）
    node_mask: dict = field(default_factory=dict)   # 节点 -> 位掩码上界（% 0xFFFFFFFF）
    # 由「位不重叠的 or/xor」折成纯 add 的节点（assoc 会把这类链重平衡成树）
    bitadd: set = field(default_factory=set)
    # lshr_bits 生成的掩码节点 -> (shr 节点, 屏蔽位数 k, 掩码)；后续再与常数
    # 做 & 时合并成一个掩码（避免 (x>>k & M1) & M2 产生两条 and 节点）。
    node_lshr: dict = field(default_factory=dict)
    notes: list = field(default_factory=list)
    sig: str = ""                                    # 原始 LLVM 签名（生成主机桩用）
    # 纯 i32 字段的结构体参数：名 -> 字数（主机按 spad 字整块搬运）
    struct_params: dict = field(default_factory=dict)
    # 混合字段结构体：名 -> [(spad 字偏移, C 字节偏移, 'f64'|'i32')]
    struct_fields: dict = field(default_factory=dict)
    # 非 void 返回值：写回 spad 的固定字地址
    ret_addr: int | None = None
    ret_type: str = "void"
    # 局部数组（alloca）在 spad 里的区间 [start, end)：主机每次调用前清零，
    # 与"整块缓冲清零"的旧行为一致（C 里读未初始化栈是 UB，但不能让结果漂移）
    scratch: tuple[int, int] | None = None
    # 运行期 trip：硬件循环的迭代次数由标量实参决定（不是编译期常量）。
    # 表达式是 host C 片段，参数用 LLVM 的 %N 引用（hostgen 换成桩形参名）。
    trip_expr: str | None = None


# 运行期 trip 的 host 表达式按函数名登记，供发射器（只拿得到 DFG）查询。
RUNTIME_TRIPS: dict[str, str] = {}


class Emitter:
    def __init__(self, hints: dict | None = None, indirect_spad: bool = False,
                 spad_words: int = 0):
        self.lang = Lang()
        self.hints = hints or {}      # 语义算子编号 -> profile 观测区间
        # 目标含 div 指令（如 fp32 CGRA）时，fdiv 直接发 div 节点而非定点 Newton 展开。
        self.has_div = os.environ.get("CGRA_HAS_DIV", "0").strip() in (
            "1", "true", "on", "yes")
        # 目标含 min/max 指令时，浮点 triple-min/max（a<b?a:b）直接发 min/max 节点，
        # 而非展开成通用掩码 select（后者在 fp32 上节点爆炸且语义错）。
        self.has_minmax = os.environ.get("CGRA_HAS_MINMAX", "0").strip() in (
            "1", "true", "on", "yes")
        # ISA v2（G1b）：目标支持 ABS/变量移位/CLZ/POPCNT/BSWAP 时，LLVM
        # 的对应 intrinsic / 运行期移位直接发专用节点，而不是报"未支持"。
        self.has_isa_v2 = os.environ.get("CGRA_HAS_ISA_V2", "0").strip() in (
            "1", "true", "on", "yes")
        # fp32 raw 降低模式：所有值按 float32 位型直传（Q0、不做定标/shl/shr、
        # mul 不降位）。仅对 float32 目标启用；默认关闭，芯片 A 定点路径逐字不变。
        self.fp32 = os.environ.get("CGRA_FP32_LOWER", "0").strip() in (
            "1", "true", "on", "yes")
        # 目标 spad 是否支持 imm[13] 间接 ld/st（C-CGRACC-IND@1）。spad_words 是
        # 逻辑地址容量（11 位 → 2048），守卫用它判断"取址一定落在 spad 内"。
        self.indirect_spad = bool(indirect_spad)
        self.spad_words = int(spad_words)
        self.sites: dict[int, tuple[float, float]] = {}
        self._site = 0
        self._i = 0
        self._next_const = 0
        self._next_in = 256
        self._next_out = 512
        self._const_cache: dict[float, V] = {}
        self._raw_cache: dict[tuple[int, int], V] = {}
        self._int_cache: dict[int, V] = {}
        self._ld_cache: dict[int, V] = {}

    def _node(self, op, inputs, imm=None, indirect=False) -> str:
        self._i += 1
        nid = "n%d" % self._i
        nd = {"id": nid, "op": op, "inputs": list(inputs)}
        if imm is not None:
            nd["imm"] = imm
        if indirect:
            nd["indirect"] = True
        self.lang.nodes.append(nd)
        return nid

    def _bounds(self, lo: float, hi: float) -> tuple[int, float, float]:
        """分配语义算子编号；第二轮用 profile 观测到的区间替换推导区间。"""
        self._site += 1
        h = self.hints.get(self._site)
        if h is not None:
            lo, hi = h
        self.sites[self._site] = (lo, hi)
        return self._site, lo, hi

    def _finish(self, nid: str, qq: int, lo: float, hi: float, site: int) -> V:
        if site:
            self.lang.node_site[nid] = site
            self.lang.node_q[nid] = qq
        return V(nid, qq, lo, hi, site)

    # ---- 存储与常量
    def _ld_value(self, addr: int, qq: int, lo: float, hi: float,
                  site: int = 0, kconst: bool = False,
                  mask: int | None = None) -> V:
        v = self._finish(self._node("ld", [], imm=addr), qq, lo, hi, site)
        v.kconst = kconst
        v.mask = mask
        if mask is not None:
            self.lang.node_mask[v.node] = mask
        self._ld_cache[addr] = v
        self.lang.scales[addr] = qq
        return v

    def ld(self, addr: int, lo: float | None = None, hi: float | None = None) -> V:
        """读取 spad 地址；lo/hi 是编译期已知的实值区间（缺省 ±1）。"""
        if addr in self._ld_cache:
            return self._ld_cache[addr]
        if lo is None or hi is None:
            lo, hi = -1.0, 1.0
        site, lo, hi = self._bounds(lo, hi)
        qq = 0 if getattr(self, "fp32", False) else _q_value(max(abs(lo), abs(hi)))
        return self._ld_value(addr, qq, lo, hi, site)

    def ld_int(self, addr: int, lo: int | None = None, hi: int | None = None) -> V:
        """整数标量：按 Q0（原始整数）解释。范围未知时只允许用于动态下标。"""
        if addr in self._ld_cache:
            return self._ld_cache[addr]
        if lo is None or hi is None:
            return self._ld_value(addr, 0, -math.inf, math.inf)
        site, lo, hi = self._bounds(float(lo), float(hi))
        return self._ld_value(addr, 0, lo, hi, site)

    def ld_ind(self, addr: V, r_lo: float, r_hi: float,
               qq: int | None = None) -> V:
        """间接 LD（imm[13]=1）：地址是运行期寄存器 addr（Q0）。

        地址不参与定址缓存/`scales`（每个运行周期都可能不同）。
        """
        if addr.q != 0:
            raise RuntimeError("间接 LD 的地址必须是 Q0 整数，当前 Q%d" % addr.q)
        site, lo, hi = self._bounds(r_lo, r_hi)
        if qq is None:
            qq = _q_value(max(abs(r_lo), abs(r_hi)))
        nid = self._node("ld", [addr.node], indirect=True)
        return self._finish(nid, qq, lo, hi, site)

    def st_ind(self, addr: V, v: V) -> None:
        """间接 ST（imm[13]=1）：inputs=(写数据, 地址)，地址是 Q0 寄存器。"""
        if addr.q != 0:
            raise RuntimeError("间接 ST 的地址必须是 Q0 整数，当前 Q%d" % addr.q)
        self._node("st", [v.node, addr.node], indirect=True)
        # 地址运行期才知道，可能落在任何参数区：保守失效全部定址读。
        self._ld_cache.clear()

    def st(self, addr: int, v: V) -> None:
        # in-place 写回（同一地址先读后写，如 h[i] *= w）：必须按读时的 Q 写回，
        # 不能让 store 值的 Q 覆盖 scale——否则主机桩按新 Q 编码输入、DFG 却按旧 Q
        # 解读，值被放大 2^(差) 倍，mul 的 sx16 截断后归零。
        # 判定依据是 scales[addr]（地址的 Q 契约），不能依赖 _ld_cache——
        # 缓存会因 store 失效而清空，但 Q 契约仍然有效。
        existing_q = self.lang.scales.get(addr)
        if existing_q is not None:
            if v.q != existing_q:
                v = self._rescale(v, existing_q)
            if not hasattr(self.lang, "inplace_writes"):
                self.lang.inplace_writes = set()
            self.lang.inplace_writes.add(addr)
        else:
            self.lang.scales[addr] = v.q
        self._node("st", [v.node], imm=addr)
        # store 后按「参数区」失效 ld 缓存：布局保证不同参数占据不同的
        # spad 区间（跨区不可能别名），同区内的读写保守失效。
        # 不失效的后果：一个 ld 会被相距很远的两个消费者共享（ACS 里
        # pa[k] 被状态 j 与 j+32 共用），值在寄存器里横跨整段调度，
        # 8 个寄存器必爆。代价是少量重复 ld，换来活跃值大幅缩短。
        _regs = getattr(self.lang, "mem_regions", None)
        if not _regs:
            self._ld_cache.clear()
        else:
            _hit = [r for r in _regs if r[0] <= addr < r[1]]
            if _hit:
                lo, hi2 = _hit[0]
                for _a in [a for a in self._ld_cache if lo <= a < hi2]:
                    del self._ld_cache[_a]
            else:
                self._ld_cache.clear()

    def raw(self, ival: int, qq: int = 0) -> V:
        """按位意义的立即数（掩码/全 1），不参与区间推导。"""
        key = (ival, qq)
        if key in self._raw_cache:
            return self._raw_cache[key]
        addr = self._next_const
        self._next_const += 1
        self.lang.consts[addr] = ival / float(1 << qq)
        self.lang.scales[addr] = qq
        self._raw_cache[key] = self._ld_value(addr, qq, -math.inf, math.inf,
                                              kconst=True,
                                              mask=ival & 0xFFFFFFFF)
        return self._raw_cache[key]

    def const(self, x: float) -> V:
        if x not in self._const_cache:
            if getattr(self, "fp32", False):
                # fp32 raw：常量按 float32 位型直传（host 侧编码），Q0、无掩码。
                addr = self._next_const
                self._next_const += 1
                self.lang.consts[addr] = x
                self._const_cache[x] = self._ld_value(addr, 0, x, x)
            else:
                qq = _q_value(abs(x))
                addr = self._next_const
                self._next_const += 1
                self.lang.consts[addr] = x
                # 常量字的每一位都是已知的：掩码就是整字（低于 2^31 的整值才有意义，
                # 小数常量按四舍五入后的字给，只用来判断"不重叠"，保守即可）。
                w = int(round(x * (1 << qq)))
                self._const_cache[x] = self._ld_value(addr, qq, x, x,
                                                      mask=w & 0xFFFFFFFF)
        return self._const_cache[x]

    def loaded_const(self, addr: int) -> V:
        """从已知的 spad 常量区地址取值（全局常量表项）。"""
        x = self.lang.consts.get(addr)
        if x is None:
            raise RuntimeError("spad 常量地址 %d 没有值" % addr)
        q = self.lang.scales.get(addr, 0)
        return self._ld_value(addr, q, x, x)

    def _iconst(self, k: int) -> V:
        """整数常量（Q0，区间为 [k, k]）：多动态下标的字权重。"""
        if k not in self._int_cache:
            addr = self._next_const
            self._next_const += 1
            self.lang.consts[addr] = float(k)
            self._int_cache[k] = self._ld_value(addr, 0, float(k), float(k),
                                                kconst=True,
                                                mask=k & 0xFFFFFFFF)
        return self._int_cache[k]

    def imul(self, a: V, k: int) -> V:
        """整数（Q0）× 编译期常量：多维下标合成线性地址。

        不走 mul 的 sx16 定标检查——下标量级很小，直接保持 Q0 语义。
        """
        if k == 1:
            return a
        if a.q != 0:
            raise RuntimeError("多维下标必须是 Q0 整数")
        lo, hi = a.lo * k, a.hi * k
        if lo > hi:
            lo, hi = hi, lo
        return V(self._node("mul", [a.node, self._iconst(k).node]), 0, lo, hi)

    def alloc_in(self, name: str) -> int:
        addr = self._next_in
        self._next_in += 1
        self.lang.inputs[name] = addr
        return addr

    def alloc_out(self, name: str) -> int:
        addr = self._next_out
        self._next_out += 1
        self.lang.outputs[name] = addr
        return addr

    # ---- 定标辅助
    def _down(self, v: V, k: int) -> V:
        """保数值的降 Q：值不变，小数位减 k。"""
        if k <= 0:
            return v
        return V(self._node("shr", [v.node], imm=k), v.q - k, v.lo, v.hi)

    def _up(self, v: V, k: int) -> V:
        """保数值的升 Q：值不变，小数位加 k（要求新整数放得下 32 位）。"""
        if k <= 0:
            return v
        if not _fits(v.lo, v.hi, v.q + k):
            raise RuntimeError(
                "升 Q 溢出：值区间 [%g, %g] 无法用 Q%d 表示" % (v.lo, v.hi, v.q + k))
        return V(self._node("shl", [v.node], imm=k), v.q + k, v.lo, v.hi)

    def _rescale(self, v: V, qq: int) -> V:
        return self._up(v, qq - v.q) if qq > v.q else self._down(v, v.q - qq)

    @staticmethod
    def _common_q(qa: int, qb: int, lo_a, hi_a, lo_b, hi_b, lo_r, hi_r) -> int:
        """两侧对齐到同一个 Q：先试较高的一侧，任何一边放不下就降。

        精确零操作数（如 `fneg` 展开成的 `sub(0, a)` 里的 0）不能被它的 Q
        拉高对齐：const(0.0) 按 _q_fit(0) 会取到 Q_MAX=30，若参与 max，会
        把另一侧升 Q 十几位，再经 mul 的 shr 降回时因中间 shl 溢出而丢精度。
        零在任何 Q 下都表示同一个值，对齐时按 Q0 处理即可。
        """
        qa_eff = 0 if lo_a == hi_a == 0 else qa
        qb_eff = 0 if lo_b == hi_b == 0 else qb
        caps = min(_q_fit(max(abs(lo_a), abs(hi_a)), INT32_MAX),
                   _q_fit(max(abs(lo_b), abs(hi_b)), INT32_MAX),
                   _q_fit(max(abs(lo_r), abs(hi_r)), INT32_MAX))
        return max(0, min(max(qa_eff, qb_eff), caps))

    def _binary(self, op: str, a: V, b: V, lo: float, hi: float) -> V:
        site, lo, hi = self._bounds(lo, hi)
        if getattr(self, "fp32", False):
            return self._finish(self._node(op, [a.node, b.node]), 0, lo, hi, site)
        qq = self._common_q(a.q, b.q, a.lo, a.hi, b.lo, b.hi, lo, hi)
        a2, b2 = self._rescale(a, qq), self._rescale(b, qq)
        return self._finish(self._node(op, [a2.node, b2.node]), qq, lo, hi, site)

    # ---- 实数算子
    def add(self, a: V, b: V) -> V:
        return self._binary("add", a, b, a.lo + b.lo, a.hi + b.hi)

    def sub(self, a: V, b: V) -> V:
        return self._binary("sub", a, b, a.lo - b.hi, a.hi - b.lo)

    def max(self, a: V, b: V) -> V:
        # max 的区间是逐端点取 max，不能用并集（否则下钳位会把下界放回负值）
        return self._binary("max", a, b, max(a.lo, b.lo), max(a.hi, b.hi))

    def min(self, a: V, b: V) -> V:
        # min 的区间逐端点取 min（与 max 对称）：select 的 min 识别路径会调用它。
        return self._binary("min", a, b, min(a.lo, b.lo), min(a.hi, b.hi))

    def neg(self, a: V) -> V:
        return self.sub(self.const(0.0), a)

    def _mul_operand(self, v: V) -> V:
        """乘法操作数必须落在有符号 16 位（cgra_pe.sv 的 sx16）。"""
        bound = max(abs(v.lo), abs(v.hi))
        if not math.isfinite(bound):
            raise RuntimeError("乘法操作数区间未知，无法定标")
        if bound > MUL_MAX:
            if v.kconst:
                # 超大常量哨兵（如 demap 的 1e30 best 初值）：clamp 到
                # sx16 上限，比较语义不变（实际距离远小于该值）。
                v = V(v.node, 0, math.copysign(MUL_MAX, v.lo),
                      math.copysign(MUL_MAX, v.hi), v.site, kconst=True)
                bound = MUL_MAX
            else:
                raise RuntimeError(
                    "乘法操作数 |x| ≤ %g 超过 16 位定点的表示范围（需先缩小动态范围）" % bound)
        cap = _q_fit(bound, MUL_MAX)
        return v if v.q <= cap else self._down(v, v.q - cap)

    def mul(self, a: V, b: V) -> V:
        if getattr(self, "fp32", False):
            corners = (a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi)
            site, lo, hi = self._bounds(min(corners), max(corners))
            return self._finish(self._node("mul", [a.node, b.node]), 0, lo, hi, site)
        a = self._mul_operand(a)
        b = self._mul_operand(b)
        qq = a.q + b.q
        corners = (a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi)
        site, lo, hi = self._bounds(min(corners), max(corners))
        raw = self._node("mul", [a.node, b.node])
        cap = _q_fit(max(abs(lo), abs(hi)), SAFE)
        v = V(raw, qq, lo, hi) if qq <= cap else self._down(V(raw, qq, lo, hi), qq - cap)
        return self._finish(v.node, v.q, lo, hi, site)

    def shr(self, a: V, k: int) -> V:
        """逻辑/算术右移（位级）：取符号位、拼掩码用，不保持数值语义。"""
        return V(self._node("shr", [a.node], imm=k), max(a.q - k, 0),
                 -math.inf, math.inf)

    def and_(self, a: V, b: V) -> V:
        return V(self._node("and", [a.node, b.node]), 0,
                 -math.inf, math.inf)

    def xor(self, a: V, b: V) -> V:
        return V(self._node("xor", [a.node, b.node]), 0,
                 -math.inf, math.inf)

    # ---- 位运算（Q0 整数）
    # 硬件只有 and/xor（or 用恒等式合成），shr 是**算术**右移；这三条决定了
    # 下面所有降低规则。位运算是位级语义，不做定标，操作数必须是 Q0。
    @staticmethod
    def _require_q0(v: V, what: str) -> None:
        if v.q != 0:
            raise RuntimeError("%s 的操作数必须是整数（Q0），当前 Q%d" % (what, v.q))

    @staticmethod
    def _is_const(v: V, k: int) -> bool:
        return v.q == 0 and v.lo == k and v.hi == k

    def bit_and(self, a: V, b: V) -> V:
        """按位与。掩码是正常量时结果必落在 [0, mask]（与操作数的符号无关）。"""
        self._require_q0(a, "and")
        self._require_q0(b, "and")
        if self._is_const(a, -1):
            return b
        if self._is_const(b, -1):
            return a
        # 合并 (x>>k & M1) & M2 成单条 and：lshr_bits 为了把硬件算术右移
        # 变回逻辑右移先 & 了 (1<<(32-k))-1，调用方（如符号位提取）往往
        # 紧接着再 & 一个更小的常数；两步 and 合成一步（语义等价：按位与
        # 可结合）。只对紧邻的常数掩码生效，不改变其它内核的图。
        _li = getattr(self.lang, "node_lshr", None)
        if _li and a.node in _li and math.isfinite(b.lo) and b.lo == b.hi \
                and float(b.lo).is_integer() and b.q == 0:
            _sh, _k, _m1, _mm = _li[a.node]
            _m2 = int(b.lo) & 0xFFFFFFFF
            _nm = _m1 & _m2
            if _nm == _m1:
                return a
            if _nm != 0:
                _cb = self._raw_cache.get((_nm, 0))
                if _cb is None:
                    _cb = self._const_cache.get(float(_nm))
                if _cb is None:
                    _cb = self.raw(_nm)
                _nid = self._node("and", [_sh, _cb.node])
                _m = _nm if a.mask is None else (a.mask & _m2)
                self.lang.node_mask[_nid] = _m
                return V(_nid, 0, 0.0, float(_nm), mask=_m)
        lo, hi = -math.inf, math.inf
        for m, _ in ((a, b), (b, a)):
            if m.lo == m.hi and math.isfinite(m.lo) and m.lo >= 0:
                lo, hi = 0.0, m.lo
                break
        else:
            if a.lo >= 0 and b.lo >= 0:
                lo, hi = 0.0, min(a.hi, b.hi)
        # 掩码必须单调收敛：只取已知的一侧与另一侧的已知掩码求交。
        if a.mask is not None and b.mask is not None:
            mask = a.mask & b.mask
        elif a.mask is not None:
            mask = a.mask          # a&b 的位 ⊆ a 的位
        else:
            mask = b.mask
        v = V(self._node("and", [a.node, b.node]), 0, lo, hi, mask=mask)
        if mask is not None:
            self.lang.node_mask[v.node] = mask
        return v

    @staticmethod
    def _or_range(a: V, b: V) -> tuple[float, float]:
        """非负操作数的 or/xor 上界：结果不超过两侧最高位的全 1 掩码。"""
        if a.lo < 0 or b.lo < 0 or not (math.isfinite(a.hi) and math.isfinite(b.hi)):
            return -math.inf, math.inf
        top = max(a.hi, b.hi)
        k = max(0, int(top).bit_length())
        return 0.0, float((1 << k) - 1)

    @staticmethod
    def _union_mask(a: V, b: V) -> int | None:
        if a.mask is None or b.mask is None:
            return None
        return (a.mask | b.mask) & 0xFFFFFFFF

    @staticmethod
    def _disjoint(a: V, b: V) -> bool:
        """两侧可能为 1 的位互不重叠 → `a|b == a+b`（不进位，模 2^32 恒等）。"""
        if a.mask is None or b.mask is None:
            return False
        return (a.mask & b.mask) == 0 and a.lo >= 0 and b.lo >= 0

    def bit_or(self, a: V, b: V) -> V:
        """按位或：目标有 OR 指令（ISA v2）时直接一条；否则位不重叠用 add，
        否则 a|b = a + b - (a&b)。

        判决位内核里 64 个 `w` 各自只占一位（`(x>>31 & 1) << k`），整棵
        归约树的叶子两两不重叠，于是每个 `or` 都退化成一条 `add`：
        节点数 3→1、深度也砍掉一半（真值表等价，语义无损）。
        """
        self._require_q0(a, "or")
        self._require_q0(b, "or")
        if getattr(self, "has_isa_v2", False):
            # 原生 OR：非负操作数满足 a|b <= a+b，用它保住动态下标的区间上界
            # （map 的 (b0<<1)|b1 需要证明 <4 才能访问 4 项全局表）。
            mask = self._union_mask(a, b)
            if a.lo >= 0 and b.lo >= 0 and math.isfinite(a.hi) and math.isfinite(b.hi):
                lo, hi = max(a.lo, b.lo), a.hi + b.hi
            else:
                lo, hi = -math.inf, math.inf
            nid = self._node("or", [a.node, b.node])
            if mask is not None:
                self.lang.node_mask[nid] = mask
            return V(nid, 0, lo, hi, mask=mask)
        if self._is_const(a, 0):
            return b
        if self._is_const(b, 0):
            return a
        mask = self._union_mask(a, b)
        if self._disjoint(a, b):
            nid = self._node("add", [a.node, b.node])
            v = V(nid, 0, a.lo + b.lo, a.hi + b.hi, mask=mask)
            self.lang.node_mask[nid] = mask
            self.lang.bitadd.add(nid)
            return v
        both = self._node("and", [a.node, b.node])
        total = self._node("add", [a.node, b.node])
        nid = self._node("sub", [total, both])
        lo, hi = self._or_range(a, b)
        return V(nid, 0, lo, hi, mask=mask)

    def bit_xor(self, a: V, b: V) -> V:
        self._require_q0(a, "xor")
        self._require_q0(b, "xor")
        if self._is_const(a, 0):
            return b
        if self._is_const(b, 0):
            return a
        # ~x（x ^ -1）在掩码运算里很常见：结果区间是精确的 [-1-hi, -1-lo]
        for c, x in ((a, b), (b, a)):
            if self._is_const(c, -1):
                lo = -1.0 - x.hi if math.isfinite(x.hi) else -math.inf
                hi = -1.0 - x.lo if math.isfinite(x.lo) else math.inf
                return V(self._node("xor", [x.node, c.node]), 0, lo, hi)
        mask = self._union_mask(a, b)
        if self._disjoint(a, b):          # 不重叠时 xor 也是纯 add
            nid = self._node("add", [a.node, b.node])
            self.lang.node_mask[nid] = mask
            self.lang.bitadd.add(nid)
            return V(nid, 0, a.lo + b.lo, a.hi + b.hi, mask=mask)
        lo, hi = self._or_range(a, b)
        nid = self._node("xor", [a.node, b.node])
        if mask is not None:
            self.lang.node_mask[nid] = mask
        return V(nid, 0, lo, hi, mask=mask)

    def shl_bits(self, a: V, k: int) -> V:
        """逻辑左移（位级，保持 Q0）：溢出位直接丢弃（模 2^32）。"""
        self._require_q0(a, "shl")
        if not 0 <= k < 32:
            raise RuntimeError("位移量 %d 超出 0..31" % k)
        if k == 0:
            return a
        nid = self._node("shl", [a.node], imm=k)
        mask = None if a.mask is None else (a.mask << k) & 0xFFFFFFFF
        if mask is not None:
            self.lang.node_mask[nid] = mask
        if a.lo >= 0 and math.isfinite(a.hi) and a.hi * (1 << k) <= INT32_MAX:
            return V(nid, 0, a.lo * (1 << k), a.hi * (1 << k), mask=mask)
        return V(nid, 0, -math.inf, math.inf, mask=mask)

    def lshr_bits(self, a: V, k: int) -> V:
        """逻辑右移：硬件 shr 是算术右移，负数会补符号位，必须再与掩码。"""
        self._require_q0(a, "lshr")
        if not 0 <= k < 32:
            raise RuntimeError("位移量 %d 超出 0..31" % k)
        if k == 0:
            return a
        shifted = self._node("shr", [a.node], imm=k)
        mask = (1 << (32 - k)) - 1
        nid = self._node("and", [shifted, self.raw(mask).node])
        # `x & mask` 的位必然 ⊆ mask：与 x 的掩码是否已知无关（判决位内核里
        # 就是 `(gt >> 31) & 1`，靠这一步才拿到"只占第 0 位"的事实）。
        m = mask if a.mask is None else ((a.mask >> k) & mask)
        self.lang.node_mask[nid] = m
        self.lang.node_lshr[nid] = (shifted, k, mask, m)
        return V(nid, 0, 0.0, float(mask), mask=m)

    def ashr_bits(self, a: V, k: int) -> V:
        """算术右移：硬件 shr 本身就是算术右移，直接映射；区间按 floor 缩小。"""
        self._require_q0(a, "ashr")
        if not 0 <= k < 32:
            raise RuntimeError("位移量 %d 超出 0..31" % k)
        if k == 0:
            return a
        lo = math.floor(a.lo / (1 << k)) if math.isfinite(a.lo) else a.lo
        hi = math.floor(a.hi / (1 << k)) if math.isfinite(a.hi) else a.hi
        return V(self._node("shr", [a.node], imm=k), 0, lo, hi)

    # ---- ISA v2 通用位运算（G1b）：ABS / 变量移位 / CLZ / POPCNT / BSWAP
    # 这些算子只在目标模型声明了对应 op 时才会被 llvm.py 调用（见
    # CGRA_HAS_ISA_V2）；机器字是 32 位，全部按 Q0 位级语义处理。
    def abs(self, a: V) -> V:
        self._require_q0(a, "abs")
        if math.isfinite(a.lo) and math.isfinite(a.hi):
            lo = 0.0 if a.lo <= 0.0 <= a.hi else min(abs(a.lo), abs(a.hi))
            hi = max(abs(a.lo), abs(a.hi))
        else:
            lo, hi = 0.0, math.inf
        return V(self._node("abs", [a.node]), 0, lo, hi)

    def shlv(self, a: V, b: V) -> V:
        """变量左移：dst = a << b[4:0]（模 2^32）。"""
        self._require_q0(a, "shlv")
        self._require_q0(b, "shlv")
        return V(self._node("shlv", [a.node, b.node]), 0, -math.inf, math.inf)

    def shrv(self, a: V, b: V) -> V:
        """变量算术右移：dst = $signed(a) >>> b[4:0]。"""
        self._require_q0(a, "shrv")
        self._require_q0(b, "shrv")
        return V(self._node("shrv", [a.node, b.node]), 0, -math.inf, math.inf)

    def clz(self, a: V) -> V:
        self._require_q0(a, "clz")
        return V(self._node("clz", [a.node]), 0, 0.0, 32.0)

    def popc(self, a: V) -> V:
        self._require_q0(a, "popc")
        return V(self._node("popc", [a.node]), 0, 0.0, 32.0)

    def bswap(self, a: V) -> V:
        self._require_q0(a, "bswap")
        return V(self._node("bswap", [a.node]), 0, -math.inf, math.inf)

    # ---- 条件执行（静态微码没有分支）
    def cmp(self, pred: str, a: V, b: V) -> V:
        v = self._cmp(pred, a, b)
        v.m01 = True                   # 全宽掩码：只可能是 0 或 -1
        return v

    def _cmp(self, pred: str, a: V, b: V) -> V:
        """比较 → 全宽掩码（0 或 -1），供 select/布尔结果使用。

        `o`/`u`（浮点有序/无序）和 `s`（整数有符号）前缀都剥掉：定点域里没有
        NaN，无序比较与有符号比较等价。无符号比较只有在区间非负时才能直接
        走这里；区间可能为负时调用方应改用 `ucmp`（按符号位分流）。
        """
        pred = pred[1:] if pred[:1] in ("o", "u", "s") else pred   # ogt/sgt -> gt
        if pred in ("gt", "lt"):
            d = self.sub(a, b) if pred == "lt" else self.sub(b, a)
            return self.shr(d, 31)                          # d<0 → -1，否则 0
        if pred == "ge":                                    # a ≥ b ⇔ not(a < b)
            return self.xor(self.shr(self.sub(a, b), 31), self.raw(-1))
        if pred == "le":                                    # a ≤ b ⇔ (a-b-1) < 0
            d = self.sub(a, b)
            return self.shr(self.sub(d, self.const_at(1.0, d.q)), 31)
        if pred in ("eq", "ne"):
            d = self.sub(a, b)
            nz = self.shr(self.xor(d, self._neg_raw(d)), 31)   # d≠0 → -1
            return nz if pred == "ne" else self.xor(nz, self.raw(-1))
        raise RuntimeError("不支持的比较谓词 %s" % pred)

    def _neg_raw(self, v: V) -> V:
        return V(self._node("sub", [self.raw(0).node, v.node]), v.q,
                 -math.inf, math.inf)

    def ucmp(self, pred: str, a: V, b: V) -> V:
        v = self._ucmp(pred, a, b)
        v.m01 = True
        return v

    def _ucmp(self, pred: str, a: V, b: V) -> V:
        """无符号比较（lt/le/gt/ge）→ 全宽掩码。

        不能简单翻符号位再相减：两侧异号时差值会越过 32 位边界，`sub` 回绕后
        符号位是错的。这里先按符号位分流——异号时"负数"就是无符号更大者，
        同号时差值一定不溢出，可以安全复用有符号的 `sub >> 31`。
        """
        pred = pred[1:] if pred[:1] == "u" else pred
        sa, sb = self.shr(a, 31), self.shr(b, 31)        # 0 或 -1
        diff = self.xor(sa, sb)                          # 异号 → -1
        lt_u = self.and_(self.xor(sa, self.raw(-1)), sb)  # 异号时 a<b ⇔ a 非负、b 为负
        lt_s = self.cmp("lt", a, b)                       # 同号时减法不溢出
        lt = self.select(diff, lt_u, lt_s)
        if pred == "lt":
            return lt
        if pred == "ge":
            return self.xor(lt, self.raw(-1))
        eq = self.cmp("eq", a, b)
        le = self.sub(self.add(lt, eq), self.and_(lt, eq))   # 掩码的 or
        if pred == "le":
            return le
        if pred == "gt":
            return self.xor(le, self.raw(-1))
        raise RuntimeError("不支持的无符号比较谓词 %s" % pred)

    def const_at(self, x: float, qq: int) -> V:
        """把常量放到指定的 Q 上（比较用的 1、布尔结果的 1.0）。"""
        return self.raw(quant(x, qq), qq)

    def mask_of(self, v: V) -> V:
        """把 0/1.0 形式的布尔数据值转成全宽掩码（0 或 -1）。"""
        m = self.sub(self.raw(0), v)
        r = self.shr(m, v.q) if v.q > 0 else m
        r.m01 = True
        return r

    def bool_val(self, mask: V, qq: int = BOOL_Q) -> V:
        """全宽掩码 → 1.0/0.0 的数据值（定点 Qqq）。

        `mask & (1<<qq)` 的位只可能是第 qq 位，把这个事实记进掩码域：
        判决位内核的 `(gt>>31)&1` 就是这里产出的，后面 `<< k` 拼字时
        64 个值位两两不重叠，整棵 or 树才能折成加法。
        """
        bit = (1 << qq) & 0xFFFFFFFF
        nid = self._node("and", [mask.node, self.raw(1 << qq, qq).node])
        self.lang.node_mask[nid] = bit
        return V(nid, qq, 0.0, 1.0, mask=bit)

    def fptosi(self, v: V) -> V:
        """定点 → 整数（向零截断），结果为 Q0。

        硬件只有算术右移（向 -∞ 取整），所以对负数的小数部分补 1：
        先取 floor，再用「符号位 & 小数位非零」的掩码加回去。
        """
        if v.q == 0:
            return V(v.node, 0, v.lo, v.hi)
        base = self.shr(v, v.q)                                  # floor
        frac = self.and_(v, self.raw((1 << v.q) - 1, 0))
        nz = self.cmp("ne", frac, self.const_at(0.0, 0))
        inc = self.and_(nz, self.shr(v, 31))                     # 负数且带小数 → -1
        out = self.sub(base, inc)                                # base - (-1) = base + 1
        lo = math.trunc(v.lo) if math.isfinite(v.lo) else v.lo
        hi = math.trunc(v.hi) if math.isfinite(v.hi) else v.hi
        return V(out.node, 0, lo, hi)

    def sdiv_pow2(self, a: V, k: int) -> V:
        """有符号整数 a / 2^k，向零取整（C/LLVM sdiv 语义）。

        硬件 shr 是算术右移（floor），负数且除不尽时结果比向零小 1，
        用「符号位 & 余数非零」的掩码把 1 补回去（与 fptosi 同一模式）。
        """
        self._require_q0(a, "sdiv")
        if k == 0:
            return V(a.node, 0, a.lo, a.hi)
        base = self.shr(a, k)                                    # floor(a / 2^k)
        frac = self.and_(a, self.raw((1 << k) - 1, 0))           # 低 k 位（余数）
        nz = self.cmp("ne", frac, self.const_at(0.0, 0))
        inc = self.and_(nz, self.shr(a, 31))                     # 负数且余数非零 → -1
        out = self.sub(base, inc)                                # base - (-1) = base + 1
        lo = math.trunc(a.lo / (1 << k)) if math.isfinite(a.lo) else a.lo
        hi = math.trunc(a.hi / (1 << k)) if math.isfinite(a.hi) else a.hi
        return V(out.node, 0, lo, hi)

    def srem_pow2(self, a: V, k: int) -> V:
        """有符号余数 a % 2^k，符号跟随被除数（C/LLVM srem 语义）。

        不用「a - (a/2^k)*2^k」回乘——商很大时回乘会越过 32 位而失真。
        改走位级：|a| & mask 得到余数的绝对值，负数时再取负。全在位宽内。
        """
        self._require_q0(a, "srem")
        if k == 0:
            z = self.raw(0)
            return V(z.node, 0, 0.0, 0.0)
        mask = (1 << k) - 1
        sign = self.shr(a, 31)                               # a<0 → -1，否则 0
        neg = self.sub(self.raw(0), a)                       # -a（模 2^32）
        mag = self.select(sign, neg, a)                      # |a|
        r_mag = self.and_(mag, self.raw(mask, 0))            # |a| & mask
        r = self.select(sign, self.sub(self.raw(0), r_mag), r_mag)
        return V(r.node, 0, -float(mask), float(mask))

    def select(self, mask: V, a: V, b: V) -> V:
        # 常量掩码直接取分支：循环展开的跨迭代值靠它保持单点区间，
        # 否则每轮 select 的区间并集会让嵌套展开的常量种子失效。
        if mask.q == 0 and mask.lo == mask.hi and math.isfinite(mask.lo):
            return a if mask.lo != 0 else b
        # `cond ? C : 0`（C 是常量位）是全宽掩码的一位位选：mask 只取 0/-1，
        # 于是 x&mask 就是 0 或 x 本身，不必走 xor/and/xor 三条。
        # 判决位内核的 64 个 `w`（`(x>>31 & 1) << k`）全靠这一步收敛成 1 条 and。
        if (mask.m01 and mask.q == 0 and a.q == 0 and b.q == 0
                and b.lo == b.hi == 0.0):
            return self.bit_and(a, mask)
        lo, hi = min(a.lo, b.lo), max(a.hi, b.hi)
        site, lo, hi = self._bounds(lo, hi)
        qq = self._common_q(a.q, b.q, a.lo, a.hi, b.lo, b.hi, lo, hi)
        a2, b2 = self._rescale(a, qq), self._rescale(b, qq)
        diff = self._node("xor", [a2.node, b2.node])
        sel = self._node("and", [diff, mask.node])
        return self._finish(self._node("xor", [b2.node, sel]), qq, lo, hi, site)

    def index_ld(self, base_addr: int, idx: V, lo: int, hi: int,
                 r_lo: float, r_hi: float, step: int = 1,
                 int_values: bool = False,
                 known: dict | None = None) -> V:
        """a[idx]（M8）：把运行期下标变成「N 个固定地址读 + 选择链」。

        硬件没有间接寻址、没有分支，ld 只有立即数地址，所以只能穷举
        [lo, hi] 内每个地址各读一次，再用 idx==k 的掩码串成选择链。
        下标必须落在 [lo, hi]（上界由测试向量或数组常量下标给出）。
        `step` 是元素步长（结构体数组里每个元素可能占多个字）；`int_values`
        表示元素按 Q0 原始整数解释（i32 数组）；`known` 是同一块里已经写过、
        还没落到 spad 的值（地址 → V），优先使用它们，否则动态读会读到旧值。
        """
        if hi < lo:
            raise RuntimeError("动态下标区间为空：[%d, %d]" % (lo, hi))
        if hi - lo > 1024:
            raise RuntimeError("动态下标范围 [%d, %d] 太大：选择链会放不下" % (lo, hi))
        if idx.q != 0:
            raise RuntimeError("动态下标必须是整数（Q0），当前 Q%d" % idx.q)
        vals = []
        for k in range(lo, hi + 1):
            a = base_addr + k * step
            if known is not None and a in known:
                vals.append(known[a])
            elif int_values:
                vals.append(self.ld_int(a, r_lo, r_hi))
            else:
                vals.append(self.ld(a, r_lo, r_hi))
        cur = vals[-1]
        for k in range(hi - 1, lo - 1, -1):
            m = self.cmp("eq", idx, self.const_at(k, idx.q))
            cur = self.select(m, vals[k - lo], cur)
        return cur

    def index_ld_indirect(self, base_addr: int, idx: V, lo: int, hi: int,
                          step: int = 1, r_lo: float = -1.0, r_hi: float = 1.0,
                          int_values: bool = False) -> V | None:
        """a[idx] 的单条间接 LD：addr = base + idx*step（imm[13]=1）。

        守卫不成立时返回 None，调用方回退到 `index_ld` 的选择链（结果不变）：
          - 目标 spad 声明支持间接寻址，且已知容量；
          - idx 是 Q0 且区间完全落在 [lo, hi]（可界定、单调无回绕）；
          - 取址上界 base+hi*step 落在 spad 字容量内。
        """
        if not self.indirect_spad or self.spad_words <= 0:
            return None
        if hi < lo or idx.q != 0:
            return None
        if not (idx.lo >= lo and idx.hi <= hi):
            return None
        top = base_addr + hi * step
        if base_addr < 0 or top >= self.spad_words:
            return None
        addr = self.add(self._iconst(base_addr), self.imul(idx, step))
        out = self.ld_ind(addr, r_lo, r_hi, qq=0 if int_values else None)
        # 间接读不产生定址 ld 节点，输入/常量区的 Q 契约要在这里补登记：否则
        # 主机桩与 IMEM 闭环按默认 Q15 编码输入，与 DFG 的 Q0 解读不一致。
        for a in range(base_addr, top + 1, max(step, 1)):
            self.lang.scales.setdefault(a, out.q)
        # 运行期全局表的上传 Q 只能按基址记（hostgen 用）
        if not hasattr(self.lang, "rt_q"):
            self.lang.rt_q = {}
        self.lang.rt_q[base_addr] = out.q
        return out

    def _refit(self, v: V, lo: float, hi: float) -> V:
        """按已知的更紧区间重新选 Q（只升 Q，不降；真实值不变）。"""
        h = self.hints.get(v.site)
        if h is not None:
            lo, hi = h
        v = V(v.node, v.q, lo, hi, v.site)
        qq = _q_fit(max(abs(lo), abs(hi)), SAFE)
        out = self._up(v, qq - v.q) if qq > v.q else v
        return V(out.node, out.q, lo, hi, v.site)

    def div(self, a: V, b: V) -> V:
        """a / b：目标含 div 指令（fp32）时直发 div 节点；否则定点 Newton 展开。"""
        if self.has_div:
            site, lo, hi = self._bounds(-math.inf, math.inf)
            return self._finish(self._node("div", [a.node, b.node]), 0, lo, hi, site)
        if b.lo == b.hi and math.isfinite(b.lo) and b.lo != 0.0:
            # 倒数初值公式只覆盖 [FLOOR, 2]；常量除数（x/3、r/18）直接乘精确倒数，
            # 否则 b >= 2 时初值为负、Newton 会发散。
            return self.mul(a, self.const(1.0 / b.lo))
        b = self.max(b, self.const(FLOOR))
        if "除法前插入下钳位" not in str(self.lang.notes):
            self.lang.notes.append("除法前插入下钳位 %.4f（倒数初值公式的有效范围）" % FLOOR)
        l1 = self.sub(self.const(4.0), self.mul(self.const(4.0), b))
        l2 = self.sub(self.const(2.0), b)
        # 朴素区间在 Newton 里会越算越宽；用 1/b 的解析界收紧（只影响定标）。
        blo, bhi = max(b.lo, FLOOR), max(b.hi, FLOOR)   # 钳位之后 b 的真实下界
        ilo, ihi = 1.0 / max(bhi, FLOOR), 1.0 / max(blo, FLOOR)
        inv = self._refit(self.max(l1, l2), 0.5 * ilo, 2.0 * ihi)
        for _ in range(2):
            # Newton 残差 2 - b·inv 落在 1 附近；朴素区间会把相关项拆开算得很宽，
            # 这里给它一个保守的数值约定（±3 以内），避免中间值被迫降到低 Q。
            step = self._refit(self.sub(self.const(2.0), self.mul(b, inv)), 0.25, 3.0)
            inv = self._refit(self.mul(inv, step), 0.5 * ilo, 2.0 * ihi)
        return self.mul(a, inv)

    # ---- 复数算子
    def cmul(self, a, b):
        return (self.sub(self.mul(a[0], b[0]), self.mul(a[1], b[1])),
                self.add(self.mul(a[0], b[1]), self.mul(a[1], b[0])))

    def cscale(self, s: V, a):
        return (self.mul(s, a[0]), self.mul(s, a[1]))

    def cdiv(self, a, s: V):
        return (self.div(a[0], s), self.div(a[1], s))

    def cabs2(self, a) -> V:
        return self.add(self.mul(a[0], a[0]), self.mul(a[1], a[1]))

    def cconj(self, a):
        return (a[0], self.neg(a[1]))


class Lowerer:
    def __init__(self, fn: FunctionIR):
        self.fn = fn
        self.em = Emitter()
        self._cplx: dict[int, tuple] = {}
        self._in: dict[tuple, V] = {}

    def run(self):
        for i, e in enumerate(self.fn.ret):
            if e.ty == "complex":
                re, im = self.cplx(e)
                self.em.st(self.em.alloc_out("ret%d.re" % i), re)
                self.em.st(self.em.alloc_out("ret%d.im" % i), im)
            else:
                self.em.st(self.em.alloc_out("ret%d" % i), self.real(e))
        return self.em.lang

    # ---- 参数取用（带缓存，避免同一元素重复分配地址）
    def _elem(self, param: str, idx: int, part: str) -> V:
        key = (param, idx, part)
        if key not in self._in:
            self._in[key] = self.em.ld(self.em.alloc_in("%s.%d.%s" % (param, idx, part)))
        return self._in[key]

    def _scalar(self, param: str) -> V:
        key = (param, -1, "s")
        if key not in self._in:
            self._in[key] = self.em.ld(self.em.alloc_in(param))
        return self._in[key]

    # ---- 实数
    def real(self, e: Expr) -> V:
        if e.op == "const":
            return self.em.const(e.val)
        if e.op == "param":
            return self._scalar(e.name)
        if e.op == "index":
            base = e.args[0]
            if base.op != "param":
                raise ValueError("只支持下标的基对象是参数")
            if e.ty == "complex":
                return self.cplx(e)[0]
            return self._elem(base.name, int(e.name), "s")
        if e.op == "abs2":
            return self.em.cabs2(self.cplx(e.args[0]))
        if e.op == "real":
            return self.cplx(e.args[0])[0]
        if e.op == "imag":
            return self.cplx(e.args[0])[1]
        if e.op == "neg":
            return self.em.neg(self.real(e.args[0]))
        if e.op in ("add", "sub", "mul", "div"):
            a, b = e.args
            fn = {"add": self.em.add, "sub": self.em.sub,
                  "mul": self.em.mul, "div": self.em.div}[e.op]
            return fn(self.real(a), self.real(b))
        raise ValueError("实数降低失败：%s（%s）" % (e.op, e.ty))

    # ---- 复数
    def cplx(self, e: Expr):
        key = id(e)
        if key in self._cplx:
            return self._cplx[key]
        v = self._cplx_impl(e)
        self._cplx[key] = v
        return v

    def _cplx_impl(self, e: Expr):
        if e.op == "param":
            return (self._scalar(e.name + ".re"), self._scalar(e.name + ".im"))
        if e.op == "index":
            base = e.args[0]
            if base.op != "param":
                raise ValueError("只支持下标的基对象是参数")
            return (self._elem(base.name, int(e.name), "re"),
                    self._elem(base.name, int(e.name), "im"))
        if e.op == "conj":
            return self.em.cconj(self.cplx(e.args[0]))
        if e.op == "neg":
            a = self.cplx(e.args[0])
            return (self.em.neg(a[0]), self.em.neg(a[1]))
        if e.op in ("add", "sub"):
            a, b = e.args
            va = self.cplx(a) if a.ty == "complex" else (self.real(a), self.em.const(0.0))
            vb = self.cplx(b) if b.ty == "complex" else (self.real(b), self.em.const(0.0))
            return ((self.em.add(va[0], vb[0]), self.em.add(va[1], vb[1])) if e.op == "add"
                    else (self.em.sub(va[0], vb[0]), self.em.sub(va[1], vb[1])))
        if e.op == "mul":
            a, b = e.args
            if a.ty == "complex" and b.ty == "complex":
                return self.em.cmul(self.cplx(a), self.cplx(b))
            if a.ty == "complex":
                return self.em.cscale(self.real(b), self.cplx(a))
            return self.em.cscale(self.real(a), self.cplx(b))
        if e.op == "div":
            a, b = e.args
            if b.ty == "complex":
                raise ValueError("暂不支持复数除法")
            return self.em.cdiv(self.cplx(a), self.real(b))
        raise ValueError("复数降低失败：%s" % e.op)


def lower(fn: FunctionIR) -> Lang:
    return Lowerer(fn).run()
