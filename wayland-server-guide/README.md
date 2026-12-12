# Wayland Server 源码导读

这是一套面向新手的 `libwayland-server` 源码阅读教程。它不要求你先会写 Wayland 合成器，只要求你会 C、用过 Linux 的基础系统调用（`poll`/`epoll`、socket、`mmap`）。

和 API 手册不同，这套教程采用 **“先代码，后解析”** 的形式：每节先放一段真实源码，再逐段解释它为什么这样写、在整体架构中处于什么位置。

## 读的是哪个项目

- 项目：[wayland/wayland](https://gitlab.freedesktop.org/wayland/wayland)
- 版本：**1.26.0**（commit `87cc8a8728a923fc57938faa81ba0e74f34ecdc7`）
- 重点：`libwayland-server`，即 `src/wayland-server.c`、`src/event-loop.c`、`src/connection.c`、`src/wayland-shm.c` 和生成的协议代码
- 不重点：Weston、wlroots、Mutter 等具体合成器。它们都是 `libwayland-server` 的使用者，读完本教程再读它们会轻松很多。

获取源码：

```sh
git clone --branch 1.26.0 --depth 1 \
    https://gitlab.freedesktop.org/wayland/wayland.git
cd wayland
```

本仓库同时带了一份只读快照：[`vendor/wayland-1.26.0/`](../vendor/wayland-1.26.0/)，无需联网即可对照源码；[`generated/`](../vendor/wayland-1.26.0/generated/) 里还有 scanner 生成的核心协议代码。

## 先建立正确的心智模型

`libwayland-server` **不是**一个显示服务器，也不是合成器。它只负责：

- 监听 Unix socket，接受客户端连接；
- 按 Wayland wire format 解码请求、编码事件；
- 维护客户端对象表、`wl_resource` 生命周期；
- 提供 `wl_display`、`wl_global`、`wl_event_loop` 等基础设施；
- 提供 `wl_shm` 共享内存 buffer 的辅助函数。

真正的“窗口在哪里、什么时候重绘、输入焦点给谁”由合成器实现。`libwayland-server` 只把协议消息送到你的回调函数。

## 章节

| 章 | 主题 | 对应源码 |
|----|------|----------|
| [01](01-project-map.md) | 项目地图与构建 | `meson.build`、`src/meson.build` |
| [02](02-display.md) | `wl_display`：服务端上下文 | `wayland-server.c` |
| [03](03-event-loop.md) | 事件循环与事件源 | `event-loop.c` |
| [04](04-client-connection.md) | 客户端连接与请求分发 | `wayland-server.c`、`connection.c` |
| [05](05-globals-resources.md) | global、registry、resource | `wayland-server.c` |
| [06](06-wire-closure.md) | wire format 与 closure | `connection.c`、`wayland-private.h` |
| [07](07-lifecycle-shm.md) | 生命周期、信号与 shm | `wayland-server.c`、`wayland-shm.c` |
| [08](08-minimal-server.md) | 用 scanner 写一个最小 server | `example/` |
| [09](09-event-loop-design.md) | event loop 的设计理念 | `event-loop.c` 的设计取舍 |

建议顺序阅读。第 2–7 章每章末尾都有“读代码练习”，第 8 章把前面所有东西串起来，第 9 章从设计取舍角度总结 event loop。

## 代码优先的约定

每章会这样组织：

```text
## 先看代码
（真实源码片段，标注文件和行号）

## 逐段解析
（这段代码解决什么问题、关键字段/控制流、容易误解的地方）

## 你可以自己验证
（strace/gdb/日志/练习）
```

源码片段来自 Wayland 1.26.0，为控制篇幅可能省略错误分支、断言和注释，并用 `/* ... */` 标注。需要完整上下文时，请按标注的文件与行号打开源码。

配套客户端导读： [`wayland-client-guide/`](../wayland-client-guide/README.md)。横跨两端的基础问题整理在 [`wayland-notes/`](../wayland-notes/README.md)。

## 最小示例

`example/` 里有一个完整的 hello 协议、server 和 client，不依赖构建整个 Wayland：

```sh
cd example
make
./server
# 另开终端（server 会打印 socket 名称）
WAYLAND_DISPLAY=wayland-0 ./client
```

如果你的环境里 `WAYLAND_DISPLAY` 不是 `wayland-0`，以 server 打印的为准。示例需要系统安装 `wayland-server`、`wayland-client` 开发包和 `wayland-scanner`。

## 许可证

教程正文为原创。引用的 Wayland 源码片段受上游 MIT 许可证保护，版权归 Wayland 项目贡献者所有。示例代码同样按 MIT 使用。

配套中文协议文档：[`wayland-zh/protocol/wayland.md`](../wayland-zh/protocol/wayland.md)。
