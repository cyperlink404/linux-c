#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#define MAX_CLIENTS 128
#define MAX_EVENTS 64
#define OUT_CAP 16384
#define IDLE_SECONDS 30
#define TICK_SECONDS 5

struct client {
    int fd;
    int closing;
    size_t out_len;
    char out[OUT_CAP];
    time_t last_active;
};

static struct client g_clients[MAX_CLIENTS];
static int g_epfd = -1;
static int g_listen_fd = -1;

static int g_signal_tag;
static int g_timer_tag;

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL);
    if (flags == -1)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void client_close(struct client *c)
{
    if (c->fd == -1)
        return;
    epoll_ctl(g_epfd, EPOLL_CTL_DEL, c->fd, NULL);
    close(c->fd);
    c->fd = -1;
    c->out_len = 0;
    c->closing = 0;
}

static int client_update(struct client *c)
{
    struct epoll_event ev;
    memset(&ev, 0, sizeof ev);
    ev.data.ptr = c;
    ev.events = EPOLLRDHUP;

    if (c->out_len > 0) {
        ev.events |= EPOLLOUT;
    } else if (c->closing) {
        client_close(c);
        return 0;
    } else {
        ev.events |= EPOLLIN;
    }

    if (epoll_ctl(g_epfd, EPOLL_CTL_MOD, c->fd, &ev) == -1) {
        perror("epoll_ctl mod");
        client_close(c);
        return -1;
    }
    return 0;
}

static int client_flush(struct client *c)
{
    size_t off = 0;

    while (off < c->out_len) {
        ssize_t n = send(c->fd, c->out + off, c->out_len - off,
                         MSG_NOSIGNAL);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            perror("send");
            client_close(c);
            return -1;
        }
        if (n == 0) {
            client_close(c);
            return -1;
        }
        off += (size_t)n;
    }

    if (off > 0) {
        memmove(c->out, c->out + off, c->out_len - off);
        c->out_len -= off;
    }

    if (c->out_len == 0 && c->closing) {
        client_close(c);
        return 0;
    }

    return client_update(c);
}

static int client_queue(struct client *c, const char *buf, size_t len)
{
    if (c->out_len + len > OUT_CAP) {
        fprintf(stderr, "client fd=%d output buffer full, closing\n", c->fd);
        return -1;
    }
    memcpy(c->out + c->out_len, buf, len);
    c->out_len += len;
    return 0;
}

static void client_read(struct client *c)
{
    char buf[4096];

    for (;;) {
        ssize_t n = recv(c->fd, buf, sizeof buf, 0);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            perror("recv");
            client_close(c);
            return;
        }
        if (n == 0) {
            c->closing = 1;
            break;
        }

        c->last_active = time(NULL);
        if (client_queue(c, buf, (size_t)n) == -1) {
            client_close(c);
            return;
        }
    }

    if (client_flush(c) == -1)
        return;
    if (c->fd != -1 && c->out_len > 0)
        client_update(c);
}

static void accept_clients(void)
{
    for (;;) {
        int fd = accept4(g_listen_fd, NULL, NULL,
                         SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd == -1) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            perror("accept4");
            break;
        }

        int slot = -1;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (g_clients[i].fd == -1) {
                slot = i;
                break;
            }
        }

        if (slot == -1) {
            const char *busy = "server full\n";
            send(fd, busy, strlen(busy), MSG_NOSIGNAL);
            close(fd);
            continue;
        }

        struct client *c = &g_clients[slot];
        memset(c, 0, sizeof *c);
        c->fd = fd;
        c->last_active = time(NULL);

        struct epoll_event ev;
        memset(&ev, 0, sizeof ev);
        ev.events = EPOLLIN | EPOLLRDHUP;
        ev.data.ptr = c;
        if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, fd, &ev) == -1) {
            perror("epoll_ctl add");
            close(fd);
            c->fd = -1;
            continue;
        }

        printf("client connected: fd=%d slot=%d\n", fd, slot);
    }
}

static int handle_signal(int sfd)
{
    for (;;) {
        struct signalfd_siginfo si;
        ssize_t n = read(sfd, &si, sizeof si);
        if (n == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return 0;
            if (errno == EINTR)
                continue;
            perror("read signalfd");
            return 1;
        }
        if (n != (ssize_t)sizeof si)
            return 1;

        printf("received signal %u, shutting down\n", si.ssi_signo);
        if (si.ssi_signo == SIGINT || si.ssi_signo == SIGTERM)
            return 1;
    }
}

static void handle_timer(int tfd)
{
    uint64_t expirations;

    while (read(tfd, &expirations, sizeof expirations) == sizeof expirations)
        ;

    time_t now = time(NULL);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        struct client *c = &g_clients[i];
        if (c->fd != -1 && now - c->last_active > IDLE_SECONDS) {
            printf("closing idle client fd=%d\n", c->fd);
            client_close(c);
        }
    }
}

static int make_listener(const char *port)
{
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    int rc = getaddrinfo(NULL, port, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
        exit(EXIT_FAILURE);
    }

    int fd = -1;
    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype | SOCK_CLOEXEC,
                    p->ai_protocol);
        if (fd == -1)
            continue;

        int yes = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

        if (bind(fd, p->ai_addr, p->ai_addrlen) == 0 &&
            listen(fd, 32) == 0)
            break;

        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd == -1)
        die("bind/listen");
    if (set_nonblocking(fd) == -1)
        die("set_nonblocking");
    return fd;
}

int main(int argc, char *argv[])
{
    const char *port = argc > 1 ? argv[1] : "9200";

    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &mask, NULL) == -1)
        die("sigprocmask");

    int sfd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    if (sfd == -1)
        die("signalfd");

    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    if (tfd == -1)
        die("timerfd_create");

    struct itimerspec its = {
        .it_interval = { .tv_sec = TICK_SECONDS, .tv_nsec = 0 },
        .it_value = { .tv_sec = TICK_SECONDS, .tv_nsec = 0 },
    };
    if (timerfd_settime(tfd, 0, &its, NULL) == -1)
        die("timerfd_settime");

    g_epfd = epoll_create1(EPOLL_CLOEXEC);
    if (g_epfd == -1)
        die("epoll_create1");

    g_listen_fd = make_listener(port);

    for (int i = 0; i < MAX_CLIENTS; i++)
        g_clients[i].fd = -1;

    struct epoll_event ev;
    memset(&ev, 0, sizeof ev);
    ev.events = EPOLLIN;
    ev.data.ptr = NULL;
    if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, g_listen_fd, &ev) == -1)
        die("epoll add listener");

    memset(&ev, 0, sizeof ev);
    ev.events = EPOLLIN;
    ev.data.ptr = &g_signal_tag;
    if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, sfd, &ev) == -1)
        die("epoll add signalfd");

    memset(&ev, 0, sizeof ev);
    ev.events = EPOLLIN;
    ev.data.ptr = &g_timer_tag;
    if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, tfd, &ev) == -1)
        die("epoll add timerfd");

    printf("epoll echo server on port %s, max %d clients\n",
           port, MAX_CLIENTS);

    int stop = 0;
    while (!stop) {
        struct epoll_event events[MAX_EVENTS];
        int n = epoll_wait(g_epfd, events, MAX_EVENTS, -1);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            perror("epoll_wait");
            break;
        }

        for (int i = 0; i < n; i++) {
            void *ptr = events[i].data.ptr;
            uint32_t mask = events[i].events;

            if (ptr == NULL) {
                accept_clients();
                continue;
            }
            if (ptr == &g_signal_tag) {
                stop = handle_signal(sfd);
                continue;
            }
            if (ptr == &g_timer_tag) {
                handle_timer(tfd);
                continue;
            }

            struct client *c = ptr;
            if (c->fd == -1)
                continue;

            if (mask & (EPOLLERR | EPOLLHUP)) {
                client_close(c);
                continue;
            }
            if (mask & EPOLLIN) {
                client_read(c);
                if (c->fd == -1)
                    continue;
            }
            if (mask & EPOLLOUT) {
                client_flush(c);
                if (c->fd == -1)
                    continue;
            }
            if (mask & EPOLLRDHUP) {
                if (!c->closing) {
                    c->closing = 1;
                    if (c->out_len == 0)
                        client_close(c);
                    else
                        client_update(c);
                }
            }
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++)
        client_close(&g_clients[i]);
    close(g_listen_fd);
    close(sfd);
    close(tfd);
    close(g_epfd);
    printf("server stopped\n");
    return EXIT_SUCCESS;
}
