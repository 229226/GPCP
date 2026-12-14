/* fp32 端到端示例内核（M5 第一步）：无循环、纯 I/O，覆盖 add/mul/sub/div。
 * 经 cgracc compile-c 编成 gpcp_4x4_f32 微码，由 host 桩上传 double→float32、
 * 阵列用 fp32 语义计算、再读回。 */
void saxpy4(const double *a, const double *b, double *out) {
    out[0] = a[0] + b[0];
    out[1] = a[1] * b[1];
    out[2] = a[2] - b[2];
    out[3] = a[3] / b[3];
}