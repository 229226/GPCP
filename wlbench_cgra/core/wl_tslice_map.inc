/* QPSK 星座映射：data[0]=I 比特，data[1]=Q 比特，data[2..3]=Q15 输出。
 * 模板参数：levels=4、mask=1、table=[-23170, 23170]。 */
void wl_tslice_map_qpsk(int32_t *data)
{
    static const int32_t ax[2] = { -23170, 23170 };
    data[2] = ax[data[0] & 1];
    data[3] = ax[data[1] & 1];
}

/* QAM16 星座映射：data[0]=I 比特，data[1]=Q 比特，data[2..3]=Q15 输出。
 * 模板参数：levels=16、mask=3、table=[-31086, -10362, 31086, 10362]。 */
void wl_tslice_map_qam16(int32_t *data)
{
    static const int32_t ax[4] = { -31086, -10362, 31086, 10362 };
    data[2] = ax[data[0] & 3];
    data[3] = ax[data[1] & 3];
}

/* QAM64 星座映射：data[0]=I 比特，data[1]=Q 比特，data[2..3]=Q15 输出。
 * 模板参数：levels=64、mask=7、table=[-35393, -25286, -5057, -15171, 25286, 35393, 15171, 5057]。 */
void wl_tslice_map_qam64(int32_t *data)
{
    static const int32_t ax[8] = { -35393, -25286, -5057, -15171, 25286, 35393, 15171, 5057 };
    data[2] = ax[data[0] & 7];
    data[3] = ax[data[1] & 7];
}
