"""P4.74 CB-07：级联切段时旧 spill 读必须按「旧 ld 节点」识别，而不是按
imm 是否落在本刀 fresh 区间跳过（旧实现会漏判，导致同区覆盖未读旧值）。"""
from cgracc.frontend.segments import _old_spill_reads


def test_old_ld_inside_fresh_range_is_still_counted():
    # 旧 ld 读的槽位在 [fresh_lo, fresh_hi) 内，但它不是本刀新建的 ld：
    # 必须计入旧区占用（旧实现在此返回空 → 允许复用 → 覆盖未读旧值）。
    nodes = [
        {"id": "old_ld", "op": "ld", "imm": 100},
        {"id": "new_ld", "op": "ld", "imm": 101},
        {"id": "arith", "op": "add", "inputs": []},
    ]
    r = _old_spill_reads(nodes, region_lo=96, n_regions=2, half=16,
                         old_ids={"old_ld", "arith"})
    assert r == {0}


def test_new_ld_is_not_counted():
    nodes = [{"id": "new_ld", "op": "ld", "imm": 100}]
    r = _old_spill_reads(nodes, region_lo=96, n_regions=2, half=16,
                         old_ids=set())
    assert r == set()


def test_old_ids_none_legacy_counts_all():
    nodes = [{"id": "a", "op": "ld", "imm": 120}]
    assert _old_spill_reads(nodes, 96, 2, 16) == {1}
