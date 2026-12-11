#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

int main(void)
{
    const char *msg = "hello, Linux system programming!\n";

    /* write 是最原始的输出方式：无缓冲，直接进内核。 */
    ssize_t n = write(STDOUT_FILENO, msg, strlen(msg));
    if (n == -1) {
        perror("write");
        return EXIT_FAILURE;
    }

    struct utsname u;
    if (uname(&u) == -1) {
        perror("uname");
        return EXIT_FAILURE;
    }

    printf("kernel: %s %s %s\n", u.sysname, u.release, u.machine);
    return EXIT_SUCCESS;
}
