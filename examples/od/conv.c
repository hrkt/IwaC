/*	$OpenBSD: conv.c,v 1.10 2014/04/19 09:28:20 sobrado Exp $	*/
/*	$NetBSD: conv.c,v 1.7 2001/12/07 15:14:29 bjh21 Exp $	*/

/*
 * Copyright (c) 1989, 1993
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

#include <sys/types.h>

#include <stdio.h>
#include <ctype.h>

#include "hexdump.h"

/* iwac: *pr->cchar への書き込みが書けないので経由する */
static void
setcchar(PR *pr, int c)
{
	char *p;

	p = pr->cchar;
	*p = c;
}

void
conv_c(PR *pr, u_char *p)
{
	char buf[10];
	const char *str;

	switch(*p) {
	case '\0':
		str = "\\0";
		goto strpr;
	/* case '\a': */
	case '\007':
		if (odmode)		/* od didn't know about \a */
			break;
		str = "\\a";
		goto strpr;
	case '\b':
		str = "\\b";
		goto strpr;
	case '\f':
		str = "\\f";
		goto strpr;
	case '\n':
		str = "\\n";
		goto strpr;
	case '\r':
		str = "\\r";
		goto strpr;
	case '\t':
		str = "\\t";
		goto strpr;
	case '\v':
		if (odmode)
			break;
		str = "\\v";
		goto strpr;
	default:
		break;
	}
	if (isprint(*p)) {
		setcchar(pr, 'c');
		printf(pr->fmt, *p);
	} else {
		snprintf(buf, sizeof buf, "%03o", (int)*p);
		str = buf;
strpr:		setcchar(pr, 's');
		printf(pr->fmt, str);
	}
}

void
conv_u(PR *pr, u_char *p)
{
	static char *list =
	    "nul\0soh\0stx\0etx\0eot\0enq\0ack\0bel\0"
	    " bs\0 ht\0 lf\0 vt\0 ff\0 cr\0 so\0 si\0"
	    "dle\0dc1\0dc2\0dc3\0dc4\0nak\0syn\0etb\0"
	    "can\0 em\0sub\0esc\0 fs\0 gs\0 rs\0 us";

						/* od used nl, not lf */
	if (*p <= 0x1f) {
		setcchar(pr, 's');
		if (odmode && *p == 0x0a)
			printf(pr->fmt, "nl");
		else
			printf(pr->fmt, list + *p * 4);
	} else if (*p == 0x7f) {
		setcchar(pr, 's');
		printf(pr->fmt, "del");
	} else if (odmode && *p == 0x20) {	/* od replaced space with sp */
		setcchar(pr, 's');
		printf(pr->fmt, " sp");
	} else if (isprint(*p)) {
		setcchar(pr, 'c');
		printf(pr->fmt, *p);
	} else {
		setcchar(pr, 'x');
		printf(pr->fmt, (int)*p);
	}
}
