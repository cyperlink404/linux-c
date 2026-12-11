# 案例 02 · Redis：单线程 reactor 如何做到高吞吐

> [返回案例目录](README.md)

版本：Redis **8.12.2**（commit `048c952b`）。源码：<https://github.com/redis/redis>。

许可证提醒：Redis 8 采用 RSALv2 / SSPLv1 / AGPLv3 三选一。本文只引用少量源码做分析。

## 1. 先看整体架构

Redis 的核心模型经常被概括成“单线程”，更准确的说法是：

```text
             +--------------------------------------+
             |              main thread             |
             |  ae event loop                       |
             |  command execution (serialized)      |
             |  keyspace / expires / replication    |
             +--------+---------------------+-------+
                      |                     |
          optional I/O threads       fork for RDB/AOF
          socket read/write         background persistence
```

- **命令执行**在主线程序列化，避免数据结构的锁；
- 网络读写、协议解析可以使用 I/O 线程（`io-threads`），但最终命令仍回到主线程；
- RDB/AOF 重写通过 `fork` 子进程完成，利用 COW；
- 集群模式下还有 cluster bus，但单机模型仍是 reactor。

这和教程第 15 章的 `signalfd/timerfd/eventfd + epoll` 很像，只是 Redis 自己实现了一个更完整的 `ae` 事件循环。

关键源码：

- `src/ae.c:367` `aeProcessEvents()`
- `src/ae.c:499` `aeMain()`
- `src/ae_epoll.c:89` `aeApiPoll()`
- `src/networking.c:4036` `readQueryFromClient()`
- `src/networking.c:302` `putClientInPendingWriteQueue()`
- `src/networking.c:3085` `handleClientsWithPendingWrites()`
- `src/server.c:1990` `beforeSleep()`
- `src/server.c:1605` `serverCron()`
- `src/rdb.c:2352` `rdbSaveBackground()`

## 2. 代码路径：ae 事件循环

`aeMain()` 就是一个 while 循环：

```c
void aeMain(aeEventLoop *eventLoop) {
    eventLoop->stop = 0;
    while (!eventLoop->stop) {
        aeProcessEvents(eventLoop, AE_ALL_EVENTS|
                                   AE_CALL_BEFORE_SLEEP|
                                   AE_CALL_AFTER_SLEEP);
    }
}
```

`aeProcessEvents()` 做了几件事：

1. 调用 `beforesleep`（Redis 的 `beforeSleep`）；
2. 计算最近的时间事件，得到 `epoll_wait` 的超时；
3. `aeApiPoll()` → `epoll_wait`；
4. 调用 `aftersleep`；
5. 对每个就绪 fd，先读后写（除非设置 `AE_BARRIER` 反转）；
6. 处理时间事件。

```c
numevents = aeApiPoll(eventLoop, tvp);
for (j = 0; j < numevents; j++) {
    int fd = eventLoop->fired[j].fd;
    aeFileEvent *fe = &eventLoop->events[fd];
    int mask = eventLoop->fired[j].mask;

    if (!invert && fe->mask & mask & AE_READABLE)
        fe->rfileProc(eventLoop, fd, fe->clientData, mask);

    if (fe->mask & mask & AE_WRITABLE)
        fe->wfileProc(eventLoop, fd, fe->clientData, mask);
}
```

`AE_BARRIER` 的设计很有意思：某些场景下，Redis 希望先执行写事件（例如先 fsync），再读请求，避免“先回复客户端，数据还没落盘”。这比简单的“先读后写”更灵活。

## 3. 代码路径：一条命令如何执行

新连接注册读 handler：

```c
connSetReadHandler(conn, readQueryFromClient);
```

`readQueryFromClient()` 的核心：

- 从 socket 读到 `c->querybuf`；
- 处理大参数（`PROTO_MBULK_BIG_ARG`）时尽量让 query buffer 正好容纳一个参数，减少拷贝；
- 调用协议解析，把命令拆成 `argc/argv`；
- 查找命令表（`lookupCommand`），执行 `cmd->proc(c)`；
- 命令执行期间主线程独占 keyspace，不需要加锁。

执行完命令后，回复不是立刻 `write`，而是：

- 小回复放进 `client->buf`（固定缓冲区）；
- 大回复挂到 `client->reply` 链表；
- 把 client 放入 `server.clients_pending_write`；
- 等 `beforeSleep` 统一写。

### 为什么单线程还能快

- 所有数据在内存，命令执行是纯内存操作；
- 没有锁、没有线程上下文切换；
- 事件循环批量处理请求和回复；
- 网络 I/O 可以交给 I/O 线程；
- 数据结构（SDS、dict、listpack、intset）针对内存和 CPU 缓存优化。

代价：

- 一个慢命令（`KEYS *`、大 `SINTERSTORE`、大 key 删除）会阻塞所有客户端；
- 单核主线程限制了纯命令吞吐；
- 复杂命令/脚本会放大延迟。

## 4. 回复与背压：beforeSleep 批量写

`putClientInPendingWriteQueue()` 不立刻安装 `EPOLLOUT`，而是先标记 `CLIENT_PENDING_WRITE`、挂到链表：

```c
c->flags |= CLIENT_PENDING_WRITE;
listLinkNodeHead(server.clients_pending_write, &c->clients_pending_write_node);
```

`beforeSleep()` 调用 `handleClientsWithPendingWrites()`：

```c
if (writeToClient(c,0) == C_ERR) continue;

if (clientHasPendingReplies(c)) {
    installClientWriteHandler(c);
}
```

设计意图：

- 大多数回复很小，直接 `write` 就能完成，不需要经过 epoll 的“可写事件”；
- 只有 socket 发送缓冲区满（`EAGAIN`）时，才注册写 handler，等下次可写；
- 这样避免了“每个请求都注册 EPOLLOUT”的开销。

这就是“先尝试同步写，失败再回到事件循环”的经典优化。对应教程第 9 章的 `poll` echo server：我们在那里是阻塞/直接 send，Redis 把它做成了带缓冲区和写事件的状态机。

### 输出缓冲上限

Redis 有 `client-output-buffer-limit` 配置，按客户端类型（normal/replica/pubsub）限制：

- 超过硬限制：立即关闭客户端；
- 超过软限制并持续一段时间：关闭客户端；
- 防止慢消费者把服务器内存吃光。

这直接对应教程第 9 章“背压”和第 15 章“输出缓冲区满时监听 EPOLLOUT”。Redis 更进一步：它把“客户端太慢”视为可丢弃的连接，而不是无限缓冲。

## 5. 时间事件：serverCron

Redis 的时间事件不是每个定时器一个 timerfd，而是：

- 一个 `aeCreateTimeEvent` 注册 `serverCron`；
- `serverCron` 返回下次执行的毫秒数；
- `aeProcessEvents` 用最近时间事件计算 `epoll_wait` 超时；
- 到点后调用 `serverCron`，它再做主动过期、内存统计、复制、AOF 重写检查等。

`server.hz` 默认 10，即大约每 100ms 一次；客户端多时会动态提高频率（`dynamic_hz`）。

这和教程第 3 章 libwayland 的 timer heap 是不同取舍：

- Redis 只有一个主 cron 定时器，内部用周期计数处理各种任务；
- libwayland 支持任意数量的定时器，用 timerfd + 最小堆。

选择取决于需求：Redis 的任务大多是周期性维护，不需要大量独立定时器；Wayland 的协议超时/动画需要大量独立 deadline。

## 6. fork 持久化：COW 的收益与代价

`rdbSaveBackground()`：

```c
if ((childpid = redisFork(CHILD_TYPE_RDB)) == 0) {
    redisSetProcTitle("redis-rdb-bgsave");
    retval = rdbSave(req, filename, rsi, rdbflags);
    exitFromChild((retval == C_OK) ? 0 : 1, 0);
} else {
    if (childpid == -1) { ... }
    server.rdb_child_type = RDB_CHILD_TYPE_DISK;
}
```

父进程继续服务，子进程遍历 keyspace 写 RDB。`fork` 的 COW 让父子共享只读页，只有父进程写入的页才复制。

代价：

- 写入量越大，COW 复制的页越多，内存峰值可能接近 2 倍；
- fork 本身要复制页表，keyspace 很大时有延迟尖刺；
- 子进程写盘慢会延长 COW 窗口；
- 不能同时跑多个 RDB/AOF 子进程（`hasActiveChildProcess()` 会拒绝）。

这对应教程第 3 章“fork 与 COW”和第 14 章“进程隔离”。Redis 用 fork 换来了“持久化不影响主线程”，但不是零成本。

## 7. 设计取舍

| 选择 | 好处 | 代价 |
|------|------|------|
| 单线程命令执行 | 无锁、数据结构简单、缓存友好 | 慢命令阻塞全局，单核上限 |
| 可选 I/O 线程 | 网络读写并行 | 命令仍串行，线程间交接有成本 |
| beforeSleep 批量写 | 减少 epoll 注册/系统调用 | 需要 pending write 队列和状态管理 |
| 输出缓冲上限 | 保护内存 | 慢客户端会被断开 |
| fork 持久化 | 主线程不停服 | COW 内存/延迟尖刺 |
| 周期 cron | 实现简单 | 精度受 hz 限制 |

## 8. 自己验证

```sh
git clone --branch 8.12.2 --depth 1 https://github.com/redis/redis.git
cd redis && make -j$(nproc)

src/redis-server --port 6379 --save "" --appendonly no
src/redis-cli -p 6379 set hello world
src/redis-cli -p 6379 get hello
```

观察：

```sh
strace -f -e trace=epoll_wait,read,write,accept4 src/redis-server ...
perf stat -p <redis-pid>
```

用 `CLIENT LIST` 看 `omem`（输出缓冲）和 `cmd`；用 `CONFIG SET client-output-buffer-limit` 调整限制。

## 9. 练习

1. 跟踪一次 `SET`：从 `readQueryFromClient` 到 `setCommand` 到 `addReply`，列出调用链。
2. 把 `io-threads` 设为 1 和 4，压测并观察 CPU/延迟。
3. 用 `redis-cli --bigkeys` 或 `DEBUG SLEEP` 观察慢命令对其它客户端的影响。
4. 配置 `client-output-buffer-limit normal 1mb 0 0`，用慢消费者触发断连。
5. 触发一次 `BGSAVE`，观察 `/proc/<pid>/status` 的 `RssAnon` 和 COW。
6. 对比 Redis 的 `ae` 和教程第 15 章的 epoll server：定时器、写事件、beforeSleep 各有什么不同？

---

下一篇：[SQLite：页缓存、journal 与 WAL](03-sqlite.md)
