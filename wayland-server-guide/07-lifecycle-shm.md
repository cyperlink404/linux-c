# 第 7 章 · 生命周期、信号与 shm

> [← 上一章](06-wire-closure.md) · [返回目录](README.md) · [下一章：最小 server 实战 →](08-minimal-server.md)

本章源码：`src/wayland-server.c`（`remove_and_destroy_resource()` 约 798–829 行；`wl_client_destroy()` 约 1012–1045 行；`wl_resource_destroy()` 约 831–838 行）；`src/wayland-shm.c`（`wl_shm_buffer_get()` 约 482 行；`wl_shm_buffer_begin_access()` 约 729 行）。

## 先看代码

```c
static enum wl_iterator_result
remove_and_destroy_resource(void *element, void *data, uint32_t flags)
{
    struct wl_resource *resource = element;
    struct wl_client *client = resource->client;
    uint32_t id = resource->object.id;

    wl_signal_emit(&resource->deprecated_destroy_signal, resource);

    if (!resource_is_deprecated(resource))
        wl_priv_signal_final_emit(&resource->destroy_signal, resource);

    if (resource->destroy)
        resource->destroy(resource);

    if (id < WL_SERVER_ID_START) {
        if (client->display_resource)
            wl_resource_queue_event(client->display_resource,
                                    WL_DISPLAY_DELETE_ID, id);
        wl_map_insert_at(&client->objects, 0, id, NULL);
    } else {
        wl_map_remove(&client->objects, id);
    }

    if (!(flags & WL_MAP_ENTRY_LEGACY))
        free(resource);

    return WL_ITERATOR_CONTINUE;
}
```

客户端销毁：

```c
WL_EXPORT void
wl_client_destroy(struct wl_client *client)
{
    if (wl_list_empty(&client->link)) {
        client->error = 1;
        wl_log("wl_client_destroy: re-entrant destruction\n");
        return;
    }

    wl_list_remove(&client->link);
    wl_list_init(&client->link);

    wl_priv_signal_final_emit(&client->destroy_signal, client);

    wl_client_flush(client);
    wl_map_for_each(&client->objects, remove_and_destroy_resource, NULL);
    wl_map_release(&client->objects);
    wl_event_source_remove(client->source);
    close(wl_connection_destroy(client->connection));

    wl_priv_signal_final_emit(&client->destroy_late_signal, client);

    if (client->data_dtor)
        client->data_dtor(client->data);

    free(client);
}
```

shm buffer：

```c
struct wl_shm_buffer {
    struct wl_resource *resource;
    int internal_refcount;
    int external_refcount;
    struct wl_client *client;
    struct wl_listener client_destroy_listener;
    int32_t width, height;
    int32_t stride;
    uint32_t format;
    int offset;
    struct wl_shm_pool *pool;
};

WL_EXPORT struct wl_shm_buffer *
wl_shm_buffer_get(struct wl_resource *resource)
{
    if (resource == NULL)
        return NULL;

    return wl_resource_get_user_data(resource);
}
```

## 逐段解析

### 1. resource 销毁的四步

`remove_and_destroy_resource()` 的顺序是刻意设计的：

1. 发出 deprecated destroy signal（兼容旧 API）；
2. 发出私有 destroy signal（新 API 的 `wl_resource_add_destroy_listener`）；
3. 调用 `resource->destroy(resource)`（你的析构回调）；
4. 从对象表移除，并给客户端发 `wl_display.delete_id`；
5. 释放内存。

注意第 4 步：小 ID（`< WL_SERVER_ID_START`）由服务端分配，需要发 `delete_id` 让客户端知道可以复用；大 ID 由客户端分配，直接从映射表删除。

### 2. 为什么销毁顺序是“先发信号，再移除，再 free”

监听器可能需要在销毁时访问 resource 的字段（例如从 `resource->data` 取上下文）。如果先 free，监听器就 use-after-free；如果先从对象表移除，客户端在销毁过程中再发消息就找不到对象。

库的注释明确说明：**先让监听器和析构函数看到 resource，再把它从对象表移除，最后 free**。

### 3. `wl_resource_destroy()` 是幂等的吗？

不是。它要求 resource 仍然有效。重复调用、或回调中再次销毁同一个 resource，都是未定义行为。防止重复销毁是调用者的责任。

常见错误：

- 在 `resource->destroy` 回调里再次调用 `wl_resource_destroy(resource)`；
- 在 `wl_listener` 回调里销毁正在遍历的 resource；
- 客户端断线后还持有 resource 指针。

### 4. 客户端断线与 destroy 信号

`wl_client_destroy()` 的顺序：

1. 从 display 的 client 链表移除；
2. 发出 `destroy_signal`（早期监听器）；
3. flush 待发事件；
4. 遍历对象表，销毁所有 resource；
5. 销毁连接、移除 fd source；
6. 发出 `destroy_late_signal`（晚期监听器）；
7. `free(client)`。

你的合成器通常要监听 `destroy_signal`，清理与该客户端关联的窗口、surface、输入焦点、buffer 引用等。`destroy_late_signal` 适合在“所有 resource 都已销毁”之后做最终清理。

### 5. `wl_shm`：共享内存 buffer 的陷阱

`wl_shm_buffer` 是 `wl_buffer` resource 的辅助数据：

- 客户端创建 `wl_shm_pool`，`mmap` 共享内存；
- 服务端通过 `wl_shm_buffer_get(resource)` 取到元数据；
- `wl_shm_buffer_get_data()` 返回映射地址；
- buffer 的有效期与 `wl_resource` 绑定：resource 销毁后，`wl_shm_buffer` 立即失效。

读取映射内存可能触发 `SIGBUS`：

- 客户端声称 buffer 比实际文件大；
- 客户端截断/缩小了 backing file；
- 访问超出映射范围。

`wl_shm_buffer_begin_access()` / `wl_shm_buffer_end_access()` 会临时安装 SIGBUS handler，把错误转换成协议错误，避免合成器直接崩溃。嵌套调用必须成对，且它们是线程安全的。

### 6. shm pool 的引用计数

`wl_shm_pool` 有内部/外部引用计数：

- `wl_shm_buffer_ref_pool()` 增加外部引用；
- `wl_shm_pool_unref()` 减少；
- 没有外部引用时，pool 在合适时机自动销毁；
- buffer 会持有 pool 的引用，避免 pool 先死。

如果你在合成器里长期保存 buffer 的像素指针，必须确保对应的 `wl_buffer` resource 仍然活着，或者自己复制/引用。

### 7. 常见生命周期 bug

| 现象 | 原因 |
|------|------|
| 偶发 segfault | resource 销毁后仍保存指针 |
| double free | 重复调用 `wl_resource_destroy` |
| 客户端 ID 复用后错乱 | 忘记让库发 `delete_id`（不要手动管理小 ID） |
| compositor 被 SIGBUS 杀死 | 读 shm 前没有 `begin_access` |
| 客户端断线后崩溃 | destroy 监听器没有清理 surface/seat 状态 |
| 事件发往已销毁对象 | 没有检查 `resource->client->error` 或对象有效性 |

## 你可以自己验证

```sh
WAYLAND_DEBUG=server ./server
# 客户端连接后强制 kill -9，观察 server 的 destroy 回调日志
strace -e trace=recvmsg,sendmsg,close ./server
```

在 `wl_resource_destroy` 和 `wl_client_destroy` 下断点，观察调用顺序。

## 读代码练习

1. 解释 `remove_and_destroy_resource()` 中 `id < WL_SERVER_ID_START` 分支的作用。
2. 写一个 `wl_resource` 的 destroy 监听器，在回调里打印 resource 的 interface 和 id。
3. 阅读 `wl_shm_buffer_begin_access()`，说明它如何把 SIGBUS 转换为协议错误。
4. 设计一个 surface 管理器，说明客户端断线时应该清理哪些状态、按什么顺序。

---

最后一章把前面所有内容串起来：用 `wayland-scanner` 生成协议代码，写一个真正能跑的最小 server 和 client。
