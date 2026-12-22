/* kosaba.h -- KosabaOS 固有の子起動の口
 * (設計は KosabaOS doc/env-design.md、man getenv)
 *
 * 標準名の execve は名乗らない。KosabaOS の
 * exec は「子を起動して終了を待つ」意味で、
 * Unix の execve (自分の像を置き換える) とは
 * 違うためである。fork と置き換え型の exec が
 * 入った時点で標準名に寄せる。
 *
 * どの口も現在の environ を明示的に子へ渡す。
 * setenv で変えた分も子に見える (カーネルの
 * a2 = NULL 引き継ぎは起動時環境だけなので、
 * libc 経由では使わない)。
 */
#ifndef KOSABA_H
#define KOSABA_H

/* 前面で起動して終了ステータスを返す
 * (syscall exec = 8)。args は空白区切りの
 * 引数文字列1本 (先頭が子の argv[0]) */
int kosaba_exec(char *path, char *args);
/* argv 配列形式 (exec_argv = 26)。空白を含む
 * 引数や空文字列も1要素のまま渡る。
 * argv は argv[0] を含む NULL 終端配列 */
int kosaba_exec_argv(char *path, char **argv);
/* ジョブとして起動しジョブ番号を返す
 * (job_run = 20)。args は kosaba_exec と同じ */
int kosaba_job_run(char *path, char *args);
/* argv 配列形式 (job_run_argv = 27) */
int kosaba_job_run_argv(char *path, char **argv);
/* ジョブの終了を待って終了ステータスを返す
 * (job_wait = 22) */
int kosaba_job_wait(int job);

/* 分散・集合入出力 (readv = 68 / writev = 69)。
 * libc/uio.c の相手で、検証は uio.c 側が済ませて
 * 1 回だけ呼ぶ。iov は struct iovec の配列
 * (sys/uio.h、16 バイト: base + len 各 8 バイト)
 * を指すが、ここでは型を持ち込まず void * で受ける。
 * 戻り値は合計バイト数、失敗は -1 と errno
 * (-4 は EINTR、それ以外の負は EIO) */
long kosaba_readv(int fd, void *iov, int iovcnt);
long kosaba_writev(int fd, void *iov, int iovcnt);

#endif
