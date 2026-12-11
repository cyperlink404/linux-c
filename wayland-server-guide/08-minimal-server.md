# 第 8 章 · 最小 server 实战

> [← 上一章](07-lifecycle-shm.md) · [返回目录](README.md) · [下一章：event loop 设计理念 →](09-event-loop-design.md)

前面七章拆开了 `libwayland-server` 的内部。这一章把它们拼起来：定义一个自己的协议，用 `wayland-scanner` 生成代码，写一个最小 server 和 client，并实际跑通。

完整可编译代码在 [`example/`](example/) 下。

## 先看代码：协议定义

`example/hello.xml`：

```xml
<?xml version="1.0" encoding="UTF-8"?>
<protocol name="hello">
  <interface name="hello" version="1">
    <request name="greet">
      <arg name="name" type="string"/>
    </request>
    <event name="greeting">
      <arg name="message" type="string"/>
    </event>
  </interface>
</protocol>
```

生成：

```sh
wayland-scanner server-header hello.xml hello-server-protocol.h
wayland-scanner client-header hello.xml hello-client-protocol.h
wayland-scanner private-code  hello.xml hello-protocol.c
```

`hello-server-protocol.h` 的关键部分：

```c
struct hello;

extern const struct wl_interface hello_interface;

struct hello_interface {
    void (*greet)(struct wl_client *client,
                  struct wl_resource *resource,
                  const char *name);
};

#define HELLO_GREETING 0

static inline void
hello_send_greeting(struct wl_resource *resource_, const char *message)
{
    wl_resource_post_event(resource_, HELLO_GREETING, message);
}
```

## 先看代码：server

```c
static void hello_greet(struct wl_client *client, struct wl_resource *resource,
                        const char *name)
{
    char message[256];
    snprintf(message, sizeof message, "hello, %s!", name);
    hello_send_greeting(resource, message);
}

static const struct hello_interface hello_implementation = {
    .greet = hello_greet,
};

static void bind_hello(struct wl_client *client, void *data,
                       uint32_t version, uint32_t id)
{
    struct wl_resource *resource =
        wl_resource_create(client, &hello_interface, (int)version, id);
    if (resource == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &hello_implementation,
                                   NULL, NULL);
}

int main(void)
{
    struct wl_display *display = wl_display_create();
    const char *socket = wl_display_add_socket_auto(display);

    wl_global_create(display, &hello_interface, 1, NULL, bind_hello);
    fprintf(stderr, "hello server on %s\n", socket);
    wl_display_run(display);

    wl_display_destroy(display);
    return 0;
}
```

（完整版本含错误处理，见 [`example/server.c`](example/server.c)。）

## 逐段解析

### 1. scanner 生成了什么

`server-header` 生成：

- `struct hello` 前置声明；
- `extern const struct wl_interface hello_interface`；
- `struct hello_interface`：每个 request 一个函数指针；
- `hello_send_greeting()`：类型安全的 event 发送函数；
- `HELLO_GREETING` 等 opcode 常量。

`client-header` 生成：

- `struct hello` 代理对象；
- `hello_add_listener()`、`hello_greet()`、`hello_destroy()`；
- `struct hello_listener`：每个 event 一个回调。

`private-code` 生成 `hello_interface` 的元数据：请求/事件数组和签名。它必须和 client/server 一起链接。

### 2. server 的 bind 流程

`wl_global_create()` 把 `hello_interface` 注册为 global，并指定 `bind_hello` 回调。客户端 bind 时：

1. `registry_bind()` 校验 name/interface/version；
2. 调用 `bind_hello(client, data, version, id)`；
3. `bind_hello` 创建 `wl_resource`，把 id 映射到该客户端；
4. `wl_resource_set_implementation()` 设置 `hello_implementation`；
5. 之后客户端发 `hello.greet`，libwayland 通过 libffi 找到 `hello_implementation.greet`；
6. `hello_send_greeting()` 把 event 编码进该客户端的连接缓冲区。

### 3. client 的 bind 流程

```c
static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *interface,
                            uint32_t version)
{
    if (strcmp(interface, hello_interface.name) == 0) {
        hello = wl_registry_bind(registry, name, &hello_interface, 1);
        hello_add_listener(hello, &hello_listener, NULL);
    }
}
```

- `wl_display_get_registry()` 创建 registry；
- `wl_display_roundtrip()` 等待 global 事件；
- 看到 `hello` 后 bind；
- `hello_add_listener()` 注册 `greeting` 回调；
- `hello_greet()` 发送 request；
- 再次 `roundtrip` 等待 event。

### 4. 构建与运行

```sh
cd example
make
./server
```

server 会打印 socket 名称，例如 `wayland-0`。另开终端：

```sh
WAYLAND_DISPLAY=wayland-0 ./client
```

预期输出：

```text
server says: hello, wayland!
```

如果 socket 名字不是 `wayland-0`，用 server 打印的值。

### 5. 调试

```sh
WAYLAND_DEBUG=server ./server
WAYLAND_DEBUG=client ./client
```

`WAYLAND_DEBUG` 会打印收发的协议消息、对象 ID、opcode 和参数。对比 client/server 两侧日志，能非常直观地看到：

- `wl_display.get_registry`；
- `wl_registry.global`；
- `wl_registry.bind`；
- `hello.greet`；
- `hello.greeting`。

还可以：

```sh
strace -f -e trace=accept4,recvmsg,sendmsg,epoll_wait ./server
./server &
WAYLAND_DISPLAY=wayland-0 ./client
```

### 6. 从最小 server 到合成器

这个示例只做了协议往返，没有图形。真正的合成器还要：

- 绑定 `wl_compositor`，创建 `wl_surface`；
- 实现 `wl_shm` 或 dmabuf buffer；
- 实现 `xdg_wm_base`，处理窗口映射、配置、提交；
- 用 KMS/DRM、EGL/GL 或 Vulkan 渲染；
- 处理 seat、键盘、指针、触摸；
- 管理输出、缩放、帧回调、损伤区域。

推荐继续阅读：

1. **Weston**：Wayland 官方参考合成器，代码量大但结构完整；
2. **wlroots**：模块化合成器库，适合看现代实现；
3. **tinywl**：wlroots 自带的最小合成器示例，几百行；
4. 本仓库 `wayland-zh/protocol/wayland.md`：核心协议参考；
5. `wayland-protocols` 的 `xdg-shell.xml`：桌面窗口协议。

## 读代码练习

1. 修改 `hello.xml`，增加一个 `set_count` request 和一个 `count_changed` event，重新生成并实现。
2. 给 server 增加一个 `wl_display_add_destroy_listener`，在退出时打印日志。
3. 用 `wl_resource_get_version()` 在 `hello_greet` 中打印客户端绑定的版本。
4. 故意在 client 里 bind 不存在的 interface，观察 server 的协议错误。
5. 用 gdb 在 `bind_hello`、`hello_greet`、`wl_resource_post_event` 下断点，串起完整调用链。

---

## 结语

读 `libwayland-server` 的关键不是记住每个函数，而是抓住三条线：

1. **事件循环线**：`wl_display` → `wl_event_loop` → epoll → `wl_client_connection_data`；
2. **对象线**：`wl_global` → `registry.bind` → `wl_resource` → `implementation[opcode]`；
3. **消息线**：socket 字节 → `wl_connection` → `wl_closure` → libffi → 你的函数。

把这三条线在 gdb 和 `WAYLAND_DEBUG` 里各走一遍，再去看 Weston/wlroots，你会发现它们只是在这套机制上叠加渲染、输入和窗口管理。
