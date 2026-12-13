/*
 * A minimal text builder. sprintf costs about 20 scanlines on this CPU, enough
 * to make the frame it runs in miss 60 fps; these cost a few hundred cycles.
 * Each returns the end of what it wrote (not terminated: add the 0 yourself).
 */

#pragma once

static inline char *put_str(char *p, const char *s) {
	while (*s)
		*p++ = *s++;
	return p;
}

static inline char *put_int(char *p, int v) {
	char digits[12];
	int n = 0;
	if (v < 0) {
		*p++ = '-';
		v = -v;
	}
	do {
		digits[n++] = (char) ('0' + v % 10);
		v /= 10;
	} while (v && n < 11);
	while (n)
		*p++ = digits[--n];
	return p;
}
