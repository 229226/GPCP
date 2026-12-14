/* crc24b_rep —— 长核 + 同核重复调用 case（正是 errata-cgra-run-boundary.md
 * 那个 bug 的形状）。
 *
 * 算法：CRC24B 位串行 LFSR（TS 38.212 §5.1，gCRC24B =
 * D^24+D^23+D^6+D^5+D+1 = 0x1800063，移位后异或低 24 位 0x800063）。
 * 与 wlbench/core/wl_crc.c 的 crc24b_bit/crc24b_step 是**同一算法的最小复刻**：
 * suite 的 emit 链按 `--src 单文件` 取内核，不 include wl_crc.c；数值期望由
 * check_suite.py 里的独立 Python LFSR 实现给出（bench 内置副本只是三方对照）。
 *
 * 为什么要有这个 case：历史上 IMEM 主机写译码罩住 spad 窗口的缺陷，只有
 * 「长核（污染行 rowoff+256/257 落在取指范围内）+ 同核重复调用且第 2 次起
 * 不重装 IMEM」两个条件同时成立才可见——本 suite 其余 case 都是单次调用的
 * 短核，结构上抓不到它。runner.sh 会断言本核编译出的拍数 > 257，保证污染行
 * 真的落在取指窗口内；bench 侧连续调 3 次（链式），第 2/3 次命中桩的
 * imem_owner 缓存路径（不重装 IMEM）。
 */
static unsigned int crc24b_bit(unsigned int crc, unsigned int in)
{
    unsigned int fb = ((crc >> 23) & 1u) ^ (in & 1u);
    crc = (crc << 1) & 0xFFFFFFu;
    if (fb)
        crc ^= 0x800063u;
    return crc;
}

void crc24b_rep(const unsigned int *in, unsigned int *out)
{
    unsigned int crc = 0u;
    int i;
    for (i = 0; i < 32; i++)
        crc = crc24b_bit(crc, (in[0] >> i) & 1u);
    out[0] = crc;
}
