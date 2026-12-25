// For tests/run.sh: a byte in the file $FORKS for each process that is started
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

pid_t fork(void)
{
  const char* const path = getenv("FORKS");
  const int file = path ? open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644) : -1;
  if (file >= 0)
  {
    if (write(file, "x", 1) != 1) abort();
    close(file);
  }
  return ((pid_t (*)(void))dlsym(RTLD_NEXT, "fork"))();
}
