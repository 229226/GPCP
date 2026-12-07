#!/usr/bin/env python3
"""wlbench 自描述结果字的独立参考检查器。

不复制 C 实现，而是从语义独立推导跨字段不变量：
  - 计数关系（tb = first + retx、nack <= tb、ok+fail = links）
  - 派生量重算（ppm、layers_mean、Jain 指数、BLER）
  - 聚合关系（每 UE 比特之和 = NR + LTE 比特；UL 同理）
  - 头部自描述一致性（magic/version/length/field_count/分区表）

所有下标来自 testbench/contract.gen.py；退出码 0 = PASS，1 = FAIL。
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import result_spec as S  # noqa: E402

C = S.C
W = C.LAYOUT
UE_BASE = C.UE_OFF
UE_STRIDE = C.UE_STRIDE


def parse_words(path):
    """统一解析「索引 值」文本：跳过注释，值规约到 32 位。"""
    vals = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) < 2:
                continue
            try:
                idx = int(parts[0], 0)
                val = int(parts[1], 0)
            except ValueError:
                continue
            vals[idx] = val & 0xFFFFFFFF
    return vals


def u64(w, lo, hi):
    return w.get(lo, 0) | (w.get(hi, 0) << 32)


def u32(w, name):
    return w.get(W[name], 0)


def ppm(num, den):
    if den <= 0:
        return 0
    return int(num / float(den) * 1e6 + 0.5)


class Checker:
    """收集 PASS/FAIL/WARN 并给出结论。"""

    def __init__(self, strict):
        self.strict = strict
        self.fail = 0
        self.warn = 0

    def need(self, cond, msg):
        print("[%s] %s" % (" OK " if cond else "FAIL", msg))
        if not cond:
            self.fail += 1

    def maybe(self, cond, msg):
        if cond:
            print("[ OK ] %s" % msg)
        else:
            print("[WARN] %s" % msg)
            self.warn += 1

    def near(self, got, exp, tol, msg):
        self.need(abs(got - exp) <= tol,
                  "%s：got=%d exp=%d tol=%d" % (msg, got, exp, tol))


def check(w, strict):
    """执行全部跨字段不变量检查。"""
    c = Checker(strict)
    n_ue = u32(w, "ues")
    slots = u32(w, "slots")

    # 1. 头部自描述
    c.need(w.get(W["magic"]) == C.MAGIC, "magic = WLBC")
    c.need(w.get(W["version"]) == C.SCHEMA, "version = %d" % C.SCHEMA)
    c.need(w.get(W["length"]) == C.RESULT_WORDS,
           "length = %d" % C.RESULT_WORDS)
    c.need(w.get(W["field_count"]) == C.FIELD_COUNT,
           "field_count = %d" % C.FIELD_COUNT)
    c.need(w.get(W["kpi_off"]) == C.KPI_OFF and
           w.get(W["kpi_words"]) == C.KPI_WORDS, "KPI 分区表正确")
    c.need(w.get(W["ue_off"]) == C.UE_OFF and
           w.get(W["ue_words"]) == C.UE_WORDS, "UE 分区表正确")
    c.need(w.get(W["phy_off"]) == C.PHY_OFF and
           w.get(W["phy_words"]) == C.PHY_WORDS, "PHY 分区表正确")
    c.need(w.get(W["class_off"]) == C.CLASS_OFF and
           w.get(W["class_words"]) == C.CLASS_WORDS, "CLASS 分区表正确")
    c.need(w.get(W["cc_off"]) == C.CC_OFF and
           w.get(W["cc_words"]) == C.CC_WORDS, "CC 分区表正确")
    c.need(w.get(W["cell_off"]) == C.CELL_OFF and
           w.get(W["cell_words"]) == C.CELL_WORDS, "CELL 分区表正确")
    c.need(w.get(W["layer_off"]) == C.LAYER_OFF and
           w.get(W["layer_words"]) == C.LAYER_WORDS, "LAYER 分区表正确")
    c.need(w.get(W["section_count"]) == C.SECTION_COUNT, "分区数正确")
    c.need(w.get(W["layer_off"]) + w.get(W["layer_words"]) == C.RESULT_WORDS,
           "LAYER 分区覆盖结果字末尾")
    c.need(w.get(W["head_reserved"]) == 0, "头部保留字清零")
    c.need(slots > 0, "slots > 0")
    c.need(1 <= n_ue <= C.MAX_UE, "ues ∈ [1,%d]" % C.MAX_UE)
    c.need(u32(w, "config_hash") != 0, "config_hash != 0")

    # 2. 计数关系
    c.need(u32(w, "nr_dl_tb") == u32(w, "nr_dl_tb_first") + u32(w, "nr_dl_retx"),
           "nr_dl_tb = first + retx")
    c.need(u32(w, "nr_dl_nack") <= u32(w, "nr_dl_tb"), "nr_dl_nack <= nr_dl_tb")
    c.need(u32(w, "nr_dl_nack_first") <= u32(w, "nr_dl_tb_first"),
           "nr_dl_nack_first <= first")
    c.need(u32(w, "nr_rank2") <= u32(w, "nr_dl_tb_first"),
           "nr_rank2 <= first")
    ls = u32(w, "nr_layers_sum")
    c.need(u32(w, "nr_dl_tb_first") <= ls <= 4 * u32(w, "nr_dl_tb_first") + 1,
           "nr_dl_tb_first <= layers_sum <= 4·first")
    c.need(u32(w, "nr_ul_nack") <= u32(w, "nr_ul_tb"), "nr_ul_nack <= nr_ul_tb")
    c.need(u32(w, "nr_ul_nack_first") <= u32(w, "nr_ul_tb_first"),
           "nr_ul_nack_first <= ul_first")
    c.need(u32(w, "lte_nack") <= u32(w, "lte_tb"), "lte_nack <= lte_tb")
    c.need(u32(w, "wifi_coll") <= u32(w, "wifi_att"), "wifi_coll <= wifi_att")
    c.maybe(u32(w, "nr_ra_ok") + u32(w, "nr_ra_fail") >= u32(w, "nr_prach"),
            "ra_ok + ra_fail >= prach")

    # 3. ppm 重算
    tb = u32(w, "nr_dl_tb")
    if tb:
        c.near(u32(w, "nr_nack_ppm"), ppm(u32(w, "nr_dl_nack"), tb), 1,
               "nr_nack_ppm 与计数一致")
    tbf = u32(w, "nr_dl_tb_first")
    if tbf:
        c.near(u32(w, "nr_first_bler_ppm"),
               ppm(u32(w, "nr_dl_nack_first"), tbf), 1,
               "nr_first_bler_ppm 与计数一致")
    utb = u32(w, "nr_ul_tb")
    if utb:
        c.near(u32(w, "ul_nack_ppm"), ppm(u32(w, "nr_ul_nack"), utb), 1,
               "ul_nack_ppm 与计数一致")

    # 4. 派生量
    if tbf:
        c.near(u32(w, "layers_mean_milli"),
               int(ls / float(tbf) * 1000.0 + 0.5), 1,
               "layers_mean = layers_sum / first")
    c.need(0 <= u32(w, "jain_ppm") <= 1000000, "jain_ppm ∈ [0,1e6]")
    c.need(0 <= u32(w, "cce_util_ppm") <= 1000000, "cce_util_ppm ∈ [0,1e6]")

    # 5. 每 UE 聚合
    ue_dl = [u64(w, UE_BASE + u * UE_STRIDE, UE_BASE + u * UE_STRIDE + 1)
             for u in range(n_ue)]
    ue_ul = [u64(w, UE_BASE + u * UE_STRIDE + 2, UE_BASE + u * UE_STRIDE + 3)
             for u in range(n_ue)]
    nr_dl = u64(w, W["nr_dl_bits_lo"], W["nr_dl_bits_hi"])
    nr_ul = u64(w, W["nr_ul_bits_lo"], W["nr_ul_bits_hi"])
    lte_bits = u64(w, W["lte_bits_lo"], W["lte_bits_hi"])
    c.need(sum(ue_dl) == nr_dl + lte_bits,
           "Σ ue_dl_bits = nr_dl_bits + lte_bits")
    c.need(sum(ue_ul) == nr_ul, "Σ ue_ul_bits = nr_ul_bits")

    served = float(sum(ue_dl))
    sq = float(sum(x * x for x in ue_dl))
    if served > 0.0 and sq > 0.0 and n_ue > 0:
        j = int(served * served / (n_ue * sq) * 1e6 + 0.5)
        c.near(u32(w, "jain_ppm"), j, 2, "jain_ppm 由 Σue 独立重算")

    # 6. PHY 块
    ok, fail = u32(w, "phy_tb_ok"), u32(w, "phy_tb_fail")
    links = ok + fail
    c.need(u32(w, "phy_links") == links, "phy_links = tb_ok + tb_fail")
    if links:
        c.near(u32(w, "phy_bler_ppm"), ppm(fail, links), 1,
               "phy_bler_ppm 与计数一致")
    for name in ("phy_raw_ber_ppm", "phy_post_ber_ppm", "phy_rate_milli"):
        c.need(0 <= u32(w, name) <= 1000000, "%s 取值范围合理" % name)
    # 273 PRB 满带宽后 PRB 均值上界由契约常量给出（禁止硬编码 8000）
    c.need(0 <= u32(w, "phy_prb_milli") <= C.PHY_MAX_PRB * 1000,
           "phy_prb_milli ∈ [0, %d]" % (C.PHY_MAX_PRB * 1000))

    # 7. LDPC 口径：迭代数 × 边数 = ops（未截断时逐值成立）
    # 结果字 flags bit1 = Q16 定点变体；该变体仍是 K=7 卷积码主路径，
    # LDPC 口径恒为 0，明确记为 WARN 而非静默通过（见 docs/phy-variants.md）。
    q16 = bool(u32(w, "flags") & 2)
    iters = u32(w, "phy_ldpc_iters")
    ops = u32(w, "phy_ldpc_ops")
    if iters and iters * C.LDPC_E_HOST <= 0xFFFFFFFF:
        c.need(ops == iters * C.LDPC_E_HOST,
               "phy_ldpc_ops = phy_ldpc_iters × 边数(%d)" % C.LDPC_E_HOST)
    if q16:
        c.maybe(False, "Q16 变体暂不支持 NR 满带宽：LDPC 口径为 0（仍走 Viterbi）")
    else:
        if links:
            c.need(iters > 0, "有 PHY 链路就必然有 LDPC 迭代")
        c.need(ops == 0 or iters > 0, "ldpc_ops 非零时 ldpc_iters 必须非零")

    # 6. v5 细分段落：单维默认时等于聚合，多维时各维度自洽
    cls_names = ("embb", "urllc", "mmtc")
    cls_bits = [u64(w, W["class_%s_bits_lo" % k], W["class_%s_bits_hi" % k])
                for k in cls_names]
    c.need(sum(cls_bits) == sum(ue_dl), "Σ per-class bits = Σ ue_dl_bits")
    c.need(sum(u32(w, "class_%s_nack" % k) for k in cls_names) ==
           u32(w, "nr_dl_nack"), "Σ per-class nack = nr_dl_nack")
    c.need(sum(u32(w, "class_%s_queue_bits" % k) for k in cls_names) ==
           sum(w.get(UE_BASE + u * UE_STRIDE + 4, 0) for u in range(n_ue)),
           "Σ per-class queue = Σ per-UE dl_queue")
    for k in cls_names:
        c.need(u32(w, "class_%s_tb" % k) + u32(w, "class_%s_nack" % k) > 0 or
               u32(w, "class_%s_lat_mslot" % k) == 0,
               "class %s 无样本时 lat 为 0" % k)

    cc_bits = [u64(w, W["cc%d_bits_lo" % i], W["cc%d_bits_hi" % i])
               for i in range(C.MAX_CARRIER)]
    layer_bits = [u64(w, W["layer%d_bits_lo" % i], W["layer%d_bits_hi" % i])
                  for i in range(C.MAX_LAYER)]
    c.need(sum(cc_bits) == nr_dl, "Σ per-carrier bits = nr_dl_bits")
    c.need(sum(layer_bits) == nr_dl, "Σ per-layer bits = nr_dl_bits")
    c.need(u64(w, W["cell_own_bits_lo"], W["cell_own_bits_hi"]) == nr_dl,
           "cell own_bits = nr_dl_bits")
    c.need(u32(w, "cell_neighbor_power_milli") <= 1000000000,
           "neighbor_power_milli 在合理范围")
    c.need(u32(w, "cell_reserved") == 0, "CELL 保留字清零")
    for seg, count in (("cc", C.MAX_CARRIER), ("layer", C.MAX_LAYER)):
        for i in range(count):
            c.need(u32(w, "%s%d_reserved" % (seg, i)) == 0,
                   "%s%d 保留字清零" % (seg, i))
    if not q16:
        c.need(sum(u32(w, "cc%d_links" % i) for i in range(C.MAX_CARRIER)) ==
               u32(w, "phy_links"), "Σ per-carrier links = phy_links")
        c.need(sum(u32(w, "cc%d_fft_ops" % i) for i in range(C.MAX_CARRIER)) ==
               u32(w, "phy_fft_ops"), "Σ per-carrier fft_ops = phy_fft_ops")
        c.need(sum(u32(w, "cc%d_ldpc_ops" % i) for i in range(C.MAX_CARRIER)) ==
               u32(w, "phy_ldpc_ops"), "Σ per-carrier ldpc_ops = phy_ldpc_ops")
        c.need(sum(u32(w, "layer%d_phy_ops" % i) for i in range(C.MAX_LAYER)) ==
               u32(w, "phy_fft_ops"), "Σ per-layer phy_ops = phy_fft_ops")

    print("ref_model: %d failures, %d warnings (strict=%s)" %
          (c.fail, c.warn, strict))
    return 0 if c.fail == 0 and (not strict or c.warn == 0) else 1



def selftest(path):
    """证明检查器不是空转：注入两类错误必须被抓住，原样必须通过。"""
    import contextlib
    import io

    base = parse_words(path)

    def run(mut):
        w = dict(base)
        mut(w)
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            return check(w, strict=False)

    ok = True
    if run(lambda w: None) != 0:
        print("[FAIL] 原始结果应通过")
        ok = False
    else:
        print("[ OK ] 原始结果通过")

    def break_sum(w):
        w[W["nr_dl_bits_lo"]] = (w.get(W["nr_dl_bits_lo"], 0) + 1) & 0xFFFFFFFF

    if run(break_sum) == 0:
        print("[FAIL] Σ ue_dl_bits 被破坏却未捕获")
        ok = False
    else:
        print("[ OK ] Σ ue_dl_bits 破坏被捕获")

    def break_tb(w):
        w[W["nr_dl_tb"]] = (w.get(W["nr_dl_tb"], 0) + 3) & 0xFFFFFFFF

    if run(break_tb) == 0:
        print("[FAIL] nr_dl_tb 计数关系被破坏却未捕获")
        ok = False
    else:
        print("[ OK ] nr_dl_tb 计数关系破坏被捕获")

    def break_header(w):
        w[W["length"]] = (w.get(W["length"], 0) + 1) & 0xFFFFFFFF

    if run(break_header) == 0:
        print("[FAIL] 头部 length 被破坏却未捕获")
        ok = False
    else:
        print("[ OK ] 头部 length 破坏被捕获")

    print("ref_model selftest: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


def main(argv=None):
    ap = argparse.ArgumentParser(prog="wlbench-refcheck")
    ap.add_argument("--result", required=True, help="wlbench 结果字文件")
    ap.add_argument("--strict", action="store_true", help="warning 也算失败")
    ap.add_argument("--selftest", action="store_true", help="变异自检")
    a = ap.parse_args(argv)
    if not os.path.exists(a.result):
        raise SystemExit("找不到结果文件：%s" % a.result)
    if a.selftest:
        return selftest(a.result)
    return check(parse_words(a.result), a.strict)


if __name__ == "__main__":
    sys.exit(main())
