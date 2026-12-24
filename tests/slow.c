/* Loaded into the program (LD_PRELOAD): the disk isn't done with what is written to a memory unit's file until the file SLOW_UNTIL is there. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

int fsync(int file)
{
	char link[32], path[4096];
	const char *until = getenv("SLOW_UNTIL");
	snprintf(link, sizeof link, "/proc/self/fd/%d", file);
	const ssize_t size = readlink(link, path, sizeof path - 1);
	path[size > 0 ? size : 0] = 0;
	/* (a minute at most) */
	if (until && strstr(path, "/vmu"))
		for (int i = 0; i < 1200 && access(until, F_OK); ++i)
		{
			struct timespec time = {0, 50000000};
			nanosleep(&time, NULL);
		}
	return (int)syscall(SYS_fsync, file);
}
