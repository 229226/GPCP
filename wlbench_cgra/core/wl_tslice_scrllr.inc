/* 16 元素/片的解扰：data[0..15]=LLR，data[16]=16 位掩码，data[17]=补齐。
 * 模板参数：width=16、mask_bits=16、clip=32767（int16 语义）。 */
void wl_tslice_scrllr16(int32_t *data)
{
    int i;
    for (i = 0; i < 16; i++) {
        int32_t v = data[i];
        int32_t nv = -v;
        if (nv > 32767)
            nv = 32767;
        if ((data[16] >> i) & 1)
            v = nv;
        data[i] = v;
    }
    data[17] = 0;
}
