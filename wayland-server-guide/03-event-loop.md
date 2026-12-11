# 第 3 章 · 事件循环与事件源

> [← 上一章](02-display.md) · [返回目录](README.md) · [下一章：客户端连接 →](04-client-connection.md)

本章源码：`src/event-loop.c`（结构体约 56–92 行；`wl_event_loop_add_fd()` 约 175–197 行；`wl_event_loop_dispatch()` 约 998–1075 行）。

## 先看代码

```c
struct wl_event_source {
    struct wl_event_source_interface *interface;
    struct wl_event_loop *loop;
    struct wl_list link;
    void *data;
    int fd;
};

struct wl_event_loop {
    int epoll_fd;
    struct wl_list check_list;
    struct wl_list idle_list;
    struct wl_list destroy_list;

    struct wl_priv_signal destroy_signal;

    struct wl_timer_heap timers;
};

struct wl_event_source_interface {
    int (*dispatch)(struct wl_event_source *source,
                    struct epoll_event *ep);
};
```

添加 fd 源：

```c
WL_EXPORT struct wl_event_source *
wl_event_loop_add_fd(struct wl_event_loop *loop,
                     int fd, uint32_t mask,
                     wl_event_loop_fd_func_t func,
                     void *data)
{
    struct wl_event_source_fd *source;

    source = zalloc(sizeof *source);
    if (source == NULL)
        return NULL;

    source->base.interface = &fd_source_interface;
    source->base.fd = wl_os_dupfd_cloexec(fd, 0);
    source->func = func;
    source->fd = fd;

    return add_source(loop, &source->base, mask, data);
}
```

dispatch 主循环（节选）：

```c
WL_EXPORT int
wl_event_loop_dispatch(struct wl_event_loop *loop, int timeout)
{
    struct epoll_event ep[32];
    struct wl_event_source *source;
    int i, count;
    bool has_timers = false;

    wl_event_loop_dispatch_idle(loop);

    while (true) {
        count = epoll_wait(loop->epoll_fd, ep, ARRAY_LENGTH(ep), timeout);
        if (count >= 0)
            break;
        else if (count < 0 && errno != EINTR && errno != EAGAIN)
            break;
        /* EINTR/EAGAIN：重算超时后重试 */
    }

    if (count < 0)
        return -1;

    for (i = 0; i < count; i++) {
        source = ep[i].data.ptr;
        if (source == &loop->timers.base) {
            has_timers = true;
            break;
        }
    }

    if (has_timers)
        wl_timer_heap_dispatch(&loop->timers);

    for (i = 0; i < count; i++) {
        source = ep[i].data.ptr;
        if (source->fd != -1)
            source->interface->dispatch(source, &ep[i]);
    }

    wl_event_loop_process_destroy_list(loop);
    wl_event_loop_dispatch_idle(loop);

    while (post_dispatch_check(loop));

    return 0;
}
```

## 逐段解析

### 1. 所有事件源共享一个 epoll

`wl_event_loop` 只有一个 `epoll_fd`。每个事件源（fd、timer、signal、idle）都通过 `epoll_event.data.ptr` 指回自己的 `struct wl_event_source`：

```c
ep.data.ptr = source;
```

`epoll_wait` 返回后，`source->interface->dispatch(source, &ep[i])` 根据源类型分派。这是 C 语言实现“多态”的常见手法：结构体首字段放函数表指针，子类结构体把 `base` 放在最前面，然后强制转换。

例如 fd 源：

```c
struct wl_event_source_fd {
    struct wl_event_source base;
    wl_event_loop_fd_func_t func;
    int fd;
};
```

`base.interface = &fd_source_interface`，dispatch 时再 `(struct wl_event_source_fd *)source` 取回自己的字段。

### 2. 为什么 fd 要被 dup 一次

```c
source->base.fd = wl_os_dupfd_cloexec(fd, 0);
source->fd = fd;
```

这里有两个 fd：

- `source->base.fd` 是 epoll 使用的副本，`wl_event_source_remove()` 会关闭它；
- `source->fd` 是调用者传入的原始 fd，dispatch 时传给回调。

这样事件源可以独立管理自己的 epoll 注册生命周期，而不会误关调用者的 fd。`wl_os_dupfd_cloexec` 保证副本带 `FD_CLOEXEC`。

### 3. timer 不是每个定时器一个 timerfd

如果每个 `wl_event_loop_add_timer()` 都创建一个 timerfd，定时器一多就会耗尽 fd。libwayland 的做法：

- 每个 loop 最多一个 `timerfd`；
- 所有定时器放在一个 **最小堆**（`struct wl_timer_heap`）里，按 deadline 排序；
- 只把最早到期的 deadline 写进 timerfd；
- timerfd 触发后，从堆里取出所有到期定时器，重新设置下一个 deadline。

相关代码在 `wl_timer_heap_*` 和 `wl_event_source_timer_update()`。这也解释了为什么 `wl_event_source_timer_update()` 要处理“新 deadline 是否比当前最早 deadline 更早”的情况。

### 4. signal 源用 signalfd

```c
sigemptyset(&mask);
sigaddset(&mask, signal_number);
source->base.fd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
sigprocmask(SIG_BLOCK, &mask, NULL);
```

`wl_event_loop_add_signal()` 内部就是第 15 章讲的 `signalfd` 模式：

- 阻塞信号；
- 创建 signalfd；
- 注册到 epoll；
- 信号到达时，signalfd 可读，dispatch 回调收到信号编号。

注意：它只阻塞 **当前线程** 的信号，文档要求调用者确保其他线程也阻塞了该信号。

### 5. idle、check、destroy 三个特殊链表

| 链表 | 用途 |
|------|------|
| `idle_list` | 在进入 `epoll_wait` 前执行一次的任务；执行后自动销毁 |
| `check_list` | 在正常 dispatch 后反复执行，直到 dispatch 返回 0；用于“可能还有数据没处理完”的源 |
| `destroy_list` | `wl_event_source_remove()` 不立即 free，而是延迟到 dispatch 结束，避免回调中删除自己导致 use-after-free |

dispatch 顺序：

1. 先执行 idle 源；
2. `epoll_wait`；
3. 如果有 timer，先分发 timer；
4. 分发普通 fd/signal 源；
5. 处理 destroy 链表；
6. 再执行一次 idle（因为前面的回调可能创建了 idle）；
7. 反复执行 check 源，直到全部返回 0。

### 6. `timeout` 与 EINTR

`epoll_wait` 可能被信号打断返回 `EINTR`。代码会重算剩余超时再重试，而不是直接把 `EINTR` 当错误返回。这和我们第 2 章讲的可靠 I/O 循环是同一个原则。

`timeout = -1` 表示永久阻塞；`0` 表示立即返回；正数表示毫秒超时。

## 你可以自己验证

```sh
strace -e trace=epoll_create1,epoll_ctl,epoll_wait,timerfd_create,eventfd2 ./server
```

用 gdb 在 `wl_event_loop_dispatch` 下断点，观察 `ep[i].data.ptr` 和 `source->interface`。

## 读代码练习

1. 找到 `wl_event_source_remove()`，解释为什么它把 source 放进 `destroy_list` 而不是直接 `free`。
2. 画出 `wl_event_loop_dispatch()` 的完整执行顺序，标出 idle/timer/fd/check 的位置。
3. 如果两个定时器同时到期，`wl_timer_heap_dispatch()` 如何保证都执行？
4. 把 `wl_event_loop_add_signal()` 改成使用传统 `sigaction`，会遇到哪些 async-signal-safe 问题？

---

下一章：一个客户端连上来后，libwayland 如何从 socket 字节流中解析出对象 ID、opcode 和参数，并调用到你的 `wl_resource` 实现？

> 这一章讲“怎么实现”，第 9 章会从设计取舍角度总结 event loop：单线程 reactor、水平触发、timerfd + 堆、signalfd、延迟销毁和背压。
