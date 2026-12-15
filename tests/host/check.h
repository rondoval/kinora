/* SPDX-License-Identifier: MPL-2.0 */
/*
 * check.h - what the host tests count their checks with.  Each test program is one file, so each
 * has its own count.
 */
#ifndef KINORA_HOST_CHECK_H
#define KINORA_HOST_CHECK_H

#include <stdio.h>

static int failures; /* checks that failed; a test program returns 1 when there were any */

/**
 * check() - Print a check's outcome, "ok name" or "FAIL name: why", and count a failure.
 * @name: what is checked
 * @good: it held
 * @why:  what was found instead, for a failure
 */
static void check(const char *name, int good, const char *why)
{
	if (good)
		printf("ok %s\n", name);
	else
	{
		printf("FAIL %s: %s\n", name, why);
		failures++;
	}
}

#endif /* KINORA_HOST_CHECK_H */
