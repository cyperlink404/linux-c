# 01 · epoll + fcntl：非阻塞事件循环

> [返回组合目录](README.md)

## 问题

单线程服务器要同时处理很多连接。`epoll` 负责告诉你“哪些 fd 就绪”，但它**不负责**：

- 把 fd 设成非阻塞；
- 处理短读/短写；
- 管理连接生命周期；
- 处理 `EAGAIN`、`EINTR`、`EPOLLHUP`；
- 在 `exec` 时关闭不需要的 fd。

这些都要和 `fcntl`、`accept4`、`O_NONBLOCK`、`FD_CLOEXEC` 配合。

## API 拼图

| API | 作用 | 组合中的位置 |
|-----|------|--------------|
| `socket(AF_INET, SOCK_STREAM, 0)` | 创建监听 socket | 启动 |
| `fcntl(fd, F_SETFL, flags | O_NONBLOCK)` | 非阻塞 | 注册 epoll 前 |
| `setsockopt(SO_REUSEADDR)` | 快速重启 | bind 前 |
| `bind`/`listen` | 绑定/监听 | 启动 |
| `epoll_create1` | 创建 epoll 实例 | 启动 |
| `epoll_ctl(ADD, listen_fd, EPOLLIN)` | 注册监听 fd | 启动 |
| `accept4(..., SOCK_NONBLOCK | SOCK_CLOEXEC)` | 接受连接并原子设置标志 | 事件回调 |
| `epoll_ctl(ADD, conn_fd, EPOLLIN | EPOLLRDHUP)` | 注册客户端 | accept 后 |
| `recv`/`send` | 非阻塞读写 | 事件回调 |
| `epoll_ctl(MOD, ..., EPOLLOUT)` | 输出背压 | 发送不完整时 |
| `close` | 关闭连接 | 错误/EOF/退出 |

## 代码骨架

仓库示例：[`examples/15-events/epoll_echo_server.c`](../examples/15-events/epoll_echo_server.c)。

监听 socket 非阻塞：

```c
static int make_listener(const char *port)
{
    /* getaddrinfo / socket / setsockopt / bind / listen ... */
    if (set_nonblocking(fd) == -1)
        die("set_nonblocking");
    return fd;
}

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL);
    if (flags == -1)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
```

接受连接时用 `accept4` 一次性设置非阻塞和 CLOEXEC：

```c
int conn = accept4(listen_fd, NULL, NULL,
                   SOCK_NONBLOCK | SOCK_CLOEXEC);
```

注册到 epoll：

```c
struct epoll_event ev = {
    .events = EPOLLIN | EPOLLRDHUP,
    .data.ptr = client,
};
epoll_ctl(epfd, EPOLL_CTL_ADD, conn, &ev);
```

读循环必须处理 `EAGAIN`：

```c
for (;;) {
    ssize_t n = recv(c->fd, buf, sizeof buf, 0);
    if (n == -1) {
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            break;          /* 读干净了 */
        /* 真错误 */
    }
    if (n == 0) {
        c->closing = 1;     /* 对端关闭 */
        break;
    }
    /* queue buf[0..n] */
}
```

发送不完整时注册 `EPOLLOUT`：

```c
if (client_has_pending(c)) {
    ev.events = EPOLLIN | EPOLLOUT | EPOLLRDHUP;
    epoll_ctl(epfd, EPOLL_CTL_MOD, c->fd, &ev);
}
```

## 关键交互

### 1. 非阻塞是打开文件描述的属性

`fcntl(F_SETFL, O_NONBLOCK)` 改的是 **open file description**，不是单个 fd。`dup`/`fork` 出来的 fd 共享这个状态。

这意味着：

- 在 `accept` 后对 `conn` 设非阻塞，它和任何 `dup` 出来的 fd 都非阻塞；
- 如果在 `epoll` 注册之后才设非阻塞，中间窗口可能触发一次阻塞读；
- 多个线程共享同一个 fd 时，非阻塞状态也是共享的。

`accept4(SOCK_NONBLOCK)` 的优点是原子：创建时就是非阻塞，不存在窗口。

### 2. 水平触发要求“读到 EAGAIN”

`epoll` 默认是水平触发：只要缓冲区还有数据，下一次 `epoll_wait` 还会返回。所以读循环必须读到 `EAGAIN`，或者至少读到你自己愿意处理的上限。

如果每次只读 1 字节就返回，会反复触发、CPU 飙高；如果读到一半就去处理别的，可能延迟后续数据。示例用“读到 EAGAIN”最简单。

### 3. `EPOLLRDHUP` 与 EOF

`recv` 返回 0 是对端关闭写端（半关闭）的 EOF。`EPOLLRDHUP` 可以提前告诉你对端关闭，但**数据可能还没读完**：

- 先处理 `EPOLLIN` 把剩余数据读完；
- 再根据 `EPOLLRDHUP` 决定是否关闭；
- 如果还有输出缓冲，先 flush 再关。

示例用 `closing` 标志：

```c
if (mask & EPOLLIN) {
    client_read(c);
    if (c->fd == -1) continue;
}
if (mask & EPOLLOUT) {
    client_flush(c);
    if (c->fd == -1) continue;
}
if (mask & EPOLLRDHUP) {
    c->closing = 1;
    if (c->out_len == 0) client_close(c);
    else client_update(c);
}
```

### 4. epoll 的兴趣绑定在打开文件描述上

`epoll_ctl` 注册的是“fd 对应的打开文件描述”，不是 fd 数字。`dup` 出来的 fd 与原 fd 指向同一个描述，因此：

- 关闭原 fd 不一定从 epoll 移除，只要还有 dup 引用；
- 对 dup fd 的 `EPOLL_CTL_MOD` 会影响同一个描述；
- 多线程/多进程共享 epoll 实例非常容易乱，通常一个线程一个 epoll，或用 `EPOLLONESHOT`。

### 5. `fcntl(F_SETFD, FD_CLOEXEC)` 不能替代 `accept4`

`accept` 后 `fcntl(F_SETFD, FD_CLOEXEC)` 有竞态：另一个线程可能在这两步之间 `fork` + `exec`，fd 就泄漏到子进程。正确做法：

- `accept4(..., SOCK_CLOEXEC)`；
- `socket(..., SOCK_CLOEXEC)`；
- `open(..., O_CLOEXEC)`；
- `pipe2(..., O_CLOEXEC)`。

`FD_CLOEXEC` 只影响 `exec`，不影响 `fork`；`fork` 会继承 fd。

## 常见坑

| 现象 | 原因 |
|------|------|
| 一个慢客户端卡住所有人 | fd 没设非阻塞，或 `send` 阻塞 |
| CPU 100% | 水平触发下没读到 `EAGAIN` |
| `epoll_wait` 不返回 | fd 没有正确注册，或事件掩码错误 |
| 关闭 fd 后还收到事件 | stale event；用 `data.ptr`/instance 校验或及时 `EPOLL_CTL_DEL` |
| 客户端断开后崩溃 | `EPOLLRDHUP`/EOF 后继续读写已关闭 fd |
| `exec` 后 fd 泄漏 | 没有 `CLOEXEC`，或 `fcntl` 设置有竞态 |
| 发送只发了一半 | 没处理 `send` 返回值，没注册 `EPOLLOUT` |

## 小实验

```sh
make
./bin/15-events/epoll_echo_server 9200
./bin/09-sockets/tcp_client 127.0.0.1 9200 hello
strace -f -e trace=epoll_wait,epoll_ctl,accept4,recvfrom,sendto ./bin/15-events/epoll_echo_server 9200
```

用 `strace` 找一个 `EAGAIN`，再找一次 `EPOLL_CTL_MOD`，观察背压如何注册 `EPOLLOUT`。

## 练习

1. 把 `set_nonblocking` 移到 `epoll_ctl` 之后，制造一次阻塞读，观察行为。
2. 把读循环改成“只读一次就返回”，用压测观察 CPU 和延迟。
3. 用 `EPOLLET` 改写，确保每次事件都读到 `EAGAIN`。
4. 给服务器加“最大输出缓冲”，超过就断开慢客户端。
5. 用 `dup` 复制一个客户端 fd，验证 epoll 兴趣和关闭行为。

---

下一篇：[02 · pipe + dup2 + fork + exec + waitpid](02-pipe-fork-exec.md)
