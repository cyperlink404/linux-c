# 第 1 章 · Zig 系统编程基础

> [返回 Zig 目录](README.md) · [下一章：文件 I/O →](02-file-io.md)

本章代码：[`examples/src/hello.zig`](examples/src/hello.zig)；构建脚本：[`examples/build.zig`](examples/build.zig)。

## 先看代码

```zig
const std = @import("std");

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);

    const stdout = std.Io.File.stdout();
    try stdout.writeStreamingAll(io, "hello, Zig system programming!\n");

    for (args, 0..) |arg, i| {
        var buf: [256]u8 = undefined;
        const line = try std.fmt.bufPrint(&buf, "argv[{d}] = {s}\n", .{ i, arg });
        try stdout.writeStreamingAll(io, line);
    }
}
```

## 逐段解析

### 1. `main` 的参数变了

Zig 0.17 的入口是：

```zig
pub fn main(init: std.process.Init) !void
```

`init` 提供：

| 字段 | 用途 |
|------|------|
| `init.io` | I/O 上下文，所有文件/网络/线程同步操作都要传它 |
| `init.gpa` | 通用分配器，适合临时分配 |
| `init.arena` | 进程生命周期 arena，退出时统一释放 |
| `init.minimal.args` | 命令行参数 |
| `init.environ_map` | 环境变量 map |

你仍然可以写 `pub fn main() !void`，但那样就没有自动初始化的 `Io`，需要自己构造 `std.Io.Threaded`。新手直接用 `Init` 最简单。

### 2. `std.Io`：I/O 必须显式传入

Zig 0.17 把 I/O 抽象成 `std.Io`：

```zig
const stdout = std.Io.File.stdout();
try stdout.writeStreamingAll(io, "hello\n");
```

`Io` 不是文件描述符，而是“执行 I/O 的实现”：

- 普通程序用 `init.io`，默认是 `Io.Threaded`；
- 可以换成 `io_uring`、测试用 mock I/O、单线程运行时；
- 所有 `File.Reader`/`Writer`、`Mutex`、`Condition`、`net.Stream` 都接受 `io`。

这种设计把“怎么执行 I/O”和“对什么执行 I/O”分开。代价是每个调用都要多传一个参数。

### 3. 参数与 arena

```zig
const arena = init.arena.allocator();
const args = try init.minimal.args.toSlice(arena);
```

`toSlice` 返回 `[]const [:0]const u8`（带 sentinel 的字符串切片）。`arena` 会在进程退出时统一释放，所以参数这种“活到进程结束”的数据非常适合放进去。

如果只是临时字符串，用 `init.gpa` 并在作用域结束 `defer` 释放；不要用 `init.gpa` 分配永久数据然后忘记释放。

### 4. 错误是值，不是全局 errno

C：

```c
int fd = open(path, O_RDONLY);
if (fd == -1) { /* errno */ }
```

Zig：

```zig
const file = std.Io.Dir.cwd().openFile(io, path, .{}) catch |err| {
    std.debug.print("open {s}: {t}\n", .{ path, err });
    return err;
};
defer file.close(io);
```

- `!T` 表示“返回值 T 或错误”；
- `try` 遇到错误立即返回当前函数；
- `catch |err|` 显式处理；
- `errdefer` 只在函数因错误返回时执行；
- `defer` 在作用域退出时执行，多个 `defer` 按 LIFO 顺序。

`defer file.close(io)` 紧跟在 `open` 后面，清理路径和资源获取点相邻，读者一眼就能看到。

### 5. allocator：没有隐藏的 malloc

Zig 标准库不默认分配堆内存。需要堆时，显式传入 allocator：

```zig
const buf = try allocator.alloc(u8, 4096);
defer allocator.free(buf);
```

常见 allocator：

| allocator | 用途 |
|-----------|------|
| `init.gpa` | 通用、线程安全，适合长生命周期/临时分配 |
| `init.arena.allocator()` | 批量分配，统一释放 |
| `std.heap.page_allocator` | 直接向内核要页，适合大块/底层 |
| `std.heap.GeneralPurposeAllocator` | 自己构造时可用，带泄漏检测 |

Zig 的 `std.ArrayList` 等容器都要求显式传 allocator，这是和 C++ `std::vector` 最大的区别之一。

### 6. build.zig：构建也是 Zig

`examples/build.zig`：

```zig
const std = @import("std");

const names = [_][]const u8{ "hello", "cat", "copy", "stat", ... };

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    for (names) |name| {
        const exe = b.addExecutable(.{
            .name = name,
            .root_module = b.createModule(.{
                .root_source_file = b.path(b.fmt("src/{s}.zig", .{name})),
                .target = target,
                .optimize = optimize,
            }),
        });
        b.installArtifact(exe);
    }
}
```

运行：

```sh
cd zig/examples
zig build
./zig-out/bin/hello
```

`zig build -Doptimize=ReleaseSafe` 可以切换优化模式；`zig build -Dtarget=x86_64-linux-gnu` 可以交叉编译。

## 与 C 的第一个对比

| C | Zig |
|---|-----|
| `int main(int argc, char **argv)` | `pub fn main(init: std.process.Init) !void` |
| `printf`/`write` | `std.Io.File.stdout().writeStreamingAll(io, ...)` |
| `errno` | `error` union |
| `malloc/free` | allocator + `defer` |
| `Makefile`/CMake | `build.zig` |
| 预处理宏 | `comptime` |

## 练习

1. 修改 `hello.zig`，只打印参数个数和程序名，不打印每个参数。
2. 用 `init.gpa` 分配一个字符串，打印后 `defer` 释放。
3. 把 `hello.zig` 改成 `pub fn main() !void`，自己构造 `std.Io.Threaded`，观察需要多写哪些代码。
4. 在 `build.zig` 里增加一个 `run` step，运行 `hello`。
5. 用 `zig build -Doptimize=ReleaseFast` 和 `Debug` 各构建一次，比较二进制大小。

---

下一章：用 `std.Io.File` 实现 `cat`、`cp` 和 `stat`，并理解 Zig 的 Reader/Writer 缓冲区模型。
