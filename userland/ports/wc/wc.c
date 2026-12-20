/* wc.c -- OpenBSD wc の移植 (libc 段2/段3 の受け入れ確認)
 *
 * 元は OpenBSD 4.6 の usr.bin/wc/wc.c
 * ($OpenBSD: wc.c,v 1.12 2008/06/19 18:29:06 otto Exp $)。
 * 下の著作権表示の条件で再配布する。
 *
 * KosabaOS + IwaC libc への適応:
 *   - fstat は KosabaOS の syscall 64 の写し
 *   - sys/param.h / sys/file.h / util.h は
 *     libc の互換ヘッダで受ける
 *   - 連鎖代入、(void) キャスト、コンマ区切りの
 *     宣言、条件の中の代入は v75 で読めるように
 *     なったので、元の形に戻した
 *   - -m は今の OpenBSD 版に合わせて文字数を
 *     数える (libc のロケール、doc/locale-design.md)。
 *     元の版は -c と -m が同じバイト数だった。
 *     差分は dochar の区別と -m 専用の読み取り
 *     経路だけで、他は元の形のまま
 *
 * ビルド例 (KosabaOS 用 ELF):
 *   iwac -I libc userland/ports/wc/wc.c libc/stdio.c libc/fmt_float.c libc/string.c
 *        libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c
 *        libc/getopt.c libc/locale.c libc/stat.c
 *        libc/fmt_scaled.c
 *        libc/kosaba_io.c > wc.elf
 */

/*
 * Copyright (c) 1980, 1987, 1991, 1993
 *	The Regents of the University of California.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <sys/param.h>
#include <sys/stat.h>
#include <sys/file.h>

#include <ctype.h>
#include <err.h>
#include <fcntl.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <util.h>
#include <wchar.h>
#include <wctype.h>

int64_t tlinect, twordct, tcharct;

int doline, doword, dochar, dohuman;

int rval;

void print_counts(int64_t, int64_t, int64_t, char *);

void cnt(char *);

int main(int argc, char *argv[])
{
	int ch;

	(void)setlocale(LC_ALL, "");

	while ((ch = getopt(argc, argv, "lhwcm")) != -1) {
		switch ((char)ch) {
		case 'l':
			doline = 1;
			break;
		case 'h':
			dohuman = 1;
			break;
		case 'w':
			doword = 1;
			break;
		case 'c':
			dochar = 1;
			break;
		case 'm':
			dochar = 2;
			break;
		case '?':
		default:
			fprintf(stderr,
			    "usage: %s [-c | -m] [-hlw] [file ...]\n",
			    __progname);
			exit(1);
		}
	}
	argv += optind;
	argc -= optind;

	/*
	 * wc is unusual in that its flags are on by default, so,
	 * if you don't get any arguments, you have to turn them
	 * all on.
	 */
	if (!doline && !doword && !dochar)
		doline = doword = dochar = 1;

	if (!*argv) {
		cnt((char *)NULL);
	} else {
		int dototal = (argc > 1);

		do {
			cnt(*argv);
		} while (*++argv);

		if (dototal)
			print_counts(tlinect, twordct, tcharct, "total");
	}
	exit(rval);
}

void cnt(char *file)
{
	u_char *C;
	short gotsp;
	int len;
	int64_t linect, wordct, charct;
	int fd;
	u_char buf[MAXBSIZE];

	linect = wordct = charct = 0;

	if (file) {
		fd = open(file, O_RDONLY, 0);
		if (fd < 0) {
			warn("%s", file);
			rval = 1;
			return;
		}
	} else {
		fd = STDIN_FILENO;
	}

	if (dochar == 2) {
		/*
		 * -m: count characters, not bytes, and
		 * use iswspace for word boundaries (as
		 * in current OpenBSD wc).  Invalid bytes
		 * count as one character each so that
		 * nothing is dropped.
		 */
		static u_char wbuf[MAXBSIZE + 4];
		mbstate_t ps;
		int carrylen = 0;

		memset(&ps, 0, sizeof(ps));
		gotsp = 1;
		while ((len = read(fd, buf, MAXBSIZE)) > 0) {
			int total = carrylen + len;
			int i = 0;
			memcpy(wbuf, wbuf + MAXBSIZE + 4 - carrylen,
			    carrylen);
			memcpy(wbuf + carrylen, buf, len);
			while (i < total) {
				wchar_t wc;
				size_t r = mbrtowc(&wc,
				    (char *)wbuf + i, total - i, &ps);
				if (r == (size_t)-2)
					break;
				if (r == (size_t)-1) {
					wc = wbuf[i];
					r = 1;
				} else if (r == 0) {
					r = 1;
				}
				++charct;
				if (wc == '\n')
					++linect;
				if (iswspace(wc)) {
					gotsp = 1;
				} else if (gotsp) {
					gotsp = 0;
					++wordct;
				}
				i += (int)r;
			}
			carrylen = total - i;
			memcpy(wbuf + MAXBSIZE + 4 - carrylen,
			    wbuf + i, carrylen);
			memset(&ps, 0, sizeof(ps));
		}
		if (len == -1) {
			warn("%s", file);
			rval = 1;
		}
		/* incomplete sequence at EOF counts
		 * as one character per byte */
		charct += carrylen;
	} else if (!doword) {
		/*
		 * Line counting is split out because it's a lot
		 * faster to get lines than to get words, since
		 * the word count requires some logic.
		 */
		if (doline) {
			while ((len = read(fd, buf, MAXBSIZE)) > 0) {
				charct += len;
				for (C = buf; len--; ++C)
					if (*C == '\n')
						++linect;
			}
			if (len == -1) {
				warn("%s", file);
				rval = 1;
			}
		}

		/*
		 * If all we need is the number of characters,
		 * and the file is a regular file, just stat
		 * it.
		 */
		else if (dochar) {
			struct stat sb;

			if (fstat(fd, &sb) == -1) {
				warn("%s", file);
				rval = 1;
			} else if (S_ISREG(sb.st_mode)) {
				charct = sb.st_size;
			} else {
				while ((len = read(fd, buf,
				    MAXBSIZE)) > 0)
					charct += len;
				if (len == -1) {
					warn("%s", file);
					rval = 1;
				}
			}
		}
	} else {
		/* Do it the hard way... */
		gotsp = 1;
		while ((len = read(fd, buf, MAXBSIZE)) > 0) {
			/*
			 * This loses in the presence of multi-byte
			 * characters.  To do it right would require
			 * a function to return a character while
			 * knowing how many bytes it consumed.
			 */
			charct += len;
			for (C = buf; len--; ++C) {
				if (isspace(*C)) {
					gotsp = 1;
					if (*C == '\n')
						++linect;
				} else {
					/*
					 * This line implements the POSIX
					 * spec, i.e. a word is a "maximal
					 * string of characters delimited by
					 * whitespace."  Notice nothing was
					 * said about a character being
					 * printing or non-printing.
					 */
					if (gotsp) {
						gotsp = 0;
						++wordct;
					}
				}
			}
		}
		if (len == -1) {
			warn("%s", file);
			rval = 1;
		}
	}

	print_counts(linect, wordct, charct, file);

	/*
	 * Don't bother checking doline, doword, or dochar -- speeds
	 * up the common case
	 */
	tlinect += linect;
	twordct += wordct;
	tcharct += charct;

	if (close(fd) != 0) {
		warn("%s", file);
		rval = 1;
	}
}

void format_and_print(long long v)
{
	if (dohuman) {
		char buf[FMT_SCALED_STRSIZE];
		fmt_scaled(v, buf);
		printf(" %7s", buf);
	} else
		printf(" %7lld", v);
}

void print_counts(int64_t lines, int64_t words, int64_t chars, char *name)
{
	if (doline)
		format_and_print((long long)lines);
	if (doword)
		format_and_print((long long)words);
	if (dochar)
		format_and_print((long long)chars);
	if (name)
		printf(" %s\n", name);
	else
		printf("\n");
}
