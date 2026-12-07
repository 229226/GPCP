/* wl_compat.h —— C11 与 C++17 双兼容桥（唯一改动点，禁止到处写裸宏）
 *
 * 为什么需要它：wlbench 的契约头原本是纯 C11，`include/wl_phy.h` 里的裸
 * `_Static_assert` 在 C++17 下直接编译失败（`expected constructor`），
 * 于是任何 C++ 宿主（VP / Verilator / 后端 testbench）都必须先把头文件
 * 包进 `extern "C" { }` 再打补丁。有了本文件，头文件本身即可双兼容。
 *
 * 三个宏：
 *   WL_STATIC_ASSERT(cond, msg)  编译期断言：C11 -> _Static_assert，C++ -> static_assert
 *   WL_EXTERN_C_BEGIN / _END     语言链接保护（C 下展开为空，零开销）
 *   WL_NORETURN                  不返回标注，**必须写在声明最前面**
 *                                （C++ 的 [[noreturn]] 是声明属性，
 *                                 写在 `)` 之后只作用于类型并触发 -Wattributes）
 *
 * 本文件不含任何实现、不引入任何头文件依赖，可被任意 TU 反复包含。
 */
#ifndef WL_COMPAT_H
#define WL_COMPAT_H

#ifdef __cplusplus
#  define WL_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#  define WL_EXTERN_C_BEGIN           extern "C" {
#  define WL_EXTERN_C_END             }
#  define WL_NORETURN                  [[noreturn]]
#else
#  define WL_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#  define WL_EXTERN_C_BEGIN
#  define WL_EXTERN_C_END
#  define WL_NORETURN                  _Noreturn
#endif

#endif /* WL_COMPAT_H */
