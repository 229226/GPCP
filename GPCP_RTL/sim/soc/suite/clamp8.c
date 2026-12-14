/* 逐元素 clamp 到 [lo, hi]：max/min 比较-选择路径。
 * 用输入数组传边界，避免把大常量 100 交给调度器定标。 */
void clamp8(const int *in, const int *lo, const int *hi, int *out)
{
#pragma unroll
    for (int i = 0; i < 8; i++) {
        int x = in[i];
        int y = (x > lo[i]) ? x : lo[i];
        out[i] = (y < hi[i]) ? y : hi[i];
    }
}