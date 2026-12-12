# Wayland Client 源码导读

这是一套面向新手的 `libwayland-client` 源码阅读教程，和 [`wayland-server-guide/`](../wayland-server-guide/README.md) 平行。

它不要求你先会写 Wayland 应用或工具包，只要求你会 C、用过 Linux 的 socket/poll 基础。重点是理解 **客户端如何连接 compositor、如何创建代理对象、如何收发协议消息、如何把 Wayland fd 接进自己的事件循环**。

## 读的是哪个项目

- 项目：[wayland/wayland](https://gitlab.freedesktop.org/wayland/wayland)
- 版本：**1.26.0**（commit `87cc8a8728a923fc57938faa81ba0e74f34ecdc7`）
- 重点：`libwayland-client`，即 `src/wayland-client.c`、`src/connection.c`、`src/wayland-util.c` 和生成的 client 协议代码
- 不重点：GTK/Qt/SDL、wlroots、Weston 客户端。它们都是 `libwayland-client` 的使用者。

源码获取：

```sh
git clone --branch 1.26.0 --depth 1 \
    https://gitlab.freedesktop.org/wayland/wayland.git
```

本仓库已有只读快照：[`vendor/wayland-1.26.0/`](../vendor/wayland-1.26.0/)，其中的 [`generated/`](../vendor/wayland-1.26.0/generated/) 已包含 scanner 生成的核心协议头文件和 `wayland-protocol.c`，无需先构建 Wayland。

## 先建立心智模型

`libwayland-client` **不是** GUI 工具包，也不创建窗口。它只负责：

- 连接 compositor 的 Unix socket；
- 把 C 函数调用编码成 Wayland 请求；
- 把 compositor 发来的事件解码成回调；
- 维护代理对象（`wl_proxy`）和对象 ID；
- 提供事件队列、读取/分发、flush 等基础设施；
- 提供 `wl_shm` 共享内存 buffer 的辅助。

窗口、surface、输入处理由 `wl_compositor`、`xdg-shell`、`wl_seat` 等协议接口完成；工具包再包一层。

## 章节

| 章 | 主题 | 对应源码 |
|----|------|----------|
| [01](01-project-map.md) | 项目地图与构建 | `src/meson.build` |
| [02](02-display.md) | `wl_display`：连接与上下文 | `wayland-client.c` |
| [03](03-proxy.md) | `wl_proxy`、对象 ID 与 marshalling | `wayland-client.c`、`wayland-private.h` |
| [04](04-event-queue-dispatch.md) | 事件队列、读取、分发与多线程 | `wayland-client.c` |
| [05](05-registry-scanner.md) | registry、global、bind 与 scanner | `wayland-client-protocol.h` |
| [06](06-events-listener-closure.md) | 监听器、closure、错误处理 | `wayland-client.c`、`connection.c` |
| [07](07-shm-buffer.md) | `wl_shm`、buffer、共享内存与 fd | `wayland-shm.c`、`wayland-client.c` |
| [08](08-event-loop-minimal-client.md) | 接入自己的事件循环 + 最小客户端 | `example/` |

## 代码优先的约定

每章：

```text
## 先看代码
（真实源码片段，标注文件和行号）

## 逐段解析
（对象关系、控制流、容易误解的地方）

## 自己验证
（WAYLAND_DEBUG/strace/gdb/练习）
```

源码片段来自 Wayland 1.26.0，可能省略错误分支/断言，并用 `/* ... */` 标注。

## 最小客户端

`example/list_globals.c` 连接任意 Wayland compositor，枚举 registry 中的 global：

```sh
cd wayland-client-guide/example
make
WAYLAND_DISPLAY=wayland-0 ./list_globals
```

如果没有正在运行的 Wayland 会话，可以先启动 server 导读里的 hello server：

```sh
cd wayland-server-guide/example
make && ./server
# 另开终端
cd wayland-client-guide/example
WAYLAND_DISPLAY=wayland-0 ./list_globals
```

## 和 server 导读的关系

- server 侧是 `wl_display` + `wl_event_loop` + `wl_global` + `wl_resource`；
- client 侧是 `wl_display` + `wl_event_queue` + `wl_proxy`；
- 两边共享 `connection.c` 的 wire format 和 `wl_closure`；
- 一个请求在客户端是 `wl_proxy_marshal_*`，在服务端变成 `wl_resource` 的 `implementation[opcode]`。

读完两边，再看 `wayland-scanner` 生成代码，就能把“协议 XML → C 函数 → socket 字节 → 回调”整条链路串起来。

横跨 client/server 的基础问题（`wl_map`、ring buffer mask、`wl_resource` 兼容层、阅读顺序）整理在 [`wayland-notes/`](../wayland-notes/README.md)。
