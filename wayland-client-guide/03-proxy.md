# 第 3 章 · wl_proxy：客户端对象与 marshalling

> [← 上一章](02-display.md) · [返回目录](README.md) · [下一章：事件队列 →](04-event-queue-dispatch.md)

本章源码：`src/wayland-client.c`（`struct wl_proxy` 约 63–75 行；`wl_proxy_add_listener()` 约 656 行；`wl_proxy_marshal_array_flags()` 约 904 行；`wl_proxy_destroy()` 约 625 行）。

## 先看代码

```c
struct wl_proxy {
    struct wl_object object;
    struct wl_display *display;
    struct wl_event_queue *queue;
    uint32_t flags;
    int refcount;
    void *user_data;
    wl_dispatcher_func_t dispatcher;
    uint32_t version;
    const char * const *tag;
    struct wl_list queue_link;
};
```

发送请求（节选）：

```c
WL_EXPORT struct wl_proxy *
wl_proxy_marshal_array_flags(struct wl_proxy *proxy, uint32_t opcode,
                             const struct wl_interface *interface,
                             uint32_t version, uint32_t flags,
                             union wl_argument *args)
{
    struct wl_closure *closure;
    struct wl_proxy *new_proxy = NULL;
    struct wl_display *disp = proxy->display;

    pthread_mutex_lock(&disp->mutex);

    message = &proxy->object.interface->methods[opcode];
    if (interface) {
        new_proxy = create_outgoing_proxy(proxy, message, args,
                                          interface, version);
        if (new_proxy == NULL)
            goto err_unlock;
    }

    if (proxy->display->last_error)
        goto err_unlock;

    closure = wl_closure_marshal(&proxy->object, opcode, args, message);
    if (closure == NULL) {
        display_fatal_error(proxy->display, errno);
        goto err_unlock;
    }

    if (wl_closure_send(closure, proxy->display->connection))
        display_fatal_error(proxy->display, errno);

    wl_closure_destroy(closure);

err_unlock:
    if (flags & WL_MARSHAL_FLAG_DESTROY)
        wl_proxy_destroy_caller_locks(proxy);

    pthread_mutex_unlock(&disp->mutex);
    return new_proxy;
}
```

## 逐段解析

### 1. `wl_proxy` 是客户端的“远程对象句柄”

`wl_proxy` 包含：

- `object.id`：客户端对象 ID；
- `object.interface`：接口元数据；
- `object.implementation`：事件回调表（listener）；
- `display`：所属连接；
- `queue`：事件队列；
- `version`：这个代理的协议版本；
- `refcount`/`flags`：生命周期与特殊状态。

它是 `wl_display` 之外的几乎所有 Wayland 对象（`wl_registry`、`wl_compositor`、`wl_surface`、`wl_buffer` 等）的底层表示。生成的协议头会把它包装成类型安全的 `struct wl_surface *` 等。

### 2. 请求发送：生成的 wrapper → marshal → closure

以 `wl_surface_attach()` 为例，生成的 inline 函数大致是：

```c
static inline void
wl_surface_attach(struct wl_surface *surface,
                  struct wl_buffer *buffer, int32_t x, int32_t y)
{
    wl_proxy_marshal_flags((struct wl_proxy *)surface,
                           WL_SURFACE_ATTACH,
                           NULL, wl_proxy_get_version((struct wl_proxy *)surface),
                           0, buffer, x, y);
}
```

`wl_proxy_marshal_flags()`：

1. 从 `proxy->object.interface->methods[opcode].signature` 解析参数；
2. 对 `new_id` 参数创建新的 `wl_proxy`；
3. `wl_closure_marshal()` 编码成 wire format；
4. `wl_closure_send()` 写入连接缓冲区；
5. 解锁返回。

真正的 `send` 不在这里发生；`wl_closure_send` 只是写进 `wl_connection` 的输出缓冲区，等 `wl_display_flush()` 才发到 socket。

### 3. `new_id` 参数的代理创建

`wl_registry_bind()` 有一个 `new_id` 参数。`wl_proxy_marshal_array_flags()` 检测到 `interface` 非空时：

- 分配一个新的客户端对象 ID；
- 创建 `wl_proxy`；
- 把 ID 编码进请求；
- 返回新代理指针。

生成函数返回 `void *`，再强转成 `struct wl_compositor *` 等具体类型。这就是为什么 `wl_registry_bind` 的返回值可以赋给不同类型的对象。

### 4. 版本

`wl_proxy_get_version()` 返回代理创建时协商的版本。生成的 wrapper 会把它传给 marshal，确保新对象继承正确的版本。

- 绑定 global 时传入的 version 不能高于 server 公布的版本；
- 如果使用旧头文件创建对象，version 可能是 0（见 `wl_display` 的兼容注释）；
- 发送新版本才有的请求前，必须检查 `wl_proxy_get_version()`。

### 5. 监听器：`wl_proxy_add_listener`

```c
int wl_proxy_add_listener(struct wl_proxy *proxy,
                          void (**implementation)(void), void *data);
```

它只做两件事：

- 把 `implementation` 存到 `proxy->object.implementation`；
- 把 `data` 存到 `proxy->user_data`。

同一个 proxy **只能注册一次** listener；重复注册返回 -1。需要更换回调时，先用 `wl_proxy_add_dispatcher`/自定义 dispatcher，或者销毁重建对象。

生成的 `wl_registry_add_listener()` 只是把它包装成类型安全的 `struct wl_registry_listener *`。

### 6. 销毁：zombie 与 delete_id

客户端对象 ID 由客户端分配，但释放要等服务端确认：

```c
wl_proxy_destroy(proxy);
```

- 如果对象已经收到 `delete_id`，直接从对象表移除；
- 否则把它标记成 zombie，等服务端 `wl_display.delete_id`；
- 期间 ID 不能被复用。

这是为了防止“客户端刚销毁对象，服务端还有事件在路上”导致 ID 复用冲突。`display_event` 里的 `delete_id` 处理会清理 zombie。

### 7. `WL_MARSHAL_FLAG_DESTROY`

有些生成 wrapper 会在发送请求的同时销毁 proxy：

```c
wl_proxy_marshal_flags(..., WL_MARSHAL_FLAG_DESTROY, ...);
```

这样“发送 + 销毁”在同一把 display 锁内完成，避免中间被其他线程插入。对 `wl_callback`、一次性对象很有用。

### 8. `wl_proxy` 与事件队列

`proxy->queue` 决定它的事件进入哪个队列。新代理通常继承工厂对象的队列；可以用 `wl_proxy_set_queue()` 改。

不同队列可以由不同线程分发，这就是客户端多线程事件处理的基础。第 4 章详细讲。

## 自己验证

```sh
WAYLAND_DEBUG=client ./your-client
```

`WAYLAND_DEBUG` 会打印每个请求的 interface/opcode/参数，以及对象 ID。

用 gdb 在 `wl_proxy_marshal_array_flags` 下断点，查看：

- `proxy->object.interface->name`
- `message->name`
- `message->signature`
- `new_proxy` 的 ID

## 练习

1. 用 `wl_proxy_get_id()`/`wl_proxy_get_version()` 打印客户端对象信息。
2. 写一个 wrapper，统计某类请求的发送次数（提示：包一层 marshal）。
3. 解释为什么 `wl_proxy_destroy` 需要 zombie/delete_id。
4. 找到 `wl_proxy_set_queue`，说明它影响什么。
5. 用 `wl_proxy_add_dispatcher` 实现一个简单的日志 dispatcher。

---

下一章：事件队列、`wl_display_dispatch`、`wl_display_prepare_read`，以及如何把 Wayland fd 接进自己的 poll/epoll。
