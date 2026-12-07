/* 整文件没有可下沉内核：--auto 仍应成功并输出 partition。 */
void host_loop(double *x, int n)
{
    int i;
    for (i = 0; i < n; i++)
        x[i] = x[i] + 1.0;
}
