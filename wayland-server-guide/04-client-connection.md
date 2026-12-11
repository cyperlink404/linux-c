# 第 4 章 · 客户端连接与请求分发

> [← 上一章](03-event-loop.md) · [返回目录](README.md) · [下一章：global 与 resource →](05-globals-resources.md)

本章源码：`src/wayland-server.c`（`struct wl_client` 约 73–89 行；`wl_client_create()` 约 585–640 行；`wl_client_connection_data()` 约 366–535 行；`socket_data()` 约 1835–1853 行）。

## 先看代码

客户端结构：

```c
struct wl_client {
    struct wl_connection *connection;
    struct wl_event_source *source;
    struct wl_display *display;
    struct wl_resource *display_resource;
    struct wl_list link;
    struct wl_map objects;
    struct wl_priv_signal destroy_signal;
    struct wl_priv_signal destroy_late_signal;
    pid_t pid;
    uid_t uid;
    gid_t gid;
    bool error;
    struct wl_priv_signal resource_created_signal;
    void *data;
    wl_user_data_destroy_func_t data_dtor;
};
```

创建客户端（节选）：

```c
WL_EXPORT struct wl_client *
wl_client_create(struct wl_display *display, int fd)
{
    struct wl_client *client;

    client = zalloc(sizeof *client);
    if (client == NULL)
        return NULL;

    client->display = display;
    client->source = wl_event_loop_add_fd(display->loop, fd,
                         WL_EVENT_READABLE,
                         wl_client_connection_data, client);
    if (!client->source)
        goto err_client;

    if (wl_os_socket_peercred(fd, &client->uid, &client->gid,
                              &client->pid) != 0)
        goto err_source;

    client->connection = wl_connection_create(fd, display->max_buffer_size);
    if (client->connection == NULL)
        goto err_source;

    wl_map_init(&client->objects, WL_MAP_SERVER_SIDE);
    wl_map_insert_at(&client->objects, 0, 0, NULL);

    wl_priv_signal_init(&client->destroy_signal);
    wl_priv_signal_init(&client->destroy_late_signal);
    bind_display(client, display);

    wl_list_insert(display->client_list.prev, &client->link);
    wl_priv_signal_emit(&display->create_client_signal, client);
    return client;
}
```

请求处理主循环（大幅节选）：

```c
static int
wl_client_connection_data(int fd, uint32_t mask, void *data)
{
    struct wl_client *client = data;
    struct wl_connection *connection = client->connection;
    struct wl_resource *resource;
    struct wl_closure *closure;
    const struct wl_message *message;
    uint32_t p[2];
    int opcode, size;
    int len = 0;

    if (mask & WL_EVENT_HANGUP) {
        wl_client_destroy(client);
        return 1;
    }

    if (mask & WL_EVENT_WRITABLE)
        wl_connection_flush(connection);

    len = 0;
    if (mask & WL_EVENT_READABLE)
        len = wl_connection_read(connection);

    while (len >= 0 && (size_t)len >= sizeof p) {
        wl_connection_copy(connection, p, sizeof p);
        opcode = p[1] & 0xffff;
        size = p[1] >> 16;

        if (size > WL_MAX_MESSAGE_SIZE) {
            wl_resource_post_error(client->display_resource,
                                   WL_DISPLAY_ERROR_INVALID_METHOD,
                                   "message length too large");
            break;
        }

        if (len < size)
            break;

        resource = wl_map_lookup(&client->objects, p[0]);
        if (resource == NULL) {
            wl_resource_post_error(client->display_resource,
                                   WL_DISPLAY_ERROR_INVALID_OBJECT,
                                   "invalid object %u", p[0]);
            break;
        }

        message = &resource->object.interface->methods[opcode];
        closure = wl_connection_demarshal(connection, size,
                                          &client->objects, message);
        wl_closure_invoke(closure, WL_CLOSURE_INVOKE_SERVER,
                          &resource->object, opcode, client);
        wl_closure_destroy(closure);
        len = wl_connection_pending_input(connection);
    }

    if (client->error)
        destroy_client_with_error(client, "error in client communication");

    return 1;
}
```

## 逐段解析

### 1. 一个客户端 = 一个 fd 事件源 + 一个连接对象

`wl_client_create()` 做四件事：

1. 把 socket fd 注册到 display 的 event loop，回调是 `wl_client_connection_data()`；
2. 用 `SO_PEERCRED` 取 `pid/uid/gid`，用于权限判断和日志；
3. 创建 `wl_connection`，内部有输入/输出环形缓冲区和 fd 队列；
4. 初始化对象表 `objects`，并绑定 `wl_display` 本身（对象 ID 1）。

注意：`wl_client_create()` 接管 fd 所有权；失败时调用者要 `close(fd)`。

### 2. 对象表：客户端 ID ↔ 服务端 resource

`struct wl_map objects` 保存这个客户端的对象映射：

- key 是客户端分配的 object ID；
- value 是服务端的 `struct wl_resource *`；
- `WL_MAP_SERVER_SIDE` 表示这是服务端视角的对象表。

`wl_display` 本身是特殊对象，ID 固定为 1（`WL_SERVER_ID_START` 之前的小 ID 由协议保留）。`bind_display()` 创建 `client->display_resource` 并设置 `display_interface`。

### 3. 消息头只有 8 字节

Wayland wire format 的每条消息开头：

```text
uint32_t object_id;
uint32_t size_opcode;   /* 高 16 位 size，低 16 位 opcode */
```

所以：

```c
opcode = p[1] & 0xffff;
size   = p[1] >> 16;
```

`size` 包含 8 字节头和参数，必须是 4 的倍数。代码先检查“消息是否完整到达”，不完整就退出循环，等待下一次可读事件。

### 4. 多层校验

在调用你的实现之前，libwayland 会检查：

- `size <= WL_MAX_MESSAGE_SIZE`：防止恶意超长消息耗尽内存；
- `size` 是否已经全部读入；
- object ID 是否存在；
- opcode 是否小于 `interface->method_count`；
- 资源版本是否满足消息的 `since` 版本；
- 参数解码是否成功、对象参数能否在对象表中找到。

任何一步失败都会发 `wl_display.error` 并标记 `client->error`，随后销毁客户端。

### 5. 从字节到函数调用

`wl_connection_demarshal()` 把 wire 数据解析成 `struct wl_closure`，里面保存：

- 消息签名；
- `uint32/string/object/new_id/array/fd` 等参数；
- 参数中的 object id 已经通过 `wl_closure_lookup_objects()` 转换成 `wl_resource *`。

然后：

- 普通 C 实现：`wl_closure_invoke()` 用 libffi 按函数签名调用 `resource->object.implementation[opcode]`；
- 非 C 语言绑定/自定义调度器：`wl_closure_dispatch()` 调用 `resource->dispatcher`。

下一章会看到 `implementation` 是怎么设置的。

### 6. accept 的入口

```c
static int
socket_data(int fd, uint32_t mask, void *data)
{
    struct wl_display *display = data;
    int client_fd = wl_os_accept_cloexec(fd, NULL, NULL);

    if (client_fd < 0)
        wl_log("failed to accept: %s\n", strerror(errno));
    else if (!wl_client_create(display, client_fd))
        close(client_fd);

    return 1;
}
```

监听 socket 本身也是 event loop 的 fd source。`wl_display_add_socket_auto()` 会：

- 创建 `AF_LOCAL`/`SOCK_STREAM` socket；
- 绑定 `$XDG_RUNTIME_DIR/wayland-N`；
- 用 lock file 防止多个 compositor 抢同一个名字；
- `listen(fd, 128)`；
- 把 fd 注册为 `socket_data` 的源。

## 你可以自己验证

```sh
WAYLAND_DEBUG=server ./server
strace -f -e trace=accept4,recvfrom,sendto,epoll_wait ./server
```

用 gdb 在 `wl_client_connection_data` 断点，打印 `p[0]`、`p[1]`、`opcode`、`size`，再观察 `resource->object.interface->name`。

## 读代码练习

1. 计算一条 `wl_display.sync` 请求的 `size`，在 `wl_client_connection_data` 中验证。
2. 如果客户端发送一个不存在的 object ID，libwayland 会发送什么错误？找到对应代码。
3. 解释 `wl_connection_read()` 返回 0 和返回 -1/EAGAIN 的区别。
4. 用 `gdb` 在 `wl_closure_invoke` 断点，查看 libffi 如何把参数转成 C 函数调用。

---

下一章：`wl_global`、`wl_registry`、`wl_resource` 三者的关系，以及 `wl_resource_set_implementation()` 如何把请求接到你的回调。
