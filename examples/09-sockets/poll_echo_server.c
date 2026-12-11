#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_CLIENTS 64
#define BACKLOG 32

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void die(const char *what)
{
    perror(what);
    exit(EXIT_FAILURE);
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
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

    int listen_fd = -1;
    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
        int fd = socket(p->ai_family, p->ai_socktype | SOCK_CLOEXEC,
                        p->ai_protocol);
        if (fd == -1)
            continue;

        int yes = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

        if (bind(fd, p->ai_addr, p->ai_addrlen) == 0 &&
            listen(fd, BACKLOG) == 0) {
            listen_fd = fd;
            break;
        }

        int saved = errno;
        close(fd);
        errno = saved;
    }
    freeaddrinfo(res);

    if (listen_fd == -1)
        die("bind/listen");
    return listen_fd;
}

int main(int argc, char *argv[])
{
    const char *port = argc > 1 ? argv[1] : "9001";

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    int listen_fd = make_listener(port);

    struct pollfd fds[MAX_CLIENTS + 1];
    for (int i = 0; i <= MAX_CLIENTS; i++) {
        fds[i].fd = -1;
        fds[i].events = POLLIN;
        fds[i].revents = 0;
    }
    fds[0].fd = listen_fd;

    printf("poll echo server listening on port %s, max %d clients\n",
           port, MAX_CLIENTS);
    fflush(stdout);

    while (!g_stop) {
        int nready = poll(fds, MAX_CLIENTS + 1, -1);
        if (nready == -1) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }

        for (int i = 0; i <= MAX_CLIENTS; i++) {
            if (fds[i].fd == -1)
                continue;
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;

            if (i == 0) {
                /* 监听 socket：接受新连接 */
                int conn = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC);
                if (conn == -1) {
                    if (errno != EINTR)
                        perror("accept4");
                    continue;
                }

                int slot = -1;
                for (int j = 1; j <= MAX_CLIENTS; j++) {
                    if (fds[j].fd == -1) {
                        slot = j;
                        break;
                    }
                }

                if (slot == -1) {
                    const char *busy = "server full\n";
                    send_all(conn, busy, strlen(busy));
                    close(conn);
                    continue;
                }

                fds[slot].fd = conn;
                fds[slot].events = POLLIN;
                printf("client connected: fd=%d slot=%d\n", conn, slot);
                fflush(stdout);
                continue;
            }

            char buf[4096];
            ssize_t n = recv(fds[i].fd, buf, sizeof buf, 0);
            if (n == -1) {
                if (errno == EINTR)
                    continue;
                perror("recv");
                close(fds[i].fd);
                fds[i].fd = -1;
            } else if (n == 0) {
                printf("client disconnected: fd=%d\n", fds[i].fd);
                fflush(stdout);
                close(fds[i].fd);
                fds[i].fd = -1;
            } else {
                if (send_all(fds[i].fd, buf, (size_t)n) == -1) {
                    perror("send");
                    close(fds[i].fd);
                    fds[i].fd = -1;
                }
            }
        }
    }

    for (int i = 0; i <= MAX_CLIENTS; i++) {
        if (fds[i].fd != -1)
            close(fds[i].fd);
    }
    close(listen_fd);
    printf("server stopped\n");
    return EXIT_SUCCESS;
}
