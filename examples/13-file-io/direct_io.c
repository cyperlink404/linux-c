#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BLOCK 4096

int main(int argc, char *argv[])
{
    const char *path = argc > 1 ? argv[1] : "/tmp/direct-io.bin";

    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_DIRECT | O_CLOEXEC,
                  0644);
    if (fd == -1) {
        if (errno == EINVAL) {
            fprintf(stderr, "O_DIRECT not supported on this filesystem: %s\n",
                    path);
            return EXIT_SUCCESS;
        }
        perror("open O_DIRECT");
        return EXIT_FAILURE;
    }

    void *buf = NULL;
    if (posix_memalign(&buf, BLOCK, BLOCK) != 0) {
        fprintf(stderr, "posix_memalign failed\n");
        return EXIT_FAILURE;
    }

    memset(buf, 'A', BLOCK);
    ssize_t n = pwrite(fd, buf, BLOCK, 0);
    if (n != BLOCK) {
        perror("pwrite");
        return EXIT_FAILURE;
    }

    memset(buf, 0, BLOCK);
    n = pread(fd, buf, BLOCK, 0);
    if (n != BLOCK) {
        perror("pread");
        return EXIT_FAILURE;
    }

    if (memcmp(buf, "AAAA", 4) != 0) {
        fprintf(stderr, "data verification failed\n");
        return EXIT_FAILURE;
    }

    printf("O_DIRECT read/write ok: %s (%d bytes)\n", path, BLOCK);

    free(buf);
    if (close(fd) == -1) {
        perror("close");
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
