#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

int main(void)
{
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    if (tfd == -1) {
        perror("timerfd_create");
        return EXIT_FAILURE;
    }

    struct itimerspec its = {
        .it_interval = { .tv_sec = 0, .tv_nsec = 500 * 1000 * 1000 },
        .it_value = { .tv_sec = 0, .tv_nsec = 500 * 1000 * 1000 },
    };

    if (timerfd_settime(tfd, 0, &its, NULL) == -1) {
        perror("timerfd_settime");
        return EXIT_FAILURE;
    }

    struct pollfd pfd = { .fd = tfd, .events = POLLIN };

    for (int i = 0; i < 5; i++) {
        int ret = poll(&pfd, 1, 2000);
        if (ret == -1) {
            if (errno == EINTR) {
                i--;
                continue;
            }
            perror("poll");
            break;
        }
        if (ret == 0) {
            printf("timeout waiting for timer\n");
            break;
        }

        uint64_t expirations;
        ssize_t n = read(tfd, &expirations, sizeof expirations);
        if (n != (ssize_t)sizeof expirations) {
            perror("read timerfd");
            break;
        }

        printf("tick %d: %llu expiration(s)\n",
               i + 1, (unsigned long long)expirations);
    }

    close(tfd);
    return EXIT_SUCCESS;
}
