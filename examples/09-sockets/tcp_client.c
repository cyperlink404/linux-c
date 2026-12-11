#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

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

int main(int argc, char *argv[])
{
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    const char *port = argc > 2 ? argv[2] : "9000";
    const char *msg = argc > 3 ? argv[3] : "hello from tcp_client";

    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, port, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
        return EXIT_FAILURE;
    }

    int fd = -1;
    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype | SOCK_CLOEXEC,
                    p->ai_protocol);
        if (fd == -1)
            continue;

        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0)
            break;

        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd == -1)
        die("connect");

    size_t msglen = strlen(msg);
    if (send_all(fd, msg, msglen) == -1)
        die("send");
    if (shutdown(fd, SHUT_WR) == -1)
        die("shutdown");

    char buf[4096];
    size_t got = 0;

    while (got < msglen) {
        ssize_t n = recv(fd, buf + got, sizeof buf - got, 0);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            die("recv");
        }
        if (n == 0)
            break;              /* 服务器提前关闭 */
        got += (size_t)n;
    }

    printf("sent %zu bytes, echoed %zu bytes: ", msglen, got);
    fwrite(buf, 1, got, stdout);
    putchar('\n');

    close(fd);
    return got == msglen ? EXIT_SUCCESS : EXIT_FAILURE;
}
