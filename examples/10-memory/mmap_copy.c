#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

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
    if (argc != 2) {
        fprintf(stderr, "usage: %s FILE\n", argv[0]);
        return EXIT_FAILURE;
    }

    int fd = open(argv[1], O_RDONLY | O_CLOEXEC);
    if (fd == -1)
        die("open");

    struct stat st;
    if (fstat(fd, &st) == -1)
        die("fstat");

    if (st.st_size == 0) {
        close(fd);
        return EXIT_SUCCESS;       /* mmap 长度为 0 会失败 */
    }

    size_t len = (size_t)st.st_size;
    char *p = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED)
        die("mmap");

    if (write_all(STDOUT_FILENO, p, len) == -1)
        die("write");

    if (munmap(p, len) == -1)
        die("munmap");
    if (close(fd) == -1)
        die("close");

    return EXIT_SUCCESS;
}
