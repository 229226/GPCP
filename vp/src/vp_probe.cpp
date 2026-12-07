/* 虚拟原型探针：导出给 Python 的 C ABI，用于与 cgracc/frontend/imemsim.py
 * 在同一份微码上逐位对拍（数值）并取模型周期。 */
#include "gpcp_vp.h"

static gpcp::Vp &P() { return gpcp::vp(); }

extern "C" {

void vp_probe_reset(void) { P().reset(); }

void vp_probe_spad_set(uint32_t idx, uint32_t val) {
    if (idx < gpcp::kSpadWords) P().upload(idx, &val, 1u);
}

uint32_t vp_probe_spad_get(uint32_t idx) { return P().spad(idx); }

void vp_probe_imem_set(uint32_t bank, uint32_t idx, uint32_t val) {
    if (bank < 2u && idx < gpcp::kImemWords) {
        uint64_t v = val;   /* imem_load 按 64-bit 槽装载（C-ISA40@1） */
        P().imem_load(&v, 1u, idx, bank);
    }
}

/* 直接跑一段常驻 IMEM 微码；row 以 cycle 为单位（= word_offset/16）。 */
int vp_probe_run(uint32_t row, uint32_t cycles, uint32_t bank, uint32_t page) {
    return P().array_run(row, cycles, bank, page);
}

uint64_t vp_probe_cycles(void) { return P().cycles(); }
uint32_t vp_probe_perf(uint32_t idx) { return P().perf(idx); }
uint32_t vp_probe_errors(void) { return P().errors(); }
uint32_t vp_probe_reg(uint32_t pe, uint32_t r) { return P().reg(pe, r); }
int32_t vp_probe_acc(uint32_t pe) { return P().acc(pe); }
uint32_t vp_probe_link(uint32_t pe) { return P().link(pe); }

}  /* extern "C" */
