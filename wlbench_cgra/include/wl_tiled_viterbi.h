#ifndef WL_TILED_VITERBI_H
#define WL_TILED_VITERBI_H

#include <stdint.h>

/* P4.6: tiled CGRA K=7 (64-state, 0o133/0o171) Viterbi decoder.
 * Uses the existing wl_tslice_viterbi_acs kernel (4 states per tile, 16 tiles
 * update all 64 states per call, 334 cycles). State indices follow the
 * kernel's shift-right convention: s' = bitrev6(s_cpu); decisions match the
 * CPU wifi_viterbi bit-for-bit (ties pick predecessor p0).
 *
 * Input : llr[2*t], llr[2*t+1] for t = 0..nsteps-1 (nsteps <= 48), signed.
 * Output: hard bits out[0..nsteps-1]; zero-tail assumed (trace starts at
 *         state 0, same as the CPU reference).
 */
int wl_tiled_viterbi_k7(const int32_t *llr, int nsteps, uint8_t *out);

#endif /* WL_TILED_VITERBI_H */
