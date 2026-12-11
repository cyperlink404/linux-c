# 第 3 章 · 进程与信号

> [← 上一章](02-file-io.md) · [返回 Zig 目录](README.md) · [下一章：线程 →](04-threads.md)

本章代码：[`process.zig`](examples/src/process.zig)、[`pipeline.zig`](examples/src/pipeline.zig)、[`signals.zig`](examples/src/signals.zig)。

## 先看代码：启动子进程

```zig
var child = try std.process.spawn(io, .{
    .argv = argv_list.items,
    .stdin = .inherit,
    .stdout = .inherit,
    .stderr = .inherit,
});

const term = try child.wait(io);
switch (term) {
    .exited => |code| std.debug.print("child exited with code {d}\n", .{code}),
    .signal => |sig| std.debug.print("child killed by {t}\n", .{sig}),
    .stopped => |sig| std.debug.print("child stopped by {t}\n", .{sig}),
    .unknown => |code| std.debug.print("child ended with status {d}\n", .{code}),
}
```

## 逐段解析

### 1. `std.process.spawn` 封装了 fork/exec/环境

`std.process.spawn(io, options)` 会：

- 解析 `argv[0]`（可以查 `PATH`，也可以指定绝对路径）；
- fork 子进程；
- 在子进程里 dup 标准输入/输出/错误、设置 cwd/uid/gid 等；
- exec 目标程序；
- 返回一个 `std.process.Child`。

它比手写 `fork + exec + dup2` 安全得多，尤其是：

- 自动处理 `O_CLOEXEC`；
- 自动关闭无关 fd（取决于运行时的实现）；
- 子进程 exec 失败时，错误会传回父进程；
- `wait` 会回收子进程，避免僵尸。

`argv` 是字符串切片数组。Zig 0.17 的参数类型是 `[]const [:0]const u8`，需要转换成 `[]const []const u8` 时会遇到 sentinel 类型差异；示例中先把参数 append 到 `ArrayList([]const u8)`，再传 `argv_list.items`，这是最省事的写法。

### 2. `Term` 解析退出状态

`Child.wait(io)` 返回 `Term` union：

```zig
switch (term) {
    .exited => |code| ...,  // 正常退出码
    .signal => |sig| ...,   // 被信号杀死
    .stopped => |sig| ...,  // 被停止（需要 WUNTRACED）
    .unknown => |status| ...,
}
```

`Child.Term` 的 `success()` 可以判断是否 `exited(0)`。和 C 的 `WIFEXITED/WEXITSTATUS` 相比，Zig 用类型系统直接区分了四种情况，不需要手动位运算。

### 3. 捕获 stdout：先读管道，再 wait

`pipeline.zig`：

```zig
var child = try std.process.spawn(io, .{
    .argv = &.{ "sh", "-c", "printf 'one\\ntwo\\nthree\\n'" },
    .stdout = .pipe,
});

var pipe = child.stdout.?;
var reader_buffer: [1024]u8 = undefined;
var reader = pipe.reader(io, &reader_buffer);

var buffer: [1024]u8 = undefined;
while (true) {
    const n = try reader.interface.readSliceShort(&buffer);
    if (n == 0) break;
    try stdout.writeStreamingAll(io, buffer[0..n]);
}

const term = try child.wait(io);
```

顺序很重要：

- `.stdout = .pipe` 创建管道；
- `child.stdout` 是父进程的读端；
- 先读管道，再 `wait`，避免子进程输出太多把管道写满而阻塞；
- 管道 EOF 后再 `wait` 回收子进程。

如果输出很小，也可以先 `wait` 再读，但不推荐养成这个习惯。

### 4. 为什么还需要 `fork/exec` 的知识

`std.process.spawn` 是推荐接口，但读源码/排查问题时仍然需要知道它背后是 `fork` + `execve`：

- 子进程从父进程复制地址空间（COW）；
- exec 替换代码段，fd 默认保留（除非 CLOEXEC）；
- 父进程必须 wait，否则僵尸；
- 信号处置和进程组会影响子进程。

Zig 没有隐藏这些系统调用，只是把常见组合封装得更安全。

## 先看代码：信号

```zig
var stop = std.atomic.Value(bool).init(false);

fn onSignal(sig: std.posix.SIG) callconv(.c) void {
    _ = sig;
    stop.store(true, .monotonic);
    _ = std.os.linux.write(
        std.posix.STDOUT_FILENO,
        "caught signal, stopping\n",
        24,
    );
}

pub fn main(init: std.process.Init) !void {
    var sa = std.posix.Sigaction{
        .handler = .{ .handler = onSignal },
        .mask = std.posix.sigemptyset(),
        .flags = 0,
    };
    std.posix.sigaction(.INT, &sa, null);
    std.posix.sigaction(.TERM, &sa, null);

    while (!stop.load(.monotonic)) {
        _ = std.os.linux.pause();
    }
}
```

### 5. `sigaction` 的直接映射

Zig 的 `std.posix.Sigaction` 和 C 的 `struct sigaction` 对应：

```zig
var sa = std.posix.Sigaction{
    .handler = .{ .handler = onSignal },
    .mask = std.posix.sigemptyset(),
    .flags = 0,
};
std.posix.sigaction(.INT, &sa, null);
```

- `.handler` 是 union，既可以放简单 handler，也可以放 `SA_SIGINFO` 风格的三参数 handler；
- `.mask` 是 handler 执行期间额外屏蔽的信号；
- `.flags` 可取 `SA_RESTART` 等；
- `std.posix.sigaction` 失败会 `panic`/abort（因为 POSIX 规定它不该失败），不是返回 error。

### 6. handler 里只做最小工作

信号处理器仍然只能调用 async-signal-safe 函数。示例做了两件事：

1. `std.atomic.Value(bool).store(..., .monotonic)` 设置停止标志；
2. `std.os.linux.write` 写固定字符串。

不要在这里 `std.debug.print`、分配内存、加 `std.Io.Mutex`、调用 `std.Io`。`std.os.linux.write` 是直接系统调用，安全；`std.atomic` 的 bool 操作在目标平台是原子的。

`std.os.linux.pause()` 让主线程睡眠，直到信号到达。真实程序通常用 `signalfd` 或 `epoll` 统一事件循环，避免信号中断带来的复杂性；Zig 的 `std.posix.signalfd` 也存在，可以配合 `std.posix.poll` 使用。

## 运行

```sh
cd zig/examples
zig build

./zig-out/bin/process                 # 默认 ls -l /
./zig-out/bin/process uname -a
./zig-out/bin/pipeline

./zig-out/bin/signals &
kill -INT $!
```

## 练习

1. 写一个 `timeout` 包装器：启动子进程，等待 N 秒，超时后 `kill`（提示：`std.process.Child.kill(io)`，或起一个定时线程）。
2. 修改 `pipeline.zig`，同时捕获 stdout 和 stderr，并分别打印。
3. 用 `sigaction` 捕获 `SIGCHLD`，在 handler 里只设置标志，主循环 `waitpid` 回收。
4. 用 `std.posix.signalfd` + `std.posix.poll` 重写 `signals.zig`。
5. 解释为什么 `std.process.Child.wait` 必须在读取完管道之后调用，或者为什么需要并发读取。

---

下一章：`std.Thread`、`std.Io.Mutex` 和条件变量。Zig 0.17 的锁为什么需要 `Io`？生产者/消费者怎么写？
