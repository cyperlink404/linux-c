# 第 1 章 · 项目地图与构建

> [返回目录](README.md) · [下一章：wl_display →](02-display.md)

## 先看代码

`src/meson.build` 里 `libwayland-client` 的定义（节选）：

```meson
wayland_client = library(
    'wayland-client',
    sources: [
        wayland_client_protocol_core_h,
        wayland_client_protocol_h,
        wayland_protocol_c,
        'wayland-client.c'
    ],
    dependencies: [
        epoll_dep,
        ffi_dep,
        wayland_private_dep,
        wayland_util_dep,
        mathlib_dep,
        threads_dep
    ],
    version: '.'.join(['0', wayland_version[1], wayland_version[2]]),
)
```

`wayland_private` 和 `wayland_util`：

```meson
wayland_private = static_library(
    'wayland-private',
    sources: [ 'connection.c', 'wayland-os.c' ],
    dependencies: [ epoll_dep, ffi_dep, rt_dep ]
)

wayland_util = static_library(
    'wayland-util',
    sources: 'wayland-util.c'
)
```

## 逐段解析

### 1. client 只多一个 `wayland-client.c`

对比 server：

| 组件 | client | server |
|------|--------|--------|
| 核心对象 | `wayland-client.c` | `wayland-server.c` |
| 事件循环 | 无（由调用者提供） | `event-loop.c` |
| 连接/序列化 | `connection.c` | 同左 |
| 共享内存 | `wayland-shm.c`（client/server 共用 helper） | 同左 |
| 通用工具 | `wayland-util.c` | 同左 |
| 生成协议 | `wayland-client-protocol.h` + `wayland-protocol.c` | server 版本 |

关键区别：**client 没有自己的 event loop 实现**。它把 socket fd 暴露给调用者：

```c
int fd = wl_display_get_fd(display);
```

你可以用 `poll`、`epoll`、GLib、Qt、libuv 等任何事件循环等待它。Wayland client 库只提供“准备读 / 读取 / 分发”的 API。

### 2. 公共头文件怎么选

- `<wayland-client-core.h>`：只包含库 API，不含核心协议；
- `<wayland-client.h>`：包含 core + `wayland-client-protocol.h`（核心协议）；
- 具体扩展协议（`xdg-shell`、`linux-dmabuf` 等）由 `wayland-scanner client-header` 生成，单独包含。

工具包通常只用 core + 生成的协议头，避免隐式依赖核心协议。

### 3. 生成代码也参与链接

`wayland_client_protocol_core_h`、`wayland_client_protocol_h`、`wayland_protocol_c` 是 scanner 根据 `protocol/wayland.xml` 生成的。本仓库快照已经把生成结果放在 [`vendor/wayland-1.26.0/generated/`](../vendor/wayland-1.26.0/generated/)：

| 文件 | 内容 |
|------|------|
| [`wayland-client-protocol.h`](../vendor/wayland-1.26.0/generated/wayland-client-protocol.h) | 类型安全 wrapper、listener 结构、接口声明 |
| [`wayland-client-protocol-core.h`](../vendor/wayland-1.26.0/generated/wayland-client-protocol-core.h) | 同上，但 include `wayland-client-core.h`，供库内部使用 |
| [`wayland-protocol.c`](../vendor/wayland-1.26.0/generated/wayland-protocol.c) | `wl_*_interface` 元数据（方法/事件签名） |

- 头文件提供 `wl_display_interface`、`wl_registry_interface` 等；
- `wayland-protocol.c` 提供接口元数据（方法/事件签名）；
- 生成的 inline wrapper（如 `wl_display_get_registry()`）调用 `wl_proxy_marshal_flags()`。

你写的每个 `wl_surface_attach()` 最终都是这些生成的 inline 函数 + `wl_proxy`。生成文件的来源和重新生成命令见 [`vendor/README.md`](../vendor/README.md#生成的协议代码)。

### 4. 依赖

| 依赖 | 用途 |
|------|------|
| `epoll` | 仅用于内部 poll 辅助（`wl_display_dispatch`），不是强制的全局事件循环 |
| `libffi` | 按签名调用事件回调 |
| `pthread` | `wl_display` 的 mutex/cond，支持多线程读取 |
| `rt` | 旧系统时间函数 |

## 源码目录速查

```text
wayland/
├── protocol/wayland.xml        # 核心协议
├── src/
│   ├── wayland-client.c        # 客户端核心
│   ├── wayland-client-core.h
│   ├── wayland-client.h
│   ├── connection.c            # 共享 wire format
│   ├── wayland-shm.c
│   ├── wayland-util.c
│   ├── wayland-private.h
│   └── scanner.c
├── generated/                  # 本仓库附带的 scanner 产物
│   ├── wayland-client-protocol.h
│   ├── wayland-client-protocol-core.h
│   ├── wayland-server-protocol.h
│   ├── wayland-server-protocol-core.h
│   └── wayland-protocol.c
├── tests/
└── doc/
```

## 构建与阅读环境

```sh
meson setup build -Dlibraries=true -Dscanner=true
ninja -C build
```

系统安装的 `libwayland-client` + 头文件 + `wayland-scanner` 就足够跑示例。

推荐：

```sh
WAYLAND_DEBUG=client ./your-client
strace -f -e trace=connect,sendmsg,recvmsg,poll,ppoll ./your-client
gdb --args ./your-client
```

`WAYLAND_DEBUG=client` 会打印客户端收发的协议消息，是读源码时最直接的运行轨迹。

## 练习

1. 对比 `src/meson.build` 中 client/server 的源文件列表，解释为什么 client 没有 `event-loop.c`。
2. 用 `nm -D /usr/lib*/libwayland-client.so.0 | head` 看导出符号。
3. 打开 [`generated/wayland-client-protocol.h`](../vendor/wayland-1.26.0/generated/wayland-client-protocol.h)，找到 `wl_display_get_registry()` 的 inline wrapper；再用 `wayland-scanner client-header` 生成一个自定义协议的客户端头作对比。
4. 阅读 `wayland-client-core.h`，找出所有 `wl_display_*`、`wl_proxy_*`、`wl_event_queue_*` 函数。

---

下一章从 `wl_display_connect()` 开始：客户端到底连到了什么？
