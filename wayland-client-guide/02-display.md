# 第 2 章 · wl_display：连接与客户端上下文

> [← 上一章](01-project-map.md) · [返回目录](README.md) · [下一章：wl_proxy →](03-proxy.md)

本章源码：`src/wayland-client.c`（`struct wl_display` 约 83–111 行；`wl_display_connect_to_fd()` 约 1235–1345 行；`wl_display_connect()` 约 1352–1385 行；`wl_display_disconnect()` 约 1392–1410 行）。

## 先看代码

```c
struct wl_display {
    struct wl_proxy proxy;
    struct wl_connection *connection;

    int last_error;

    struct {
        uint32_t code;
        const struct wl_interface *interface;
        uint32_t id;
    } protocol_error;

    int fd;
    struct wl_map objects;
    struct wl_event_queue display_queue;
    struct wl_event_queue default_queue;
    pthread_mutex_t mutex;

    int reader_count;
    uint32_t read_serial;
    pthread_cond_t reader_cond;
};
```

连接 socket：

```c
WL_EXPORT struct wl_display *
wl_display_connect_to_fd(int fd)
{
    struct wl_display *display = zalloc(sizeof *display);
    if (display == NULL) {
        close(fd);
        return NULL;
    }

    display->fd = fd;
    wl_map_init(&display->objects, WL_MAP_CLIENT_SIDE);
    wl_event_queue_init(&display->default_queue, display, "Default Queue");
    wl_event_queue_init(&display->display_queue, display, "Display Queue");
    pthread_mutex_init(&display->mutex, NULL);
    pthread_cond_init(&display->reader_cond, NULL);
    display->reader_count = 0;

    wl_map_insert_at(&display->objects, 0, 0, NULL);
    display->proxy.object.id = wl_map_insert_new(&display->objects, 0, display);
    display->proxy.object.interface = &wl_display_interface;
    display->proxy.display = display;
    display->proxy.object.implementation = (void (**)(void)) &display_listener;
    display->proxy.user_data = display;
    display->proxy.queue = &display->default_queue;
    display->proxy.version = 0;

    display->connection = wl_connection_create(display->fd, 0);
    if (display->connection == NULL)
        goto err_connection;

    return display;
}
```

`wl_display_connect()` 的路径选择：

```c
WL_EXPORT struct wl_display *
wl_display_connect(const char *name)
{
    char *connection = getenv("WAYLAND_SOCKET");

    if (connection) {
        /* 解析 fd 数字，设置 FD_CLOEXEC，unsetenv */
        ...
    } else {
        fd = connect_to_socket(name);
        if (fd < 0)
            return NULL;
    }

    return wl_display_connect_to_fd(fd);
}
```

## 逐段解析

### 1. `wl_display` 是一个特殊的 `wl_proxy`

`struct wl_display` 的第一个字段就是 `struct wl_proxy proxy`。这意味着：

- `wl_display` 本身也是协议对象，ID 固定（通常是 1）；
- 它可以接收 `wl_display.error`、`wl_display.delete_id` 事件；
- `wl_proxy` 的通用函数可以作用于它；
- 但它还有连接、对象表、事件队列、线程同步等额外字段。

`display->proxy.object.interface = &wl_display_interface`，实现是内部的 `display_listener`（处理 `error`/`delete_id`）。

### 2. 连接路径由环境变量决定

`wl_display_connect(name)`：

1. 如果设置了 `WAYLAND_SOCKET`，把它当成已打开的 fd 数字，直接使用；
2. 否则调用 `connect_to_socket(name)`：
   - `name == NULL` 时取 `WAYLAND_DISPLAY`，默认 `wayland-0`；
   - 相对路径拼到 `XDG_RUNTIME_DIR` 下；
   - 绝对路径直接使用；
   - 连接 Unix socket。

这就是为什么：

```sh
WAYLAND_DISPLAY=wayland-1 ./client
```

能连接到不同的 compositor。

`WAYLAND_SOCKET` 是给“父进程已经建好 socketpair”的场景用的，常见于测试、沙箱、Xwayland。

### 3. 两个事件队列

`wl_display` 初始化了两个队列：

- `default_queue`：普通对象事件默认放这里；
- `display_queue`：`wl_display` 自身的特殊事件（`delete_id` 等）放这里。

为什么分开？因为 `delete_id` 必须及时处理，不能被业务队列阻塞。分发时 `display_queue` 总会先被清空。

### 4. 对象表是客户端 ID 空间

`display->objects` 是一个 `wl_map`，key 是客户端对象 ID，value 是 `wl_proxy *`。

- `wl_map_insert_at(..., 0, 0, NULL)` 占位 ID 0；
- `wl_map_insert_new` 给 `wl_display` 分配 ID（通常是 1）；
- 之后 `wl_display_get_registry` 等 new_id 请求会继续分配 ID；
- 关闭对象时，客户端 ID 需要等服务端 `delete_id` 才能复用（zombie 机制，下一章讲）。

### 5. 多线程同步

`mutex`、`reader_cond`、`reader_count` 是为多线程读取设计的：

- 多个线程可以同时“准备读”；
- 只有一个线程真正 `read` socket；
- 其他线程等待 `reader_cond`；
- `read_serial` 用来唤醒等待者。

这并不意味着你可以随意在多个线程里调用 `wl_display_dispatch()`；规则是“同一事件队列由同一线程分发”，详见第 4 章。

### 6. `wl_display_get_fd()` 和 `wl_display_flush()`

```c
int fd = wl_display_get_fd(display);
```

把 fd 接入自己的 `poll`/`epoll`。`wl_display_flush()` 把请求缓冲区写到 socket：

```c
if (wl_display_flush(display) == -1 && errno == EAGAIN) {
    /* 等 fd 可写 */
}
```

`flush` 从不阻塞；写不完时返回 `EAGAIN`，需要等 `POLLOUT`。

### 7. `wl_display_disconnect()`

```c
wl_connection_destroy(display->connection);
wl_map_for_each(&display->objects, free_zombies, NULL);
wl_map_release(&display->objects);
wl_event_queue_release(&display->default_queue);
wl_event_queue_release(&display->display_queue);
pthread_mutex_destroy(&display->mutex);
pthread_cond_destroy(&display->reader_cond);
close(display->fd);
free(display);
```

注意：调用 `wl_display_disconnect()` 前应先销毁自己创建的 `wl_proxy`/`wl_event_queue`。库会清理内部队列，但你主动创建的对象泄漏了不会被追踪。

## 自己验证

```sh
WAYLAND_DEBUG=client ./your-client
strace -e trace=connect,sendmsg,recvmsg,poll,ppoll ./your-client
```

用 gdb 在 `wl_display_connect_to_fd` 返回处打印 `*display`，观察 `fd`、`objects`、两个队列。

## 练习

1. 用 `WAYLAND_DISPLAY` 和绝对路径各连接一次，观察 `connect` 的 sockaddr。
2. 用 `WAYLAND_SOCKET` 把一个已打开的 socket fd 传给客户端，验证 `unsetenv` 行为。
3. 打印 `wl_display_get_fd()`，用 `poll` 等它可读，再 `wl_display_dispatch()`。
4. 解释 `display_queue` 和 `default_queue` 分开的原因。
5. 阅读 `wl_display_disconnect`，列出它没有自动释放的资源。

---

下一章：`wl_proxy` 如何表示对象、如何分配 ID、`wl_proxy_marshal_flags` 如何把请求写进连接。
