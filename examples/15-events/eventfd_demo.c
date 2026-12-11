#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <unistd.h>

static int read_eventfd(int fd)
{
    uint64_t value;
    ssize_t n = read(fd, &value, sizeof value);
    if (n != (ssize_t)sizeof value) {
        perror("read eventfd");
        return -1;
    }
    return (int)value;
}

int main(void)
{
    int efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (efd == -1) {
        perror("eventfd");
        return EXIT_FAILURE;
    }

    uint64_t value = 5;
    if (write(efd, &value, sizeof value) != (ssize_t)sizeof value) {
        perror("write eventfd");
        return EXIT_FAILURE;
    }
    printf("read after write(5): %d\n", read_eventfd(efd));

    pid_t pid = fork();
    if (pid == -1) {
        perror("fork");
        return EXIT_FAILURE;
    }

    if (pid == 0) {
        usleep(200 * 1000);
        uint64_t v = 7;
        if (write(efd, &v, sizeof v) != (ssize_t)sizeof v)
            perror("child write");
        _exit(0);
    }

    struct pollfd pfd = { .fd = efd, .events = POLLIN };
    if (poll(&pfd, 1, 2000) == -1) {
        perror("poll");
    } else {
        printf("read after child write(7): %d\n", read_eventfd(efd));
    }

    waitpid(pid, NULL, 0);
    close(efd);
    return EXIT_SUCCESS;
}
