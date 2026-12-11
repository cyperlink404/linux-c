# 03 · signalfd + timerfd + eventfd + epoll

> [返回组合目录](README.md)

## 问题

一个事件循环要同时处理：

- 客户端 socket 可读/可写；
- `SIGINT`/`SIGTERM` 优雅退出；
- 定时任务；
- 其他线程/进程的唤醒通知。

如果信号用 `sigaction`、定时器用 `alarm`、线程唤醒用条件变量，逻辑会散落在多个地方，还会互相打断。组合方案是：**把它们都变成 fd，注册到同一个 epoll**。

## API 拼图

| API | 变成什么 fd | 关键调用 |
|-----|-------------|----------|
| `signalfd` | 可读 fd | `sigprocmask` 先阻塞，再 `read` `signalfd_siginfo` |
| `timerfd` | 可读 fd | `timerfd_settime`，`read` 到期计数 |
| `eventfd` | 可读 fd | `write` 加计数，`read` 清零/减一 |
| `epoll` | 统一等待 | `epoll_ctl(ADD)` + `epoll_wait` |
| `fcntl` | 非阻塞/CLOEXEC | 或用创建函数的 flags |

## 代码骨架

仓库示例：

- [`examples/15-events/signalfd_demo.c`](../examples/15-events/signalfd_demo.c)
- [`examples/15-events/timerfd_demo.c`](../examples/15-events/timerfd_demo.c)
- [`examples/15-events/eventfd_demo.c`](../examples/15-events/eventfd_demo.c)
- [`examples/15-events/epoll_echo_server.c`](../examples/15-events/epoll_echo_server.c)

### signalfd

```c
sigset_t mask;
sigemptyset(&mask);
sigaddset(&mask, SIGINT);
sigaddset(&mask, SIGTERM);

/* 必须先阻塞，否则默认动作先执行 */
sigprocmask(SIG_BLOCK, &mask, NULL);

int sfd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
```

读：

```c
struct signalfd_siginfo si;
ssize_t n = read(sfd, &si, sizeof si);
if (n == sizeof si) {
    if (si.ssi_signo == SIGTERM)
        stop = 1;
}
```

### timerfd

```c
int tfd = timerfd_create(CLOCK_MONOTONIC,
                         TFD_CLOEXEC | TFD_NONBLOCK);

struct itimerspec its = {
    .it_interval = { .tv_sec = 5 },
    .it_value = { .tv_sec = 5 },
};
timerfd_settime(tfd, 0, &its, NULL);
```

到期后必须 `read` 一个 `uint64_t`，否则水平触发会反复通知。

### eventfd

```c
int efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);

uint64_t one = 1;
write(efd, &one, sizeof one);   /* 唤醒 */
uint64_t value;
read(efd, &value, sizeof value); /* 清零 */
```

### 统一注册

```c
struct epoll_event ev = { .events = EPOLLIN };

ev.data.ptr = &signal_tag;
epoll_ctl(epfd, EPOLL_CTL_ADD, sfd, &ev);

ev.data.ptr = &timer_tag;
epoll_ctl(epfd, EPOLL_CTL_ADD, tfd, &ev);

ev.data.ptr = &event_tag;
epoll_ctl(epfd, EPOLL_CTL_ADD, efd, &ev);
```

## 关键交互

### 1. 信号必须先阻塞

`signalfd` 不是“把信号变成 fd 后就可以不阻塞”。如果信号没有阻塞，默认动作（终止进程）会先发生。

多线程程序里，每个线程都要阻塞这些信号；否则信号可能被其他线程的 handler/默认动作取走。可以在创建线程前统一 `pthread_sigmask`。

### 2. signalfd 读的是待处理信号

标准信号会合并：连续两次 `SIGINT` 可能只留下一个待处理信号。不要用普通信号做计数；需要计数用实时信号或 eventfd。

### 3. timerfd 必须 read

`timerfd` 到期后 fd 可读，`read` 返回 `uint64_t` 表示过期次数。如果不读：

- 水平触发下会一直返回；
- 边缘触发下可能只通知一次，但计数会累积。

### 4. eventfd 是计数器，不是消息队列

`eventfd` 只保存一个 64 位计数：

- `write` 加值；
- `read` 返回值并清零（默认）；
- `EFD_SEMAPHORE` 时每次 `read` 减 1；
- 适合“有事件/唤醒”，不适合传数据。

需要传数据用 pipe 或 socketpair。

### 5. epoll 的 data.ptr 要能区分类型

所有 fd 都注册到同一个 epoll，`epoll_wait` 返回后必须知道“这是 socket 还是 signal/timer/event”。示例用 `data.ptr` 指向不同的 tag：

```c
if (ev.data.ptr == &signal_tag) ...
else if (ev.data.ptr == &timer_tag) ...
else if (ev.data.ptr == &event_tag) ...
else handle_client(ev.data.ptr, ev.events);
```

注意对象生命周期：client 关闭后要把指针从 epoll 移除，避免 stale event。

### 6. 唤醒阻塞在 epoll_wait 的线程

另一个线程要通知 event loop，可以：

- `write(eventfd, 1)`；
- 或 `pipe` 写一个字节；
- 或 `signalfd`（如果走信号）。

这比 `pthread_cond_signal` 更适合“线程 + epoll”模型，因为 event loop 阻塞在 `epoll_wait`，不是条件变量。

## 常见坑

| 现象 | 原因 |
|------|------|
| signalfd 不触发 | 信号没有阻塞，默认动作先执行 |
| 定时器只触发一次 | `it_interval` 为 0，或忘记 read |
| eventfd 永远可读 | 计数没有 read 清零 |
| 退出不干净 | SIGTERM 只设置标志，没有关闭 listen/client |
| 线程收不到唤醒 | eventfd 没注册到同一个 epoll |
| CPU 100% | timerfd/eventfd 水平触发但没 read |

## 小实验

```sh
./bin/15-events/epoll_echo_server 9200
# 另开终端
kill -TERM <pid>
strace -e trace=epoll_wait,read,write ./bin/15-events/epoll_echo_server 9200
```

在 `epoll_wait` 返回时观察 `data.ptr`，确认 signal/timer/socket 事件如何分流。

## 练习

1. 把 `signalfd` 换成 `sigaction` + self-pipe，比较代码。
2. 用 `timerfd` 给 echo server 加空闲超时。
3. 用 `eventfd` 让工作线程通知主线程“队列有任务”。
4. 用 `EPOLLET` 改写，注意 timerfd/eventfd 也要读到 `EAGAIN`。
5. 处理 `SIGCHLD`：signalfd 读取后 `waitpid(-1, ..., WNOHANG)` 循环回收。

---

下一篇：[04 · fcntl 锁 + fsync + rename + mmap](04-locks-fsync-rename.md)
