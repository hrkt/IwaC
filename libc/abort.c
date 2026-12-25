/* abort.c -- 異常終了 (設計は doc/libc.md)
 *
 * C17 7.22.4.1: SIGABRT を上げ、戻ってきても
 * 終了する。KosabaOS のシグナルは SIGINT /
 * SIGKILL / SIGTERM の3種だけで SIGABRT が
 * 無いので、raise は失敗し、最後は
 * _exit(128 + SIGABRT) で終わる。終了
 * ステータスの 128 + 番号はシェルの慣習。
 * ストリームの掃き出しはしない (C17 でも
 * 実装定義)。OS に SIGABRT が入れば raise が
 * 効く形にしてある (man/abort.md)。
 * Berkeley DB 1.85 対応 (2026-12-25) で追加。
 */
#include <stdlib.h>
#include <signal.h>
#include <unistd.h>

void abort(void) {
    raise(SIGABRT);
    _exit(128 + SIGABRT);
    while (1) {
    }
}
