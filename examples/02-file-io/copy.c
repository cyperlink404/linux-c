#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define BUFSZ (64 * 1024)

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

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

int main(int argc, char *argv[])
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s SRC DST\n", argv[0]);
        return EXIT_FAILURE;
    }

    int src = open(argv[1], O_RDONLY | O_CLOEXEC);
    if (src == -1)
        die("open src");

    /* 先不截断目标，确认不是同一个文件后再截断。 */
    int dst = open(argv[2], O_WRONLY | O_CREAT | O_CLOEXEC, 0666);
    if (dst == -1)
        die("open dst");

    struct stat ss, ds;
    if (fstat(src, &ss) == -1)
        die("fstat src");
    if (fstat(dst, &ds) == -1)
        die("fstat dst");

    if (ss.st_dev == ds.st_dev && ss.st_ino == ds.st_ino) {
        fprintf(stderr, "copy: input and output are the same file\n");
        close(src);
        close(dst);
        return EXIT_FAILURE;
    }

    if (ftruncate(dst, 0) == -1)
        die("ftruncate");

    char *buf = malloc(BUFSZ);
    if (buf == NULL)
        die("malloc");

    for (;;) {
        ssize_t n = read(src, buf, BUFSZ);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            die("read");
        }
        if (n == 0)
            break;
        if (write_all(dst, buf, (size_t)n) == -1)
            die("write");
    }

    free(buf);

    if (close(src) == -1)
        die("close src");
    if (close(dst) == -1)
        die("close dst");

    return EXIT_SUCCESS;
}
