# 第 6 章 · wire format 与 closure

> [← 上一章](05-globals-resources.md) · [返回目录](README.md) · [下一章：生命周期与 shm →](07-lifecycle-shm.md)

本章源码：`src/wayland-private.h`（`struct wl_closure` 约 167–176 行）；`src/connection.c`（`wl_connection_demarshal()` 约 891 行起；`wl_closure_invoke()` 约 1211–1246 行）；`src/wayland-server.c`（`wl_resource_post_event()` 约 268–280 行）。

## 先看代码

```c
struct wl_closure {
    int count;
    const struct wl_message *message;
    uint32_t opcode;
    uint32_t sender_id;
    union wl_argument args[WL_CLOSURE_MAX_ARGS];
    struct wl_list link;
    struct wl_proxy *proxy;
    struct wl_array extra[0];
};
```

解码一条消息（节选）：

```c
struct wl_closure *
wl_connection_demarshal(struct wl_connection *connection,
                        uint32_t size,
                        struct wl_map *objects,
                        const struct wl_message *message)
{
    uint32_t *p, *end;
    uint32_t length;
    int num_arrays;
    struct wl_closure *closure;
    const char *signature;
    struct argument_details arg;

    closure = wl_closure_init(message, size, &num_arrays, NULL);
    if (closure == NULL) {
        wl_connection_consume(connection, size);
        return NULL;
    }

    p = (uint32_t *)(closure->extra + num_arrays);
    end = p + size / sizeof *p;
    wl_connection_copy(connection, p, size);

    closure->sender_id = *p++;
    closure->opcode = *p++ & 0x0000ffff;

    signature = message->signature;
    for (int i = 0; i < closure->count; i++) {
        signature = get_next_argument(signature, &arg);

        switch (arg.type) {
        case WL_ARG_UINT:
            closure->args[i].u = *p++;
            break;
        case WL_ARG_INT:
            closure->args[i].i = *p++;
            break;
        case WL_ARG_STRING:
            length = *p++;
            /* 读取长度、校验 '\0'、复制到 extra */
            closure->args[i].s = (char *)p;
            p += div_roundup(length, sizeof *p);
            break;
        case WL_ARG_OBJECT:
        case WL_ARG_NEW_ID:
            closure->args[i].o = (void *)(uintptr_t)*p++;
            break;
        /* fixed/array/fd 类似 */
        }
    }

    return closure;
}
```

调用实现：

```c
void
wl_closure_invoke(struct wl_closure *closure, uint32_t flags,
                  struct wl_object *target, uint32_t opcode, void *data)
{
    ffi_cif cif;
    ffi_type *ffi_types[WL_CLOSURE_MAX_ARGS + 2];
    void *ffi_args[WL_CLOSURE_MAX_ARGS + 2];
    void (*const *implementation)(void);

    int count = arg_count_for_signature(closure->message->signature);

    ffi_types[0] = &ffi_type_pointer;
    ffi_args[0] = &data;
    ffi_types[1] = &ffi_type_pointer;
    ffi_args[1] = &target;

    convert_arguments_to_ffi(closure->message->signature, flags,
                             closure->args, count,
                             ffi_types + 2, ffi_args + 2);

    ffi_prep_cif(&cif, FFI_DEFAULT_ABI, count + 2,
                 &ffi_type_void, ffi_types);

    implementation = target->implementation;
    if (!implementation[opcode])
        wl_abort("listener function for opcode %u is NULL\n", opcode);

    ffi_call(&cif, implementation[opcode], NULL, ffi_args);
}
```

发送事件：

```c
WL_EXPORT void
wl_resource_post_event(struct wl_resource *resource, uint32_t opcode, ...)
{
    union wl_argument args[WL_CLOSURE_MAX_ARGS];
    struct wl_object *object = &resource->object;
    va_list ap;

    va_start(ap, opcode);
    wl_argument_from_va_list(object->interface->events[opcode].signature,
                             args, WL_CLOSURE_MAX_ARGS, ap);
    va_end(ap);

    wl_resource_post_event_array(resource, opcode, args);
}
```

## 逐段解析

### 1. `wl_interface` 是运行时元数据

`wayland-scanner` 生成的 `hello_interface` 大致是：

```c
static const struct wl_message hello_requests[] = {
    { "greet", "s", hello_types + 0 },
};

static const struct wl_message hello_events[] = {
    { "greeting", "s", hello_types + 0 },
};

const struct wl_interface hello_interface = {
    "hello", 1,
    1, hello_requests,
    1, hello_events,
};
```

核心协议里同样的结构可以直接在 [`generated/wayland-protocol.c`](../vendor/wayland-1.26.0/generated/wayland-protocol.c) 里看：`wl_registry_requests`、`wl_registry_events` 和 `wl_registry_interface` 在 170–183 行。`wayland-protocol.c` 由 `wayland-scanner public-code` 生成，client 和 server 链接的是同一份接口元数据。

`wl_message.signature` 用字符表示参数类型：

| 字符 | 类型 |
|------|------|
| `i` | int |
| `u` | uint |
| `f` | fixed |
| `s` | string |
| `o` | object |
| `n` | new_id |
| `a` | array |
| `h` | fd |
| `?` | 后面的 object/string 可为 NULL |

`wl_closure` 就是“按签名解析好的一条消息”。

### 2. wire 数据与 closure 的关系

一条消息在 socket 上是：

```text
object_id | size/opcode | arg0 | arg1 | ...
```

`wl_connection_demarshal()` 把参数部分复制到 `closure->extra`，并让 `closure->args[]` 指向这块内存：

- 整数直接复制；
- 字符串：长度 + 字节 + `\0` + 对齐填充；
- 对象/`new_id`：先存 object ID；
- fd：不在字节流里，通过 `SCM_RIGHTS` 辅助数据传递，存在 `connection->fds_in`。

`wl_closure_lookup_objects()` 随后把 object ID 换成服务端 `wl_resource *`，这样回调里拿到的是指针，而不是整数 ID。

### 3. libffi 为什么要参与

C 函数签名在编译时固定，但协议消息在运行时才知道参数类型。`wl_closure_invoke()` 根据 `wl_message.signature` 构造 `ffi_cif`，把 `wl_argument` 数组转成 libffi 的参数数组，再调用：

```c
implementation[opcode]
```

生成的 `hello_interface` 里，每个请求对应一个函数指针，顺序与 opcode 一致。这就是“协议 XML → 函数指针数组 → libffi 调用”的链路。

如果不想用 libffi，可以实现自己的 `wl_dispatcher_func_t`：

```c
void my_dispatcher(const void *implementation, void *target,
                   uint32_t opcode, const struct wl_message *message,
                   union wl_argument *args);
```

然后 `wl_resource_set_dispatcher(resource, my_dispatcher, ...)`。脚本语言绑定通常走这条路。

### 4. 发送方向：closure → wire

`wl_resource_post_event()` 是服务端发送事件的入口：

1. `wl_argument_from_va_list()` 把可变参数转成 `union wl_argument[]`；
2. `wl_closure_marshal()` 按事件签名计算大小、写入 header 和参数；
3. `wl_closure_send()` 直接写连接缓冲区，`wl_closure_queue()` 排队；
4. 真正发到 socket 的时机通常是 `wl_display_flush_clients()` 或下一次 event loop 迭代。

因此你在回调里连续 `post_event`，不一定会立刻触发 `send`；如果客户端读得慢，输出缓冲区会增长，`wl_display_flush_clients()` 会把 fd 改成可写监听。

### 5. 对象参数的生命周期

`wl_closure_lookup_objects()` 把 object ID 解析成 `wl_resource *` 后，**不会增加引用计数**。这意味着：

- 在回调执行期间，参数对象必须仍然有效；
- 如果回调中销毁了参数对象，后续再访问会 use-after-free；
- 事件参数里的 `new_id` 由服务端创建 resource，生命周期由服务端管理。

### 6. fd 传递不是普通字节

`h` 类型参数不写入普通缓冲区，而是通过 Unix socket 的 `SCM_RIGHTS` 控制消息传递。`wl_connection` 维护 `fds_in`/`fds_out` 队列，保证 fd 与消息顺序对应。客户端发送 fd 时，libwayland 用 `sendmsg` + `cmsg`；服务端用 `recvmsg` 接收。

这也是为什么 `wl_closure` 里有 `extra` 数组：字符串/数组等变长数据需要额外空间。

## 你可以自己验证

```sh
WAYLAND_DEBUG=server ./server
strace -f -e trace=sendmsg,recvmsg,read,write ./server
sed -n '170,183p' vendor/wayland-1.26.0/generated/wayland-protocol.c
```

用 gdb 在 `wl_connection_demarshal` 和 `wl_closure_invoke` 下断点，观察 `message->name`、`signature`、`closure->args`。

## 读代码练习

1. 找到 `wl_connection_demarshal()` 中对 string 和 array 的处理，解释对齐规则。
2. 用 `WAYLAND_DEBUG=server` 找一条真实请求，手工写出它的 object_id/size/opcode。
3. 解释 `wl_closure_send()` 和 `wl_closure_queue()` 的区别。
4. 如果协议签名是 `"2u?o"`，分别代表什么？

---

下一章：资源销毁、客户端断线、信号和 `wl_shm` buffer——这些“生命周期问题”是 Wayland server 崩溃的主要来源。
