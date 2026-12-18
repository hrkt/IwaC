/* err.h -- エラー表示 (設計は doc/libc.md)
 *
 * BSD の warn / err 一族。表示は stderr へ
 * 「プログラム名: メッセージ: 理由」の形。
 * プログラム名は __progname。スタートアップ
 * (kosaba_init) が argv[0] を入れる。main を
 * 直接呼ぶ検証などでは "prog" のまま。
 */
#ifndef ERR_H
#define ERR_H

/* 仮定義で宣言する (errno.h の注記参照) */
char *__progname;

void warn(char *fmt, ...);
void warnx(char *fmt, ...);
void err(int eval, char *fmt, ...);
void errx(int eval, char *fmt, ...);
/* 理由を引数で渡す形 (rm/cp/mv 移植で追加) */
void warnc(int code, char *fmt, ...);
void errc(int eval, int code, char *fmt, ...);

#endif
