# Zig 系统编程篇

这是主教程的 Zig 补充篇，和 C 篇并行：同样的 Linux 系统编程主题，用 Zig 0.17 的现代标准库重写。

Zig 适合系统编程的几个原因：

- 没有隐藏控制流、隐藏分配、隐藏宏；
- 用 error union 代替 `errno` 检查；
- 用显式 allocator 代替隐式 `malloc`；
- `defer`/`errdefer` 让清理路径贴近资源获取点；
- `comptime` 在编译期生成代码，不需要预处理器；
- 可以直接 `@cImport` 调 libc，也可以不链接 libc；
- 自带 `zig build` 构建系统，不需要额外写 Makefile/CMake。

代价是：**标准库 API 仍在快速演进**。本篇锁定 **Zig 0.17.1**（当前环境版本）。如果你用 0.16/0.18，部分 `std.Io` 接口可能已经变化，以编译器报错和标准库源码为准。

## 章节

| 章 | 主题 | 示例 |
|----|------|------|
| [01](01-basics.md) | `main(init)`、`std.Io`、错误处理、allocator、build.zig | `hello` |
| [02](02-file-io.md) | `std.Io.File`、读文件、复制、stat | `cat`、`copy`、`stat` |
| [03](03-process-signals.md) | `std.process.Child`、管道、`sigaction` | `process`、`pipeline`、`signals` |
| [04](04-threads.md) | `std.Thread`、`std.Io.Mutex`、条件变量 | `threads` |
| [05](05-network.md) | `std.Io.net`、TCP echo server/client | `echo_server`、`echo_client` |
| [06](06-c-to-zig.md) | C 与 Zig 的系统编程对照表 | — |

## 构建全部示例

```sh
cd zig/examples
zig build
```

产物在 `zig-out/bin/`：

```sh
./zig-out/bin/hello
./zig-out/bin/cat ../README.md
./zig-out/bin/echo_server 9000
```

格式化代码：

```sh
zig fmt src build.zig
```

优化构建：

```sh
zig build -Doptimize=ReleaseSafe
```

Zig 的优化模式：

| 模式 | 用途 |
|------|------|
| `Debug` | 默认，安全检查最全，编译快 |
| `ReleaseSafe` | 优化 + 保留安全检查，推荐生产默认 |
| `ReleaseFast` | 优化 + 去掉部分安全检查，追求性能 |
| `ReleaseSmall` | 优化体积 |

## 目录

```text
zig/
├── README.md
├── 01-basics.md
├── 02-file-io.md
├── 03-process-signals.md
├── 04-threads.md
├── 05-network.md
├── 06-c-to-zig.md
└── examples/
    ├── build.zig
    └── src/
        ├── hello.zig
        ├── cat.zig
        ├── copy.zig
        ├── stat.zig
        ├── process.zig
        ├── pipeline.zig
        ├── signals.zig
        ├── threads.zig
        ├── echo_server.zig
        └── echo_client.zig
```

## 学习建议

如果你已经读过 C 篇，建议对照看：

- C 的 `open/read/write` ↔ Zig 的 `std.Io.File`/`Reader`/`Writer`；
- C 的 `errno` ↔ Zig 的 `error` union；
- C 的 `malloc/free` ↔ Zig 的 allocator + `defer`；
- C 的 `fork/exec/wait` ↔ Zig 的 `std.process.Child`；
- C 的 pthread ↔ Zig 的 `std.Thread` + `std.Io.Mutex/Condition`；
- C 的 socket ↔ Zig 的 `std.Io.net`。

Zig 不是“更短的 C”。它把很多隐式行为显式化：所有 I/O 需要 `Io`，所有堆分配需要 allocator，所有错误必须处理或显式 `catch`。这会让代码更长一点，但边界更清楚。
