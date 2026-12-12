# 第 1 章 · 项目地图与构建

> [返回目录](README.md) · [下一章：wl_display →](02-display.md)

## 先看代码

`src/meson.build` 里 `libwayland-server` 的定义（节选）：

```meson
wayland_server = library(
    'wayland-server',
    sources: [
        wayland_server_protocol_core_h,
        wayland_server_protocol_h,
        wayland_protocol_c,
        'wayland-server.c',
        'wayland-shm.c',
        'event-loop.c'
    ],
    dependencies: [
        epoll_dep,
        ffi_dep,
        wayland_private_dep,
        wayland_util_dep,
        mathlib_dep,
        threads_dep,
        rt_dep
    ],
    version: '.'.join(['0', wayland_version[1], wayland_version[2]]),
)
```

`wayland_private` 和 `wayland-util` 的定义（节选）：

```meson
wayland_util = static_library(
    'wayland-util',
    sources: 'wayland-util.c'
)

wayland_private = static_library(
    'wayland-private',
    sources: [
        'connection.c',
        'wayland-os.c'
    ],
    dependencies: [ epoll_dep, ffi_dep, rt_dep ]
)
```

## 逐段解析

### 1. 这个项目只有两部分

从构建图看，Wayland 仓库产出两类东西：

1. **`wayland-scanner`**：把协议 XML 转成 C 头文件和编解码代码；
2. **`libwayland-client` / `libwayland-server`**：协议运行时。

`libwayland-server` 自己并不实现协议接口，它只提供“消息如何收发、对象如何管理”的机制。`wayland.xml`、`xdg-shell.xml` 等协议定义决定了“有哪些接口、哪些请求/事件”。

### 2. server 的源码由四层组成

| 层 | 文件 | 作用 |
|----|------|------|
| 公共 API | `wayland-server-core.h`、`wayland-server.h` | `wl_display`、`wl_global`、`wl_resource`、`wl_event_loop`、`wl_client` 等声明 |
| 协议运行时 | `wayland-server.c` | 客户端连接、对象映射、请求分发、事件发送、资源生命周期 |
| 事件循环 | `event-loop.c` | 基于 epoll/timerfd 的 fd、timer、signal、idle 事件源 |
| 连接/序列化 | `connection.c`、`wayland-private.h` | 环形缓冲区、wire format、fd 传递、`wl_closure` |
| 共享内存 | `wayland-shm.c` | `wl_shm` 协议实现、buffer/pool 辅助函数、SIGBUS 防护 |
| 通用工具 | `wayland-util.c` | `wl_list`、`wl_array`、`wl_map`、信号等 |

`connection.c` 和 `wayland-util.c` 同时被 client 和 server 使用，所以放在 `wayland_private`/`wayland_util` 静态库里。

### 3. 为什么生成代码也参与链接

`wayland_server_protocol_h`、`wayland_server_protocol_core_h`、`wayland_protocol_c` 是构建时由 `wayland-scanner` 根据 `protocol/wayland.xml` 生成的核心协议代码：

- 头文件提供 `wl_display_interface`、`wl_registry_interface`、`wl_surface_interface` 等 `struct wl_interface` 和类型安全的发送函数；
- `wayland-protocol.c` 提供这些接口的元数据（方法/事件签名、参数类型），运行时的 marshalling 依赖它；
- 你的合成器通常还会用同一套 scanner 为自己定义的 XML 生成额外代码。

本仓库快照已经把生成结果放在 [`vendor/wayland-1.26.0/generated/`](../vendor/wayland-1.26.0/generated/)：

| 文件 | 内容 |
|------|------|
| [`wayland-server-protocol.h`](../vendor/wayland-1.26.0/generated/wayland-server-protocol.h) | 服务端 request 实现结构、事件发送 wrapper、since 版本宏 |
| [`wayland-server-protocol-core.h`](../vendor/wayland-1.26.0/generated/wayland-server-protocol-core.h) | 同上，但 include `wayland-server-core.h`，供库内部使用 |
| [`wayland-protocol.c`](../vendor/wayland-1.26.0/generated/wayland-protocol.c) | `wl_*_interface` 元数据，client/server 共享 |

生成文件的来源和重新生成命令见 [`vendor/README.md`](../vendor/README.md#生成的协议代码)。

### 4. 依赖项的含义

| 依赖 | 用途 |
|------|------|
| `epoll` | Linux 事件循环 |
| `libffi` | 按协议签名动态调用 C 实现函数 |
| `timerfd`/`eventfd` | `event-loop.c` 的定时器和唤醒 |
| `threads` | 少量线程安全/原子操作（例如 shm 的 TLS） |
| `rt` | 部分旧系统需要的实时库 |
| `expat` | 只用于 `wayland-scanner` 解析 XML，不进 server 库 |

### 5. 公共头文件怎么选

- **新代码**优先包含 `<wayland-server-core.h>`：只暴露库 API，不包含生成的协议头；
- `<wayland-server.h>` 会同时引入 `wayland-server-core.h` 和 `wayland-server-protocol.h`，适合直接使用核心协议类型的程序；
- 具体协议（如 `xdg-shell`）通常由你的构建系统生成 `*-server-protocol.h`，单独包含。

## 源码目录速查

```text
wayland/
├── protocol/
│   ├── wayland.xml        # 核心协议定义
│   └── wayland.dtd
├── src/
│   ├── wayland-server.c   # 服务端核心
│   ├── wayland-server-core.h
│   ├── event-loop.c
│   ├── connection.c
│   ├── wayland-shm.c
│   ├── wayland-util.c
│   ├── scanner.c          # wayland-scanner 实现
│   └── meson.build
├── generated/             # 本仓库附带的 scanner 产物
│   ├── wayland-server-protocol.h
│   ├── wayland-server-protocol-core.h
│   ├── wayland-client-protocol.h
│   ├── wayland-client-protocol-core.h
│   └── wayland-protocol.c
├── tests/                 # 大量行为测试，读不懂实现时很有用
└── doc/
```

## 构建与阅读环境

```sh
meson setup build -Dlibraries=true -Dscanner=true
ninja -C build
```

如果只想快速验证示例，不必编译整个 Wayland；安装发行版的 `wayland-server`、`wayland-client`、`wayland-scanner` 开发包即可。

推荐工具：

```sh
strace -f -e trace=network,epoll_wait,read,write ./your-server
gdb --args ./your-server
WAYLAND_DEBUG=server ./your-server
```

`WAYLAND_DEBUG=server` 会让库打印它收发的协议消息，是读源码时最直接的“运行轨迹”。

## 读代码练习

1. 打开 `src/meson.build`，找出 `libwayland-server` 和 `libwayland-client` 的源码差异。为什么 `event-loop.c` 只在 server 里？
2. 用 `nm -D /usr/lib*/libwayland-server.so.0 | head` 看导出的符号，对照 `wayland-server-core.h`。
3. 打开 [`generated/wayland-server-protocol.h`](../vendor/wayland-1.26.0/generated/wayland-server-protocol.h)，找到 `struct wl_registry_interface` 和 `wl_registry_send_global()`；再对比 `wayland-scanner` 的 `server-header` 与 `private-code` 两种输出模式。

---

下一章从 `wl_display_create()` 开始：一个 Wayland server 的“根对象”到底包含哪些东西？
