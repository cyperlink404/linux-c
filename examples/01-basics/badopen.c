#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
    const char *path = argc > 1 ? argv[1] : "/no/such/file";

    int fd = open(path, O_RDONLY);
    if (fd == -1) {
        /* 注意：先保存 errno 再调用可能修改 errno 的函数。 */
        int saved = errno;
        fprintf(stderr, "open(%s) failed: errno=%d (%s)\n",
                path, saved, strerror(saved));
        errno = saved;
        perror("open");
        return EXIT_FAILURE;
    }

    printf("open(%s) ok, fd=%d\n", path, fd);
    close(fd);
    return EXIT_SUCCESS;
}
