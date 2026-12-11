#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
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

    int pfd[2];
    if (pipe(pfd) == -1)
        die("pipe");

    off_t total = 0;

    for (;;) {
        ssize_t n = splice(in, NULL, pfd[1], NULL, 65536, SPLICE_F_MOVE);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            die("splice in->pipe");
        }
        if (n == 0)
            break;

        size_t left = (size_t)n;
        while (left > 0) {
            ssize_t m = splice(pfd[0], NULL, out, NULL, left, SPLICE_F_MOVE);
            if (m == -1) {
                if (errno == EINTR)
                    continue;
                die("splice pipe->out");
            }
            left -= (size_t)m;
            total += m;
        }
    }

    close(pfd[0]);
    close(pfd[1]);
    if (close(in) == -1)
        die("close src");
    if (close(out) == -1)
        die("close dst");

    printf("copied %lld bytes with splice\n", (long long)total);
    return EXIT_SUCCESS;
}
