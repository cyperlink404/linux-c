# 第 9 章 · Socket 网络编程：从 echo 服务器开始

> [← 上一章](08-filesystem.md) · [返回目录](../README.md) · [下一章：内存 →](10-memory.md)

socket 也是文件描述符：`read`/`write`/`close` 都能用。但它多了一层协议栈：地址、端口、连接状态、字节序、部分读写，都是新问题。

这一章实现三个程序：单线程 TCP echo 服务器、配套客户端、以及用 `poll` 同时服务多个连接的服务器。

## 9.1 TCP 与 UDP 的最小认知

| | TCP | UDP |
|---|-----|-----|
| 连接 | 面向连接，三次握手 | 无连接 |
| 可靠性 | 可靠、有序、自动重传 | 不保证到达/顺序 |
| 边界 | **字节流，无消息边界** | 保留数据报边界 |
| 典型用途 | HTTP、SSH、数据库 | DNS、视频、游戏、局域网发现 |

TCP 是字节流：发送端 `write` 两次，接收端可能一次读到全部，也可能分十次读到。**没有“一条消息”的概念**，必须自己定协议：

- 换行分隔（文本协议，如 HTTP/1.1 头、Redis）；
- 长度前缀（二进制协议，如 `[u32 len][payload]`）；
- 固定长度消息。

UDP 保留数据报边界，但可能丢包、乱序、重复，适合“最新状态优先”的场景。

## 9.2 地址、端口与字节序

IPv4 地址是 32 位整数，端口是 16 位整数。网络协议规定使用 **大端序**（network byte order），而 x86 是小端，所以必须转换：

```c
#include <arpa/inet.h>

uint16_t htons(uint16_t hostshort);   /* host to network short */
uint16_t ntohs(uint16_t netshort);
uint32_t htonl(uint32_t hostlong);
uint32_t ntohl(uint32_t netlong);
```

现代代码很少手工填充 `sockaddr_in`，而是用 `getaddrinfo`：

```c
struct addrinfo hints = {
    .ai_family = AF_INET,          /* AF_UNSPEC 可同时支持 IPv4/IPv6 */
    .ai_socktype = SOCK_STREAM,
    .ai_flags = AI_PASSIVE,        /* 服务器：绑定本机所有地址 */
};
struct addrinfo *res;

int rc = getaddrinfo(NULL, "9000", &hints, &res);
if (rc != 0) {
    fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
    exit(EXIT_FAILURE);
}
```

`getaddrinfo` 返回链表，因为一个主机名可能对应多个地址（IPv4/IPv6）。服务器应遍历链表，尝试 `socket`+`bind`，直到成功。

数字地址与字符串互转：

```c
struct in_addr addr;
inet_pton(AF_INET, "127.0.0.1", &addr);     /* 字符串 -> 二进制 */
char buf[INET_ADDRSTRLEN];
inet_ntop(AF_INET, &addr, buf, sizeof buf); /* 二进制 -> 字符串 */
```

`inet_pton` 失败返回 0（格式不对）或 -1（地址族不支持），不要只看 -1。

## 9.3 TCP 服务器的固定套路

```c
int fd = socket(AF_INET, SOCK_STREAM, 0);

int yes = 1;
setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

bind(fd, res->ai_addr, res->ai_addrlen);
listen(fd, 16);                 /* backlog：已完成+未完成连接队列上限 */

for (;;) {
    struct sockaddr_storage peer;
    socklen_t len = sizeof peer;
    int conn = accept(fd, (struct sockaddr *)&peer, &len);
    if (conn == -1) {
        if (errno == EINTR) continue;
        perror("accept");
        continue;
    }
    handle(conn);               /* 这里串行处理，一次只能服务一个客户端 */
    close(conn);
}
```

要点：

- `SO_REUSEADDR` 让服务器重启时能立刻复用处于 `TIME_WAIT` 的端口；
- `bind` 的地址来自 `getaddrinfo`，`AI_PASSIVE` + `NULL` 表示绑定 `0.0.0.0`；
- `listen` 的 backlog 不是“最大连接数”，只是等待 accept 的队列长度；
- `accept` 返回一个 **新的 fd**，代表这条连接；监听 fd 继续接收新连接；
- `accept` 可能被信号打断（`EINTR`），要重试；
- 客户端关闭时 `recv` 返回 0，这是正常的 EOF，不是错误。

## 9.4 实现 echo 服务器

完整代码：[`examples/09-sockets/tcp_echo_server.c`](../examples/09-sockets/tcp_echo_server.c)。

核心是 `recv` 循环加可靠的 `send_all`：

```c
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

static void echo_connection(int fd)
{
    char buf[4096];
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            perror("recv");
            return;
        }
        if (n == 0)
            return;                    /* 对端关闭 */
        if (send_all(fd, buf, (size_t)n) == -1)
            return;
    }
}
```

用 `MSG_NOSIGNAL` 避免对端已关闭时触发 `SIGPIPE`（另一种做法是 `signal(SIGPIPE, SIG_IGN)`）。

运行：

```sh
make
./bin/09-sockets/tcp_echo_server 9000
# 另开终端：
./bin/09-sockets/tcp_client 127.0.0.1 9000 "hello tcp"
# 或者用 nc：
printf 'hello\n' | nc 127.0.0.1 9000
```

服务器会打印客户端地址，并把收到的每个字节原样送回。

## 9.5 客户端：getaddrinfo + connect

完整代码：[`examples/09-sockets/tcp_client.c`](../examples/09-sockets/tcp_client.c)。

```c
int fd = -1;
for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
    fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
    if (fd == -1)
        continue;
    if (connect(fd, p->ai_addr, p->ai_addrlen) == 0)
        break;
    close(fd);
    fd = -1;
}
freeaddrinfo(res);
if (fd == -1) { ... }
```

`connect` 失败要关闭 socket 再试下一个地址。成功后：

```c
send_all(fd, msg, strlen(msg));

char buf[4096];
size_t got = 0;
while (got < strlen(msg)) {
    ssize_t n = recv(fd, buf + got, sizeof buf - got, 0);
    if (n == -1) { if (errno == EINTR) continue; ... }
    if (n == 0) break;              /* 对端提前关闭 */
    got += (size_t)n;
}
fwrite(buf, 1, got, stdout);
```

这个客户端假设“发多少收多少”。真实协议要在应用层定义消息边界和超时，否则可能永久阻塞。

## 9.6 同时服务多个客户端：poll

单线程 accept 后串行处理，一个慢客户端会堵住所有人。常见方案：

| 模型 | 优点 | 缺点 |
|------|------|------|
| 每连接一个进程 | 隔离好，编程简单 | 进程重、上下文切换贵 |
| 每连接一个线程 | 共享内存方便 | 线程栈占内存，需同步 |
| `select`/`poll` | 单线程事件循环，简单 | 每次扫描全部 fd，O(n) |
| `epoll`（Linux） | 高并发，O(1) 就绪通知 | API 复杂，边缘触发易错 |
| 协程/异步框架 | 高并发、写法接近同步 | 运行时复杂，调试难 |

[`examples/09-sockets/poll_echo_server.c`](../examples/09-sockets/poll_echo_server.c) 用 `poll` 管理监听 fd 和最多 64 个客户端：

```c
struct pollfd fds[MAX_CLIENTS + 1];
fds[0].fd = listen_fd;
fds[0].events = POLLIN;

for (;;) {
    int nready = poll(fds, MAX_CLIENTS + 1, -1);
    if (nready == -1) { if (errno == EINTR) continue; ... }

    for (int i = 0; i <= MAX_CLIENTS; i++) {
        if (fds[i].fd == -1 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR)))
            continue;

        if (i == 0) {
            int conn = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC);
            /* 放到空闲槽位 */
        } else {
            ssize_t n = recv(fds[i].fd, buf, sizeof buf, 0);
            if (n <= 0) { close(fds[i].fd); fds[i].fd = -1; }
            else send_all(fds[i].fd, buf, (size_t)n);
        }
    }
}
```

运行：

```sh
./bin/09-sockets/poll_echo_server 9001
# 多个终端同时：
./bin/09-sockets/tcp_client 127.0.0.1 9001 "client A"
./bin/09-sockets/tcp_client 127.0.0.1 9001 "client B"
```

### 这个例子仍然简化了什么

- 阻塞式 `send`：如果客户端只发不收，服务器可能卡在发送上。生产级实现要记录每个连接的输出缓冲区，并监听 `POLLOUT`。
- 没有连接超时、心跳、最大请求长度、限流。
- 没有处理 `IN_Q_OVERFLOW` 类的问题（那是 inotify），但 `poll` 的 `POLLHUP`/`POLLERR` 必须处理。
- 单线程，CPU 密集任务会阻塞事件循环。

`epoll` 的改进是把“注册 fd”和“等待事件”分开，不必每次传入整个数组。边缘触发（`EPOLLET`）下必须一次读到 `EAGAIN`，否则会丢事件。初学建议先用 `poll` 把状态机写对。

## 9.7 close、shutdown 与 TIME_WAIT

- `close(fd)`：关闭 fd。若有 `dup` 或 `fork` 共享，连接要到最后一个 fd 关闭才真正关闭。
- `shutdown(fd, SHUT_WR)`：发送 FIN，告诉对端“我不再发数据”，但仍可读。HTTP 客户端有时用这个表示请求结束。
- `shutdown(fd, SHUT_RDWR)`：双向关闭。

主动关闭方会进入 `TIME_WAIT`，持续 2×MSL（Linux 通常 60 秒），以确保最后的 ACK 能重传、旧报文不会串到新连接。`SO_REUSEADDR` 允许绑定处于 `TIME_WAIT` 的端口（对服务器重启很重要）。大量 `TIME_WAIT` 通常是短连接太多，考虑连接池或长连接。

## 9.8 UDP 速览

UDP 没有 `connect`/`accept`，服务器：

```c
int fd = socket(AF_INET, SOCK_DGRAM, 0);
bind(fd, res->ai_addr, res->ai_addrlen);

struct sockaddr_storage peer;
socklen_t plen = sizeof peer;
char buf[1500];
ssize_t n = recvfrom(fd, buf, sizeof buf, 0,
                     (struct sockaddr *)&peer, &plen);
sendto(fd, buf, (size_t)n, 0, (struct sockaddr *)&peer, plen);
```

客户端可以 `connect` 到服务器后再 `send/recv`，这样内核会过滤其他来源的包。UDP 单包理论最大 65507 字节，实际受 MTU 限制（以太网约 1472），大包会分片，丢了任一片整个包就废了。

## 9.9 安全与健壮性清单

- 永远不要假设 `recv` 一次拿到完整消息；也不要假设 `send` 一次发完。
- 对长度字段做上限检查，防止内存耗尽。
- 设置超时（`SO_RCVTIMEO`/`SO_SNDTIMEO`，或 `poll` 超时），防止慢连接占满资源。
- 限制并发连接数、每连接缓冲区大小、请求速率。
- 不要用 `strcpy`/`sprintf` 处理网络数据。
- 二进制协议注意字节序和结构体填充（用固定宽度类型 + 序列化函数）。
- 明文 TCP 不提供加密/认证；需要时用 TLS（OpenSSL/mbedTLS）或 SSH 隧道。

## 9.10 本章示例

```sh
make

# 终端 1
./bin/09-sockets/tcp_echo_server 9000
# 终端 2
./bin/09-sockets/tcp_client 127.0.0.1 9000 "hello"
printf 'line one\nline two\n' | nc 127.0.0.1 9000

# poll 版
./bin/09-sockets/poll_echo_server 9001
```

用 `ss -ltnp | grep 900` 查看监听状态，用 `strace -f -e trace=network` 观察 socket 调用。

## 9.11 练习

1. 给 echo 服务器加一个文本协议：客户端发 `QUIT\n` 时服务器关闭连接并打印日志。
2. 实现长度前缀协议：每条消息 `[uint32_t 网络序长度][payload]`，客户端循环发送多条消息，服务器逐条回显。
3. 把 `poll_echo_server` 改成每连接一个线程，比较代码复杂度和 `strace -f`/`perf` 的差异。
4. 用 `epoll` 重写 poll 服务器，先实现水平触发（LT），再尝试边缘触发（ET）并处理 `EAGAIN`。
5. 写一个 UDP 时间服务器：收到任意包就回复当前时间；客户端测量往返时延。
6. 给客户端加超时：用 `poll` 等待可读，5 秒无响应就退出。
7. 用 `getaddrinfo` 支持 IPv6：服务器同时绑定 `::`，客户端连接 `::1`，观察 `ss` 输出。

---

想继续深入非阻塞 I/O、`epoll` 和事件驱动服务器，见[第 15 章](15-event-notification.md)与[第 16 章](16-memory-performance.md)。

下一章：进程的地址空间里到底有什么？`malloc` 的内存从哪来？`mmap` 如何把文件直接映射进内存？
