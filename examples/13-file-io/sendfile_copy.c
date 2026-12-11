#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <unistd.h>

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

int main(int argc, char *argv[])
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s SRC DST\n", argv[0]);
        return EXIT_FAILURE;
    }

    int in = open(argv[1], O_RDONLY | O_CLOEXEC);
    if (in == -1)
        die("open src");

    int out = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (out == -1)
        die("open dst");

    off_t offset = 0;
    off_t total = 0;

    for (;;) {
        ssize_t n = sendfile(out, in, &offset, 1 << 20);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            die("sendfile");
        }
        if (n == 0)
            break;
        total += n;
    }

    if (close(in) == -1)
        die("close src");
    if (close(out) == -1)
        die("close dst");

    printf("copied %lld bytes with sendfile\n", (long long)total);
    return EXIT_SUCCESS;
}
