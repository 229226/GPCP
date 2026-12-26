/* wl_tiled_kern.c —— tiled 目标专用的 emit 源（共享构建不编本文件）。
 *
 * `compile-c --auto --src` 只接受单个源文件，而 tiled 需要把 CRC 核与
 * tiled 切片核（wl_tslice.c）同时编进同一份产物；这里用 #include 合并。
 * 切片核（wl_tslice_*）在共享架构上不可用（共享 spad 没有 tile 私有模型，
 * hostgen 的切片桩会拒绝），所以不能并进 wl_crc.c。
 * P3.1：64QAM demap 三核（wl_tslice_demap.c）同属 tiled 专用，一并合并。
 */
#include "wl_crc.c"
#include "wl_tslice.c"
#include "wl_tslice_demap.c"
