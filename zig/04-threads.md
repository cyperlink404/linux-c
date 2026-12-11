# 第 4 章 · 线程与同步

> [← 上一章](03-process-signals.md) · [返回 Zig 目录](README.md) · [下一章：Socket 与 echo server →](05-network.md)

本章代码：[`threads.zig`](examples/src/threads.zig)。

## 先看代码

```zig
const Queue = struct {
    mutex: std.Io.Mutex = .init,
    not_empty: std.Io.Condition = .init,
    not_full: std.Io.Condition = .init,
    buffer: [4]u64 = undefined,
    head: usize = 0,
    tail: usize = 0,
    count: usize = 0,
    sum: u64 = 0,
};

fn push(io: std.Io, queue: *Queue, value: u64) void {
    queue.mutex.lock(io) catch return;
    while (queue.count == queue.buffer.len) {
        queue.not_full.wait(io, &queue.mutex) catch {
            queue.mutex.unlock(io);
            return;
        };
    }

    queue.buffer[queue.tail] = value;
    queue.tail = (queue.tail + 1) % queue.buffer.len;
    queue.count += 1;
    queue.not_empty.signal(io);
    queue.mutex.unlock(io);
}
```

## 逐段解析

### 1. `std.Thread.spawn` 创建线程

```zig
const producer_thread = try std.Thread.spawn(.{}, producer, .{ io, &queue });
const consumer_thread = try std.Thread.spawn(.{}, consumer, .{ io, &queue });

producer_thread.join();
consumer_thread.join();
```

- 第一个参数是 `SpawnConfig`（栈大小、名称等），默认 `{}`；
- 第二个参数是函数，第三个是参数元组；
- 线程函数返回 `void`（不能直接返回 error）；
- `join()` 等待线程结束并释放资源；
- 不 `join` 也不 `detach` 会泄漏线程资源。

`std.Thread` 在 Linux 上最终会走 `clone`。Zig 没有隐藏线程创建，只是把 pthread/clone 的细节封装在 `std.Thread` 里。

### 2. 为什么 Mutex 需要 `io`

Zig 0.17 的 `std.Io.Mutex`：

```zig
queue.mutex.lock(io);
...
queue.mutex.unlock(io);
```

锁的实现使用 futex；当锁竞争时，需要让当前线程睡眠/唤醒。Zig 把“如何睡眠/唤醒”抽象进 `Io`，所以 `lock/unlock` 都接受 `io`。

这意味着：

- `io` 可以安全复制、跨线程传递；
- 你可以用不同的 `Io` 实现（例如测试 mock、io_uring）改变等待方式；
- 但调用锁的代码必须能拿到 `io`。

`lock` 返回 `Cancelable!void`，因为等待锁可能被取消。简单程序可以 `catch return`，但生产代码应处理 `error.Canceled`。

### 3. 条件变量必须配合互斥锁

```zig
queue.mutex.lock(io);
while (queue.count == queue.buffer.len) {
    queue.not_full.wait(io, &queue.mutex);
}
/* 修改共享状态 */
queue.not_empty.signal(io);
queue.mutex.unlock(io);
```

`Condition.wait(io, &mutex)` 会：

1. 原子地释放 mutex；
2. 睡眠等待 signal/broadcast；
3. 被唤醒后重新加锁；
4. 返回（可能虚假唤醒）。

因此条件判断必须放在 `while` 循环里，不能写 `if`。

### 4. 有界缓冲区示例

- 容量 4；
- 生产者 push 1000 次；
- 消费者 pop 1000 次；
- 队列满时生产者在 `not_full` 上等待；
- 队列空时消费者在 `not_empty` 上等待；
- 每次修改后 signal 对方。

最终 `sum = 0 + 1 + ... + 999 = 499500`，可以验证没有丢数据/重复消费。

### 5. 原子变量与内存序

如果只是“停止标志”，不需要 Mutex：

```zig
var stop = std.atomic.Value(bool).init(false);

stop.store(true, .monotonic);       // 一个线程写
while (!stop.load(.monotonic)) { }  // 另一个线程读
```

常用内存序：

| 内存序 | 语义 |
|--------|------|
| `.monotonic` | 原子但无同步，适合计数器/标志 |
| `.acquire` | 读之后的访问不能重排到读之前 |
| `.release` | 写之前的访问不能重排到写之后 |
| `.acq_rel` | acquire + release |
| `.seq_cst` | 全局顺序一致，最强也最慢 |

Zig 的原子 API 和 C11 `stdatomic.h` 类似。不要把普通 `var` 当跨线程标志——编译器优化和 CPU 重排都可能让你“看不到”。

### 6. 线程栈与资源

每个线程有独立栈，默认大小由 `std.Thread.SpawnConfig.default_stack_size` 决定。线程里的大局部数组会占栈；需要大缓冲区时用 allocator 分配。

线程函数的参数通常是指针：

```zig
fn worker(io: std.Io, shared: *Shared) void
```

必须保证 `shared` 活到线程结束。示例里 `queue` 在 `main` 栈上，`join` 之后才离开作用域，所以安全。

## 运行

```sh
cd zig/examples
zig build
./zig-out/bin/threads
# sum=499500
```

用 `ReleaseSafe` 构建再跑：

```sh
zig build -Doptimize=ReleaseSafe
```

## 练习

1. 把生产者改成 2 个、消费者改成 2 个，验证 `sum` 仍然正确。
2. 用 `std.atomic.Value(u64)` 实现无锁计数器，和 Mutex 版本比较性能。
3. 给队列加 `close()`：生产者结束后设置 `done`，消费者在队列空且 done 时退出。
4. 用 `std.Io.Condition.broadcast(io)` 替代 `signal`，观察行为和性能差异。
5. 解释：为什么 `wait` 必须在 `while` 里，`if` 会导致什么问题？
6. 用 `std.Thread.setName` 给线程命名，在 `ps -L` 中查看。

---

下一章：用 `std.Io.net` 写 TCP echo server/client，并处理“socket 不能按文件方式读满缓冲区”的细节。
