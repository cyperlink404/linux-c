#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(void)
{
    long pid = syscall(SYS_getpid);
    long tid = syscall(SYS_gettid);

    const char msg[] = "hello from raw syscall\n";
    long n = syscall(SYS_write, STDOUT_FILENO, msg, sizeof msg - 1);
    if (n == -1) {
        perror("syscall write");
        return EXIT_FAILURE;
    }

    printf("getpid() via syscall = %ld\n", pid);
    printf("gettid() via syscall = %ld\n", tid);
    printf("write()  via syscall = %ld bytes\n", n);
    return EXIT_SUCCESS;
}
