# 案例 01 · nginx：master/worker、epoll 与非阻塞状态机

> [返回案例目录](README.md)

版本：nginx **1.31.11**（commit `e9b917e3`）。源码：<https://github.com/nginx/nginx>。

## 1. 先看整体架构

nginx 的经典模型：

```text
                    +----------------+
                    |  master process |
                    |  config/signals |
                    +--------+-------+
                             | fork
        +--------------------+--------------------+
        |                    |                    |
  +-----v-----+        +-----v-----+        +-----v-----+
  |  worker 0 |        |  worker 1 |  ...   |  worker N |
  |  epoll    |        |  epoll    |        |  epoll    |
  |  HTTP     |        |  HTTP     |        |  HTTP     |
  +-----------+        +-----------+        +-----------+
        |                    |
        +---- shared listen sockets / accept mutex ----+
```

master 不处理业务请求，只负责：

- 解析配置、绑定监听 socket；
- fork worker；
- 接收信号（`HUP` 重载、`QUIT` 优雅退出、`TERM` 快速退出、`USR1` 重开日志）；
- 监控 worker，异常退出时重新拉起。

worker 才处理连接。多个 worker 共享监听 fd，通过 accept mutex 或 `SO_REUSEPORT` 避免“惊群”。

关键源码：

- `src/os/unix/ngx_process_cycle.c:74` `ngx_master_process_cycle()`
- `src/os/unix/ngx_process_cycle.c:358` `ngx_start_worker_processes()`
- `src/os/unix/ngx_process_cycle.c:729` `ngx_worker_process_cycle()`
- `src/event/ngx_event.c:195` `ngx_process_events_and_timers()`
- `src/event/modules/ngx_epoll_module.c:784` `ngx_epoll_process_events()`

## 2. 代码路径：master 只做控制面

`ngx_master_process_cycle()` 先阻塞一组信号，然后 fork worker：

```c
sigemptyset(&set);
sigaddset(&set, SIGCHLD);
sigaddset(&set, SIGALRM);
sigaddset(&set, SIGIO);
sigaddset(&set, SIGINT);
/* ... HUP/QUIT/TERM/USR1/USR2 ... */
sigprocmask(SIG_BLOCK, &set, NULL);

ngx_start_worker_processes(cycle, ccf->worker_processes,
                           NGX_PROCESS_RESPAWN);

for ( ;; ) {
    sigsuspend(&set);        /* 等信号 */
    if (ngx_reap) {
        live = ngx_reap_children(cycle);
    }
    /* 处理 reload / reopen / shutdown */
}
```

设计要点：

- **信号先阻塞，再 `sigsuspend`**，避免“检查标志”和“进入睡眠”之间的竞态（和第 4 章 `sigsuspend` 的模式一致）。
- master 用 `waitpid`/`ngx_reap_children()` 回收 worker，避免僵尸。
- `ngx_spawn_process()` 内部是 `fork` + 在子进程里调用 worker cycle；worker 继承监听 fd。

这不是“多线程服务器”，而是**多进程 + 每个进程单线程 event loop**。每个 worker 独立地址空间，崩溃不会拖垮其他 worker；代价是进程间共享状态困难，内存占用比线程高。

## 3. 代码路径：worker 的事件循环

worker 的主循环非常短：

```c
for ( ;; ) {
    if (ngx_exiting) {
        if (ngx_event_no_timers_left() == NGX_OK)
            ngx_worker_process_exit(cycle);
    }

    ngx_process_events_and_timers(cycle);

    if (ngx_terminate) { ... exit ... }
    if (ngx_quit) {
        ngx_exiting = 1;
        ngx_set_shutdown_timer(cycle);
        ngx_close_listening_sockets(cycle);
        ngx_close_idle_connections(cycle);
        ngx_event_process_posted(cycle, &ngx_posted_events);
    }
    if (ngx_reopen) { ngx_reopen_files(cycle, -1); }
}
```

`ngx_process_events_and_timers()` 负责：

1. 找出最近定时器的超时时间；
2. 如果使用 accept mutex，尝试抢锁；抢到就把 accept 事件“延后处理”（`NGX_POST_EVENTS`）；
3. 调用事件模块的 `ngx_process_events()`（在 Linux 上是 `epoll_wait`）；
4. 处理 accept 队列，释放 accept mutex；
5. 过期定时器；
6. 处理普通 posted events。

关键代码（`src/event/ngx_event.c:195`）：

```c
if (ngx_use_accept_mutex) {
    if (ngx_accept_disabled > 0) {
        ngx_accept_disabled--;
    } else {
        if (ngx_trylock_accept_mutex(cycle) == NGX_ERROR)
            return;

        if (ngx_accept_mutex_held)
            flags |= NGX_POST_EVENTS;
        else if (timer == NGX_TIMER_INFINITE ||
                 timer > ngx_accept_mutex_delay)
            timer = ngx_accept_mutex_delay;
    }
}

(void) ngx_process_events(cycle, timer, flags);

ngx_event_process_posted(cycle, &ngx_posted_accept_events);

if (ngx_accept_mutex_held)
    ngx_shmtx_unlock(&ngx_accept_mutex);

ngx_event_expire_timers();
ngx_event_process_posted(cycle, &ngx_posted_events);
```

### 为什么需要 accept mutex

所有 worker 都继承了同一个监听 fd。如果都阻塞在 `epoll_wait`，新连接到达时可能同时被唤醒，只有一个能 `accept` 成功，其他白跑一趟——这就是“惊群”。

nginx 的方案：

- 同一时刻只让一个 worker 持有 accept mutex，由它 accept；
- 其他 worker 不监听 listen fd 的可读事件，或者只等待有限时间；
- accept 到的连接放入该 worker 的 event loop；
- 如果某个 worker 连接数接近上限（`ngx_accept_disabled`），主动少抢锁，把负载让给别人。

现代内核支持 `SO_REUSEPORT` 时，可以让每个 worker 有独立监听 socket，内核做负载均衡，accept mutex 可以关闭。两种方案各有取舍：accept mutex 可移植、连接分配更可控；`SO_REUSEPORT` 少锁竞争，但连接分布由内核哈希决定。

## 4. 代码路径：epoll 只负责“报告就绪”

`ngx_epoll_process_events()` 的核心：

```c
events = epoll_wait(ep, event_list, nevents, timer);
/* EINTR: 若只是 timer alarm，直接返回 */
for (i = 0; i < events; i++) {
    c = event_list[i].data.ptr;
    instance = (uintptr_t)c & 1;
    c = (ngx_connection_t *)((uintptr_t)c & ~1);
    rev = c->read;

    if (c->fd == -1 || rev->instance != instance)
        continue;   /* 本轮中已关闭 fd 的过期事件 */

    if (revents & (EPOLLERR|EPOLLHUP))
        revents |= EPOLLIN|EPOLLOUT;

    if ((revents & EPOLLIN) && rev->active) {
        rev->ready = 1;
        rev->handler(rev);   /* 或 post 到队列 */
    }
    /* EPOLLOUT 同理 */
}
```

几个细节：

- `data.ptr` 指向 `ngx_connection_t`，最低位存 `instance` 计数，用来识别“fd 已关闭又被复用”的 stale event。
- `epoll_wait` 返回的事件只是“就绪通知”，真正的读写由 `rev->handler` 完成；handler 必须把 fd 读到 `EAGAIN`（水平触发）。
- 如果当前持有 accept mutex，事件先 post 到队列，等锁释放后再处理，避免在持锁期间做长耗时工作。
- `EPOLLERR/EPOLLHUP` 时强制标记可读可写，让上层有机会清理连接。

这和教程第 9 章的 `poll` 服务器是同一模型，只是 nginx 把“连接、读事件、写事件、定时器、accept 队列”做成了高度可配置的框架。

## 5. 内存池：为什么不每个请求 malloc

nginx 大量使用 `ngx_pool_t`：

```c
ngx_pool_t *pool = ngx_create_pool(4096, log);
void *p = ngx_palloc(pool, size);
/* 请求结束 */
ngx_destroy_pool(pool);
```

特点：

- 请求/连接生命周期内批量分配，结束时统一释放；
- 小分配从 pool 的当前块切，减少 `malloc/free` 次数；
- 大分配单独 `ngx_palloc_block`/`ngx_palloc_large`；
- 连接池、请求池、配置池分层。

代价：

- 生命周期必须严格匹配，不能把一个请求 pool 的指针带到请求结束之后；
- 长时间存活的缓存不能放请求 pool；
- 内存碎片形态和通用 allocator 不同，需要专门的监控。

这对应教程第 10 章“malloc 内部”和第 13 章“页缓存/内存映射”：高性能服务器往往不是“少调用 malloc”，而是“按生命周期批量管理”。

## 6. 输出与背压

HTTP 响应不是一次 `write` 就完事。nginx 的 output filter chain 生成 `ngx_chain_t`，通过 `ngx_http_write_filter` 写到连接；如果 socket 发送缓冲区满：

- `write` 返回 `EAGAIN`；
- 注册 `EPOLLOUT`（`wev->handler = ngx_http_writer`）；
- 等可写事件再继续发送；
- 同时受 `send_timeout`、`client_max_body_size` 等限制。

这就是“事件驱动 + 输出缓冲 + 背压”。教程第 9 章的 `poll` server 只做了最简单的 echo；nginx 把它扩展成了完整的流式响应状态机。

## 7. 优雅退出

`QUIT` 信号的处理：

1. 设置 `ngx_quit`；
2. worker 关闭监听 socket（不再接新连接）；
3. 关闭空闲连接；
4. 等待活跃请求完成或 `worker_shutdown_timeout` 到期；
5. 所有定时器结束后退出。

`TERM` 则是快速退出。master 负责在 worker 退出后回收，最终自己退出。

这和教程第 4 章“信号 + `sigsuspend`”、第 3 章“waitpid 回收”直接对应。区别是 nginx 把“退出”做成了多阶段状态机，而不是 handler 里直接 `exit`。

## 8. 设计取舍

| 选择 | 好处 | 代价 |
|------|------|------|
| master/worker 多进程 | 隔离、可热重载、可绑定 CPU | 进程间共享状态难，内存开销大 |
| 每 worker 单线程 epoll | 无锁、可预测、缓存友好 | 单 worker 不能利用多核，阻塞操作会拖垮整个 worker |
| 非阻塞 + 状态机 | 高并发、低内存 | 代码复杂，必须处理短读/短写/半关闭 |
| 内存池 | 快、碎片可控 | 生命周期约束强，误用会 use-after-free |
| accept mutex / reuseport | 解决惊群 | 调优复杂，行为依赖内核/配置 |
| 过滤器链 | 模块化（gzip、proxy、SSL） | 调用链长，调试成本高 |

## 9. 自己验证

```sh
# 构建
./auto/configure --with-debug
make -j$(nproc)

# 跑一个最小配置
./objs/nginx -c /path/to/nginx.conf

# 观察
strace -f -e trace=epoll_wait,accept4,recvfrom,sendto ./objs/nginx
perf stat -p <worker-pid>
```

在 `ngx_epoll_process_events`、`ngx_event_accept`、`ngx_http_process_request` 下 gdb 断点，跟踪一个 `GET /`。

## 10. 练习

1. 找到 accept mutex 的初始化和 `ngx_trylock_accept_mutex()`，解释 `ngx_accept_disabled` 的作用。
2. 用 `worker_processes 1` 和 `4` 各跑一次压测，观察 CPU 利用和连接分布。
3. 把 `worker_connections` 调小，观察 `accept` 和新连接行为。
4. 用 `strace` 找一个 `EAGAIN`，说明 nginx 如何注册 `EPOLLOUT`。
5. 阅读 `ngx_http_write_filter`，画出响应数据从 filter 到 socket 的路径。
6. 对比 `SO_REUSEPORT` 和 accept mutex 两种模式，列出优缺点。

---

下一篇：[Redis：单线程 reactor 如何做到高吞吐](02-redis.md)
