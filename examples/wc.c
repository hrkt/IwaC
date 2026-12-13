/* wc.c -- OpenBSD wc の移植 (libc 段2/段3 の受け入れ確認)
 *
 * 元は OpenBSD 4.6 の usr.bin/wc/wc.c
 * ($OpenBSD: wc.c,v 1.12 2008/06/19 18:29:06 otto Exp $)。
 * 下の著作権表示の条件で再配布する。
 *
 * KosabaOS + IwaC libc への適応:
 *   - sys/param.h / sys/stat.h / sys/file.h / util.h を
 *     外し、stdint.h / fcntl.h を足した。MAXBSIZE と
 *     u_char はここで定義する
 *   - fstat で大きさだけ取る近道は外し、読んで数える
 *   - -h (fmt_scaled) は外した
 *   - open は引数2つ。main の argv は char **
 *   - __progname は main の頭で argv[0] を入れる
 *   - 連鎖代入 (a = b = 1)、(void) キャスト、
 *     コンマ区切りの宣言、条件の中の代入
 *     (while ((len = read(...)) > 0)) は iwac が
 *     読めないので分けて書いた
 *
 * ビルド例 (KosabaOS 用 ELF):
 *   iwac -I libc examples/wc.c libc/stdio.c libc/string.c
 *        libc/stdlib.c libc/ctype.c libc/errno.c libc/err.c
 *        libc/getopt.c libc/locale.c libc/kosaba_io.c > wc.elf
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>
#include <ctype.h>
#include <err.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

#define MAXBSIZE 8192

typedef unsigned char u_char;

int64_t tlinect;
int64_t twordct;
int64_t tcharct;

int doline;
int doword;
int dochar;

int rval;

void print_counts(int64_t, int64_t, int64_t, char *);

void cnt(char *);

int main(int argc, char **argv)
{
	int ch;

	__progname = argv[0];

	setlocale(LC_ALL, "");

	/* 元は while ((ch = getopt(...)) != -1) だが、
	 * 条件の中の代入を iwac が読めないので分けた */
	ch = getopt(argc, argv, "lwcm");
	while (ch != -1) {
		switch ((char)ch) {
		case 'l':
			doline = 1;
			break;
		case 'w':
			doword = 1;
			break;
		case 'c':
		case 'm':
			dochar = 1;
			break;
		case '?':
		default:
			fprintf(stderr,
			    "usage: %s [-c | -m] [-lw] [file ...]\n",
			    __progname);
			exit(1);
		}
		ch = getopt(argc, argv, "lwcm");
	}
	argv += optind;
	argc -= optind;

	/*
	 * wc is unusual in that its flags are on by default, so,
	 * if you don't get any arguments, you have to turn them
	 * all on.
	 */
	if (!doline && !doword && !dochar) {
		doline = 1;
		doword = 1;
		dochar = 1;
	}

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
	int64_t linect;
	int64_t wordct;
	int64_t charct;
	int fd;
	u_char buf[MAXBSIZE];

	linect = 0;
	wordct = 0;
	charct = 0;

	if (file) {
		fd = open(file, O_RDONLY);
		if (fd < 0) {
			warn("%s", file);
			rval = 1;
			return;
		}
	} else {
		fd = STDIN_FILENO;
	}

	if (!doword) {
		/*
		 * Line counting is split out because it's a lot
		 * faster to get lines than to get words, since
		 * the word count requires some logic.
		 */
		if (doline) {
			len = read(fd, buf, MAXBSIZE);
		while (len > 0) {
				charct += len;
				for (C = buf; len--; ++C)
					if (*C == '\n')
						++linect;
				len = read(fd, buf, MAXBSIZE);
			}
			if (len == -1) {
				warn("%s", file);
				rval = 1;
			}
		}

		/*
		 * If all we need is the number of characters,
		 * just read and count.  (The original used
		 * fstat for regular files; KosabaOS has no
		 * stat yet.)
		 */
		else if (dochar) {
			len = read(fd, buf, MAXBSIZE);
		while (len > 0) {
				charct += len;
				len = read(fd, buf, MAXBSIZE);
			}
			if (len == -1) {
				warn("%s", file);
				rval = 1;
			}
		}
	} else {
		/* Do it the hard way... */
		gotsp = 1;
		len = read(fd, buf, MAXBSIZE);
		while (len > 0) {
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
			len = read(fd, buf, MAXBSIZE);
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
