# 第 5 章 · registry、global、bind 与 scanner

> [← 上一章](04-event-queue-dispatch.md) · [返回目录](README.md) · [下一章：监听器与 closure →](06-events-listener-closure.md)

本章源码：[`generated/wayland-client-protocol.h`](../vendor/wayland-1.26.0/generated/wayland-client-protocol.h)（`wl_display_get_registry()` 约 1120 行；`wl_registry_add_listener()` 约 1176 行；`wl_registry_bind()` 约 1233 行）、[`generated/wayland-protocol.c`](../vendor/wayland-1.26.0/generated/wayland-protocol.c)（`wl_registry_interface` 约 179 行）和 `protocol/wayland.xml`。

## 先看代码

`wl_display_get_registry()` 是 scanner 生成的 inline wrapper：

```c
static inline struct wl_registry *
wl_display_get_registry(struct wl_display *wl_display)
{
    struct wl_proxy *registry;

    registry = wl_proxy_marshal_flags(
        (struct wl_proxy *)wl_display,
        WL_DISPLAY_GET_REGISTRY,
        &wl_registry_interface,
        wl_proxy_get_version((struct wl_proxy *)wl_display),
        0, NULL);

    return (struct wl_registry *)registry;
}
```

registry 事件：

```c
struct wl_registry_listener {
    void (*global)(void *data, struct wl_registry *wl_registry,
                   uint32_t name, const char *interface,
                   uint32_t version);
    void (*global_remove)(void *data, struct wl_registry *wl_registry,
                          uint32_t name);
};

static inline int
wl_registry_add_listener(struct wl_registry *wl_registry,
                         const struct wl_registry_listener *listener,
                         void *data)
{
    return wl_proxy_add_listener((struct wl_proxy *)wl_registry,
                                 (void (**)(void))listener, data);
}
```

绑定：

```c
static inline void *
wl_registry_bind(struct wl_registry *wl_registry, uint32_t name,
                 const struct wl_interface *interface, uint32_t version)
{
    struct wl_proxy *id;

    id = wl_proxy_marshal_flags(
        (struct wl_proxy *)wl_registry,
        WL_REGISTRY_BIND, interface, version,
        0, name, interface->name, version, NULL);

    return (void *)id;
}
```

## 逐段解析

### 1. registry 是服务端 global 的目录

连接后，客户端通常先：

```c
struct wl_registry *registry = wl_display_get_registry(display);
wl_registry_add_listener(registry, &registry_listener, state);
wl_display_roundtrip(display);
```

服务端会为每个 global 发 `wl_registry.global(name, interface, version)`。客户端根据 interface 字符串决定是否 bind。

### 2. bind 创建新 proxy

`wl_registry_bind()` 是 `new_id` 请求：

- 传入 registry 代理、global name、接口、版本；
- `wl_proxy_marshal_flags()` 发现 `interface` 非空，创建新的 `wl_proxy`；
- 返回的 `void *` 强转成 `struct wl_compositor *` 等。

新 proxy：

- 继承 registry 的 display 和 event queue；
- version 是 bind 时请求的版本；
- 需要自己 `wl_*_add_listener()` 注册事件回调；
- 销毁时 `wl_*_destroy()`。

### 3. 版本协商

服务端在 `global` 事件里公布 `version`。客户端 bind 时请求的 version：

- 不能高于服务端公布的版本；
- 通常取 `min(interface_version, server_version)`；
- 决定后续能使用哪些请求/事件。

如果使用新版本接口，先检查 `wl_proxy_get_version()`。

### 4. 必须 roundtrip 才能看到 global

`wl_display_get_registry()` 只是把请求放进缓冲区；需要 flush + 读事件。`wl_display_roundtrip()` 是最简单的同步方式：

```c
wl_display_roundtrip(display);  /* 等 global 事件 */
```

也可以手动 `wl_display_dispatch` 直到收集完成，但要注意事件循环。

### 5. `global_remove`

global 可能消失：

- `global_remove(name)` 通知客户端；
- 已经 bind 的 proxy 仍然有效，但服务端可能忽略请求；
- 客户端应销毁对应 proxy 并清理状态。

不要假设 global 永远存在。

### 6. scanner 生成什么

`wayland-scanner client-header` 生成：

- `struct wl_registry` 前置声明；
- `extern const struct wl_interface wl_registry_interface`；
- `struct wl_registry_listener`；
- `wl_registry_add_listener()`；
- `wl_registry_bind()`；
- `wl_registry_destroy()`/`set_user_data()` 等。

`private-code`（核心协议用 `public-code`）生成接口元数据和方法/事件签名，必须和客户端一起链接。

本仓库快照的生成结果可以直接打开对照：[`generated/wayland-client-protocol.h`](../vendor/wayland-1.26.0/generated/wayland-client-protocol.h)、[`generated/wayland-protocol.c`](../vendor/wayland-1.26.0/generated/wayland-protocol.c)。例如 `wl_registry_interface` 的定义：

```c
static const struct wl_message wl_registry_requests[] = {
    { "bind", "usun", wayland_types + 0 },
};

static const struct wl_message wl_registry_events[] = {
    { "global", "usu", wayland_types + 0 },
    { "global_remove", "u", wayland_types + 0 },
};

WL_EXPORT const struct wl_interface wl_registry_interface = {
    "wl_registry", 1,
    1, wl_registry_requests,
    2, wl_registry_events,
};
```

这就是运行时的“协议字典”：`wl_proxy_marshal_flags()` 用 `methods[opcode].signature` 编码请求，`wl_closure_invoke()` 用 `events[opcode].signature` 找到 listener 并调用。`wayland-client-protocol.h` 与 `wayland-client-protocol-core.h` 内容相同，只有开头 include 不同；前者面向应用，后者供库内部使用。

### 7. 自定义协议

例如 `xdg-shell.xml`：

```sh
wayland-scanner client-header xdg-shell.xml xdg-shell-client-protocol.h
wayland-scanner private-code xdg-shell.xml xdg-shell-protocol.c
```

然后：

```c
if (strcmp(interface, xdg_wm_base_interface.name) == 0)
    state->xdg_wm_base = wl_registry_bind(registry, name,
                                          &xdg_wm_base_interface, version);
```

第 8 章的 hello client 就是同一个流程。

## 自己验证

```sh
WAYLAND_DEBUG=client ./list_globals
WAYLAND_DEBUG=client ./client   # hello client
```

观察：

```text
wl_display.get_registry
wl_registry.global(name, interface, version)
wl_registry.bind(...)
```

用 `wayland-scanner client-header` 生成一个自定义协议头，对照函数实现。

## 练习

1. 写一个 `list_globals`，打印所有 interface/version。
2. 找到所有 `wl_compositor` global，bind 并立即销毁。
3. 处理 `global_remove`，从自己的状态中移除对象。
4. 解释 bind 的 version 与服务端 global version 的关系。
5. 用 scanner 生成 `xdg-shell` 客户端代码，找到 `xdg_wm_base_get_xdg_surface` 的 wrapper。

---

下一章：监听器、`wl_closure`、事件分发与错误处理。
