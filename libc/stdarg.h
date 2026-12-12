/* stdarg.h -- 可変長引数 (v66、設計は doc/varargs.md)
 *
 * va_start / va_arg / va_end は iwac の組み込み。
 * va_list はただのポインタで、ここではその
 * typedef だけを用意する。
 */
#ifndef STDARG_H
#define STDARG_H

typedef char *va_list;

#endif
