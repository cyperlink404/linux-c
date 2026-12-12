# 第 4 章 · 事件队列、读取与分发

> [← 上一章](03-proxy.md) · [返回目录](README.md) · [下一章：registry 与 scanner →](05-registry-scanner.md)

本章源码：`src/wayland-client.c`（`struct wl_event_queue` 约 76–81 行；`wl_display_dispatch_queue_timeout()` 约 2088 行；`wl_display_prepare_read_queue()` 约 1975 行；`wl_display_read_events()` 约 1840 行；`wl_display_dispatch_pending()` 约 2332 行）。

## 先看代码

```c
struct wl_event_queue {
    struct wl_list event_list;
    struct wl_list proxy_list;
    struct wl_display *display;
    char *name;
};
```

简单分发：

```c
WL_EXPORT int
wl_display_dispatch(struct wl_display *display)
{
    return wl_display_dispatch_queue(display, &display->default_queue);
}
```

内部读取/分发（节选）：

```c
WL_EXPORT int
wl_display_dispatch_queue_timeout(struct wl_display *display,
                                  struct wl_event_queue *queue,
                                  const struct timespec *timeout)
{
    if (wl_display_prepare_read_queue(display, queue) == -1)
        return wl_display_dispatch_queue_pending(display, queue);

    /* flush；EAGAIN 时等 POLLOUT */
    ...
    /* poll；可读时 read_events */
    ...
    ret = wl_display_read_events(display);
    ...
    ret = wl_display_dispatch_queue_pending(display, queue);
    ...
}
```

外部事件循环的正确用法（来自 man/注释）：

```c
while (wl_display_prepare_read_queue(display, queue) != 0)
    wl_display_dispatch_queue_pending(display, queue);
wl_display_flush(display);

ret = poll(fds, nfds, -1);
if (has_error(ret))
    wl_display_cancel_read(display);
else
    wl_display_read_events(display);

wl_display_dispatch_queue_pending(display, queue);
```

## 逐段解析

### 1. 事件队列保存“还没分发的 closure”

`event_list` 是一个 `wl_list`，每个节点是 `wl_closure`（解码后的协议消息）。事件到达时，`queue_event()` 根据对象 ID 找到 `wl_proxy`，把 closure 挂到 `proxy->queue->event_list`。

`proxy_list` 记录哪些 proxy 属于这个队列，销毁队列时可以检查泄漏。

### 2. 两个内置队列

- `display_queue`：`wl_display` 自身事件（`error`、`delete_id`）；
- `default_queue`：普通对象默认队列。

`dispatch_queue()` 总是先清空 `display_queue`，再分发目标队列。这样 `delete_id` 不会被业务事件堵住。

### 3. `wl_display_dispatch` 是“阻塞读 + 分发”

`wl_display_dispatch(display)`：

1. 尝试 `wl_display_prepare_read_queue(default_queue)`；
2. 如果队列已有事件（返回 -1/EAGAIN），直接 `dispatch_pending`；
3. 否则 flush 请求；
4. `poll` display fd；
5. `read_events` 把 socket 数据解码成 closure 并入队；
6. `dispatch_pending` 调用 listener。

如果队列为空，它会阻塞；如果不想阻塞，用 `wl_display_dispatch_pending()`。

### 4. `wl_display_roundtrip` 是“同步屏障”

```c
wl_display_roundtrip(display);
```

它发送一个 `wl_display.sync` 请求，然后不断 dispatch，直到收到 `wl_callback.done`。用途：

- 连接后等待 registry 的 initial global 事件；
- 确保之前的请求都被服务端处理；
- 测试/调试。

注意：它可能分发其他事件；不能在“已 prepare_read”状态下调用，否则死锁。

### 5. 多线程读取协议

`wl_display` 允许多个线程“准备读”，但只有一个线程真正读 socket：

- `wl_display_prepare_read_queue()`：声明“我要读”，如果队列非空返回 -1；
- `wl_display_read_events()`：真正读；如果多个线程准备，最后一个进入的读，其他等待；
- `wl_display_cancel_read()`：放弃读取意图（poll 失败/超时）。

规则：

- 每个事件队列应由固定线程分发；
- 不要在 `prepare_read` 和 `read_events` 之间调用 `wl_display_dispatch`；
- 失败路径必须 `cancel_read`，否则其他线程可能死锁。

### 6. 为什么不能直接 `poll` + `wl_display_dispatch`

`wl_display_dispatch` 内部也会 prepare/read。如果你先 `poll`（没有 prepare），然后另一个线程读走了数据，你的 `dispatch` 可能阻塞或死锁。

正确方式：

- 用 `wl_display_dispatch` 全权负责；
- 或严格按 `prepare_read → poll → read_events/cancel_read → dispatch_pending` 的顺序。

### 7. 事件分发：`dispatch_event`

```c
static void
dispatch_event(struct wl_display *display, struct wl_event_queue *queue)
{
    closure = wl_container_of(queue->event_list.next, closure, link);
    wl_list_remove(&closure->link);
    proxy = closure->proxy;
    ...
    pthread_mutex_unlock(&display->mutex);

    if (proxy->dispatcher)
        wl_closure_dispatch(closure, proxy->dispatcher, ...);
    else if (proxy->object.implementation)
        wl_closure_invoke(closure, WL_CLOSURE_INVOKE_CLIENT,
                          &proxy->object, opcode, proxy->user_data);

    pthread_mutex_lock(&display->mutex);
    destroy_queued_closure(closure);
}
```

注意：回调执行时**释放 display 锁**，所以回调里可以安全调用其他 Wayland API；但不要在回调里销毁正在分发的对象（closure 还引用它）。

### 8. 错误

`wl_display.error` 是致命错误：

- `wl_display_get_error(display)` 返回错误码；
- 如果是 `EPROTO`，用 `wl_display_get_protocol_error()` 取 interface/code/id；
- 错误发生后 display 不可再用，通常直接退出/重连。

## 自己验证

```sh
WAYLAND_DEBUG=client ./your-client
strace -e trace=poll,ppoll,recvmsg,sendmsg ./your-client
```

用 gdb 在 `dispatch_event` 下断点，观察 `queue->name`、`proxy->object.interface->name`、`closure->opcode`。

## 练习

1. 用 `wl_display_dispatch_pending` 写一个非阻塞轮询循环。
2. 用 `wl_display_prepare_read` + `poll` + `read_events` 接入自己的事件循环。
3. 创建两个 `wl_event_queue`，把不同 proxy 分到不同队列，用两个线程分发。
4. 解释 `wl_display_roundtrip` 为什么不能在 prepared read 状态下调用。
5. 用 `WAYLAND_DEBUG=client` 观察 `wl_display.delete_id` 和 zombie 的清理。

---

下一章：registry、global、bind，以及 `wayland-scanner` 生成的客户端代码。
