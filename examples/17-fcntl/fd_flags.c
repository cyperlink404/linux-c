#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *access_mode(int flags)
{
    switch (flags & O_ACCMODE) {
    case O_RDONLY:
        return "O_RDONLY";
    case O_WRONLY:
        return "O_WRONLY";
    case O_RDWR:
        return "O_RDWR";
    default:
        return "?";
    }
}

static void print_status(const char *label, int flags)
{
    printf("%s: access=%s append=%s nonblock=%s\n",
           label,
           access_mode(flags),
           (flags & O_APPEND) ? "on" : "off",
           (flags & O_NONBLOCK) ? "on" : "off");
}

int main(void)
{
    const char *path = "/tmp/fcntl-flags-demo.txt";
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd == -1) {
        perror("open");
        return EXIT_FAILURE;
    }

    int fdflags = fcntl(fd, F_GETFD);
    if (fdflags == -1) {
        perror("F_GETFD");
        return EXIT_FAILURE;
    }
    printf("FD_CLOEXEC before: %s\n",
           (fdflags & FD_CLOEXEC) ? "on" : "off");

    if (fcntl(fd, F_SETFD, fdflags | FD_CLOEXEC) == -1) {
        perror("F_SETFD");
        return EXIT_FAILURE;
    }

    fdflags = fcntl(fd, F_GETFD);
    printf("FD_CLOEXEC after : %s\n",
           (fdflags & FD_CLOEXEC) ? "on" : "off");

    int flags = fcntl(fd, F_GETFL);
    if (flags == -1) {
        perror("F_GETFL");
        return EXIT_FAILURE;
    }
    print_status("status before", flags);

    if (fcntl(fd, F_SETFL, flags | O_APPEND | O_NONBLOCK) == -1) {
        perror("F_SETFL");
        return EXIT_FAILURE;
    }

    flags = fcntl(fd, F_GETFL);
    print_status("status after ", flags);

    close(fd);
    unlink(path);

    int pfd[2];
    if (pipe(pfd) == -1) {
        perror("pipe");
        return EXIT_FAILURE;
    }

    int pflags = fcntl(pfd[0], F_GETFL);
    if (pflags == -1) {
        perror("F_GETFL pipe");
        return EXIT_FAILURE;
    }
    if (fcntl(pfd[0], F_SETFL, pflags | O_NONBLOCK) == -1) {
        perror("F_SETFL pipe");
        return EXIT_FAILURE;
    }

    char c;
    ssize_t n = read(pfd[0], &c, 1);
    if (n == -1)
        printf("empty nonblocking pipe read: %s\n", strerror(errno));

    close(pfd[0]);
    close(pfd[1]);
    return EXIT_SUCCESS;
}
