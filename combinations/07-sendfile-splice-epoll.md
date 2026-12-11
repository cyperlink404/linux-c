# 07 · sendfile/splice + 非阻塞 socket + EPOLLOUT

> [返回组合目录](README.md)

## 问题

把大文件发给客户端，如果用“read 到用户缓冲区 + send”，会有多次拷贝和用户态/内核态切换。`sendfile`/`splice` 可以做零拷贝，但和 **非阻塞 socket + epoll** 组合时，会出现：

- `sendfile` 返回部分字节；
- 返回 -1/`EAGAIN`，需要等 `EPOLLOUT`；
- 文件偏移要保存；
- 客户端关闭时 `SIGPIPE`/`EPIPE`；
- 不能一次发送就假设完成。

## API 拼图

| API | 作用 |
|-----|------|
| `open` | 打开文件 |
| `fstat` | 获取大小 |
| `sendfile(out_fd, in_fd, &offset, count)` | 页缓存 → socket |
| `splice` | 通过管道搬运 |
| `fcntl(F_SETPIPE_SZ)` | 调整管道容量（splice） |
| `fcntl(F_SETFL, O_NONBLOCK)` | socket 非阻塞 |
| `epoll_ctl(EPOLLOUT)` | 等 socket 可写 |
| `EPOLLRDHUP`/`send(MSG_NOSIGNAL)` | 处理对端关闭 |

## 代码骨架

基础复制示例：[`examples/13-file-io/sendfile_copy.c`](../examples/13-file-io/sendfile_copy.c)。

阻塞版本：

```c
off_t offset = 0;
while (offset < size) {
    ssize_t n = sendfile(sockfd, filefd, &offset, size - offset);
    if (n == -1) {
        if (errno == EINTR) continue;
        break;
    }
    if (n == 0) break;
}
```

非阻塞事件循环版本需要一个连接状态：

```c
struct send_state {
    int filefd;
    int sockfd;
    off_t offset;
    off_t size;
    int epfd;
};

static int send_more(struct send_state *s)
{
    while (s->offset < s->size) {
        ssize_t n = sendfile(s->sockfd, s->filefd, &s->offset,
                             (size_t)(s->size - s->offset));
        if (n == -1) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                /* 等 EPOLLOUT */
                struct epoll_event ev = {
                    .events = EPOLLOUT | EPOLLRDHUP,
                    .data.ptr = s,
                };
                epoll_ctl(s->epfd, EPOLL_CTL_MOD, s->sockfd, &ev);
                return 0;
            }
            return -1;
        }
        /* n 可能小于请求，继续循环 */
    }

    /* 发送完成，切回只读/关闭 */
    return 1;
}
```

在 epoll 事件里：

```c
if (events & EPOLLOUT) {
    int done = send_more(state);
    if (done == 1)
        close_connection(state);
    else if (done == -1)
        close_connection(state);
}
```

## 关键交互

### 1. 短写是常态

`sendfile` 的返回值可能小于请求长度，尤其是在非阻塞 socket 上。必须用 `offset` 循环，不能假设一次完成。

注意：`sendfile` 会更新 `offset`，但 socket 发送缓冲的进度由内核维护；你只需要关心文件偏移和剩余长度。

### 2. `EAGAIN` 不是错误

非阻塞 socket 发送缓冲区满时：

- `sendfile` 返回 -1，`errno = EAGAIN`；
- 注册 `EPOLLOUT`；
- 等下一次可写事件继续；
- 不要在 `EAGAIN` 时忙循环重试。

### 3. `sendfile` 的限制

- `in_fd` 必须是支持 mmap 的普通文件；
- `out_fd` 在 Linux 上可以是 socket 或普通文件；
- 不是所有文件系统/内核都支持；
- TLS 加密的 socket 不能用普通 `sendfile`（数据需要加密，不能直接零拷贝），通常用 `SSL_write` 或 kTLS。

### 4. `splice` 与管道容量

`splice` 至少一端是管道：

```c
splice(filefd, &off, pipe_w, NULL, len, SPLICE_F_MOVE);
splice(pipe_r, NULL, sockfd, NULL, len, SPLICE_F_MOVE);
```

可以用 `fcntl(F_SETPIPE_SZ)` 调整管道容量，但不要指望它解决背压：socket 缓冲满时仍然 `EAGAIN`。

### 5. 对端关闭与 SIGPIPE

- `sendfile`/`send` 对已关闭 socket 可能触发 `SIGPIPE`；
- 忽略 `SIGPIPE` 或使用 `MSG_NOSIGNAL`（`sendfile` 没有 flags，通常要全局忽略 `SIGPIPE`）；
- 检查 `EPIPE`，关闭连接，释放文件 fd。

### 6. 文件描述符生命周期

- 每个连接打开文件，连接结束关闭；
- 如果多个连接共享同一个文件，可以共享 filefd + 各自 offset（`sendfile` 的 offset 是 `off_t*`，可以每连接一份）；
- 文件被截断后继续 `sendfile` 可能返回 0 或短读，注意处理。

## 常见坑

| 现象 | 原因 |
|------|------|
| 只发了一半就停 | 没处理短写 |
| CPU 100% | `EAGAIN` 后忙循环，没等 `EPOLLOUT` |
| 连接被 SIGPIPE 杀死 | 没忽略 `SIGPIPE` |
| 文件偏移错乱 | 多连接共享了同一个 offset |
| 大文件卡住 | 发送缓冲区满，没注册写事件 |
| `sendfile` EINVAL | out_fd 不支持，或文件系统不支持 |

## 小实验

```sh
./bin/13-file-io/sendfile_copy README.md /tmp/sendfile.copy
strace -e trace=sendfile,openat,write,close ./bin/13-file-io/sendfile_copy ...
```

写一个“文件下载服务器”练手：accept 后 `sendfile`，非阻塞，`EPOLLOUT` 续传。

## 练习

1. 把 `sendfile_copy` 改成非阻塞 socket 版本，支持多个并发下载。
2. 用 `splice` 实现文件 → socket，比较 `strace` 中的拷贝次数。
3. 用 `perf stat` 比较 `read+write` 和 `sendfile` 的 CPU/系统调用。
4. 给下载服务器加 Range 支持（`offset`/`size` 来自 HTTP 头）。
5. 测试客户端中途关闭，确保服务器不崩溃、文件 fd 正确关闭。

---

下一篇：[08 · inotify + epoll + fcntl](08-inotify-epoll.md)
