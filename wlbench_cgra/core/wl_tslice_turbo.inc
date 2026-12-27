/* 由 wlbench_cgra/tools/gen_turbo_tslice.py 生成，勿手改。
 * P4.2b：LTE Turbo 8 状态 max-log-MAP 前向/后向递推切片核，3 步/调用。
 * SPAD：data[0..7]=初值，data[8..13]=3 步 (sap,par)，data[14..45]=输出历史。
 */
#ifndef WL_TSLICE_TURBO_H
#define WL_TSLICE_TURBO_H
#define WL_TURBO_TSLICE_STEPS 3
#define WL_TURBO_TSLICE_CUR_BASE 14
#define WL_TURBO_TSLICE_OUT_BASE 22

void wl_tslice_turbo_fwd(int32_t *data)
{
    int32_t a0, a1, a2, a3, a4, a5, a6, a7;
    int32_t n0, n1, n2, n3, n4, n5, n6, n7;
    a0 = data[0];
    a1 = data[1];
    a2 = data[2];
    a3 = data[3];
    a4 = data[4];
    a5 = data[5];
    a6 = data[6];
    a7 = data[7];
    { /* step 0 */
        int32_t sap = data[8];
        int32_t par = data[9];
        int32_t v0, v1;
        v0 = a0 + (-sap) + (-par);
        v1 = a1 + (sap) + (par);
        n0 = v0 > v1 ? v0 : v1;
        v0 = a2 + (sap) + (-par);
        v1 = a3 + (-sap) + (par);
        n1 = v0 > v1 ? v0 : v1;
        v0 = a4 + (-sap) + (par);
        v1 = a5 + (sap) + (-par);
        n2 = v0 > v1 ? v0 : v1;
        v0 = a6 + (sap) + (par);
        v1 = a7 + (-sap) + (-par);
        n3 = v0 > v1 ? v0 : v1;
        v0 = a0 + (sap) + (par);
        v1 = a1 + (-sap) + (-par);
        n4 = v0 > v1 ? v0 : v1;
        v0 = a2 + (-sap) + (par);
        v1 = a3 + (sap) + (-par);
        n5 = v0 > v1 ? v0 : v1;
        v0 = a4 + (sap) + (-par);
        v1 = a5 + (-sap) + (par);
        n6 = v0 > v1 ? v0 : v1;
        v0 = a6 + (-sap) + (-par);
        v1 = a7 + (sap) + (par);
        n7 = v0 > v1 ? v0 : v1;
        data[22] = n0;
        data[23] = n1;
        data[24] = n2;
        data[25] = n3;
        data[26] = n4;
        data[27] = n5;
        data[28] = n6;
        data[29] = n7;
        a0 = n0;
        a1 = n1;
        a2 = n2;
        a3 = n3;
        a4 = n4;
        a5 = n5;
        a6 = n6;
        a7 = n7;
    }
    { /* step 1 */
        int32_t sap = data[10];
        int32_t par = data[11];
        int32_t v0, v1;
        v0 = a0 + (-sap) + (-par);
        v1 = a1 + (sap) + (par);
        n0 = v0 > v1 ? v0 : v1;
        v0 = a2 + (sap) + (-par);
        v1 = a3 + (-sap) + (par);
        n1 = v0 > v1 ? v0 : v1;
        v0 = a4 + (-sap) + (par);
        v1 = a5 + (sap) + (-par);
        n2 = v0 > v1 ? v0 : v1;
        v0 = a6 + (sap) + (par);
        v1 = a7 + (-sap) + (-par);
        n3 = v0 > v1 ? v0 : v1;
        v0 = a0 + (sap) + (par);
        v1 = a1 + (-sap) + (-par);
        n4 = v0 > v1 ? v0 : v1;
        v0 = a2 + (-sap) + (par);
        v1 = a3 + (sap) + (-par);
        n5 = v0 > v1 ? v0 : v1;
        v0 = a4 + (sap) + (-par);
        v1 = a5 + (-sap) + (par);
        n6 = v0 > v1 ? v0 : v1;
        v0 = a6 + (-sap) + (-par);
        v1 = a7 + (sap) + (par);
        n7 = v0 > v1 ? v0 : v1;
        data[30] = n0;
        data[31] = n1;
        data[32] = n2;
        data[33] = n3;
        data[34] = n4;
        data[35] = n5;
        data[36] = n6;
        data[37] = n7;
        a0 = n0;
        a1 = n1;
        a2 = n2;
        a3 = n3;
        a4 = n4;
        a5 = n5;
        a6 = n6;
        a7 = n7;
    }
    { /* step 2 */
        int32_t sap = data[12];
        int32_t par = data[13];
        int32_t v0, v1;
        v0 = a0 + (-sap) + (-par);
        v1 = a1 + (sap) + (par);
        n0 = v0 > v1 ? v0 : v1;
        v0 = a2 + (sap) + (-par);
        v1 = a3 + (-sap) + (par);
        n1 = v0 > v1 ? v0 : v1;
        v0 = a4 + (-sap) + (par);
        v1 = a5 + (sap) + (-par);
        n2 = v0 > v1 ? v0 : v1;
        v0 = a6 + (sap) + (par);
        v1 = a7 + (-sap) + (-par);
        n3 = v0 > v1 ? v0 : v1;
        v0 = a0 + (sap) + (par);
        v1 = a1 + (-sap) + (-par);
        n4 = v0 > v1 ? v0 : v1;
        v0 = a2 + (-sap) + (par);
        v1 = a3 + (sap) + (-par);
        n5 = v0 > v1 ? v0 : v1;
        v0 = a4 + (sap) + (-par);
        v1 = a5 + (-sap) + (par);
        n6 = v0 > v1 ? v0 : v1;
        v0 = a6 + (-sap) + (-par);
        v1 = a7 + (sap) + (par);
        n7 = v0 > v1 ? v0 : v1;
        data[38] = n0;
        data[39] = n1;
        data[40] = n2;
        data[41] = n3;
        data[42] = n4;
        data[43] = n5;
        data[44] = n6;
        data[45] = n7;
        a0 = n0;
        a1 = n1;
        a2 = n2;
        a3 = n3;
        a4 = n4;
        a5 = n5;
        a6 = n6;
        a7 = n7;
    }
}

void wl_tslice_turbo_bwd(int32_t *data)
{
    int32_t a0, a1, a2, a3, a4, a5, a6, a7;
    int32_t n0, n1, n2, n3, n4, n5, n6, n7;
    a0 = data[0];
    a1 = data[1];
    a2 = data[2];
    a3 = data[3];
    a4 = data[4];
    a5 = data[5];
    a6 = data[6];
    a7 = data[7];
    { /* step 2 */
        int32_t sap = data[12];
        int32_t par = data[13];
        int32_t v0, v1;
        v0 = a0 + (-sap) + (-par);
        v1 = a4 + (sap) + (par);
        n0 = v0 > v1 ? v0 : v1;
        v0 = a4 + (-sap) + (-par);
        v1 = a0 + (sap) + (par);
        n1 = v0 > v1 ? v0 : v1;
        v0 = a5 + (-sap) + (par);
        v1 = a1 + (sap) + (-par);
        n2 = v0 > v1 ? v0 : v1;
        v0 = a1 + (-sap) + (par);
        v1 = a5 + (sap) + (-par);
        n3 = v0 > v1 ? v0 : v1;
        v0 = a2 + (-sap) + (par);
        v1 = a6 + (sap) + (-par);
        n4 = v0 > v1 ? v0 : v1;
        v0 = a6 + (-sap) + (par);
        v1 = a2 + (sap) + (-par);
        n5 = v0 > v1 ? v0 : v1;
        v0 = a7 + (-sap) + (-par);
        v1 = a3 + (sap) + (par);
        n6 = v0 > v1 ? v0 : v1;
        v0 = a3 + (-sap) + (-par);
        v1 = a7 + (sap) + (par);
        n7 = v0 > v1 ? v0 : v1;
        data[38] = n0;
        data[39] = n1;
        data[40] = n2;
        data[41] = n3;
        data[42] = n4;
        data[43] = n5;
        data[44] = n6;
        data[45] = n7;
        a0 = n0;
        a1 = n1;
        a2 = n2;
        a3 = n3;
        a4 = n4;
        a5 = n5;
        a6 = n6;
        a7 = n7;
    }
    { /* step 1 */
        int32_t sap = data[10];
        int32_t par = data[11];
        int32_t v0, v1;
        v0 = a0 + (-sap) + (-par);
        v1 = a4 + (sap) + (par);
        n0 = v0 > v1 ? v0 : v1;
        v0 = a4 + (-sap) + (-par);
        v1 = a0 + (sap) + (par);
        n1 = v0 > v1 ? v0 : v1;
        v0 = a5 + (-sap) + (par);
        v1 = a1 + (sap) + (-par);
        n2 = v0 > v1 ? v0 : v1;
        v0 = a1 + (-sap) + (par);
        v1 = a5 + (sap) + (-par);
        n3 = v0 > v1 ? v0 : v1;
        v0 = a2 + (-sap) + (par);
        v1 = a6 + (sap) + (-par);
        n4 = v0 > v1 ? v0 : v1;
        v0 = a6 + (-sap) + (par);
        v1 = a2 + (sap) + (-par);
        n5 = v0 > v1 ? v0 : v1;
        v0 = a7 + (-sap) + (-par);
        v1 = a3 + (sap) + (par);
        n6 = v0 > v1 ? v0 : v1;
        v0 = a3 + (-sap) + (-par);
        v1 = a7 + (sap) + (par);
        n7 = v0 > v1 ? v0 : v1;
        data[30] = n0;
        data[31] = n1;
        data[32] = n2;
        data[33] = n3;
        data[34] = n4;
        data[35] = n5;
        data[36] = n6;
        data[37] = n7;
        a0 = n0;
        a1 = n1;
        a2 = n2;
        a3 = n3;
        a4 = n4;
        a5 = n5;
        a6 = n6;
        a7 = n7;
    }
    { /* step 0 */
        int32_t sap = data[8];
        int32_t par = data[9];
        int32_t v0, v1;
        v0 = a0 + (-sap) + (-par);
        v1 = a4 + (sap) + (par);
        n0 = v0 > v1 ? v0 : v1;
        v0 = a4 + (-sap) + (-par);
        v1 = a0 + (sap) + (par);
        n1 = v0 > v1 ? v0 : v1;
        v0 = a5 + (-sap) + (par);
        v1 = a1 + (sap) + (-par);
        n2 = v0 > v1 ? v0 : v1;
        v0 = a1 + (-sap) + (par);
        v1 = a5 + (sap) + (-par);
        n3 = v0 > v1 ? v0 : v1;
        v0 = a2 + (-sap) + (par);
        v1 = a6 + (sap) + (-par);
        n4 = v0 > v1 ? v0 : v1;
        v0 = a6 + (-sap) + (par);
        v1 = a2 + (sap) + (-par);
        n5 = v0 > v1 ? v0 : v1;
        v0 = a7 + (-sap) + (-par);
        v1 = a3 + (sap) + (par);
        n6 = v0 > v1 ? v0 : v1;
        v0 = a3 + (-sap) + (-par);
        v1 = a7 + (sap) + (par);
        n7 = v0 > v1 ? v0 : v1;
        data[22] = n0;
        data[23] = n1;
        data[24] = n2;
        data[25] = n3;
        data[26] = n4;
        data[27] = n5;
        data[28] = n6;
        data[29] = n7;
        a0 = n0;
        a1 = n1;
        a2 = n2;
        a3 = n3;
        a4 = n4;
        a5 = n5;
        a6 = n6;
        a7 = n7;
    }
}

#endif
