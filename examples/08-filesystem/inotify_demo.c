#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

struct event_name {
    uint32_t bit;
    const char *name;
};

static const struct event_name events[] = {
    { IN_ACCESS,        "ACCESS" },
    { IN_ATTRIB,        "ATTRIB" },
    { IN_CLOSE_WRITE,   "CLOSE_WRITE" },
    { IN_CLOSE_NOWRITE, "CLOSE_NOWRITE" },
    { IN_CREATE,        "CREATE" },
    { IN_DELETE,        "DELETE" },
    { IN_DELETE_SELF,   "DELETE_SELF" },
    { IN_MODIFY,        "MODIFY" },
    { IN_MOVE_SELF,     "MOVE_SELF" },
    { IN_MOVED_FROM,    "MOVED_FROM" },
    { IN_MOVED_TO,      "MOVED_TO" },
    { IN_OPEN,          "OPEN" },
    { IN_IGNORED,       "IGNORED" },
    { IN_ISDIR,         "ISDIR" },
    { IN_Q_OVERFLOW,    "Q_OVERFLOW" },
    { IN_UNMOUNT,       "UNMOUNT" },
};

static void print_event(const struct inotify_event *ev)
{
    printf("wd=%d mask=0x%08x cookie=%u", ev->wd, ev->mask, ev->cookie);

    for (size_t i = 0; i < sizeof events / sizeof events[0]; i++) {
        if (ev->mask & events[i].bit)
            printf(" %s", events[i].name);
    }

    if (ev->len > 0)
        printf(" name=%s", ev->name);
    putchar('\n');
}

int main(int argc, char *argv[])
{
    const char *path = argc > 1 ? argv[1] : ".";

    int ifd = inotify_init1(IN_CLOEXEC);
    if (ifd == -1) {
        perror("inotify_init1");
        return EXIT_FAILURE;
    }

    uint32_t mask = IN_CREATE | IN_DELETE | IN_MODIFY | IN_ATTRIB |
                    IN_MOVED_FROM | IN_MOVED_TO |
                    IN_DELETE_SELF | IN_MOVE_SELF;
    int wd = inotify_add_watch(ifd, path, mask);
    if (wd == -1) {
        perror("inotify_add_watch");
        return EXIT_FAILURE;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) == -1 ||
        sigaction(SIGTERM, &sa, NULL) == -1) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    printf("watching %s (wd=%d), Ctrl-C to stop\n", path, wd);
    fflush(stdout);

    /* inotify_event 含 int/uint32_t，缓冲区需按指针宽度对齐。 */
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    struct pollfd pfd = { .fd = ifd, .events = POLLIN };

    while (!g_stop) {
        int ret = poll(&pfd, 1, 500);
        if (ret == -1) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }
        if (ret == 0)
            continue;           /* 超时，回去检查 g_stop */

        ssize_t n = read(ifd, buf, sizeof buf);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            perror("read inotify");
            break;
        }

        for (char *p = buf; p < buf + n; ) {
            struct inotify_event *ev = (struct inotify_event *)p;
            print_event(ev);
            p += sizeof(struct inotify_event) + ev->len;
        }
        fflush(stdout);
    }

    inotify_rm_watch(ifd, wd);
    close(ifd);
    return EXIT_SUCCESS;
}
