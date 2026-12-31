/* dtach - Copyright (C) 2004-2016 Ned T. Crigler  SPDX-License-Identifier: GPL-2.0-or-later */
#include "dtach.h"

/* Make sure the binary has a copyright. */
const char copyright[] =
	"cloonix-dtach, from dtach 0.9 (C)Copyright 2004-2016 Ned T. Crigler";

/* argv[0] from the program */
char *progname;
/* The name of the passed in socket. */
char *sockname;
/* Original terminal settings: the master inits the pty with them, the attacher restores them. */
struct termios orig_term;
int dont_have_tty;

int
main(int argc, char **argv)
{
	int mode = (argc > 2 && argv[1][0] == '-') ? argv[1][1] : 0;

	progname = argv[0];
	if (!((mode == 'a' && argc == 3) || (mode == 'n' && argc > 3)))
	{
		printf("Usage: cloonix-dtach -n <socket> <command...>\n"
		       "       cloonix-dtach -a <socket>\n");
		return 1;
	}
	sockname = argv[2];

	/* Started by root for that user: its socket and its tail are made with
	   his rights; the exec of the command gives root back to it. */
	if (getenv("CLOONIX_CALLER_UID") && getenv("CLOONIX_CALLER_GID"))
	{
		setfsgid(atoi(getenv("CLOONIX_CALLER_GID")));
		setfsuid(atoi(getenv("CLOONIX_CALLER_UID")));
	}

	/* Save the original terminal settings. */
	if (tcgetattr(0, &orig_term) < 0)
	{
		memset(&orig_term, 0, sizeof(struct termios));
		dont_have_tty = 1;
	}

	if (mode == 'a')
	{
		if (dont_have_tty)
		{
			printf("%s: attaching requires a terminal.\n", progname);
			return 1;
		}
		return attach_main();
	}
	return master_main(argv + 3);
}
