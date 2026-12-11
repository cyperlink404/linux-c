#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(void)
{
    int pfd[2];
    if (pipe(pfd) == -1) {
        perror("pipe");
        return EXIT_FAILURE;
    }

    int size = fcntl(pfd[0], F_GETPIPE_SZ);
    if (size == -1) {
        perror("F_GETPIPE_SZ");
        return EXIT_FAILURE;
    }
    printf("default pipe size: %d bytes\n", size);

    int target = 1 << 20;       /* 1 MiB */
    int new_size = fcntl(pfd[0], F_SETPIPE_SZ, target);
    if (new_size == -1) {
        if (errno == EPERM) {
            printf("F_SETPIPE_SZ(%d) denied; check /proc/sys/fs/pipe-max-size\n",
                   target);
        } else {
            perror("F_SETPIPE_SZ");
        }
    } else {
        printf("requested %d bytes, kernel set %d bytes\n", target, new_size);
    }

    close(pfd[0]);
    close(pfd[1]);
    return EXIT_SUCCESS;
}
