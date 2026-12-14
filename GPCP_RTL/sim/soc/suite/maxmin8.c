/* 逐元素 max/min：|a-b| = max(a,b) - min(a,b)。 */
void maxmin8(const int *a, const int *b, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++) {
        int hi = (a[i] > b[i]) ? a[i] : b[i];
        int lo = (a[i] < b[i]) ? a[i] : b[i];
        out[i] = hi - lo;
    }
}