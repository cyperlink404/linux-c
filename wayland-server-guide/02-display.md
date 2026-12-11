# 第 2 章 · wl_display：服务端上下文

> [← 上一章](01-project-map.md) · [返回目录](README.md) · [下一章：事件循环 →](03-event-loop.md)

本章源码：`src/wayland-server.c`（`struct wl_display` 约 91–116 行；`wl_display_create()` 约 1274–1337 行；`wl_display_run()` 约 1735–1744 行）。

## 先看代码

```c
struct wl_display {
    struct wl_event_loop *loop;
    bool run;

    uint32_t next_global_name;
    uint32_t serial;

    struct wl_list registry_resource_list;
    struct wl_list global_list;
    struct wl_list socket_list;
    struct wl_list client_list;
    struct wl_list protocol_loggers;

    struct wl_priv_signal destroy_signal;
    struct wl_priv_signal create_client_signal;

    struct wl_array additional_shm_formats;

    wl_display_global_filter_func_t global_filter;
    void *global_filter_data;

    int terminate_efd;
    struct wl_event_source *term_source;

    size_t max_buffer_size;
};
```

创建流程（省略了环境变量和错误分支）：

```c
WL_EXPORT struct wl_display *
wl_display_create(void)
{
    struct wl_display *display;

    display = zalloc(sizeof *display);
    if (display == NULL)
        return NULL;

    display->loop = wl_event_loop_create();
    if (display->loop == NULL) {
        free(display);
        return NULL;
    }

    display->terminate_efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (display->terminate_efd < 0)
        goto err_eventfd;

    display->term_source = wl_event_loop_add_fd(display->loop,
                            display->terminate_efd,
                            WL_EVENT_READABLE,
                            handle_display_terminate,
                            NULL);
    if (display->term_source == NULL)
        goto err_term_source;

    wl_list_init(&display->global_list);
    wl_list_init(&display->socket_list);
    wl_list_init(&display->client_list);
    wl_list_init(&display->registry_resource_list);
    wl_list_init(&display->protocol_loggers);

    wl_priv_signal_init(&display->destroy_signal);
    wl_priv_signal_init(&display->create_client_signal);

    display->next_global_name = 1;
    display->serial = 0;
    display->max_buffer_size = WL_BUFFER_DEFAULT_MAX_SIZE;
    wl_array_init(&display->additional_shm_formats);

    return display;
}
```

主循环：

```c
WL_EXPORT void
wl_display_run(struct wl_display *display)
{
    display->run = true;

    while (display->run) {
        wl_display_flush_clients(display);
        if (wl_event_loop_dispatch(display->loop, -1) < 0)
            break;
    }
}
```

## 逐段解析

### 1. `wl_display` 是“服务端上下文”，不是 socket

很多初学者以为 `wl_display` 对应一个 socket。实际上：

- **socket 对象是 `struct wl_socket`**，可以有很多个；
- **客户端是 `struct wl_client`**，每个连接一个；
- **`wl_display` 是它们共同的根**，持有事件循环、global 列表、client 列表、序列号等。

一个进程通常只有一个 `wl_display`。合成器的所有客户端、全局对象、socket 都挂在它下面。

### 2. 事件循环是第一个被创建的东西

`display->loop = wl_event_loop_create()` 先于 socket、global、client。原因：

- socket 监听和客户端 fd 都要注册到事件循环；
- `wl_display_run()` 的核心就是 `wl_event_loop_dispatch()`；
- 定时器、idle、信号等也都走同一个 loop。

下一章会拆开 `wl_event_loop_create()`。

### 3. `terminate_efd`：用 eventfd 唤醒阻塞中的 epoll

`wl_display_run()` 通常阻塞在 `epoll_wait`。如果另一个线程或信号处理逻辑调用 `wl_display_terminate()`，怎么让阻塞的 loop 醒来？

```c
WL_EXPORT void
wl_display_terminate(struct wl_display *display)
{
    uint64_t terminate = 1;

    display->run = false;
    write(display->terminate_efd, &terminate, sizeof terminate);
}
```

`terminate_efd` 是一个 nonblocking eventfd，被注册为 loop 的 fd source。写一个 8 字节值后，epoll 返回，`handle_display_terminate()` 读掉计数，`wl_display_run()` 看到 `run == false` 退出。

这是“self-pipe/eventfd 唤醒事件循环”的标准模式，和第 15 章的 eventfd 用法一致。

### 4. 五条链表各有分工

| 链表 | 内容 | 谁遍历 |
|------|------|--------|
| `global_list` | 所有 `wl_global` | `wl_display_create`/registry 通告 |
| `socket_list` | 所有监听 socket | `wl_display_destroy` 清理 |
| `client_list` | 所有 `wl_client` | `wl_display_flush_clients`、销毁 |
| `registry_resource_list` | 所有 `wl_registry` 资源 | 新 global 创建时发通告 |
| `protocol_loggers` | 协议日志器 | 收发消息时调用 |

`next_global_name` 从 1 开始，因为 0 保留给 `wl_display` 自身。`serial` 用于 `wl_display.sync` 等需要序列号的场景。

### 5. 两个信号：销毁与新建客户端

`wl_priv_signal` 是库内部的信号实现（公开 API 的 `wl_signal` 在 `wayland-util.h`）。这里有两个关键信号：

- `destroy_signal`：`wl_display_destroy()` 时通知监听者；
- `create_client_signal`：`wl_client_create()` 成功后通知监听者。

为什么用私有信号？公开的 `wl_signal` 在 1.x 中字段是公开的，库需要更严格的“发射期间不能修改监听器链表”语义；`wl_priv_signal` 用 `listener_list` + `emit_list` 实现安全发射。

### 6. shm 格式是可扩展数组

`additional_shm_formats` 允许合成器通过 `wl_display_add_shm_format()` 增加额外的 `wl_shm` 像素格式。默认支持 ARGB8888/XRGB8888，其他格式（如 `WL_SHM_FORMAT_NV12`）需要显式注册。

### 7. `wl_display_destroy()` 的顺序

```c
wl_priv_signal_final_emit(&display->destroy_signal, display);

wl_list_for_each_safe(s, next, &display->socket_list, link)
    wl_socket_destroy(s);

close(display->terminate_efd);
wl_event_source_remove(display->term_source);
wl_event_loop_destroy(display->loop);

wl_list_for_each_safe(global, gnext, &display->global_list, link)
    free(global);

free(display);
```

顺序很重要：

1. 先发 destroy 信号，让使用者清理自己的资源；
2. 关闭 socket、移除 event source；
3. 销毁事件循环；
4. 释放 global；
5. 释放 display。

注意：`wl_display_destroy()` **不会**自动销毁所有 client。正确做法是先调用 `wl_display_destroy_clients(display)`，再 `wl_display_destroy(display)`。否则客户端资源可能泄漏或触发 use-after-free。

## 你可以自己验证

```sh
# 在最小 server 里打印 display 指针和 loop 指针
WAYLAND_DEBUG=server ./server
strace -e trace=epoll_wait,eventfd2,read,write ./server
```

用 gdb 在 `wl_display_create` 返回处断点，打印 `*display`，对照结构体字段。

## 读代码练习

1. 找到 `wl_display_destroy()`，解释为什么 `wl_display_destroy_clients()` 要单独调用。
2. 把 `wl_display_run()` 改成 `while (1) wl_event_loop_dispatch(loop, 1000)`，观察 `wl_display_terminate()` 是否还能退出。
3. 找到 `handle_display_terminate()`，说明 eventfd 的读操作为什么可以忽略返回值。
4. 用 `gdb` 在 `wl_display_create` 后打印 `display->client_list`，确认它是空链表。

---

下一章拆开 `wl_event_loop`：epoll、事件源接口、timerfd，以及为什么 libwayland 的定时器要自己维护一个堆。
