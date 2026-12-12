# 第 6 章 · 监听器、closure 与错误处理

> [← 上一章](05-registry-scanner.md) · [返回目录](README.md) · [下一章：shm buffer →](07-shm-buffer.md)

本章源码：`src/wayland-client.c`（`wl_proxy_add_listener()` 约 656 行；`dispatch_event()` 约 1696 行；`read_events()` 约 1742 行；`wl_display_get_error()` 约 2371 行）；`src/connection.c`（`wl_connection_demarshal()` 约 891 行）。

## 先看代码

```c
WL_EXPORT int
wl_proxy_add_listener(struct wl_proxy *proxy,
                      void (**implementation)(void), void *data)
{
    if (proxy->object.implementation || proxy->dispatcher) {
        wl_log("proxy %p already has listener\n", proxy);
        return -1;
    }

    proxy->object.implementation = implementation;
    proxy->user_data = data;
    return 0;
}
```

事件分发：

```c
static void
dispatch_event(struct wl_display *display, struct wl_event_queue *queue)
{
    closure = wl_container_of(queue->event_list.next, closure, link);
    wl_list_remove(&closure->link);
    opcode = closure->opcode;

    validate_closure_objects(closure);
    proxy = closure->proxy;

    if (proxy->flags & WL_PROXY_FLAG_DESTROYED) {
        destroy_queued_closure(closure);
        return;
    }

    pthread_mutex_unlock(&display->mutex);

    if (proxy->dispatcher)
        wl_closure_dispatch(closure, proxy->dispatcher, &proxy->object, opcode);
    else if (proxy->object.implementation)
        wl_closure_invoke(closure, WL_CLOSURE_INVOKE_CLIENT,
                          &proxy->object, opcode, proxy->user_data);

    pthread_mutex_lock(&display->mutex);
    destroy_queued_closure(closure);
}
```

## 逐段解析

### 1. listener 是一个函数指针数组

生成的监听器结构：

```c
struct wl_registry_listener {
    void (*global)(void *data, struct wl_registry *registry,
                   uint32_t name, const char *interface, uint32_t version);
    void (*global_remove)(void *data, struct wl_registry *registry,
                          uint32_t name);
};
```

它的**内存布局**和 `void (**)(void)` 数组一致，所以 `wl_registry_add_listener` 可以直接强转：

```c
wl_proxy_add_listener((struct wl_proxy *)registry,
                      (void (**)(void))listener, data);
```

每个 opcode 对应数组下标。生成头文件保证顺序与协议 XML 一致。

### 2. 事件到达后的路径

```text
socket → wl_connection_read
       → queue_event() 解析 8 字节头
       → wl_closure_demarshal() 解析参数
       → 找到 proxy，挂到 proxy->queue->event_list
       → wl_display_dispatch → dispatch_event
       → wl_closure_invoke → listener[opcode] (data, proxy, args...)
```

`wl_closure` 保存解码后的参数；`wl_closure_invoke` 用 libffi 按 C 函数签名调用 listener。

### 3. 回调执行时 display 锁是释放的

`dispatch_event` 在调用 listener 前 `pthread_mutex_unlock(&display->mutex)`。因此回调里可以：

- 发送新请求（`wl_surface_attach` 等）；
- 创建/销毁其他 proxy；
- 调用 `wl_display_dispatch_pending`。

但不要销毁正在分发的 proxy：closure 仍然引用它，`destroy_queued_closure` 会再访问。需要延迟销毁（例如标记后下一轮删）。

### 4. listener 的生命周期

`proxy->object.implementation` 指向**静态 listener 结构**，通常是：

```c
static const struct wl_registry_listener registry_listener = {...};
```

不要在栈上创建 listener 后注册然后返回；proxy 会一直持有指针。确保 listener 在 proxy 生命周期内有效。

`user_data` 也一样：它只是 `void *`，库不管理生命周期。

### 5. 事件参数里的对象生命周期

`wl_closure_lookup_objects` 把 object ID 解析成 `wl_proxy *`，但不增加引用。回调参数里的对象可能：

- 在回调前被销毁（`validate_closure_objects` 会把已销毁对象置 NULL）；
- 在回调返回后被销毁。

不要在回调里长期保存参数指针，除非自己 `ref`（客户端 API 没有通用 ref，需业务层管理）或复制数据。

### 6. 错误处理

`wl_display.error` 是致命错误：

```c
int err = wl_display_get_error(display);
if (err == EPROTO) {
    const struct wl_interface *iface;
    uint32_t id;
    uint32_t code = wl_display_get_protocol_error(display, &iface, &id);
    fprintf(stderr, "protocol error %u on %s#%u\n",
            code, iface ? iface->name : "?", id);
}
```

错误发生后 display 不可用，应销毁/重连。

### 7. dispatcher：语言绑定/自定义分发

`wl_proxy_add_dispatcher()` 允许你接管事件分发：

```c
int wl_proxy_add_dispatcher(struct wl_proxy *proxy,
                            wl_dispatcher_func_t dispatcher,
                            const void *implementation, void *data);
```

C 代码通常用 listener；脚本语言绑定用 dispatcher，把 opcode/签名映射到动态函数调用。

### 8. 事件顺序

- 同一队列按到达顺序分发；
- `display_queue` 先于普通队列清空；
- 不同队列之间没有全局顺序保证；
- 多线程各自分发不同队列时，回调可能并发。

## 自己验证

```sh
WAYLAND_DEBUG=client ./list_globals
strace -e trace=recvmsg,poll,ppoll ./list_globals
```

用 gdb 在 `dispatch_event` 下断点，查看 `closure->message->name`、`closure->opcode`、`proxy->object.interface->name`。

## 练习

1. 给 `list_globals` 加 `wl_display` 的 error listener，打印协议错误。
2. 在 registry 回调里 bind 一个对象，并给它注册 listener。
3. 故意在回调里销毁正在分发的 proxy，观察行为（不要在生产代码里这样做）。
4. 用 `wl_proxy_add_dispatcher` 写一个日志 dispatcher。
5. 解释 `validate_closure_objects` 的作用，以及它不能解决什么。

---

下一章：`wl_shm` buffer、共享内存和 fd 传递。
