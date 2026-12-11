#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BUFSZ 4096

static int write_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

static int cat_fd(int fd, const char *name)
{
    char buf[BUFSZ];

    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            fprintf(stderr, "mycat: %s: %s\n", name, strerror(errno));
            return -1;
        }
        if (n == 0)
            break;

        if (write_all(STDOUT_FILENO, buf, (size_t)n) == -1) {
            perror("mycat: write");
            return -1;
        }
    }
    return 0;
}

int main(int argc, char *argv[])
{
    int status = 0;

    if (argc == 1)
        return cat_fd(STDIN_FILENO, "<stdin>") == 0 ? EXIT_SUCCESS : EXIT_FAILURE;

    for (int i = 1; i < argc; i++) {
        int fd = open(argv[i], O_RDONLY | O_CLOEXEC);
        if (fd == -1) {
            fprintf(stderr, "mycat: %s: %s\n", argv[i], strerror(errno));
            status = 1;
            continue;
        }

        if (cat_fd(fd, argv[i]) == -1)
            status = 1;

        if (close(fd) == -1) {
            perror("mycat: close");
            status = 1;
        }
    }

    return status == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
