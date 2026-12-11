# 第 5 章 · Socket 与 TCP echo server

> [← 上一章](04-threads.md) · [返回 Zig 目录](README.md) · [下一章：C 与 Zig 对照 →](06-c-to-zig.md)

本章代码：[`echo_server.zig`](examples/src/echo_server.zig)、[`echo_client.zig`](examples/src/echo_client.zig)。

## 先看代码：server

```zig
const address = try std.Io.net.IpAddress.parse("127.0.0.1", port);
var server = try address.listen(io, .{ .reuse_address = true });
defer server.deinit(io);

while (true) {
    var stream = try server.accept(io);
    defer stream.close(io);

    var writer_buffer: [4096]u8 = undefined;
    var writer = stream.writer(io, &writer_buffer);

    while (true) {
        var data: [4096]u8 = undefined;
        var iovec = [_][]u8{&data};
        const n = try stream.read(io, &iovec);
        if (n == 0)
            break;
        try writer.interface.writeAll(data[0..n]);
        try writer.interface.flush();
    }
}
```

## 逐段解析

### 1. `std.Io.net` 是新的网络抽象

Zig 0.17 把 socket 放进了 `std.Io.net`，而不是旧的 `std.net`：

```zig
const IpAddress = std.Io.net.IpAddress;

const address = try IpAddress.parse("127.0.0.1", 9000);
var server = try address.listen(io, .{ .reuse_address = true });
```

`listen` 返回 `std.Io.net.Server`，`accept` 返回 `Stream`。`Stream` 包装一个 socket handle，并提供：

- `stream.read(io, iovec)`；
- `stream.writer(io, buffer)`；
- `stream.close(io)`；
- `stream.shutdown(io, how)`。

和 C 的 `socket/bind/listen/accept` 一一对应，但地址解析、错误处理、CLOEXEC 等细节由标准库处理。

### 2. 为什么用 `stream.read` 而不是 `File.Reader`

第 2 章说 `readSliceShort` 会尽量填满缓冲区，直到 EOF。对 socket：

- 客户端可能只发 9 字节，然后等待响应；
- `readSliceShort` 会阻塞等待第 10 字节，导致死锁。

所以 server/client 都用底层的：

```zig
var iovec = [_][]u8{&data};
const n = try stream.read(io, &iovec);
```

`Stream.read` 返回当前可读到的字节数，最多填满 iovec。它对应 C 的 `recv`。

### 3. Writer 需要 flush

```zig
var writer_buffer: [4096]u8 = undefined;
var writer = stream.writer(io, &writer_buffer);

try writer.interface.writeAll(data[0..n]);
try writer.interface.flush();
```

`stream.writer` 创建一个带用户态缓冲区的 `Writer`：

- `writeAll` 先把数据放进缓冲区；
- `flush` 触发真正的 `sendmsg`；
- 如果数据小于 4096，不 flush 就不会发出去。

生产代码通常会批量写、最后 flush，以减少系统调用；示例为了简单，每次 echo 后立即 flush。

### 4. 单线程 server 的限制

这个示例一次只服务一个客户端：

- `accept` 后进入该客户端的读循环；
- 直到客户端关闭，才回到 `accept`；
- 其他客户端会在 listen backlog 中排队。

要同时服务多个客户端，可以：

1. 每个连接一个线程：`std.Thread.spawn`，注意线程栈和连接数上限；
2. 用 `std.Io` 的并发/异步能力（`io.async`、`io.concurrent`）；
3. 自己做 poll/epoll 事件循环（Zig 的 `std.posix` 有 `poll`，Linux syscall 也可用）。

Zig 0.17 的 `std.Io` 正在把异步 I/O 抽象成 `io.async`/`io.concurrent`，但 API 仍在演进。新手先用“每连接一线程”或“单线程顺序服务”把逻辑写对，再考虑并发。

### 5. 客户端

```zig
const address = try std.Io.net.IpAddress.parse("127.0.0.1", port);
var stream = try address.connect(io, .{ .mode = .stream });
defer stream.close(io);

var writer_buffer: [1024]u8 = undefined;
var writer = stream.writer(io, &writer_buffer);
try writer.interface.writeAll(message);
try writer.interface.flush();

var data: [4096]u8 = undefined;
var iovec = [_][]u8{&data};
const n = try stream.read(io, &iovec);
```

`connect` 需要显式 `.mode = .stream`；`listen` 的默认 mode 就是 stream。

### 6. 边界条件

真实服务器还需要处理：

- 短读/短写：`stream.read` 可能只返回一部分，`writeAll` 已处理短写；
- 连接关闭：`n == 0` 是正常 EOF；
- `SIGPIPE`：Zig 的 `send` 路径通常会使用 `MSG_NOSIGNAL`，但仍要处理写错误；
- 超时：`std.Io` 支持 `Timeout`，或在 accept/read 外层加定时器；
- 连接数上限：限制并发，避免 fd/内存耗尽；
- 协议边界：TCP 是字节流，需要长度前缀或分隔符；
- 地址：示例绑定 `127.0.0.1`，生产环境通常绑定 `0.0.0.0` 或 `::`。

## 运行

```sh
cd zig/examples
zig build

./zig-out/bin/echo_server 9000
# 另开终端
./zig-out/bin/echo_client 9000 "hello zig"
```

也可以用 C 篇的客户端测试：

```sh
./../../bin/09-sockets/tcp_client 127.0.0.1 9000 "from C"
```

## 练习

1. 把 server 改成每连接一个线程，支持多个客户端并发 echo。
2. 给 server 加行协议：收到 `QUIT\n` 关闭连接。
3. 实现长度前缀协议：`[u32 网络序长度][payload]`。
4. 用 `std.Io.Timeout` 给 accept/read 加超时（查 `std.Io` 的 timeout 参数）。
5. 绑定 `0.0.0.0` 或 IPv6 `::1`，用 `ss -ltnp` 观察监听地址。
6. 比较 `Stream.read`、`File.Reader.readSliceShort` 和 C 的 `recv` 语义。

---

下一章：把 C 篇的系统编程概念和 Zig 写法做一张对照表，方便你迁移已有代码。
