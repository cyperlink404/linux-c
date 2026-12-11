#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

int main(int argc, char *argv[])
{
    const char *path = argc > 1 ? argv[1] : "/tmp/hole.bin";

    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd == -1)
        die("open");

    if (write(fd, "A", 1) != 1)
        die("write A");

    /* 跳到 1 MiB - 1 的位置写 Z，中间形成空洞。 */
    off_t pos = lseek(fd, 1024 * 1024 - 1, SEEK_SET);
    if (pos == -1)
        die("lseek");
    if (write(fd, "Z", 1) != 1)
        die("write Z");

    off_t end = lseek(fd, 0, SEEK_END);
    if (end == -1)
        die("lseek end");

    struct stat st;
    if (fstat(fd, &st) == -1)
        die("fstat");
    if (close(fd) == -1)
        die("close");

    printf("path      : %s\n", path);
    printf("logical   : %lld bytes\n", (long long)end);
    printf("st_size   : %lld bytes\n", (long long)st.st_size);
    printf("disk usage: %lld bytes (st_blocks * 512)\n",
           (long long)st.st_blocks * 512);
    return EXIT_SUCCESS;
}
