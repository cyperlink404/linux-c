# 第 5 章 · global、registry 与 resource

> [← 上一章](04-client-connection.md) · [返回目录](README.md) · [下一章：wire format 与 closure →](06-wire-closure.md)

本章源码：`src/wayland-server.c`（`struct wl_global` 约 123–141 行；`wl_global_create()` 约 1456–1505 行；`registry_bind()` 约 1060–1095 行；`struct wl_resource` 约 143–157 行；`wl_resource_create()` 约 2240–2290 行）。

## 先看代码

```c
struct wl_global {
    struct wl_display *display;
    const struct wl_interface *interface;
    struct wl_list offer_list;
    uint32_t name;
    uint32_t version;
    void *data;
    wl_global_bind_func_t bind;
    wl_global_withdrawn_func_t withdrawn;
    struct wl_list link;
    bool unpublished;
};

struct wl_resource {
    struct wl_object object;
    wl_resource_destroy_func_t destroy;
    struct wl_list link;
    struct wl_signal deprecated_destroy_signal;
    struct wl_client *client;
    void *data;
    int version;
    wl_dispatcher_func_t dispatcher;
    struct wl_priv_signal destroy_signal;
};
```

创建 global：

```c
WL_EXPORT struct wl_global *
wl_global_create(struct wl_display *display,
                 const struct wl_interface *interface, int version,
                 void *data, wl_global_bind_func_t bind)
{
    struct wl_global *global;
    struct wl_resource *resource;

    if (version < 1 || version > interface->version)
        return NULL;

    global = zalloc(sizeof *global);
    if (global == NULL)
        return NULL;

    global->display = display;
    global->name = display->next_global_name++;
    global->interface = interface;
    global->version = version;
    global->data = data;
    global->bind = bind;
    global->withdrawn = NULL;
    global->unpublished = false;

    wl_list_insert(display->global_list.prev, &global->link);
    wl_list_init(&global->offer_list);

    wl_list_for_each(resource, &display->registry_resource_list, link)
        if (wl_global_is_visible(resource->client, global))
            wl_global_publish(global, resource);

    return global;
}
```

绑定请求：

```c
static void
registry_bind(struct wl_client *client,
              struct wl_resource *resource, uint32_t name,
              const char *interface, uint32_t version, uint32_t id)
{
    struct wl_global *global;
    struct wl_registry *registry = resource->data;
    struct wl_display *display = registry->display;

    wl_list_for_each(global, &display->global_list, link)
        if (global->name == name)
            break;

    if (&global->link == &display->global_list ||
        !wl_global_is_visible(client, global))
        wl_resource_post_error(...);
    else if (strcmp(global->interface->name, interface) != 0)
        wl_resource_post_error(...);
    else if (version == 0 || global->version < version)
        wl_resource_post_error(...);
    else
        global->bind(client, global->data, version, id);
}
```

创建 resource：

```c
WL_EXPORT struct wl_resource *
wl_resource_create(struct wl_client *client,
                   const struct wl_interface *interface,
                   int version, uint32_t id)
{
    struct wl_resource *resource = zalloc(sizeof *resource);
    if (resource == NULL)
        return NULL;

    if (id == 0) {
        id = wl_map_insert_new(&client->objects, 0, NULL);
        if (id == 0) {
            free(resource);
            return NULL;
        }
    }

    resource->object.id = id;
    resource->object.interface = interface;
    resource->object.implementation = NULL;
    wl_signal_init(&resource->deprecated_destroy_signal);
    wl_priv_signal_init(&resource->destroy_signal);
    resource->destroy = NULL;
    resource->client = client;
    resource->data = NULL;
    resource->version = version;
    resource->dispatcher = NULL;

    if (wl_map_insert_at(&client->objects, 0, id, resource) < 0) {
        if (errno == EINVAL)
            wl_resource_post_error(client->display_resource, ...);
        free(resource);
        return NULL;
    }

    wl_priv_signal_emit(&client->resource_created_signal, resource);
    return resource;
}
```

## 逐段解析

### 1. global 是“服务器提供的接口实例”

`wl_global` 表示一个对所有客户端可见的接口，例如 `wl_compositor`、`wl_shm`、`xdg_wm_base`。它包含：

- `interface`：接口元数据（方法/事件签名）；
- `name`：在 registry 中的数字名字；
- `version`：服务器实现支持的版本；
- `bind`：客户端绑定该 global 时调用的回调；
- `data`：给 bind 回调的上下文。

`wl_global_create()` 会把它插入 `display->global_list`，并立即向**已经存在的 registry 资源**发送 `wl_registry.global` 事件。新客户端稍后创建 registry 时，`display_get_registry()` 会遍历 global 列表补发。

### 2. registry 是客户端的“目录服务”

`wl_display.get_registry` 创建一个 `wl_registry` 资源。服务端为每个可见 global 发送：

```text
wl_registry.global(name, interface, version)
```

这些事件和请求都不是手写的：发送函数 `wl_registry_send_global()` 由 scanner 生成在 [`generated/wayland-server-protocol.h`](../vendor/wayland-1.26.0/generated/wayland-server-protocol.h)（约 1125 行），`wl_registry_interface` 的签名元数据在 [`generated/wayland-protocol.c`](../vendor/wayland-1.26.0/generated/wayland-protocol.c)（约 179 行）。

客户端拿到 `name` 后，用 `wl_registry.bind(name, interface, version, new_id)` 绑定。服务端 `registry_bind()` 校验：

- global 是否存在；
- 是否被 global filter 隐藏；
- interface 字符串是否匹配；
- 请求的 version 是否在 `[1, global->version]` 内。

校验通过后调用 `global->bind(client, global->data, version, id)`。这个回调是**合成器提供的**，不是 libwayland 自动实现的。

### 3. bind 回调负责创建 resource 并设置实现

一个典型 bind 回调：

```c
static void
bind_hello(struct wl_client *client, void *data,
           uint32_t version, uint32_t id)
{
    struct wl_resource *resource =
        wl_resource_create(client, &hello_interface, version, id);

    if (resource == NULL) {
        wl_client_post_no_memory(client);
        return;
    }

    wl_resource_set_implementation(resource, &hello_implementation,
                                   data, NULL);
}
```

`wl_resource_set_implementation()` 把：

- `resource->object.implementation = implementation;`
- `resource->data = data;`
- `resource->destroy = destroy;`

之后客户端发来的请求，会通过 `resource->object.implementation[opcode]` 调用到 `hello_implementation.greet`。

### 4. resource 是“某个客户端上的对象”

`wl_global` 是全局的，`wl_resource` 是每个客户端各自的对象：

```text
wl_global (1 个)
 ├── wl_resource (client A 的 hello)
 ├── wl_resource (client B 的 hello)
 └── ...
```

每个 `wl_resource` 有：

- `client`：属主；
- `object.id`：客户端侧 object ID；
- `object.interface`：接口；
- `object.implementation`：请求回调表；
- `data`：你的上下文；
- `version`：该客户端绑定的版本；
- `destroy`：销毁回调。

`wl_resource_create()` 把 resource 插入 `client->objects` 映射表。如果 `id == 0`，库分配一个可用 ID（用于服务端主动创建对象，例如事件中的 `new_id`）。

### 5. 版本不是一个数字，而是每个对象一份

同一个 global 可以被不同客户端以不同 version 绑定：

- 客户端 A 绑 v1，只能收到 v1 定义的事件；
- 客户端 B 绑 v4，可以收到 v4 事件；
- 服务端必须用 `wl_resource_get_version(resource)` 判断能否发送新事件。

`registry_bind()` 的版本校验和 `wl_client_connection_data()` 的 `since` 校验共同保证不会向低版本对象发送未定义的消息。

### 6. global 的发布、撤回与销毁

- `wl_global_create()` 创建并发布；
- `wl_global_remove()` 广播 `wl_registry.global_remove`，但不立即释放；
- 客户端必须回复 `wl_fixes.ack_global_remove`，所有客户端确认后触发 `withdrawn` 回调，再调用 `wl_global_destroy()` 安全释放。

这是为了处理异步协议中的竞态：如果服务端刚广播 remove 就释放 global，客户端可能还在发送 bind 请求。

## 你可以自己验证

```sh
WAYLAND_DEBUG=server ./server
# 客户端连接后，观察 wl_registry.global 的 name/interface/version
```

在 `registry_bind()` 下断点，打印 `name`、`interface`、`version`、`id`，观察客户端请求的版本。

## 读代码练习

1. 画出一个 `wl_global` 与三个客户端 `wl_resource` 的关系图。
2. 如果客户端请求的 version 高于 global version，服务端会发什么错误？找到代码。
3. 解释 `wl_resource_create()` 中 `id == 0` 和 `id != 0` 两种路径。
4. 为什么 `wl_global_remove()` 不能立刻 `wl_global_destroy()`？

---

下一章深入 wire format：一条消息如何从字节流变成 `wl_closure`，再变成你的 C 函数调用。
