# 08 · inotify + epoll + fcntl

> [返回组合目录](README.md)

## 问题

程序要监控目录变化，同时还要处理网络连接、信号、定时器。`inotify` 的 fd 可以像 socket 一样注册到 `epoll`，但有几个组合细节：

- inotify fd 必须非阻塞；
- 事件是变长结构，读取缓冲区要对齐；
- 事件可能溢出；
- 目录递归要自己加 watch；
- 和 `epoll` 的事件类型混在一起，需要区分。

## API 拼图

| API | 作用 |
|-----|------|
| `inotify_init1(IN_NONBLOCK | IN_CLOEXEC)` | 创建 inotify fd |
| `inotify_add_watch(fd, path, mask)` | 添加监视 |
| `epoll_ctl(ADD, ifd, EPOLLIN)` | 接入事件循环 |
| `read(ifd, buf, size)` | 读事件 |
| `inotify_rm_watch` | 移除监视 |
| `fcntl` | 可选：改非阻塞/CLOEXEC（推荐 init1 flags） |

## 代码骨架

仓库示例：[`examples/08-filesystem/inotify_demo.c`](../examples/08-filesystem/inotify_demo.c)。

```c
int ifd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
int wd = inotify_add_watch(ifd, path,
                           IN_CREATE | IN_DELETE | IN_MODIFY |
                           IN_MOVED_FROM | IN_MOVED_TO |
                           IN_DELETE_SELF | IN_MOVE_SELF);
```

接入 epoll：

```c
struct epoll_event ev = {
    .events = EPOLLIN,
    .data.ptr = &inotify_tag,
};
epoll_ctl(epfd, EPOLL_CTL_ADD, ifd, &ev);
```

读取变长事件：

```c
char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));

for (;;) {
    ssize_t n = read(ifd, buf, sizeof buf);
    if (n == -1) {
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        /* error */
        break;
    }

    for (char *p = buf; p < buf + n; ) {
        struct inotify_event *ev = (struct inotify_event *)p;
        /* ev->wd, ev->mask, ev->cookie, ev->name */
        p += sizeof(struct inotify_event) + ev->len;
    }
}
```

## 关键交互

### 1. 用 `inotify_init1` 而不是 `inotify_init` + `fcntl`

`inotify_init1(IN_NONBLOCK | IN_CLOEXEC)` 原子设置非阻塞和 CLOEXEC，避免 `fcntl` 的竞态。

如果必须用旧接口：

```c
int ifd = inotify_init();
int flags = fcntl(ifd, F_GETFL);
fcntl(ifd, F_SETFL, flags | O_NONBLOCK);
int fdflags = fcntl(ifd, F_GETFD);
fcntl(ifd, F_SETFD, fdflags | FD_CLOEXEC);
```

### 2. 事件缓冲区必须对齐

`inotify_event` 含 `int`/`uint32_t`，缓冲区要按 `__alignof__(struct inotify_event)` 对齐。否则在某些架构上未对齐访问会崩溃。

```c
char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
```

缓冲区太小会 `EINVAL`；建议至少 4 KiB 或更大。

### 3. 事件是变长的

每个事件长度是：

```c
sizeof(struct inotify_event) + ev->len
```

`ev->name` 可能为空（监视对象自身事件）。遍历时必须按 `len` 前进，不能按固定大小。

### 4. 事件会合并/丢失

- `IN_MODIFY` 可能合并；
- `IN_Q_OVERFLOW` 表示队列溢出，事件可能丢失；
- inotify 不是审计日志，不适合要求“每个事件都保留”的场景。

### 5. 递归监视要自己实现

inotify 只监视一个目录。递归需要：

- 打开目录时遍历子目录，对每个目录 `inotify_add_watch`；
- 处理 `IN_CREATE|IN_ISDIR`，给新目录加 watch；
- 处理 `IN_DELETE_SELF`/`IN_MOVE_SELF`，清理 watch；
- 防止符号链接成环。

`fanotify` 可以做全文件系统/递归监控，但需要 `CAP_SYS_ADMIN`。

### 6. 不要把日志写进被监视目录

写日志会触发 `IN_MODIFY`，日志程序再写日志，形成无限反馈循环。把输出重定向到被监视目录之外。

### 7. epoll 里的类型区分

inotify 事件和 socket/signalfd/timerfd 混在一起，`data.ptr` 必须能区分：

```c
if (ev.data.ptr == &inotify_tag)
    drain_inotify();
else
    handle_client(ev.data.ptr, ev.events);
```

### 8. 边缘触发

如果用 `EPOLLET`，必须一次读到 `EAGAIN`，否则可能丢事件。水平触发则每次都要读干净。

## 常见坑

| 现象 | 原因 |
|------|------|
| `read` 返回 EINVAL | 缓冲区太小或未对齐 |
| 只收到第一个事件 | 没有按 `len` 遍历 |
| 新子目录没事件 | inotify 不递归 |
| 事件丢失 | `IN_Q_OVERFLOW` |
| CPU 100% | 水平触发没读干净 |
| 日志无限增长 | 日志写在被监视目录 |

## 小实验

```sh
./bin/08-filesystem/inotify_demo /tmp/iwatch
# 另开终端
touch /tmp/iwatch/a
echo hi > /tmp/iwatch/a
mv /tmp/iwatch/a /tmp/iwatch/b
rm /tmp/iwatch/b
```

用 `strace -e trace=inotify_init1,inotify_add_watch,read,epoll_wait` 观察。

## 练习

1. 用 inotify + epoll 实现“目录变化自动编译”的小工具。
2. 递归监视子目录，处理新建目录。
3. 处理 `IN_Q_OVERFLOW`：记录日志并重新扫描目录。
4. 用 `EPOLLET` + 读到 `EAGAIN` 改写。
5. 比较 inotify 和 fanotify 的权限/递归能力。

---

## 组合设计总结

这八个模式覆盖了系统编程里最常见的“多调用协作”：

1. **事件循环**：`epoll` 必须配非阻塞 fd、`EAGAIN`、`EPOLLOUT`；
2. **进程/管道**：`pipe` + `dup2` + `fork` + `exec` + `waitpid`，核心是 fd 关闭顺序；
3. **事件源统一**：`signalfd/timerfd/eventfd` 都变成 fd；
4. **持久化**：锁 + 临时文件 + fsync + rename + 目录 fsync；
5. **共享内存**：映射 + 信号量，数据里不能放指针；
6. **子进程管理**：pidfd + epoll + waitpid，避免 PID 复用；
7. **零拷贝**：sendfile/splice + 非阻塞 + EPOLLOUT，处理短写/背压；
8. **文件事件**：inotify + epoll，变长事件 + 递归 + 溢出。

把这些组合画成 fd/进程/事件图，再写代码，比背 API 有用得多。
