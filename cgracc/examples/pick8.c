/* M8：运行期下标（编译期不知道具体是几）。
 *
 * pick8：a[idx] —— 只读、范围有界，编译器把它展开成「固定地址读 + 选择链」；
 * scatter8：out[idx] = x —— 写回需要按运行期地址写入，硬件没有间接寻址/谓词写，
 * 编译器必须拒绝并把整函数判为主机。
 *
 * 源码里依旧没有任何位宽、地址、kernel 标注。
 */
void pick8(const double *a, long idx, double *out) {
    out[0] = a[idx];
}

void scatter8(double x, long idx, double *out) {
    out[idx] = x;
}
