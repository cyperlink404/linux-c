#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define BACKLOG 16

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

static void echo_connection(int fd, const char *peer)
{
    char buf[4096];

    printf("connection from %s\n", peer);
    fflush(stdout);

    for (;;) {
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            perror("recv");
            return;
        }
        if (n == 0)
            return;             /* 对端关闭，正常 EOF */

        if (send_all(fd, buf, (size_t)n) == -1) {
            perror("send");
            return;
        }
    }
}

static void format_peer(const struct sockaddr *sa, socklen_t salen,
                        char *buf, size_t size)
{
    char host[NI_MAXHOST], serv[NI_MAXSERV];

    if (getnameinfo(sa, salen, host, sizeof host, serv, sizeof serv,
                    NI_NUMERICHOST | NI_NUMERICSERV) == 0)
        snprintf(buf, size, "%s:%s", host, serv);
    else
        snprintf(buf, size, "?");
}

int main(int argc, char *argv[])
{
    const char *port = argc > 1 ? argv[1] : "9000";

    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    int rc = getaddrinfo(NULL, port, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
        return EXIT_FAILURE;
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

    printf("echo server listening on port %s\n", port);
    fflush(stdout);

    for (;;) {
        struct sockaddr_storage peer;
        socklen_t peerlen = sizeof peer;

        int conn = accept(listen_fd, (struct sockaddr *)&peer, &peerlen);
        if (conn == -1) {
            if (errno == EINTR)
                continue;
            perror("accept");
            continue;
        }

        char peerstr[NI_MAXHOST + NI_MAXSERV + 2];
        format_peer((struct sockaddr *)&peer, peerlen,
                    peerstr, sizeof peerstr);

        echo_connection(conn, peerstr);
        close(conn);
    }

    close(listen_fd);
    return EXIT_SUCCESS;
}
