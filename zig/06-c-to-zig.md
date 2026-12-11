# 第 6 章 · C 与 Zig 系统编程对照

> [← 上一章](05-network.md) · [返回 Zig 目录](README.md)

这篇不是新 API 教程，而是一张迁移表：把 C 篇里的概念映射到 Zig 0.17 的写法。

## 1. 入口与构建

| C | Zig |
|---|-----|
| `int main(int argc, char **argv)` | `pub fn main(init: std.process.Init) !void` |
| `Makefile` / CMake | `build.zig` |
| `gcc -Wall -Wextra` | `zig build`（默认安全模式） |
| `-fsanitize=address` | `Debug`/`ReleaseSafe` 的边界检查、`std.heap` 调试分配器 |
| `#include <...>` | `@import("std")` / `@cImport` |
| 宏 | `comptime`、`inline fn` |

## 2. 文件描述符与文件

| C | Zig |
|---|-----|
| `int fd` | `std.Io.File`（包装 handle） |
| `open/close` | `Dir.openFile` / `File.close(io)` |
| `read/write` | `File.Reader` / `File.Writer` / `File.writeStreamingAll` |
| `stat/fstat` | `File.stat(io)` |
| `mmap` | `File.MemoryMap` 或 `std.posix.mmap` |
| `errno` | error union |
| `O_CLOEXEC` | `File.OpenOptions` / 标准库默认处理 |

注意：Zig 的 `File` 不是“自动缓冲”的 `FILE *`。Reader/Writer 才带缓冲区；裸 `File` 更接近 fd。

## 3. 内存

| C | Zig |
|---|-----|
| `malloc/free` | `allocator.alloc/free` |
| `calloc` | `allocator.alloc` + `@memset`，或 `allocator.create` |
| `realloc` | `allocator.realloc` |
| `char *` + `strlen` | `[]const u8` 切片 |
| `NULL` | `null` + optional `?T` |
| 手动初始化 | `undefined`、`std.mem.zeroes` |

Zig 的切片带长度，不会再出现“忘记 `strlen`”或“缓冲区长度传错”的问题；但切片不保证以 `\0` 结尾。需要 C 字符串时用 `allocator.dupeZ` 或 `std.fmt.allocPrintZ`。

## 4. 进程

| C | Zig |
|---|-----|
| `fork` | `std.process.spawn` 内部封装 |
| `execvp` | `std.process.spawn(io, .{ .argv = ... })` |
| `waitpid` | `Child.wait(io)` |
| `WIFEXITED/WEXITSTATUS` | `Term.exited` / `.signal` |
| `dup2` + 手动管道 | `StdIo.pipe` / `.file` |
| `system` | 不推荐；用 `spawn` + argv |

需要精细控制（进程组、uid/gid、cwd、额外 fd）时，`SpawnOptions` 提供了字段；再底层可以用 `std.os.linux.fork/execve`，但通常没必要。

## 5. 信号

| C | Zig |
|---|-----|
| `struct sigaction` | `std.posix.Sigaction` |
| `sigaction()` | `std.posix.sigaction()` |
| `sigprocmask` | `std.posix.sigprocmask` |
| `pause` | `std.os.linux.pause()` |
| `volatile sig_atomic_t` | `std.atomic.Value(bool)` |
| `signalfd` | `std.posix.signalfd` |

信号 handler 仍然只能调用 async-signal-safe 函数。Zig 不会替你检查这一点；`std.Io` 的函数在 handler 里通常都不安全。

## 6. 线程

| C | Zig |
|---|-----|
| `pthread_create` | `std.Thread.spawn` |
| `pthread_join` | `Thread.join` |
| `pthread_mutex_t` | `std.Io.Mutex`（需要 `io`） |
| `pthread_cond_t` | `std.Io.Condition`（需要 `io`） |
| `pthread_rwlock_t` | `std.Io.RwLock` |
| `atomic_*` | `std.atomic.Value` |
| `_Thread_local` | `threadlocal var` |

Zig 0.17 把 futex 等待抽象进 `Io`，所以锁/条件变量都多一个 `io` 参数。这不是多余：它允许同一个数据结构在不同 I/O 运行时下工作。

## 7. 网络

| C | Zig |
|---|-----|
| `socket/bind/listen` | `IpAddress.listen(io, ...)` |
| `accept` | `Server.accept(io)` |
| `connect` | `IpAddress.connect(io, .{ .mode = .stream })` |
| `recv/send` | `Stream.read` / `Stream.Writer` |
| `getaddrinfo` | `IpAddress.parse` / `resolve` |
| `poll/epoll` | `std.posix.poll` / `std.os.linux.epoll_*` |
| `close` | `Stream.close(io)` |

TCP 仍然是字节流：`read` 可能短读，`write` 可能短写。Zig 的 `Writer.writeAll` 处理短写，但协议边界仍要自己定义。

## 8. C 互操作

Zig 可以直接调用 C：

```zig
const c = @cImport({
    @cInclude("unistd.h");
});

pub fn main() !void {
    _ = c.write(1, "hello from libc\n", 16);
}
```

构建时链接 libc：

```zig
exe.linkLibC();
```

或者用 `zig build-exe file.zig -lc`。

适合互操作的场景：

- 调用现有 C 库（OpenSSL、libcurl、Wayland）；
- 复用已有头文件；
- 逐步迁移：C 库 + Zig 新代码。

注意事项：

- C 宏、可变参数、位域在 Zig 里可能需要手写包装；
- C 的 `errno` 不会自动变成 Zig error；
- 头文件里的 `#define` 常量有时会变成 `c.MACRO`，有时无法导入，需要手写；
- 结构体布局/对齐要一致，必要时用 `extern struct`。

## 9. 常见迁移坑

| 坑 | 建议 |
|----|------|
| 以为 `std.Io.File` 自带缓冲 | 需要 `reader/writer` 才有缓冲 |
| 用 `readSliceShort` 读 socket | 用 `Stream.read`，避免等满缓冲区 |
| 忘记 `flush` | Writer 缓冲不会自动发送 |
| 忘记 `defer close` | 文件/连接泄漏 |
| 跨线程用普通 `var` | 用 atomic 或 Mutex |
| 把 `init.gpa` 分配的数据永久保存 | 用 arena 或明确生命周期 |
| 锁/条件变量不传 `io` | Zig 0.17 的 API 需要 |
| 直接依赖 `std.posix.Stat` | Linux 上用 `File.stat`/`statx` |
| 用旧版 Zig 教程代码 | 本篇锁 0.17.1，注意 API 变化 |

## 10. 继续学习

- 读 `std/Io/File.zig`、`std/Io/net.zig`，理解 0.17 的 I/O 抽象；
- 读 `std/process/Child.zig`，看 spawn/wait 的实现；
- 用 `zig build test` 给示例加单元测试；
- 把 C 篇的迷你 shell 用 Zig 重写：解析、`spawn`、管道、`wait`；
- 尝试 `std.Io` 的 `async`/`concurrent`，写并发 echo server。

Zig 的优势不是“语法更酷”，而是把资源所有权、错误、分配和 I/O 都摆在类型系统里。习惯这些显式参数后，系统代码的边界会比 C 更清楚。
