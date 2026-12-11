# 第 2 章 · 文件 I/O：File、Reader 与 Writer

> [← 上一章](01-basics.md) · [返回 Zig 目录](README.md) · [下一章：进程与信号 →](03-process-signals.md)

本章代码：[`cat.zig`](examples/src/cat.zig)、[`copy.zig`](examples/src/copy.zig)、[`stat.zig`](examples/src/stat.zig)。

## 先看代码：cat

```zig
var file = try std.Io.Dir.cwd().openFile(io, args[1], .{});
defer file.close(io);

var reader_buffer: [4096]u8 = undefined;
var reader = file.reader(io, &reader_buffer);

var buffer: [4096]u8 = undefined;
const stdout = std.Io.File.stdout();
while (true) {
    const n = try reader.interface.readSliceShort(&buffer);
    if (n == 0)
        break;
    try stdout.writeStreamingAll(io, buffer[0..n]);
}
```

## 逐段解析

### 1. `File` 是句柄 + 模式

`std.Io.File` 包装一个 fd（POSIX 上就是 `std.posix.fd_t`），并记录是否非阻塞。打开方式：

```zig
const cwd = std.Io.Dir.cwd();

var file = try cwd.openFile(io, path, .{});          // 只读打开，不创建
var out = try cwd.createFile(io, path, .{});         // 创建/截断，默认可写
```

常用选项：

```zig
.{ .mode = .read_only }
.{ .mode = .write_only }
.{ .mode = .read_write }
.{ .truncate = false }
.{ .exclusive = true }
```

`openFile` 不会创建文件；`createFile` 会创建，默认截断。需要“不存在才创建”时用 `.exclusive = true`。

`defer file.close(io)` 保证作用域退出时关闭。多个 `defer` 按 LIFO 执行，所以先打开的后关闭。

### 2. Reader 需要一个缓冲区

```zig
var reader_buffer: [4096]u8 = undefined;
var reader = file.reader(io, &reader_buffer);
```

`File.reader()` 返回一个 `File.Reader`，内部有：

- 文件位置；
- 内部缓冲；
- 读写模式（positional/streaming）；
- 一个 `Io.Reader` 接口。

`reader.interface` 是通用的 `std.Io.Reader`，可以调用：

```zig
const n = try reader.interface.readSliceShort(&buffer);
```

`readSliceShort` 的语义：

- 返回实际读到的字节数；
- 返回 0 表示 EOF；
- 可能小于 `buffer.len`，不一定是 EOF；
- 对**文件**来说，它会尽量填满缓冲区，直到 EOF 或读满。

### 3. 为什么文件可以 `readSliceShort`，socket 不行

`readSliceShort` 的目标是“填充整个 buffer，除非流结束”。对普通文件，文件有明确 EOF，所以最终会返回；对 socket，连接可能一直开着，数据却只有 9 字节，它会继续阻塞等待第 10 个字节。

所以第 5 章的 socket 代码使用更低层的：

```zig
var iovec = [_][]u8{&data};
const n = try stream.read(io, &iovec);
```

`Stream.read` 返回“当前可读到的字节数”，不会为了填满缓冲区而等待。**文件用 Reader，socket 用 Stream.read**，这是本篇最重要的区别之一。

### 4. copy：两个方向都用 streaming

```zig
var src = try cwd.openFile(io, args[1], .{});
defer src.close(io);

var dst = try cwd.createFile(io, args[2], .{});
defer dst.close(io);

var reader_buffer: [64 * 1024]u8 = undefined;
var reader = src.reader(io, &reader_buffer);
var buffer: [64 * 1024]u8 = undefined;

while (true) {
    const n = try reader.interface.readSliceShort(&buffer);
    if (n == 0)
        break;
    try dst.writeStreamingAll(io, buffer[0..n]);
}
```

`writeStreamingAll` 会循环调用底层写，直到全部写出。对普通文件通常一次就完成，但接口保证短写也能正确处理。

### 5. stat：元数据

```zig
var file = try cwd.openFile(io, path, .{});
defer file.close(io);

const st = try file.stat(io);
std.debug.print("size={d} kind={s} mode=0{o}\n", .{
    st.size,
    @tagName(st.kind),
    st.permissions.toMode(),
});
```

`File.stat(io)` 返回 `Io.File.Stat`，包括：

- `size`；
- `kind`（file/directory/sym_link/...）；
- `nlink`；
- `permissions`；
- `atime`/`mtime`/`ctime`；
- `block_size`。

Zig 0.17 的 `std.posix.Stat` 在 Linux 上是 `void`（避免跨 libc 的 struct 布局问题），所以优先用 `File.stat` 或 `statx`，不要直接依赖 `std.posix.Stat`。

### 6. 错误处理与 `errdefer`

如果打开两个文件，第二个失败时要关闭第一个：

```zig
var src = try cwd.openFile(io, src_path, .{});
defer src.close(io);

var dst = try cwd.createFile(io, dst_path, .{});
errdefer dst.close(io);   // 只在后续步骤出错时执行
defer dst.close(io);
```

实际上 `defer dst.close(io)` 在出错返回时也会执行，所以 `errdefer` 更多用于“只在错误路径做额外清理”的场景。不要对同一个资源同时写 `errdefer` 和 `defer` 的重复关闭逻辑；close 应当幂等或只登记一次。

## 运行

```sh
cd zig/examples
zig build
./zig-out/bin/cat ../README.md
./zig-out/bin/copy ../README.md /tmp/zig-copy.md
cmp ../README.md /tmp/zig-copy.md && echo same
./zig-out/bin/stat ../README.md
```

## 练习

1. 给 `cat` 加 `-n` 行号选项。
2. 实现 `tail -n N`：用 `File.reader` 或 `File.seek`，注意不足一个缓冲区的情况。
3. 用 `createFile(.{ .exclusive = true })` 实现“不覆盖已有文件”的复制。
4. 用 `std.Io.Dir.cwd().openDir()` 遍历目录，打印文件类型（提示：查 `std.Io.Dir` 的 API）。
5. 比较 `readSliceShort` 和 `Stream.read` 在 socket 上的行为。

---

下一章：`std.process.Child` 创建子进程、捕获 stdout、等待退出状态，以及 `sigaction` 处理信号。
