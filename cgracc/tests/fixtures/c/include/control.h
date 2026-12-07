#ifndef CGRACC_TEST_CONTROL_H
#define CGRACC_TEST_CONTROL_H

void branch_pick(const double *a, const double *b, double *out, int sel);
void quantize4(const double *x, double *out);
void pick4(const double *a, const double *b, double *out, int sel);
/* 整数 select 的立即数分支（clang 生成 select i1 %c, i32 %v, i32 100） */
void isel4(const int *x, int *out, int limit);

#endif
