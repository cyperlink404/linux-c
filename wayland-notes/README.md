# Wayland 源码基础笔记

这份笔记不替代 [`wayland-client-guide/`](../wayland-client-guide/README.md) 和 [`wayland-server-guide/`](../wayland-server-guide/README.md)，而是把几个横跨两端、读源码时容易卡住的基础问题放在一起：

- 应该按什么顺序读 Wayland 源码；
- `wl_map` 到底是什么数据结构；
- 环形缓冲区为什么要计算 mask；
- `wl_resource` 里的 `deprecated_destroy_signal` 现在还有没有人依赖；
- 把对象表、wire format 和事件分发串成一条完整消息路径。

源码行号基于仓库内的 **Wayland 1.26.0** 快照：[`vendor/wayland-1.26.0/`](../vendor/wayland-1.26.0/)。scanner 生成的核心协议代码在 [`generated/`](../vendor/wayland-1.26.0/generated/)，不需要先构建 Wayland。

## 1. 阅读顺序：先协议，再对象表，再一条消息

Wayland 看起来“多个部件相互依赖”，主要是因为协议 XML 同时生成 client/server 代码，而两端又共享 `connection.c`、`wayland-util.c`。但运行时分层其实是清楚的：

```text
protocol/wayland.xml
        │
        ▼
generated/wayland-protocol.c          wl_interface / wl_message
        │
        ▼
wayland-util.h / .c                   wl_list / wl_array / wl_signal
        │
        ▼
wayland-private.h + connection.c      wl_object / wl_map / wl_closure / wire format
        │
        ├──────────────────────────────┐
        ▼                              ▼
wayland-client.c                    wayland-server.c
wl_display / wl_proxy               wl_display / wl_client / wl_resource
wl_event_queue                      event-loop.c
        │                              │
        └──────────────┬───────────────┘
                       ▼
              wayland-shm.c / 合成器 / 工具包
```

关键点：

- `libwayland-client` 和 `libwayland-server` **不会互相链接**，它们只是同一条 wire protocol 的两端；
- 两端共享的是 `wayland-util.c`、`connection.c` 和生成的协议元数据；
- 所以不要试图把“所有定义”先背完，而要先让一条消息跑通。

建议的最小定义集：

| 定义 | 位置 | 先理解到什么程度 |
|------|------|------------------|
| `wl_interface` / `wl_message` | `wayland-util.h`、生成的 `wayland-protocol.c` | 接口名、方法/事件、opcode、signature |
| `wl_object` | `wayland-private.h` | `id + interface + implementation` 三元组 |
| `wl_map` | `wayland-private.h`、`wayland-util.c` | 对象 ID → 指针的映射表 |
| `wl_list` | `wayland-util.h` | 侵入式链表，几乎所有对象都用它挂接 |
| `wl_closure` | `wayland-private.h`、`connection.c` | 一条已解码/待编码的协议消息 |
| `wl_proxy` | `wayland-client.c` | 客户端对象句柄、所属队列、版本 |
| `wl_resource` | `wayland-server.c` | 服务端对象、所属 client、实现函数表 |
| `wl_event_queue` | `wayland-client.c` | 客户端尚未分发的事件链表 |

推荐用“一条消息”作为阅读主线，而不是按文件行号顺序读：

1. 在 `protocol/wayland.xml` 找到 `wl_display.get_registry` 和 `wl_registry.global`；
2. 对照生成的 `wl_display_get_registry()` 和 `wl_registry_listener`；
3. 追客户端 `wl_proxy_marshal_flags()` → `wl_closure_marshal()`；
4. 追服务端 `wl_connection_demarshal()` → `wl_resource` → 回调；
5. 再追反方向的事件 `wl_resource_post_event()` → 客户端队列 → listener。

更详细的章节安排见本文最后“配套导读怎么读”。

## 2. `wl_map`：按对象 ID 索引的动态数组

`wl_map` 不是哈希表，而是一个**以对象 ID 为下标的动态数组 + 内嵌空闲链表**。可以把它理解成“Wayland 版的文件描述符表”：整数 ID → 对象指针。

### 2.1 结构

`src/wayland-private.h:97`：

```c
struct wl_map {
    struct wl_array client_entries;
    struct wl_array server_entries;
    uint32_t side;
    uint32_t free_list;
};
```

内部是两个 `wl_array`：

```text
client_entries:  id 0, 1, 2, ...              （id < 0xff000000）
server_entries:  id 0, 1, 2, ... + 0xff000000 （id >= 0xff000000）
```

Wayland 协议把对象 ID 分成两段：

- `0x00000000 ~ 0xfeffffff`：客户端分配；
- `0xff000000 ~ 0xffffffff`：服务端分配。

因此一个连接里同时存在两套 ID，而 `wl_map` 两边都保存：

- 客户端：`client_entries` 放自己的 `wl_proxy`，`server_entries` 放服务端创建对象的 `wl_proxy`；
- 服务端：`client_entries` 放客户端请求创建的 `wl_resource`，`server_entries` 放服务端自己创建的 `wl_resource`。

`side` 表示当前是客户端还是服务端，决定 `wl_map_insert_new()` 从哪一半分配新 ID。

### 2.2 一个 entry 怎么存指针和标志

`src/wayland-util.c:175`：

```c
union map_entry {
    uintptr_t next;
    void *data;
};
```

有效对象和空闲槽位复用同一个机器字：

- 有效对象：存 `wl_proxy *` 或 `wl_resource *`；
- 空闲槽位：存空闲链表的下一个节点。

低两位被拿来做标记，因为正常对象指针至少 4 字节对齐，低两位一定是 0：

```c
static inline bool
map_entry_is_free(union map_entry entry)
{
    return entry.next & 0x1;
}

static inline void *
map_entry_get_data(union map_entry entry)
{
    return (void *)(entry.next & ~(uintptr_t)0x3);
}

static inline uint32_t
map_entry_get_flags(union map_entry entry)
{
    return (entry.next >> 1) & 0x1;
}
```

布局大致是：

```text
bit 0      : 是否空闲
bit 1      : flags
bit 2..N   : 对象指针，或空闲链表 next
```

`flags` 只有一位，含义随 side 变化：

- 客户端：`WL_MAP_ENTRY_ZOMBIE`，表示 proxy 已销毁但还在等 `delete_id`；
- 服务端：`WL_MAP_ENTRY_LEGACY`，表示旧式 `wl_client_add_resource()` 创建的 resource。

### 2.3 空闲链表

`wl_map_remove()` 不会缩小数组，而是把槽位挂回 `free_list`：

```c
start[i].next = map->free_list;
map->free_list = (i << 1) | 1;
```

`free_list` 里存的是 `(index << 1) | 1`，最低位表示“链表非空”，高位是数组下标。下次 `wl_map_insert_new()` 优先复用空闲槽位：

```c
entry = &start[map->free_list >> 1];
map->free_list = entry->next;
```

所以：

- 分配：O(1)，优先复用空闲 ID；
- 查找：O(1)，直接数组下标；
- 删除：O(1)，挂到空闲链表；
- 数组只增不减，ID 不会因为数组收缩而失效。

### 2.4 主要操作

| 函数 | 作用 |
|------|------|
| `wl_map_insert_new()` | 从本地 ID 空间分配一个新 ID |
| `wl_map_insert_at()` | 在指定 ID 插入对象（对端已经分配好的 ID） |
| `wl_map_reserve_new()` | 收到 `new_id` 时预留对端的 ID |
| `wl_map_lookup()` | ID → 指针，O(1) |
| `wl_map_lookup_flags()` | 取该 ID 的 flag |
| `wl_map_remove()` | 释放槽位到空闲链表 |
| `wl_map_for_each()` | 遍历两个数组中的所有有效对象 |

`wl_map_reserve_new()` 的规则也体现了两个 ID 空间：

- 客户端收到服务端事件的 `new_id`，只能预留 `>= 0xff000000` 的 ID；
- 服务端收到客户端请求的 `new_id`，只能预留 `< 0xff000000` 的 ID。

### 2.5 为什么不用哈希表

因为 Wayland 对象 ID 是**连续的小整数**，而且每个连接的对象数量有限。直接数组下标比哈希更快、更简单，也没有哈希冲突和额外节点分配。空闲链表又解决了“ID 删除后如何复用”的问题。

## 3. 环形缓冲区为什么要计算 mask

`connection.c` 的 `wl_ring_buffer` 用 `head`/`tail` 记录逻辑读写位置，但访问 `data[]` 时必须先算 mask：

```c
struct wl_ring_buffer {
    char *data;
    size_t head, tail;
    uint32_t size_bits;
    uint32_t max_size_bits;
};

static inline size_t
size_pot(uint32_t size_bits)
{
    if (!(size_bits < 8 * sizeof(size_t)))
        wl_abort("Too many bits for size_t\n");
    return ((size_t)1) << size_bits;
}

static size_t
ring_buffer_capacity(const struct wl_ring_buffer *b)
{
    return size_pot(b->size_bits);
}

static size_t
ring_buffer_mask(const struct wl_ring_buffer *b, size_t i)
{
    size_t m = ring_buffer_capacity(b) - 1;
    return i & m;
}
```

源码位置：`src/connection.c:59`、`:86`、`:91`。

### 3.1 mask 本质上是快速取模

因为 capacity 一定是 2 的幂：

```text
capacity = 8
mask     = 7

i & 7  ==  i % 8
```

例如：

```text
head = 13  ->  13 & 7 = 5
head = 21  ->  21 & 7 = 5
```

`head` 已经绕了一圈，但物理下标又回到 5。位运算只保留低 `size_bits` 位，因此比除法取模快，也正好实现环形回绕。

### 3.2 但 `head`/`tail` 本身不能直接回绕

Wayland 让 `head` 和 `tail` 一直增长：

```c
b->head += count;
```

当前数据量用减法得到：

```c
static size_t
ring_buffer_size(struct wl_ring_buffer *b)
{
    return b->head - b->tail;
}
```

如果直接把 `head`/`tail` 也 `% capacity`，就会出现“满”和“空”无法区分的问题：

```text
capacity = 8

空：head = tail = 5
满：head = tail = 5   // 绕一圈后也相等
```

所以必须保留完整的逻辑计数，只用 mask 计算“数据在 `data[]` 里的哪个位置”。这样：

```text
head - tail = 0   -> 空
head - tail = 8   -> 满
```

两者物理下标相同，但逻辑长度不同。

### 3.3 跨过末尾时做两段拷贝

`ring_buffer_put()` 先算出 `head` 的物理下标；如果 `head + count` 超过 capacity，就分成两段：

```c
head = ring_buffer_mask(b, b->head);
if (head + count <= ring_buffer_capacity(b)) {
    memcpy(b->data + head, data, count);
} else {
    size = ring_buffer_capacity(b) - head;
    memcpy(b->data + head, data, size);
    memcpy(b->data, (const char *)data + size, count - size);
}
```

`ring_buffer_put_iov()` / `ring_buffer_get_iov()` 在给 `readv`/`writev` 准备 iovec 时也是同样的逻辑：跨越末尾就拆成两个 iovec。

### 3.4 前提：capacity 必须是 2 的幂

如果 capacity 不是 2 的幂，`i & (capacity - 1)` 就不等于 `i % capacity`，必须改成取模。Wayland 通过 `size_bits`、`size_pot()` 和 `ring_buffer_allocate()` 保证 capacity 始终是 `1 << size_bits`；`size_pot()` 还会在位数超过 `size_t` 时直接 `wl_abort()`。

## 4. `wl_resource` 的废弃兼容字段

`src/wayland-server.c:143` 的内部结构体里有一个看起来很奇怪的名字：

```c
struct wl_resource {
    struct wl_object object;
    wl_resource_destroy_func_t destroy;
    struct wl_list link;
    /* 旧版公开 struct wl_resource 的 destroy_signal 位置 */
    struct wl_signal deprecated_destroy_signal;
    struct wl_client *client;
    void *data;
    int version;
    wl_dispatcher_func_t dispatcher;
    struct wl_priv_signal destroy_signal;
};
```

而 `src/wayland-server.h:64` 仍然对外暴露旧结构体（除非定义 `WL_HIDE_DEPRECATED`）：

```c
struct wl_resource {
    struct wl_object object;
    wl_resource_destroy_func_t destroy;
    struct wl_list link;
    struct wl_signal destroy_signal;
    struct wl_client *client;
    void *data;
};
```

两者在 `data` 之前完全同布局。也就是说，旧代码访问 `resource->destroy_signal` 时，实际落到内部的 `deprecated_destroy_signal` 上。

### 4.1 生命周期里的兼容路径

- `wl_resource_create()` 分配完整的新结构体，并同时初始化两个信号（`src/wayland-server.c:2262`）：

```c
wl_signal_init(&resource->deprecated_destroy_signal);
wl_priv_signal_init(&resource->destroy_signal);
```

- `wl_client_add_resource()` 仍然存在，并把 resource 标记为 `WL_MAP_ENTRY_LEGACY`（`src/wayland-server.c:2750`）。
- `resource_is_deprecated()` 通过 map flag 判断这是不是旧式小结构体（`src/wayland-server.c:774`）。如果是，就不能访问 `version`、`dispatcher`、新 `destroy_signal`，否则会越界。
- 销毁时总是发旧信号；只有非 legacy resource 才发新信号（`src/wayland-server.c:804`）：

```c
wl_signal_emit(&resource->deprecated_destroy_signal, resource);
if (!resource_is_deprecated(resource))
    wl_priv_signal_final_emit(&resource->destroy_signal, resource);
```

- `wl_resource_add_destroy_listener()` 会根据 resource 是否 legacy 选择旧信号或新信号（`src/wayland-server.c:916`）。

### 4.2 为什么不能直接删

主要是 **ABI 兼容**，而不只是源码兼容。

Wayland 1.2 之前 `struct wl_resource` 是公开的，旧程序可能自己分配这个结构体，再用 `wl_client_add_resource()` 注册。`wl_resource_init()` 当年还是 inline 函数，旧二进制里可能已经内联了初始化代码。库无法要求这些程序重新编译，所以：

- 旧程序分配的结构体可能只到 `data` 字段；
- 新库如果直接访问后面的 `version`、`dispatcher`、新 `destroy_signal` 就会越界；
- 只能靠 map 里的 `WL_MAP_ENTRY_LEGACY` 标记来区分，并保持旧字段偏移不变。

只要还是 Wayland 1.x ABI，这个字段和兼容路径就不能随便删。

### 4.3 Mesa 现在还用吗

**当前 Mesa 源码已经不用了。**

2017 年 Mesa 有补丁把 `resource->data` 改成 `wl_resource_get_user_data()`，并在全局构建参数中加了：

```meson
pre_args += '-DWL_HIDE_DEPRECATED'
```

这会直接隐藏旧的 `struct wl_resource` 定义。当前 Mesa main（2026-12 检查，commit `34f66dd`）仍然是这个状态，`wayland-drm.c` 用的也是 `wl_resource_get_user_data()`。

所以那句注释里的 “e.g. mesa” 是历史例子，今天已经不完全准确。上游 Wayland master 目前也还保留着这段注释和兼容代码，没有清理。

### 4.4 新代码怎么写

把 `struct wl_resource` 当作不透明类型：

- 用 `wl_resource_create()`，不要用 `wl_client_add_resource()`；
- 用 `wl_resource_get_user_data()` / `wl_resource_set_user_data()`；
- 用 `wl_resource_add_destroy_listener()`，不要直接访问 `resource->destroy_signal`；
- 可以定义 `WL_HIDE_DEPRECATED`，让编译器帮你发现误用旧字段。

## 5. 串起来：一条消息的旅程

### 5.1 客户端发请求

以 `wl_display.get_registry` 为例：

```text
wl_display_get_registry()              generated/wayland-client-protocol.h:1120
        │
        ▼
wl_proxy_marshal_flags()               src/wayland-client.c:858
        │  new_id 参数会创建新的 wl_proxy，并分配客户端 ID
        ▼
wl_closure_marshal()                   src/connection.c:803
        │  按 wl_message.signature 编码参数
        ▼
wl_connection 输出环形缓冲区
        │
        ▼
wl_display_flush()                     src/wayland-client.c:2447
        │
        ▼
socket
```

`wl_map` 在这里负责：

- 给新的 registry proxy 分配客户端 ID（`wl_map_insert_new()`）；
- 后续根据 ID 找回 proxy（`wl_map_lookup()`）。

### 5.2 服务端收请求并回调

```text
wl_connection_read()
        │
        ▼
wl_connection_demarshal()              src/connection.c:891
        │  解析 header，把参数放进 wl_closure
        ▼
wl_map_lookup(client->objects, id)     src/wayland-util.c:375
        │  找到 wl_resource
        ▼
wl_closure_invoke()                    src/connection.c:1211
        │  按 opcode 调用 implementation[opcode]
        ▼
registry_bind() / 你自己的请求处理函数
```

如果是 `new_id` 请求，客户端发来的 ID 会先由 `wl_map_reserve_new()` 预留，再由 `wl_resource_create()` 用 `wl_map_insert_at()` 放进服务端对象表。

### 5.3 服务端发事件，客户端回调

```text
wl_resource_post_event()               src/wayland-server.c:268
        │
        ▼
wl_closure_marshal() / wl_closure_send()
        │
        ▼
socket
        │
        ▼
wl_display_read_events()               src/wayland-client.c:1840
        │
        ▼
wl_display_dispatch_pending()          src/wayland-client.c:2332
        │
        ▼
dispatch_event()                       src/wayland-client.c:1696
        │
        ▼
wl_closure_invoke()                    src/connection.c:1211
        │
        ▼
listener[opcode] 回调
```

这里三条基础线汇合：

- **对象线**：`wl_map` 负责 ID → `wl_proxy`/`wl_resource`；
- **数据线**：`wl_ring_buffer` 负责字节流的环形存取；
- **消息线**：`wl_closure` 负责把一条消息的参数解析成 C 值并调用回调。

### 5.4 三个追踪练习

1. 在客户端 `wl_map_insert_new()` 下断点，观察 `wl_display_get_registry()` 前后对象 ID 的变化。
2. 在服务端 `wl_map_lookup()` 下断点，沿着 `client->objects` 找到 `wl_resource`，打印 `object.interface->name`。
3. 用 `WAYLAND_DEBUG=client` 或 `WAYLAND_DEBUG=server` 跑一个最小程序，把打印出的 `interface.opcode` 与 `wayland-protocol.c` 里的 `wl_message` 表对应起来。

## 6. 源码速查表

| 结构/文件 | 位置 | 作用 |
|-----------|------|------|
| `wl_list` | `src/wayland-util.h` | 侵入式双向链表 |
| `wl_array` | `src/wayland-util.h` | 连续动态数组 |
| `wl_map` | `src/wayland-private.h` | 对象 ID → 指针，双 ID 空间 |
| `wl_interface` / `wl_message` | `src/wayland-util.h` | 协议接口与消息元数据 |
| `wl_object` | `src/wayland-private.h` | `id + interface + implementation` |
| `wl_closure` | `src/wayland-private.h` | 一条协议消息的运行时表示 |
| `wl_proxy` | `src/wayland-client.c` | 客户端对象句柄 |
| `wl_event_queue` | `src/wayland-client.c` | 客户端事件队列 |
| `wl_display` | `src/wayland-client.c`、`src/wayland-server.c` | 两端各自的连接上下文 |
| `wl_resource` | `src/wayland-server.c` | 服务端对象 |
| `wl_connection` | `src/connection.c` | wire format、环形缓冲区、fd 传递 |
| `wl_ring_buffer` | `src/connection.c` | 输入/输出的环形字节缓冲区 |

## 7. 配套导读怎么读

| 主题 | 客户端 | 服务端 |
|------|--------|--------|
| 项目地图 | [client 01](../wayland-client-guide/01-project-map.md) | [server 01](../wayland-server-guide/01-project-map.md) |
| display / 连接 | [client 02](../wayland-client-guide/02-display.md) | [server 02](../wayland-server-guide/02-display.md)、[04](../wayland-server-guide/04-client-connection.md) |
| 对象模型 | [client 03](../wayland-client-guide/03-proxy.md) | [server 05](../wayland-server-guide/05-globals-resources.md) |
| 事件队列 / 事件循环 | [client 04](../wayland-client-guide/04-event-queue-dispatch.md) | [server 03](../wayland-server-guide/03-event-loop.md) |
| wire / closure | [client 06](../wayland-client-guide/06-events-listener-closure.md) | [server 06](../wayland-server-guide/06-wire-closure.md) |
| registry / scanner | [client 05](../wayland-client-guide/05-registry-scanner.md) | [server 05](../wayland-server-guide/05-globals-resources.md) |
| 生命周期 / shm | [client 07](../wayland-client-guide/07-shm-buffer.md) | [server 07](../wayland-server-guide/07-lifecycle-shm.md) |
| 最小程序 | [client 08](../wayland-client-guide/08-event-loop-minimal-client.md) | [server 08](../wayland-server-guide/08-minimal-server.md) |

建议第一遍先读 client 01–04 和 server 01–05，建立“对象 + 连接”的骨架；第二遍把 client 06 和 server 06 一起读，追一条消息；最后再看生命周期、shm 和事件循环设计。

一句话总结：

> **先协议，再对象表，再追一条消息，最后分 client/server 两端；定义在调用链里遇到时再回查。**
