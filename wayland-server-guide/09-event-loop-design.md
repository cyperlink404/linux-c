# 第 9 章 · event loop 的设计理念

> [← 上一章](08-minimal-server.md) · [返回目录](README.md)

前面第 3 章拆过 `event-loop.c` 的代码。这一章不再逐行讲实现，而是回答一个更根本的问题：**libwayland-server 为什么要自己写一个事件循环？它做了哪些取舍？这些取舍对写自己的服务器有什么启发？**

源码基准仍然是 Wayland 1.26.0（`src/event-loop.c`、`src/wayland-server.c`）。源码快照见 [`vendor/wayland-1.26.0/`](../vendor/wayland-1.26.0/)。

## 1. 问题：server 到底在等什么

一个 Wayland server 同时要等很多类事件：

- 监听 socket 可读（有新客户端）；
- 每个客户端 socket 可读（有请求）；
- 客户端 socket 可写（输出缓冲区满了，等可写）；
- 定时器到期；
- 收到 `SIGTERM`/`SIGINT` 等信号；
- 需要“下一轮循环再处理”的 idle 任务；
- 某个 fd 已经读过了，但还要再检查一次是否有余留数据（check）；
- 删除事件源时不能立即 `free`，要等回调栈退出（destroy）。

最直接的写法是 `poll` 一个大数组，但 Wayland 需要：

- 每个客户端一个 fd，可能成百上千；
- 定时器不能每个都占一个 fd；
- 信号不能写异步处理函数；
- 删除事件源要避免 use-after-free；
- 要能被嵌入到其他事件循环里（`wl_event_loop_get_fd()`）。

于是 libwayland 选择了一个**最小化的单线程 reactor**：一个 `epoll`，一组事件源，一个 dispatch 循环。

## 2. 核心选择：单线程 reactor，而不是线程池

`libwayland-server` 的事件循环默认在单线程里运行：

```c
while (display->run) {
    wl_display_flush_clients(display);
    wl_event_loop_dispatch(display->loop, -1);
}
```

所有客户端、所有 global、所有协议对象都由同一个线程处理。这个选择带来：

**优点**

- 没有内部锁，协议对象不需要原子引用计数；
- 回调里可以安全访问全局状态（只要不跨线程）；
- 顺序清晰：一个请求处理完再处理下一个；
- 调试简单，`gdb` 一个线程就能看全。

**代价**

- 一个慢回调会阻塞所有客户端；
- 多核利用需要自己拆多个 `wl_display`/线程；
- 不能从其他线程直接调用大多数 `wl_display`/`wl_resource` API（除非自己加锁/投递事件）。

这不是“Wayland 只能单线程”，而是**库把并发策略留给使用者**：你可以用多个 display/loop，或者在自己的线程里把任务投递回事件循环。库本身不强制线程模型，但它的默认路径是单线程。

## 3. 事件源抽象：用 C 结构体做多态

`struct wl_event_source` 是所有事件源的公共头部：

```c
struct wl_event_source {
    struct wl_event_source_interface *interface;
    struct wl_event_loop *loop;
    struct wl_list link;
    void *data;
    int fd;
};

struct wl_event_source_interface {
    int (*dispatch)(struct wl_event_source *source,
                    struct epoll_event *ep);
};
```

具体源把 `base` 放在结构体第一个字段：

```c
struct wl_event_source_fd {
    struct wl_event_source base;
    wl_event_loop_fd_func_t func;
    int fd;
};
```

这带来几个设计好处：

1. **统一注册/删除/遍历**：所有源都能放进同一个 `wl_list`，用 `wl_event_source_remove()` 统一处理；
2. **类型特化**：fd、timer、signal、idle 各自实现 `dispatch`；
3. **零虚表分配**：接口指针是静态的，没有每个对象的额外分配；
4. **可嵌入**：`base` 放第一个字段，`(struct wl_event_source_fd *)source` 可以安全还原。

这是 Linux 内核和大量 C 库常用的“侵入式多态”。代价是类型安全靠约定，错误转换会直接踩内存。

## 4. 为什么用 epoll，而且用水平触发

Wayland 使用 `epoll`，没有使用 `select`/`poll`：

- fd 数量大时 `epoll` 不需要每次传全量数组；
- 注册/修改/删除是 O(1)；
- 支持 `EPOLLRDHUP`、`EPOLLHUP`、`EPOLLERR` 等精细事件。

关键选择：**水平触发（level-triggered），不是边缘触发（edge-triggered）**。源码里没有 `EPOLLET`，所以：

- 只要 fd 还有数据，下一次 `epoll_wait` 还会返回它；
- 回调必须把数据读到 `EAGAIN`（或者达到库的最大缓冲），否则会忙循环；
- 逻辑更简单，丢事件的概率更低。

`wl_connection_read()` 会循环 `recvmsg` 直到 `EAGAIN` 或达到最大缓冲；`wl_connection_flush()` 会循环 `sendmsg` 直到缓冲区空或 `EAGAIN`。这正是水平触发模型要求的“读/写干净”。

如果改成边缘触发，必须保证：

- 每次事件都把 fd 读到 `EAGAIN`；
- 输出缓冲区满时正确注册 `EPOLLOUT`；
- 处理 `EPOLLRDHUP`/`EPOLLHUP` 的时序；
- 不会在“读一半就去处理别的事”后丢掉后续事件。

libwayland 选择水平触发，是用一点额外的 `epoll_wait` 返回换取实现简单和正确性。

## 5. fd 所有权：dup 一次，避免误关

`wl_event_loop_add_fd()` 里：

```c
source->base.fd = wl_os_dupfd_cloexec(fd, 0);
source->fd = fd;
```

epoll 监听的是 **dup 出来的副本**，回调拿到的是原始 fd。这样：

- `wl_event_source_remove()` 关闭副本，不会误关调用者的 fd；
- 事件源的生命周期与 fd 的所有权解耦；
- 副本带 `FD_CLOEXEC`，不会泄漏给 `exec` 的子进程。

这是事件循环库常见的细节。很多手写 epoll 程序直接 `close(fd)`，如果 fd 是调用者传进来的，就会 double close 或关错对象。

## 6. 定时器：一个 timerfd + 一个最小堆

如果每个定时器一个 `timerfd`：

- 1000 个定时器就是 1000 个 fd；
- `epoll` 注册/回调数量都线性增长；
- 容易碰到 `RLIMIT_NOFILE`。

libwayland 的设计：

- 每个 loop 最多一个 `timerfd`；
- 所有定时器放在按 deadline 排序的最小堆里；
- 只把“最早到期时间”写入 timerfd；
- timerfd 触发后，弹出所有到期定时器，重新设置下一个 deadline。

这带来：

- **fd 常数级**：无论多少定时器，只占一个 fd；
- **O(log n) 插入/删除**，O(1) 取最早；
- **批量到期**：一次 timerfd 读取可以处理多个同时到期的定时器；
- **精度**：`CLOCK_MONOTONIC` 不受系统时间调整影响。

代价是实现复杂：堆的索引、deadline 比较、timerfd 重新武装、删除时避免悬挂指针。`wl_event_source_remove()` 对 timer 有特殊处理，就是为了从堆里安全移除。

## 7. 信号：signalfd，而不是 sigaction

传统信号处理函数有很多限制：

- 只能调用 async-signal-safe 函数；
- 可能打断 `malloc`/锁；
- 多线程下递送目标不确定；
- 需要 self-pipe 才能进入事件循环。

libwayland 直接使用 `signalfd`：

```c
sigemptyset(&mask);
sigaddset(&mask, signal_number);
source->base.fd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
sigprocmask(SIG_BLOCK, &mask, NULL);
```

信号变成 fd 可读事件，`dispatch` 里正常 `read()`，和 socket 没有区别。

设计理念：**把异步信号转换成同步事件**。这比在信号处理器里写复杂逻辑安全得多。代价是要求所有线程都阻塞该信号；否则信号可能被其他线程取走。

## 8. idle、check、destroy：三张表解决“延迟”和“重入”

### idle

`idle_list` 在进入 `epoll_wait` 前执行，执行一次就销毁。适合：

- “这轮循环结束前再做一次清理”；
- 避免在回调里递归触发大量工作；
- 把某些操作推迟到事件循环空闲时。

### check

`check_list` 在正常 dispatch 后反复执行，直到所有 dispatch 返回 0。适合：

- fd 已经读过，但库内部还有缓冲数据；
- 一次 dispatch 可能产生新的可处理事件；
- 需要“确认已经排空”的场景。

这是对水平触发模型的一个补充：不是所有“还有工作”的状态都表现为 fd 可读。

### destroy

`wl_event_source_remove()` 不立即 `free`，而是把 source 放进 `destroy_list`，等 dispatch 结束再统一释放。原因：

- 回调里可能删除自己或别的 source；
- 如果立即 `free`，当前 `dispatch` 栈里可能还有指向它的指针；
- 延迟释放把“从链表移除”和“释放内存”分开，避免 use-after-free。

这三张表体现了事件循环设计的一个核心原则：**不要在正在遍历/回调的结构上立即销毁它；把销毁推迟到安全点。**

## 9. 与 display/client 的耦合：flush before block

`wl_display_run()` 的顺序是：

```c
wl_display_flush_clients(display);
wl_event_loop_dispatch(display->loop, -1);
```

先 flush，再阻塞。原因是：

- 服务端处理请求时可能产生事件，事件先进入每个 client 的输出缓冲区；
- 如果直接阻塞在 `epoll_wait`，这些事件可能一直不发送；
- 先尝试 flush，能及时把数据推给客户端；
- 如果 flush 返回 `EAGAIN`，`wl_display_flush_clients()` 会把该 client 的 fd source 改成 `WL_EVENT_WRITABLE | WL_EVENT_READABLE`，等 socket 可写再继续。

这就是事件循环与网络 I/O 的背压（backpressure）设计：

- 不能无限缓冲；
- 不能忙等可写；
- 用 `EPOLLOUT` 把“可写”变成事件；
- 输出缓冲清空后，再切回只监听可读。

## 10. 错误处理：EINTR、EAGAIN 和超时

事件循环里最常见的三个错误：

| 错误 | 含义 | 处理 |
|------|------|------|
| `EINTR` | 被信号打断 | 重算剩余超时，重试 `epoll_wait` |
| `EAGAIN` | 非阻塞 fd 暂无数据/空间 | 正常状态，返回事件循环 |
| `EPOLLERR`/`EPOLLHUP` | fd 出错/挂断 | 销毁对应客户端/源 |

`wl_event_loop_dispatch()` 对 `epoll_wait` 的 `EINTR` 做了显式处理：如果设置了超时，会重新计算剩余时间，避免“被信号打断后超时被重置”。这是很多手写循环容易忽略的细节。

## 11. 为什么不用 libuv / GLib / libevent

这是一个合理的问题。libwayland 选择自己实现，原因大致是：

1. **依赖最小**：libwayland 只想依赖 libc、libffi、epoll/timerfd/signalfd，不想引入 GLib 主循环或 libuv；
2. **可嵌入**：`wl_event_loop_get_fd()` 允许把 Wayland loop 塞进别人的事件循环；
3. **语义定制**：idle/check/destroy、timer heap、client flush 等行为需要精确控制；
4. **协议库定位**：它只需要一个“足够小、足够可控”的 reactor，不需要通用网络框架；
5. **历史与 ABI**：libwayland 是底层库，行为变更要非常谨慎。

对比：

| 维度 | libwayland event loop | libuv | GLib MainLoop |
|------|----------------------|-------|---------------|
| 定位 | Wayland 协议运行时 | 跨平台异步 I/O | GNOME 应用主循环 |
| 依赖 | 极少 | 较多 | 较大 |
| 线程模型 | 单线程 reactor | 线程池 + loop | 线程 + context |
| fd 事件 | epoll | epoll/kqueue/IOCP | poll/epoll |
| 定时器 | 单 timerfd + 堆 | 堆 + timerfd | 堆 |
| 信号 | signalfd | 信号处理 + pipe | 信号源 |
| 可嵌入 | 通过 fd | 通过 fd | 通过 context |

这不是说 libuv/GLib 不好，而是**场景不同**：Wayland 需要的是一个可预测、低依赖、可嵌入的协议事件循环，而不是通用应用框架。

## 12. 设计 checklist：写自己的事件循环时

从 libwayland 的实现可以提炼出一份 checklist：

- [ ] 一个 loop 是否对应一个明确的线程/上下文？
- [ ] fd 事件是水平触发还是边缘触发？读/写是否处理到 `EAGAIN`？
- [ ] fd 所有权是否清晰？删除 source 时会不会误关调用者的 fd？
- [ ] 定时器是否每个都占 fd？能否用一个 timerfd + 堆？
- [ ] 信号是否用 signalfd/self-pipe，而不是在 handler 里做复杂逻辑？
- [ ] 是否支持 idle（推迟到下一轮）和 check（排空后复查）？
- [ ] 删除 source 是否延迟到回调栈退出？
- [ ] 输出缓冲区满时，是否用 `EPOLLOUT` 做背压？
- [ ] `EINTR` 后是否重算超时？
- [ ] 是否有最大消息/缓冲限制，防止慢客户端耗尽内存？
- [ ] 销毁顺序是否保证监听器还能访问对象，但对象已从映射表移除？
- [ ] 是否提供“把 loop 嵌入别的 loop”的 fd 接口？

如果这些问题都有明确答案，你的事件循环基本就可靠了。

## 13. 代码地图与练习

建议按这个顺序读：

1. `wl_event_loop_create()`：epoll + 三张表 + timer heap；
2. `wl_event_loop_add_fd()` / `add_source()`：fd 注册与 dup；
3. `wl_event_loop_dispatch()`：idle → epoll_wait → timer → fd → destroy → idle → check；
4. `wl_event_source_remove()`：延迟释放；
5. `wl_timer_heap_*`：timerfd + 最小堆；
6. `wl_event_loop_add_signal()`：signalfd；
7. `wl_display_run()` / `wl_display_flush_clients()`：flush 与背压。

练习：

1. 用 `epoll` + `timerfd` 写一个 1000 个定时器的程序，对比“每个定时器一个 timerfd”和“一个 timerfd + 堆”的 fd 数量与 CPU。
2. 把第 15 章的 `epoll_echo_server` 改成边缘触发，确保每次读到 `EAGAIN`，并处理 `EPOLLOUT`。
3. 用 `signalfd` 替换 `sigaction` + `write(pipe)`，比较代码复杂度和可重入性。
4. 给一个事件源实现 `wl_event_source_remove()` 的延迟释放，思考回调中删除自身会发生什么。
5. 设计一个“把 libwayland loop 嵌入自己 loop”的方案，说明 `wl_event_loop_get_fd()` 和 `wl_event_loop_dispatch()` 分别怎么用。

---

## 结语

libwayland 的 event loop 不是最通用、最强大的，但它非常清楚地回答了“一个协议运行时需要什么样的事件循环”：

- **单线程、可预测**；
- **水平触发、读到 EAGAIN**；
- **fd 所有权清晰**；
- **定时器合并到一个 timerfd**；
- **信号变成 fd**；
- **删除延迟到安全点**；
- **flush 与背压显式建模**。

这些原则比具体的 epoll 调用更值得记住。你以后写服务器、GUI 工具包、协议库，甚至嵌入式事件循环，都可以直接借用这套设计。
