/* assert.h -- 前提の確認 (設計は doc/libc.md) */
#ifndef ASSERT_H
#define ASSERT_H

void __assert_fail(void);

#ifdef NDEBUG
#define assert(e) if (0) __assert_fail()
#else
#define assert(e) if (!(e)) __assert_fail()
#endif

#endif
