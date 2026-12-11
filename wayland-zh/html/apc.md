# 附录 C. 服务器 API

> [返回 Wayland 中文文档目录](../README.md)

> 本文翻译自 Wayland 官方旧版手册 Appendix C：<https://wayland.freedesktop.org/docs/html/apc.html>。
> 原文版权 © 2012 Kristian Høgsberg, Intel Corporation，MIT 许可证。
> 中文为 AI 辅助翻译，待人工校对；API、类型和函数名保留英文。如与英文原文有出入，以英文原文为准。

## 目录

- [简介](#sec-introduction)
- [wl_argument - 协议消息参数数据类型。](#sec-wl_argument)
- [wl_array - 动态数组。](#sec-wl_array)
- [wl_client](#sec-wl_client)
- [wl_display](#sec-wl_display)
- [wl_event_loop - 事件循环上下文。](#sec-wl_event_loop)
- [wl_event_source - 抽象事件源。](#sec-wl_event_source)
- [wl_global](#sec-wl_global)
- [wl_global_offer](#sec-wl_global_offer)
- [wl_interface - 协议对象接口。](#sec-wl_interface)
- [wl_list - 双向链表。](#sec-wl_list)
- [wl_listener - Wayland 信号的单个监听器。](#sec-wl_listener)
- [wl_message - 协议消息签名。](#sec-wl_message)
- [wl_object - 协议对象。](#sec-wl_object)
- [wl_protocol_logger](#sec-wl_protocol_logger)
- [wl_protocol_logger_message](#sec-wl_protocol_logger_message)
- [wl_registry](#sec-wl_registry)
- [wl_resource](#sec-wl_resource)
- [wl_resource_iterator_context](#sec-wl_resource_iterator_context)
- [wl_shm_buffer - SHM 缓冲区。](#sec-wl_shm_buffer)
- [wl_shm_pool](#sec-wl_shm_pool)
- [wl_shm_sigbus_data](#sec-wl_shm_sigbus_data)
- [wl_signal - 一类可观察事件的来源。](#sec-wl_signal)
- [wl_socket](#sec-wl_socket)
- [函数索引](#sec-functions)

<a id="sec-introduction"></a>
## 简介

Wayland 协议的开源参考实现分为两个 C 库：libwayland-client 和 libwayland-server。它们的主要职责是处理二者之间的进程间通信（IPC），从而保证协议对象的编组和消息同步。

服务器库的设计与 libwayland-client 非常相似，但由于服务器需要支持多个协议版本，因此要复杂得多。最好先学习 libwayland-client。

每个到客户端的已打开套接字由 `wl_client` 表示。libwayland-client 用 `wl_proxy` 表示对象；在服务器端，客户端创建的对象对应 `wl_resource`，服务器创建的对象对应 `wl_global`。

服务器本身也常常是另一个 Wayland 服务器的客户端，因此必须同时链接 libwayland-client 和 libwayland-server。这会产生一些类型名冲突（例如客户端的 `wl_display` 和服务器的 `wl_display`），但这两个同名类型并不相同，且都是不透明的，只能在其所属库内部访问。因此，程序员必须始终清楚某个 `wl_display` 指针属于服务器端还是客户端，并调用对应的函数。

<a id="sec-wl_argument"></a>
## wl_argument - 协议消息参数数据类型。

该 union 表示 Wayland 协议线格式中的所有参数类型。协议实现在编组机制中使用 `wl_argument`，在客户端与合成器之间分发消息。

参见：`wl_message` 参见：`wl_interface` 参见：线格式

### i - int

```c
int32_t wl_argument::i
```

### u - uint

```c
uint32_t wl_argument::u
```

### f - fixed

```c
wl_fixed_t wl_argument::f
```

### s - string

```c
const char* wl_argument::s
```

### o - object

```c
struct wl_object* wl_argument::o
```

### n - new_id

```c
uint32_t wl_argument::n
```

### a - array

```c
struct wl_array* wl_argument::a
```

### h - fd

```c
int32_t wl_argument::h
```

<a id="sec-wl_array"></a>
## wl_array - 动态数组。

`wl_array` 是一个动态数组，只能增长直至释放。它适用于大小可变或事先未知的相对较小的分配。虽然构建 `wl_array` 并不要求所有元素具有相同的大小，但 `wl_array_for_each()` 确实要求所有元素具有相同的类型和大小。

### size - 数组大小。

```c
size_t wl_array::size
```

### alloc - 已分配空间。

```c
size_t wl_array::alloc
```

### data - 数组数据。

```c
void* wl_array::data
```

### wl_array_init - 初始化数组。

```c
void wl_array_init(struct wl_array *array)
```

- **array**：要初始化的数组

### wl_array_release - 释放数组数据。

```c
void wl_array_release(struct wl_array *array)
```

**注意**：使数组处于无效状态。

- **array**：待释放数据的数组

### wl_array_add - 将数组的大小增加 size 字节。

```c
void * wl_array_add(struct wl_array *array, size_t size)
```

- **array**：要增加大小的数组

- **size**：数组大小增加的字节数

**返回值**：指向新附加空间开头的指针，或在调整大小失败时指向 NULL。

### wl_array_copy - 将源内容复制到数组。

```c
int wl_array_copy(struct wl_array *array, struct wl_array *source)
```

- **array**：要复制到的目标数组

- **source**：要复制的源数组

**返回值**：0 表示成功，-1 表示失败

### wl_array_for_each - 迭代数组。

该宏表示 `wl_array` 的 for-each 迭代器。它将数组中的每个元素赋值给 `pos`，随后可以在宏后面的代码块中使用该元素。`pos` 必须是指向数组元素类型的指针，且所有数组元素必须具有相同的类型和大小。

- **pos**：依次指向每个数组元素的指针

- **array**：要迭代的数组

参见：`wl_list_for_each()`

<a id="sec-wl_client"></a>
## wl_client

### wl_client_flush - 将待处理事件刷新到客户端。

```c
void wl_client_flush(struct wl_client *client)
```

- **client**：客户端对象

发送到客户端的事件在缓冲区中排队，稍后写入套接字 - 通常是在合成器处理完所有请求并返回到事件循环中阻塞时。此函数立即刷新客户端的所有排队事件。

### wl_client_get_display - 获取给定客户端的显示对象。

```c
struct wl_display * wl_client_get_display(struct wl_client *client)
```

- **client**：客户端对象

**返回值**：与客户端关联的显示对象。

### wl_client_get_credentials - 返回客户端的 Unix 凭据。

```c
void wl_client_get_credentials(const struct wl_client *client, pid_t *pid, uid_t *uid, gid_t *gid)
```

- **client**：客户端对象

- **pid**：返回进程 ID

- **uid**：返回用户 ID

- **gid**：返回组 ID

此函数返回给定客户端的进程 ID、用户 ID 和组 ID。凭据通过客户端套接字 fd 上的 `getsockopt(SO_PEERCRED)` 获取。如果调用者不关心某个 ID，对应的指针可以传 NULL。

请注意，进程 ID 会受到竞争条件的影响，并且不是识别客户端的可靠方法。

请注意，对于合成器先 `fork` 再 `exec`，然后通过 `socketpair()` 连接的客户端，此函数将返回合成器的凭据。套接字对的凭据是在创建时在合成器中设置的。

### wl_client_get_fd - 获取客户端的文件描述符。

```c
int wl_client_get_fd(struct wl_client *client)
```

- **client**：客户端对象

**返回值**：用于连接的文件描述符

该函数返回给定客户端的文件描述符。

请务必使用客户端的文件描述符仅用于检查。如果调用者对文件描述符执行任何更改其状态的操作，则可能会导致问题。

参见 `wl_client_get_credentials()`。建议您评估 `wl_client_get_credentials()` 是否可以代替此函数应用于您的用例。

如果您想从客户端的请求中区分客户端和合成器本身，可以通过获取客户端凭据并检查客户端的 PID 和合成器的 PID 来完成。对于使用socketpair()的情况，需要小心。请注意 `wl_client_get_credentials()` 的文档。

如果客户端的文件描述符提供了附加信息，则此函数可用于合成器验证来自客户端的请求。例如，假设您可以从客户端的文件描述符获取安全上下文。合成器可以根据上下文验证客户端的请求，并决定是否允许或拒绝它。

### wl_client_get_object - 在客户端命名空间中查找对象。

```c
struct wl_resource * wl_client_get_object(struct wl_client *client, uint32_t id)
```

- **client**：客户端对象

- **id**：对象 ID

**返回值**：对应 ID 的对象；不存在则返回 NULL。

这将通过对象 ID 在客户端对象命名空间中查找对象。

### wl_client_post_implementation_error - 报告内部服务器错误。

```c
void wl_client_post_implementation_error(struct wl_client *client, char const *msg,...)
```

- **client**：客户端对象

- **msg**：printf 样式的格式字符串

- **...**：格式字符串参数

报告未指定的内部实现错误并断开客户端连接。

### wl_client_add_destroy_listener - 添加在 `wl_client` 开始销毁时调用的监听器

```c
void wl_client_add_destroy_listener(struct wl_client *client, struct wl_listener *listener)
```

当 `wl_client` 开始销毁时，在该客户端的任何资源被销毁之前，会调用所提供的监听器。

信号发出时不需要移除 `wl_listener` 的链接。

### wl_client_add_destroy_late_listener - 添加在 `wl_client` 销毁结束时调用的监听器

```c
void wl_client_add_destroy_late_listener(struct wl_client *client, struct wl_listener *listener)
```

当 `wl_client` 的销毁接近完成时（即该客户端的所有资源都已销毁之后），会调用所提供的监听器。

信号发出时不需要移除 `wl_listener` 的链接。

起始版本：1.22.0

### wl_client_get_link - 获取将客户端插入到客户端列表中的链接。

```c
struct wl_list * wl_client_get_link(struct wl_client *client)
```

- **client**：客户端对象

参见：`wl_client_for_each()` 参见：`wl_display_get_client_list()` 参见：`wl_client_from_link()`

### wl_client_from_link - 通过链接获取 `wl_client`

```c
struct wl_client * wl_client_from_link(struct wl_list *link)
```

- **link**：`wl_client` 的链接

参见：`wl_client_for_each()` 参见：`wl_display_get_client_list()` 参见：`wl_client_get_link()`

### wl_client_add_resource_created_listener - 为客户端的资源创建信号添加监听器。

```c
void wl_client_add_resource_created_listener(struct wl_client *client, struct wl_listener *listener)
```

- **client**：客户端对象

- **listener**：需要添加的监听器

当为此客户端创建新资源时，监听器会收到通知，新资源作为数据参数传入。

### wl_client_for_each_resource - 迭代客户端的所有资源。

```c
void wl_client_for_each_resource(struct wl_client *client, wl_client_for_each_resource_iterator_func_t iterator, void *user_data)
```

- **client**：客户端对象

- **iterator**：迭代器函数

- **user_data**：用户数据指针

对客户端拥有的每个资源，都会调用迭代器指向的函数。`user_data` 作为迭代器函数的第二个参数传入。迭代器返回 `WL_ITERATOR_CONTINUE` 时继续遍历，返回 `WL_ITERATOR_STOP` 时停止。

遍历过程中创建和销毁资源是安全的，但新建的资源不一定会被本次遍历访问到。

参见：`wl_iterator_result`

### wl_client_set_max_buffer_size - 调整客户端连接缓冲区的最大大小。

```c
void wl_client_set_max_buffer_size(struct wl_client *client, size_t max_buffer_size)
```

- **client**：客户端对象

- **max_buffer_size**：连接缓冲区的最大大小

连接缓冲区的实际大小是 2 的幂，因此请求的 max_buffer_size 会向上舍入到最接近的 2 的幂值。

如果缓冲区的当前内容不符合新的大小限制，则降低最大大小可能不会立即生效。

最小缓冲区大小为 4096。可以使用 `wl_display_set_default_max_buffer_size()` 设置默认缓冲区大小。

参见：`wl_display_set_default_max_buffer_size()`。

起始版本：1.22.90

<a id="sec-wl_display"></a>
## wl_display

### wl_client_create - 为给定的文件描述符创建一个客户端。

```c
struct wl_client * wl_client_create(struct wl_display *display, int fd)
```

- **display**：显示对象

- **fd**：客户端套接字的文件描述符

**返回值**：新的客户端对象；失败时返回 NULL。

给定一个对应于套接字一端的文件描述符，该函数将创建一个 `wl_client` 结构体，并 将新客户端添加到合成器客户端列表中。此时，客户端已初始化并准备运行，就好像客户端已连接到服务器监听套接字一样。当客户端最终向合成器发送请求时，请求处理程序的 `wl_client` 参数将是从此函数返回的 `wl_client`。

套接字的另一端可以传递给客户端的 `wl_display_connect_to_fd()` 或与客户端的 WAYLAND_SOCKET 环境变量一起使用。

客户端完全构建完成后，添加 `wl_display_add_client_created_listener()` 的监听器将会收到此函数的通知。

失败时，该函数相应地设置 errno 并返回 NULL。

成功后，新的客户端对象将获得文件描述符的所有权。失败时，套接字端点文件描述符的所有权不变，调用者有责任执行清理，例如调用 `close()`。

### wl_display_create - 创建 Wayland 显示对象。

```c
struct wl_display * wl_display_create(void)
```

**返回值**：Wayland 显示对象；创建失败时返回 NULL。

这将创建 `wl_display` 对象。

### wl_display_destroy - 销毁 Wayland 显示对象。

```c
void wl_display_destroy(struct wl_display *display)
```

- **display**：应被销毁的 Wayland 显示对象。

该函数发出 `wl_display` 销毁信号，释放添加到此显示对象的所有套接字，释放与此显示对象关联的所有全局对象，释放其他共享内存格式的内存并销毁显示对象。

参见：`wl_display_add_destroy_listener`

### wl_display_set_global_filter - 为全局对象设置过滤函数

```c
void wl_display_set_global_filter(struct wl_display *display, wl_display_global_filter_func_t filter, void *data)
```

- **display**：Wayland 显示对象。

- **filter**：全局过滤函数。

- **data**：与全局过滤器关联的用户数据。

为 `wl_display` 设置过滤器以向客户端通告或隐藏全局对象。设置的过滤器将在 `wl_global` 通告期间使用，以确定是否应将全局对象通告给给定客户端，并在 `wl_global` 绑定期间使用，以确定是否应允许给定客户端绑定到全局对象。

尝试绑定到已过滤掉的全局的客户端将引发错误。

设置过滤器NULL将导致所有全局对象被通告给所有客户端。默认是没有过滤器。

过滤器应在任何客户端连接之前安装，并且应始终在给定客户端和全局的情况下做出相同的决定。不这样做将导致过滤不一致并破坏 `wl_registry` 事件序列。

### wl_display_get_serial - 获取当前序列号。

```c
uint32_t wl_display_get_serial(const struct wl_display *display)
```

- **display**：显示对象

此函数返回最新的序列号，但不会递增它。

### wl_display_next_serial - 获取下一个序列号。

```c
uint32_t wl_display_next_serial(struct wl_display *display)
```

- **display**：显示对象

该函数增加显示序列号并返回新值。

### wl_display_destroy_clients - 销毁连接到显示对象的所有客户端。

```c
void wl_display_destroy_clients(struct wl_display *display)
```

- **display**：显示对象

该函数应该在 `wl_display_destroy()` 之前调用，以确保所有客户端资源都正确关闭。从 `wl_display_destroy_clients()` 内销毁客户端是安全的，但创建客户端会泄漏资源并引发警告。

### wl_display_set_default_max_buffer_size - 设置新客户端连接缓冲区的默认最大大小。

```c
void wl_display_set_default_max_buffer_size(struct wl_display *display, size_t max_buffer_size)
```

- **display**：显示对象

- **max_buffer_size**：连接缓冲区的默认最大大小

此函数为新客户端设置内部连接缓冲区的默认大小。它不会更改现有 `wl_client` 的缓冲区大小。

现有 `wl_client` 的连接缓冲区大小可以使用 `wl_client_set_max_buffer_size()` 进行调整。

连接缓冲区的实际大小是 2 的幂，因此请求的 max_buffer_size 会向上舍入到最接近的 2 的幂值。

最小缓冲区大小为 4096。

参见：`wl_client_set_max_buffer_size()`。

起始版本：1.22.90

### wl_display_add_socket_auto - 自动选择一个 Wayland 显示套接字供客户端连接。

```c
const char * wl_display_add_socket_auto(struct wl_display *display)
```

- **display**：应添加套接字的 Wayland 显示。

**返回值**：成功时返回套接字名称，失败时返回 NULL。

这会向 Wayland 显示添加一个 Unix 套接字，客户端可以使用它来连接到 Wayland 显示。套接字的名称会自动选择为序列“wayland-0”、“wayland-1”、“wayland-2”、...、“wayland-32”中的第一个可用名称。

此函数返回的字符串归库所有，不应释放。

参见：`wl_display_add_socket`

### wl_display_add_socket_fd - 将带有现有 fd 的套接字添加到 Wayland 显示，以便客户端进行连接。

```c
int wl_display_add_socket_fd(struct wl_display *display, int sock_fd)
```

- **display**：应添加套接字的 Wayland 显示。

- **sock_fd**：要使用的现有套接字文件描述符

**返回值**：成功返回 0，失败返回 -1。

现有的套接字 fd 必须已经创建、打开并锁定。该 fd 必须正确设置 `CLOEXEC`，并绑定到已经调用过 `bind()` 和 `listen()` 的套接字文件。

成功后，套接字 fd 的所有权会转移给 libwayland：当显示对象被销毁或调用 `wl_display_remove_socket_fd()` 时，libwayland 会关闭该套接字。

### wl_display_remove_socket_fd - 从 Wayland 显示中删除套接字 fd。

```c
int wl_display_remove_socket_fd(struct wl_display *display, int sock_fd)
```

- **display**：要从中移除套接字的 Wayland 显示对象。

- **sock_fd**：要删除的套接字文件描述符。

**返回值**：成功返回 0，失败返回 -1。

删除之前通过 `wl_display_add_socket_fd()` 添加的套接字fd。

起始版本：1.25.90

### wl_display_add_socket - 将套接字添加到 Wayland 显示以供客户端连接。

```c
int wl_display_add_socket(struct wl_display *display, const char *name)
```

- **display**：应添加套接字的 Wayland 显示。

- **name**：Unix 套接字的名称。

**返回值**：成功返回 0，失败返回 -1。

这会向 Wayland 显示添加一个 Unix 套接字，客户端可以使用它来连接到 Wayland 显示。

如果 `name` 为 NULL，则使用环境变量 `WAYLAND_DISPLAY` 作为套接字名称；如果该变量也未设置，则使用默认名称 `wayland-0`。

如果套接字名称是相对路径，则会在环境变量 `XDG_RUNTIME_DIR` 指向的目录中创建 Unix 套接字；如果该变量无效或未设置，函数失败并返回 -1。

如果套接字名称是绝对路径，则按原样用于 Unix 套接字。

计算的套接字路径的长度不得超过 Unix 套接字路径的最大长度。如果用户没有目录的写入权限或者路径已在使用中，该函数也会失败。

### wl_display_add_protocol_logger - 添加新的协议日志记录器。

```c
struct wl_protocol_logger * wl_display_add_protocol_logger(struct wl_display *display, wl_protocol_logger_func_t func, void *user_data)
```

当新的协议消息到达或从服务器发送时，将调用所有协议日志记录器函数，并携带 user_data 指针、消息类型（请求或事件）和实际消息。传递给记录器函数的消息的生命周期在它们返回时结束，因此以后无法存储和访问消息。

错误时设置 errno。

- **display**：显示对象

- **func**：调用以记录新协议消息的函数

- **user_data**：要传递给 func 的用户数据指针

**返回值**：成功时协议日志记录器对象，失败时返回 NULL。

参见：`wl_protocol_logger_destroy`

### wl_display_add_shm_format - 添加对 wl_shm 像素格式的支持。

```c
uint32_t * wl_display_add_shm_format(struct wl_display *display, uint32_t format)
```

- **display**：显示对象

- **format**：用于通告的 `wl_shm` 像素格式

**返回值**：指向已添加到列表中的 `wl_shm` 格式的指针，如果将其添加到列表失败，则返回 NULL。

将指定的 `wl_shm` 格式添加到 `wl_shm` 对象在客户端绑定到它时通告的格式列表中。将格式添加到列表意味着客户端将知道合成器支持此格式并可以使用它来创建 `wl_shm` 缓冲区。当客户端请求时，合成器必须能够处理像素格式。

合成器默认支持WL_SHM_FORMAT_ARGB8888和WL_SHM_FORMAT_XRGB8888。

### wl_display_get_client_list - 获取当前连接的客户端列表。

```c
struct wl_list * wl_display_get_client_list(struct wl_display *display)
```

- **display**：显示对象

此函数返回指向当前连接到显示对象的客户端列表的指针。您可以使用 `wl_client_for_each` 宏来迭代列表。返回值在显示对象的生命周期内有效。您不得修改返回的列表，而只能访问它。

参见：`wl_client_for_each()` 参见：`wl_client_get_link()` 参见：`wl_client_from_link()`

<a id="sec-wl_event_loop"></a>
## wl_event_loop - 事件循环上下文。

通常，您创建一个事件循环上下文，向其中添加源，然后在循环中调用 `wl_event_loop_dispatch()` 来处理事件。

参见：`wl_event_source`

### wl_event_loop_create - 创建一个新的事件循环上下文。

```c
WL_EXPORT struct wl_event_loop * wl_event_loop_create(void)
```

**返回值**：一个新的事件循环上下文对象。

这将创建一个新的事件循环上下文。最初这个上下文是空的。需要显式添加事件源。

通常，事件循环是通过在循环中调用 `wl_event_loop_dispatch()` 来运行的，直到程序终止。或者，事件循环可以通过其文件描述符嵌入到另一个事件循环中，请参阅 `wl_event_loop_get_fd()`。

### wl_event_loop_destroy - 销毁事件循环上下文。

```c
WL_EXPORT void wl_event_loop_destroy(struct wl_event_loop *loop)
```

- **loop**：要销毁的事件循环。

这会发出事件循环销毁信号，关闭事件循环文件描述符，并释放循环。

如果事件循环具有现有源，则之后无法安全地删除它们。因此，在销毁事件循环上下文之前，必须对所有事件源调用 `wl_event_source_remove()`。

### wl_event_loop_dispatch_idle - 分发空闲事件源

```c
WL_EXPORT void wl_event_loop_dispatch_idle(struct wl_event_loop *loop)
```

- **loop**：分发其空闲源的事件循环。

参见：`wl_event_loop_add_idle()`

### wl_event_loop_dispatch - 等待事件并分发它们

```c
WL_EXPORT int wl_event_loop_dispatch(struct wl_event_loop *loop, int timeout)
```

- **loop**：要等待其源的事件循环。

- **timeout**：轮询超时（以毫秒为单位）。

**返回值**：0 表示成功，-1 表示轮询（或定时器更新）错误。

所有关联的事件源都会被轮询。该函数会阻塞，直到任何事件源传递事件（空闲源除外），或者超时到期。超时为 -1 会禁用超时，导致函数无限期阻塞。超时为零会导致轮询始终立即返回。

所有空闲源都会在阻塞之前分发。空闲源在分发时会被销毁。阻塞后，所有其他就绪源都将被分发。然后，如果分发的事件创建了空闲源，则再次分发空闲源。最后，所有标有 `wl_event_source_check()` 的源都会循环分发，直到它们的分发函数全部返回零。

### wl_event_loop_get_fd - 获取事件循环文件描述符。

```c
WL_EXPORT int wl_event_loop_get_fd(struct wl_event_loop *loop)
```

- **loop**：事件循环上下文。

**返回值**：聚合文件描述符。

此函数返回聚合文件描述符，它表示与给定事件循环上下文关联的所有事件源（空闲源除外）。当任何事件源使事件可用时，它将反映在聚合文件描述符中。

当聚合文件描述符传递事件时，可以在事件循环上下文上调用 `wl_event_loop_dispatch()` 来分发所有可用事件。

### wl_event_loop_add_destroy_listener - 为事件循环上下文注册一个销毁监听器。

```c
WL_EXPORT void wl_event_loop_add_destroy_listener(struct wl_event_loop *loop, struct wl_listener *listener)
```

- **loop**：要监听其销毁的事件循环上下文。

- **listener**：具有要调用的回调的监听器。

参见：`wl_listener`

### wl_event_loop_get_destroy_listener - 获取指定回调对应的监听器结构体

```c
WL_EXPORT struct wl_listener * wl_event_loop_get_destroy_listener(struct wl_event_loop *loop, wl_notify_func_t notify)
```

- **loop**：要检查的事件循环上下文。

- **notify**：要查找的销毁回调。

**返回值**：以给定回调指针注册到该事件循环上下文的 `wl_listener`。

<a id="sec-wl_event_source"></a>
## wl_event_source - 抽象事件源。

这是 fd、定时器、信号和空闲源的通用类型。即使函数签名允许，对特定源类型进行操作的函数也不得与其他类型一起使用。

### wl_event_loop_fd_func_t - 文件描述符分发函数类型。

```c
typedef int (*wl_event_loop_fd_func_t)(int fd, uint32_t mask, void *data)
```

这种类型的函数用作文件描述符事件的回调。

- **fd**：传递事件的文件描述符。

- **mask**：将事件类型描述为按位或：WL_EVENT_READABLE、WL_EVENT_WRITABLE、WL_EVENT_HANGUP、WL_EVENT_ERROR。

- **data**：相关 `wl_event_loop_add_fd()` 调用的用户数据参数。

**返回值**：如果事件源注册了 `wl_event_source_check()` 进行重新检查：0表示全部完成，1表示需要重新检查。如果未注册，则返回值将被忽略并且应为零。

参见：`wl_event_loop_add_fd()`

### wl_event_loop_timer_func_t - 定时器分发函数类型。

```c
typedef int (*wl_event_loop_timer_func_t)(void *data)
```

这种类型的函数用作定时器到期的回调。

- **data**：相关 `wl_event_loop_add_timer()` 调用的用户数据参数。

**返回值**：如果事件源注册了 `wl_event_source_check()` 进行重新检查：0表示全部完成，1表示需要重新检查。如果未注册，则返回值将被忽略并且应为零。

参见：`wl_event_loop_add_timer()`

### wl_event_loop_signal_func_t - 信号分发函数类型。

```c
typedef int (*wl_event_loop_signal_func_t)(int signal_number, void *data)
```

这种类型的函数用作 (POSIX) 信号的回调。

- **signal_number**：要监听的信号编号。

- **data**：相关 `wl_event_loop_add_signal()` 调用的用户数据参数。

**返回值**：如果事件源注册了 `wl_event_source_check()` 进行重新检查：0表示全部完成，1表示需要重新检查。如果未注册，则返回值将被忽略并且应为零。

参见：`wl_event_loop_add_signal()`

### wl_event_loop_idle_func_t - 空闲任务函数类型。

```c
typedef void (*wl_event_loop_idle_func_t)(void *data)
```

这种类型的函数在 `wl_event_loop_dispatch()` 中用作阻塞之前的回调。

- **data**：相关 `wl_event_loop_add_idle()` 调用的用户数据参数。

参见：`wl_event_loop_add_idle()`、`wl_event_loop_dispatch()`

### wl_event_loop_add_fd - 创建文件描述符事件源。

```c
WL_EXPORT struct wl_event_source * wl_event_loop_add_fd(struct wl_event_loop *loop, int fd, uint32_t mask, wl_event_loop_fd_func_t func, void *data)
```

- **loop**：将处理新源的事件循环。

- **fd**：要监视的文件描述符。

- **mask**：要监视的事件的按位或：WL_EVENT_READABLE、WL_EVENT_WRITABLE。

- **func**：文件描述符分发函数。

- **data**：用户数据。

**返回值**：新的文件描述符事件源。

给定的文件描述符最初会监视掩码中给定的事件。可以根据需要使用 `wl_event_source_fd_update()` 进行更改。

如果程序执行可能导致文件描述符被读取，而将数据保留在缓冲区中而没有实际处理它，则可能需要注册文件描述符源以重新检查，请参见 `wl_event_source_check()`。这将确保即使文件描述符不再可读或不可写，分发函数也会被调用。这对于自动缓冲传入数据的 IPC 库特别有用，这可能是其他操作的副作用。

参见：`wl_event_loop_fd_func_t`

### wl_event_source_fd_update - 更新文件描述符源的事件掩码。

```c
WL_EXPORT int wl_event_source_fd_update(struct wl_event_source *source, uint32_t mask)
```

- **source**：要更新的文件描述符事件源。

- **mask**：新掩码，按位或：WL_EVENT_READABLE，WL_EVENT_WRITABLE。

**返回值**：0 表示成功，-1 表示失败。

这会更改哪些事件（可读和/或可写）导致调用分发回调。

文件描述符通常一开始就是可写的，因此在写入实际失败之前不需要轮询它们是否可写。当写入失败时，可以将事件掩码更改为轮询可读和可写，并在可以写入更多内容时传递分发回调。写入所有数据后，可以将掩码更改为仅轮询可读，以避免分发时忙循环。

参见：`wl_event_loop_add_fd()`

### wl_event_loop_add_timer - 创建定时器事件源。

```c
WL_EXPORT struct wl_event_source * wl_event_loop_add_timer(struct wl_event_loop *loop, wl_event_loop_timer_func_t func, void *data)
```

- **loop**：将处理新源的事件循环。

- **func**：定时器分发函数。

- **data**：用户数据。

**返回值**：新的定时器事件源。

定时器最初被解除。它需要先调用 `wl_event_source_timer_update()`，然后才能触发分发回调。

参见：`wl_event_loop_timer_func_t`

### wl_event_source_timer_update - 启用或禁用定时器。

```c
WL_EXPORT int wl_event_source_timer_update(struct wl_event_source *source, int ms_delay)
```

- **source**：要修改的定时器事件源。

- **ms_delay**：超时以毫秒为单位。

**返回值**：0 表示成功，-1 表示失败。

如果超时为零，则定时器被解除。

如果超时非零，则定时器设置为在给定超时（以毫秒为单位）后到期。当定时器到期时，从 `wl_event_loop_dispatch()` 开始调用一次 `wl_event_loop_add_timer()` 设置的分发函数。如果在另一个到期后需要再次分发，则需要再次调用 `wl_event_source_timer_update()`。

### wl_event_loop_add_signal - 创建POSIX信号事件源。

```c
WL_EXPORT struct wl_event_source * wl_event_loop_add_signal(struct wl_event_loop *loop, int signal_number, wl_event_loop_signal_func_t func, void *data)
```

- **loop**：将处理新源的事件循环。

- **signal_number**：要监视的信号编号。

- **func**：信号分发功能。

- **data**：用户数据。

**返回值**：新的信号事件源。

该函数会阻止调用线程中给定信号的正常传递，并为其创建一个“监视”。信号传递不再异步发生，而是通过 `wl_event_loop_dispatch()` 调用分发回调函数 func 进行。

调用者有责任确保所有其他线程也阻止了该信号。

参见：`wl_event_loop_signal_func_t`

### wl_event_loop_add_idle - 创建一个空闲任务。

```c
WL_EXPORT struct wl_event_source * wl_event_loop_add_idle(struct wl_event_loop *loop, wl_event_loop_idle_func_t func, void *data)
```

- **loop**：将处理新任务的事件循环。

- **func**：空闲任务分发功能。

- **data**：用户数据。

**返回值**：新的空闲任务（事件源）。

空闲任务会在 `wl_event_loop_dispatch()` 进入睡眠状态之前分发。更多详情请参见 `wl_event_loop_dispatch()`。

空闲任务触发一次，并在调用回调函数后立即自动销毁。

在 `wl_event_source_remove()` 调用回调之前，可以取消空闲任务。在回调之后或内部调用 `wl_event_source_remove()` 会导致未定义的行为。

参见：`wl_event_loop_idle_func_t`

### wl_event_source_check - 标记要重新检查的事件源。

```c
WL_EXPORT void wl_event_source_check(struct wl_event_source *source)
```

- **source**：要重新检查的事件源。

该函数永久标记 `wl_event_loop_dispatch()` 中正常分发源后重新检查的事件源。重新检查将继续迭代所有此类事件源，直到它们的分发函数全部返回零。

重新检查用于可能准备好分发的源，这是分发自身或其他事件源（包括空闲源）的副作用。重新检查确保所有传入事件在 `wl_event_loop_dispatch()` 返回之前已完全耗尽。

### wl_event_source_remove - 从事件循环中删除事件源。

```c
WL_EXPORT int wl_event_source_remove(struct wl_event_source *source)
```

- **source**：要删除的事件源。

**返回值**：零。

事件源将从为其创建的事件循环中删除，并被有效地销毁。这会使源无效。源的分发函数将不再通过该源调用。

<a id="sec-wl_global"></a>
## wl_global

### wl_global_get_name - 获取全局的名称。

```c
uint32_t wl_global_get_name(const struct wl_global *global, const struct wl_client *client)
```

- **global**：全局对象。

- **client**：要查找全局的客户端。

**返回值**：全局的名称，如果全局对客户端不可见，则为 0。

起始版本：1.22

### wl_global_get_version - 获取给定全局的版本。

```c
uint32_t wl_global_get_version(const struct wl_global *global)
```

- **global**：全局对象。

**返回值**：该全局对象通告的版本。

起始版本：1.21

### wl_global_get_display - 获取给定全局的显示对象。

```c
struct wl_display * wl_global_get_display(const struct wl_global *global)
```

- **global**：全局对象

**返回值**：与全局关联的显示对象。

起始版本：1.20

<a id="sec-wl_global_offer"></a>
## wl_global_offer

### global_link - 在 struct wl_global::offer_list 中

```c
struct wl_list wl_global_offer::global_link
```

### registry_link - 在 struct wl_registry::offer_list 中

```c
struct wl_list wl_global_offer::registry_link
```

<a id="sec-wl_interface"></a>
## wl_interface - 协议对象接口。

`wl_interface` 描述 Wayland 协议规范中定义的协议对象 API。协议实现在编组机制中使用 `wl_interface` 来编码客户端请求。

`wl_interface` 的 `name` 是对应协议接口的名称，`version` 是接口版本。成员 `method_count` 和 `event_count` 分别表示 `methods` 和 `events` 中方法（请求）和事件的数量。

例如，考虑一个名为 `foo`、版本为 1 的协议接口，它有两个请求和一个事件。

```c
<interface name="foo" version="1">
  <request name="a"></request>
  <request name="b"></request>
  <event name="c"></event>
</interface>
```

给定两个 `wl_message` 数组 `foo_requests` 和 `foo_events`，`foo` 的 `wl_interface` 可能是：

```c
struct wl_interface foo_interface = {
        "foo", 1,
        2, foo_requests,
        1, foo_events
};
```

**注意**：协议的服务器端可以定义名称中包含 `interface` 的接口实现类型。注意不要把这些服务器端结构体与名称同样以 `interface` 结尾的 `wl_interface` 变量混淆。例如，服务器可以定义 `struct wl_foo_interface` 类型，而客户端可以定义 `struct wl_interface wl_foo_interface` 变量。参见：`wl_message`、`wl_proxy`、接口、版本控制

### name - 接口名称。

```c
const char* wl_interface::name
```

### version - 接口版本。

```c
int wl_interface::version
```

### method_count - 方法数量（请求）

```c
int wl_interface::method_count
```

### methods - 方法（请求）签名。

```c
const struct wl_message* wl_interface::methods
```

### event_count - 事件数量。

```c
int wl_interface::event_count
```

### events - 事件签名。

```c
const struct wl_message* wl_interface::events
```

<a id="sec-wl_list"></a>
## wl_list - 双向链表。

单独使用时，一个 `struct wl_list` 实例就是双向链表的哨兵头，必须用 `wl_list_init()` 初始化。链表为空时，头节点的 `next` 和 `prev` 都指向头节点自身；否则 `next` 指向第一个元素，`prev` 指向最后一个元素。

用 `struct wl_list` 表示链表头，以及元素中的链接成员。使用 `wl_list_empty()` 判断链表是否为空，复杂度为 O(1)。

链表中的所有元素必须属于同一类型。元素类型必须包含一个 `struct wl_list` 成员，通常约定命名为 `link`。插入之前不必初始化元素中的链接；如果紧接着执行 `wl_list_insert()`，就不需要先对单个元素的 `struct wl_list link` 调用 `wl_list_init()`。常见的做法是在删除前初始化链接，也就是在 `wl_list_remove()` 之前调用 `wl_list_init()`，以保证安全。

假设有一个 `struct wl_list` 类型的链表头 `foo_list`，元素类型为 `struct element`，其链接成员为 `struct wl_list link`。

以下代码初始化一个列表并向其中添加三个元素。

```c
struct wl_list foo_list;

struct element {
        int foo;
        struct wl_list link;
};
struct element e1, e2, e3;

wl_list_init(&foo_list);
wl_list_insert(&foo_list, &e1.link);   // e1 is the first element
wl_list_insert(&foo_list, &e2.link);   // e2 is now the first element
wl_list_insert(&e2.link, &e3.link); // insert e3 after e2
```

此时链表的顺序为 e2、e3、e1。

`wl_list` API 提供了一些迭代器宏。例如，按顺序遍历链表：

```c
struct element *e;
wl_list_for_each(e, &foo_list, link) {
        do_something_with_element(e);
}
```

详情参见各迭代器的文档，以及内核链表实现：<http://git.kernel.org/cgit/linux/kernel/git/torvalds/linux.git/tree/include/linux/list.h>

### prev - 上一个列表元素。

```c
struct wl_list* wl_list::prev
```

### next - 下一个列表元素。

```c
struct wl_list* wl_list::next
```

### wl_list_init - 初始化列表。

```c
void wl_list_init(struct wl_list *list)
```

- **list**：要初始化的列表

### wl_list_insert - 将一个元素插入到列表中，位于列表表示的元素之后。

```c
void wl_list_insert(struct wl_list *list, struct wl_list *elm)
```

当 `list` 指向链表头本身时，`elm` 所在的结构体将成为链表中的第一个元素。

**注意**：如果 elm 已经是列表的一部分，再次插入它会导致列表损坏。

- **list**：新元素将插入到该链表元素之后

- **elm**：要插入链表的元素中的 `link` 成员

### wl_list_remove - 从列表中删除一个元素。

```c
void wl_list_remove(struct wl_list *elm)
```

**注意**：此操作使 elm 处于无效状态。

- **elm**：要从链表中删除的元素中的 `link` 成员

### wl_list_length - 确定列表的长度。

```c
int wl_list_length(const struct wl_list *list)
```

**注意**：这是一个 O(n) 操作。

- **list**：长度待定的列表

**返回值**：列表中的元素数量

### wl_list_empty - 确定列表是否为空。

```c
int wl_list_empty(const struct wl_list *list)
```

- **list**：待确定为空的列表

**返回值**：如果为空则为 1，如果不为空则为 0

### wl_list_insert_list - 将一个列表中的所有元素插入另一个列表中由列表表示的元素之后。

```c
void wl_list_insert_list(struct wl_list *list, struct wl_list *other)
```

**注意**：这使得 other 处于无效状态。

- **list**：将在其后插入其他列表元素的列表元素

- **other**：要插入的元素列表

### wl_list_for_each - 迭代列表。

该宏表示 `wl_list` 的 for-each 迭代器。给定一个链表和 `wl_list` 链接成员的名称（通常约定为 `link`），该宏将链表中的每个元素赋值给 `pos`，随后可以在宏后面的代码块中使用该元素。例如，给定由 `struct message` 元素组成的链表：

```c
struct message {
        char *contents;
        wl_list link;
};

struct wl_list *message_list;
// Assume message_list now "contains" many messages

struct message *m;
wl_list_for_each(m, message_list, link) {
        do_something_with_message(m);
}
```

- **pos**：依次指向每个链表元素的指针

- **head**：要迭代的列表头

- **member**：元素结构中链接成员的名称

### wl_list_for_each_safe - 迭代列表，防止删除列表元素。

**注意**：只有删除当前元素 pos 才是安全的。在遍历过程中删除任何其他元素可能会导致循环故障。参见：`wl_list_for_each()`

- **pos**：依次指向每个链表元素的指针

- **tmp**：与 pos 类型相同的临时指针

- **head**：要迭代的列表头

- **member**：元素结构中链接成员的名称

### wl_list_for_each_reverse - 向后迭代列表。

参见：`wl_list_for_each()`

- **pos**：依次指向每个链表元素的指针

- **head**：要迭代的列表头

- **member**：元素结构中链接成员的名称

### wl_list_for_each_reverse_safe - 向后迭代列表，防止删除列表元素。

**注意**：只有删除当前元素 pos 才是安全的。在遍历过程中删除任何其他元素可能会导致循环故障。参见：`wl_list_for_each()`

- **pos**：依次指向每个链表元素的指针

- **tmp**：与 pos 类型相同的临时指针

- **head**：要迭代的列表头

- **member**：元素结构中链接成员的名称

<a id="sec-wl_listener"></a>
## wl_listener - Wayland 信号的单个监听器。

`wl_listener` 提供监听 `wl_signal` 通知的方法。许多 Wayland 对象使用 `wl_listener` 来通知重大事件，例如对象销毁。

客户端应手动创建 `wl_listener` 对象，并可以使用 `wl_signal_add()` 将它们注册为信号的监听器，假设信号可直接访问。对于像 `wl_event_loop` 这样的不透明结构，应通过提供的访问器方法添加监听器。一个监听器同一时间只能监听一个信号。

```c
struct wl_listener your_listener;

your_listener.notify = your_callback_method;

// Direct access
wl_signal_add(&some_object->destroy_signal, &your_listener);

// Accessor access
struct wl_event_loop *loop = ...;
wl_event_loop_add_destroy_listener(loop, &your_listener);
```

如果监听器是较大结构的一部分，则可以使用 `wl_container_of` 检索指向它的指针：

```c
void your_listener(struct wl_listener *listener, void *data)
{
        struct your_data *your_data;

        your_data = wl_container_of(listener, your_data, your_member_name);
}
```

如果需要从信号中删除监听器，请使用 `wl_list_remove()`。

```c
wl_list_remove(&your_listener.link);
```

参见：`wl_signal`

### link - wl_signal::listener_list 的一部分。

```c
struct wl_list wl_listener::link
```

### notify - 回调函数指针。

```c
wl_notify_func_t wl_listener::notify
```

<a id="sec-wl_message"></a>
## wl_message - 协议消息签名。

`wl_message` 描述了遵循 Wayland 协议线格式的实际协议消息（例如请求或事件）的签名。该协议实现在其编组机制中使用 `wl_message` 来解码合成器与其客户端之间的消息。从某种意义上说，`wl_message` 对于协议消息就像类对于对象一样。

`wl_message` 的名称是对应协议消息的名称。

签名是一个有序的符号列表，表示消息参数的数据类型，以及可选的起始版本和可空性指示符。签名开头的整数表示该协议消息的起始版本。数据类型符号前的 `?` 表示后面的参数可以为空。发送不可为空参数却将其设为 NULL 的消息违反协议；但客户端的事件处理程序仍可能收到被声明为不可为空、实际却为 NULL 的对象参数。当客户端销毁了作为参数使用的对象，而服务器在得知该对象销毁之前又发送了引用它的事件时，就会发生这种情况。由于这种竞争无法避免，客户端应编写能够优雅处理“声明不可为空但实际为 NULL”的对象参数的事件处理程序。

当消息中没有参数时，签名为空字符串。

符号：

- `i`：int（整数）

- `u`：uint（无符号整数）

- `f`：fixed（定点数）

- `s`：string（字符串）

- `o`：object（对象）

- `n`：new_id（新对象 ID）

- `a`：array（数组）

- `h`：fd（文件描述符）

- `?`：后面的参数（`o` 或 `s`）可以为空

解组基本参数很直接；但在解组包含 object 或 new_id 参数的消息时，协议实现通常必须确定对象的类型。`wl_message` 的 `types` 成员是一个 `wl_interface` 指针数组，对应签名中的 `o` 和 `n` 参数；非对象类型的参数对应位置为 NULL。

例如，协议事件 `wl_display.delete_id` 只有一个 uint 参数，其 `wl_message` 为：

```c
{ "delete_id", "u", [NULL] }
```

这里消息名是 `delete_id`，签名是 `u`，参数类型数组是 `[NULL]`，表示这个 uint 参数是基本类型，没有对应的 `wl_interface`。

相反，考虑一个自版本 2 以来就存在的支持名为 `bar` 的请求的 `wl_foo` 接口，它有两个参数：一个 uint，以及一个类型为 `wl_baz_interface`、可能为 NULL 的对象。这样的 `wl_message` 可能是：

```c
{ "bar", "2u?o", [NULL, &wl_baz_interface] }
```

这里消息名是 `bar`，签名是 `2u?o`。`2` 表示起始版本，`u` 表示第一个参数是 uint，`?o` 表示第二个参数是一个可能为 NULL 的对象。参数类型数组表明第一个参数没有对应的 `wl_interface`，第二个参数的类型是 `wl_baz_interface`。

参见：`wl_argument` 参见：`wl_interface` 参见：线格式

### name - 消息名称。

```c
const char* wl_message::name
```

### signature - 消息签名。

```c
const char* wl_message::signature
```

### types - 对象参数接口。

```c
const struct wl_interface** wl_message::types
```

<a id="sec-wl_object"></a>
## wl_object - 协议对象。

`wl_object` 是位于 `wl_proxy` 或 `wl_resource` 背后的不透明结构体，用于标识协议对象。

**注意**：客户端代码通常不使用访问 `wl_object` 的函数。客户端通常应该使用扫描器生成的更高级别的接口来与合成器对象交互。

<a id="sec-wl_protocol_logger"></a>
## wl_protocol_logger

### wl_protocol_logger_destroy - 销毁协议日志记录器。

```c
void wl_protocol_logger_destroy(struct wl_protocol_logger *logger)
```

此函数会销毁协议日志记录器，并将其从使用 `wl_display_add_protocol_logger` 添加到的显示中删除。调用该函数后记录器对象将失效。

参见：`wl_display_add_protocol_logger`

<a id="sec-wl_protocol_logger_message"></a>
## wl_protocol_logger_message

<a id="sec-wl_registry"></a>
## wl_registry

<a id="sec-wl_resource"></a>
## wl_resource

### wl_resource_post_error_vargs - 发送协议错误。

```c
void wl_resource_post_error_vargs(struct wl_resource *resource, uint32_t code, const char *msg, va_list argp)
```

- **resource**：资源对象

- **code**：错误码

- **msg**：错误消息格式字符串

- **argp**：格式字符串参数列表

### wl_resource_post_error - 发送协议错误。

```c
void wl_resource_post_error(struct wl_resource *resource, uint32_t code, const char *msg,...)
```

- **resource**：资源对象

- **code**：错误码

- **msg**：错误消息格式字符串

- **...**：格式字符串参数

### wl_resource_get_class - 检索资源对象的接口名称（类）。

```c
const char * wl_resource_get_class(const struct wl_resource *resource)
```

- **resource**：资源对象

### wl_resource_get_interface - 获取资源对象的接口。

```c
const struct wl_interface * wl_resource_get_interface(struct wl_resource *resource)
```

- **resource**：资源对象

**返回值**：与资源关联的对象的接口

起始版本：1.24

### wl_resource_create - 创建一个新的资源对象。

```c
struct wl_resource * wl_resource_create(struct wl_client *client, const struct wl_interface *interface, int version, uint32_t id)
```

- **client**：新资源的客户端所有者。

- **interface**：新资源的接口。

- **version**：新资源的版本。

- **id**：新资源的 id。如果为 0，则将使用可用的 id。

通过 `wl_client_add_resource_created_listener()` 添加的监听器会在此函数结束时收到通知。

<a id="sec-wl_resource_iterator_context"></a>
## wl_resource_iterator_context

<a id="sec-wl_shm_buffer"></a>
## wl_shm_buffer - SHM 缓冲区。

`wl_shm_buffer` 提供了一个帮助程序，用于访问通过 `wl_shm` 接口创建的 `wl_buffer` 资源的内容。

一旦 `wl_resource` 被销毁，`wl_shm_buffer` 就失效。

### wl_shm_buffer_get_data - 获取指向 SHM 缓冲区内存的指针。

```c
void * wl_shm_buffer_get_data(struct wl_shm_buffer *buffer)
```

- **buffer**：缓冲区对象

返回一个指针，可用于读取给定 SHM 缓冲区中包含的数据。

由于该缓冲区是内存映射的，因此从中读取可能会生成 SIGBUS 信号。如果客户端声称缓冲区大于实际值或者某些内容截断了底层文件，则可能会发生这种情况。为了防止此信号导致合成器崩溃，您应该在从内存读取的代码周围调用 `wl_shm_buffer_begin_access()` 和 `wl_shm_buffer_end_access()`。

### wl_shm_buffer_ref - 引用 shm_buffer。

```c
struct wl_shm_buffer * wl_shm_buffer_ref(struct wl_shm_buffer *buffer)
```

- **buffer**：缓冲区对象

返回指向缓冲区的指针并增加引用计数。

合成器必须记住在不再需要引用时调用 `wl_shm_buffer_unref()` 以确保正确销毁缓冲区。

参见：`wl_shm_buffer_unref`

### wl_shm_buffer_unref - 取消引用 shm_buffer。

```c
void wl_shm_buffer_unref(struct wl_shm_buffer *buffer)
```

- **buffer**：缓冲区对象

删除对缓冲区对象的引用。

仅当合成器显式引用 `wl_shm_buffer_ref()` 时才需要这样做，否则缓冲区将在适当时自动销毁。

参见：`wl_shm_buffer_ref`

### wl_shm_buffer_ref_pool - 获取对 `wl_shm_buffer` 所属 `wl_shm_pool` 的引用。

```c
struct wl_shm_pool * wl_shm_buffer_ref_pool(struct wl_shm_buffer *buffer)
```

- **buffer**：缓冲区对象

返回指向该缓冲区所属 `wl_shm_pool` 的指针，并增加其引用计数。

合成器必须记住在不再需要引用时调用 `wl_shm_pool_unref()` 以确保正确销毁池。

参见：`wl_shm_pool_unref`

### wl_shm_buffer_begin_access - 标记给定的 SHM 缓冲区即将被访问。

```c
void wl_shm_buffer_begin_access(struct wl_shm_buffer *buffer)
```

- **buffer**：SHM缓冲区

SHM缓冲区是客户端给出的内存映射文件。根据POSIX，从超出文件末尾的内存映射区域读取将导致生成SIGBUS信号。通常这会导致合成器终止。为了使合成器对更改基础文件大小或谎报其大小的客户端具有鲁棒性，您应该通过在从内存读取之前调用此函数并在之后调用 `wl_shm_buffer_end_access()` 来保护对缓冲区的访问。这将为 SIGBUS 安装一个信号处理程序，以防止合成器崩溃。

调用此函数后，信号处理程序将在合成器进程的生命周期内保持安装状态。请注意，如果合成器还为 SIGBUS 安装自己的处理程序，则此函数将无法正常工作。

如果给定缓冲区的 SHM 池范围内的地址接收到 SIGBUS 信号，则在调用 `wl_shm_buffer_end_access()` 时，将向客户端发送错误事件。如果信号用于该范围之外的地址，则信号处理程序将重新引发该信号，这可能会导致合成器终止。

只要嵌套调用都访问同一个池，对这些函数的嵌套调用就是安全的。调用 `wl_shm_buffer_end_access()` 的次数必须与调用 `wl_shm_buffer_begin_access()` 的次数相匹配。这些函数是线程安全的，并且允许从多个线程同时访问不同的缓冲区或相同的缓冲区。

### wl_shm_buffer_end_access - 结束对由 wl_shm_buffer_begin_access() 开始的缓冲区的访问

```c
void wl_shm_buffer_end_access(struct wl_shm_buffer *buffer)
```

- **buffer**：SHM缓冲区

一旦缓冲区不再被访问，就应该在 `wl_shm_buffer_begin_access()` 之后调用。如果在这两个调用之间生成 SIGBUS 信号，则给定缓冲区的资源将发送错误。

<a id="sec-wl_shm_pool"></a>
## wl_shm_pool

### wl_shm_pool_unref - 减少 `wl_shm_pool` 的引用计数。

```c
void wl_shm_pool_unref(struct wl_shm_pool *pool)
```

- **pool**：池对象

减少 `wl_shm_pool` 对象的引用计数。

仅当合成器显式引用 `wl_shm_buffer_ref_pool()` 时才需要这样做，否则池将在适当的时候自动销毁。

参见：`wl_shm_buffer_ref_pool`

<a id="sec-wl_shm_sigbus_data"></a>
## wl_shm_sigbus_data

<a id="sec-wl_signal"></a>
## wl_signal - 一类可观察事件的来源。

信号是用于观察重大事件的注册点，合成器和服务器都可以提供信号。观察者是通过 `wl_signal_add()` 添加的 `wl_listener`。使用 `wl_signal_emit()` 发出信号时，会调用所有已注册的监听器，直到该监听器被 `wl_list_remove()` 移除（或信号被销毁）。

参见：`wl_listener`。有关 `wl_signal` 的更多信息，请参阅相应文档。

### wl_signal_emit_mutable - 发出此信号，通知所有注册的监听器。

```c
void wl_signal_emit_mutable(struct wl_signal *signal, void *data)
```

`wl_signal_emit()` 的更安全版本，可以从监听器通知回调中优雅地处理任何信号监听器的添加和删除。

在信号发出期间被删除、且在删除时尚未收到通知的监听器，不会收到本次信号。

在信号发出期间添加（或读取）的监听器会被本次发出忽略。

注意：不支持在未显式移除并重新添加监听器的情况下复用监听器，否则可能导致意外行为。

- **signal**：要发出信号的 `wl_signal` 对象

- **data**：随信号一起发出的数据

起始版本：1.20.90

### wl_signal_init - 初始化一个新的 `wl_signal` 对象

```c
static void wl_signal_init(struct wl_signal *signal)
```

- **signal**：将被初始化的信号

### wl_signal_add - 将指定的监听器添加到信号中

```c
static void wl_signal_add(struct wl_signal *signal, struct wl_listener *listener)
```

- **signal**：将向监听器发出事件的信号

- **listener**：要添加的监听器

### wl_signal_get - 获取指定回调对应的监听器结构体

```c
static struct wl_listener * wl_signal_get(struct wl_signal *signal, wl_notify_func_t notify)
```

- **signal**：包含指定监听器的信号

- **notify**：要查找的监听器回调

**返回值**：与指定回调匹配的监听器；未找到则为 NULL

### wl_signal_emit - 发出信号，通知所有已注册的监听器

```c
static void wl_signal_emit(struct wl_signal *signal, void *data)
```

- **signal**：要发出信号的 `wl_signal` 对象

- **data**：随信号一起发出的数据

<a id="sec-wl_socket"></a>
## wl_socket

<a id="sec-functions"></a>
## 函数索引

> 官方页面的 “Functions” 章节会重复列出各接口的函数签名。下面按函数名合并去重，列出本页涉及的主要签名；详细说明见前面各接口章节。

### wl_client_add_destroy_late_listener

```c
void wl_client_add_destroy_late_listener(struct wl_client *client, struct wl_listener *listener)
```

### wl_client_add_destroy_listener

```c
void wl_client_add_destroy_listener(struct wl_client *client, struct wl_listener *listener)
```

### wl_client_add_object

```c
WL_DEPRECATED struct wl_resource * wl_client_add_object(struct wl_client *client, const struct wl_interface *interface, const void *implementation, uint32_t id, void *data)
```

### wl_client_add_resource

```c
WL_DEPRECATED uint32_t wl_client_add_resource(struct wl_client *client, struct wl_resource *resource)
```

### wl_client_add_resource_created_listener

```c
void wl_client_add_resource_created_listener(struct wl_client *client, struct wl_listener *listener)
```

### wl_client_create

```c
struct wl_client * wl_client_create(struct wl_display *display, int fd)
```

### wl_client_destroy

```c
void wl_client_destroy(struct wl_client *client)
```

### wl_client_flush

```c
void wl_client_flush(struct wl_client *client)
```

### wl_client_for_each_resource

```c
void wl_client_for_each_resource(struct wl_client *client, wl_client_for_each_resource_iterator_func_t iterator, void *user_data)
```

### wl_client_for_each_resource_iterator_func_t - `wl_client_for_each_resource()` 的回调函数类型

```c
typedef enum wl_iterator_result (*wl_client_for_each_resource_iterator_func_t)(struct wl_resource *resource, void *user_data)
```

### wl_client_from_link

```c
struct wl_client * wl_client_from_link(struct wl_list *link)
```

### wl_client_get_credentials

```c
void wl_client_get_credentials(const struct wl_client *client, pid_t *pid, uid_t *uid, gid_t *gid)
```

### wl_client_get_destroy_late_listener

```c
struct wl_listener * wl_client_get_destroy_late_listener(struct wl_client *client, wl_notify_func_t notify)
```

### wl_client_get_destroy_listener

```c
struct wl_listener * wl_client_get_destroy_listener(struct wl_client *client, wl_notify_func_t notify)
```

### wl_client_get_display

```c
struct wl_display * wl_client_get_display(struct wl_client *client)
```

### wl_client_get_fd

```c
int wl_client_get_fd(struct wl_client *client)
```

### wl_client_get_link

```c
struct wl_list * wl_client_get_link(struct wl_client *client)
```

### wl_client_get_object

```c
struct wl_resource * wl_client_get_object(struct wl_client *client, uint32_t id)
```

### wl_client_get_user_data

```c
void * wl_client_get_user_data(struct wl_client *client)
```

### wl_client_new_object

```c
WL_DEPRECATED struct wl_resource * wl_client_new_object(struct wl_client *client, const struct wl_interface *interface, const void *implementation, void *data)
```

### wl_client_post_implementation_error

```c
void wl_client_post_implementation_error(struct wl_client *client, const char *msg,...)
```

### wl_client_post_no_memory

```c
void wl_client_post_no_memory(struct wl_client *client)
```

### wl_client_set_max_buffer_size

```c
void wl_client_set_max_buffer_size(struct wl_client *client, size_t max_buffer_size)
```

### wl_client_set_user_data

```c
void wl_client_set_user_data(struct wl_client *client, void *data, wl_user_data_destroy_func_t dtor)
```

### wl_dispatcher_func_t - 分发器函数类型别名

```c
typedef int (*wl_dispatcher_func_t)(const void *user_data, void *target, uint32_t opcode, const struct wl_message *msg, union wl_argument *args)
```

### wl_display_add_client_created_listener

```c
void wl_display_add_client_created_listener(struct wl_display *display, struct wl_listener *listener)
```

### wl_display_add_destroy_listener

```c
void wl_display_add_destroy_listener(struct wl_display *display, struct wl_listener *listener)
```

### wl_display_add_global

```c
WL_DEPRECATED struct wl_global * wl_display_add_global(struct wl_display *display, const struct wl_interface *interface, void *data, wl_global_bind_func_t bind)
```

### wl_display_add_protocol_logger

```c
struct wl_protocol_logger * wl_display_add_protocol_logger(struct wl_display *display, wl_protocol_logger_func_t, void *user_data)
```

### wl_display_add_shm_format

```c
uint32_t * wl_display_add_shm_format(struct wl_display *display, uint32_t format)
```

### wl_display_add_socket

```c
int wl_display_add_socket(struct wl_display *display, const char *name)
```

### wl_display_add_socket_auto

```c
const char * wl_display_add_socket_auto(struct wl_display *display)
```

### wl_display_add_socket_fd

```c
int wl_display_add_socket_fd(struct wl_display *display, int sock_fd)
```

### wl_display_create

```c
struct wl_display * wl_display_create(void)
```

### wl_display_destroy

```c
void wl_display_destroy(struct wl_display *display)
```

### wl_display_destroy_clients

```c
void wl_display_destroy_clients(struct wl_display *display)
```

### wl_display_flush_clients

```c
void wl_display_flush_clients(struct wl_display *display)
```

### wl_display_get_client_list

```c
struct wl_list * wl_display_get_client_list(struct wl_display *display)
```

### wl_display_get_destroy_listener

```c
struct wl_listener * wl_display_get_destroy_listener(struct wl_display *display, wl_notify_func_t notify)
```

### wl_display_get_event_loop

```c
struct wl_event_loop * wl_display_get_event_loop(struct wl_display *display)
```

### wl_display_get_serial

```c
uint32_t wl_display_get_serial(const struct wl_display *display)
```

### wl_display_global_filter_func_t - 全局对象过滤函数类型

```c
typedef bool (*wl_display_global_filter_func_t)(const struct wl_client *client, const struct wl_global *global, void *data)
```

### wl_display_init_shm

```c
int wl_display_init_shm(struct wl_display *display)
```

### wl_display_next_serial

```c
uint32_t wl_display_next_serial(struct wl_display *display)
```

### wl_display_remove_global

```c
WL_DEPRECATED void wl_display_remove_global(struct wl_display *display, struct wl_global *global)
```

### wl_display_remove_socket_fd

```c
int wl_display_remove_socket_fd(struct wl_display *display, int sock_fd)
```

### wl_display_run

```c
void wl_display_run(struct wl_display *display)
```

### wl_display_set_default_max_buffer_size

```c
void wl_display_set_default_max_buffer_size(struct wl_display *display, size_t max_buffer_size)
```

### wl_display_set_global_filter

```c
void wl_display_set_global_filter(struct wl_display *display, wl_display_global_filter_func_t filter, void *data)
```

### wl_display_terminate

```c
void wl_display_terminate(struct wl_display *display)
```

### wl_event_loop_add_destroy_listener

```c
void wl_event_loop_add_destroy_listener(struct wl_event_loop *loop, struct wl_listener *listener)
```

### wl_event_loop_add_fd

```c
struct wl_event_source * wl_event_loop_add_fd(struct wl_event_loop *loop, int fd, uint32_t mask, wl_event_loop_fd_func_t func, void *data)
```

### wl_event_loop_add_idle

```c
struct wl_event_source * wl_event_loop_add_idle(struct wl_event_loop *loop, wl_event_loop_idle_func_t func, void *data)
```

### wl_event_loop_add_signal

```c
struct wl_event_source * wl_event_loop_add_signal(struct wl_event_loop *loop, int signal_number, wl_event_loop_signal_func_t func, void *data)
```

### wl_event_loop_add_timer

```c
struct wl_event_source * wl_event_loop_add_timer(struct wl_event_loop *loop, wl_event_loop_timer_func_t func, void *data)
```

### wl_event_loop_create

```c
struct wl_event_loop * wl_event_loop_create(void)
```

### wl_event_loop_destroy

```c
void wl_event_loop_destroy(struct wl_event_loop *loop)
```

### wl_event_loop_dispatch

```c
int wl_event_loop_dispatch(struct wl_event_loop *loop, int timeout)
```

### wl_event_loop_dispatch_idle

```c
void wl_event_loop_dispatch_idle(struct wl_event_loop *loop)
```

### wl_event_loop_get_destroy_listener

```c
struct wl_listener * wl_event_loop_get_destroy_listener(struct wl_event_loop *loop, wl_notify_func_t notify)
```

### wl_event_loop_get_fd

```c
int wl_event_loop_get_fd(struct wl_event_loop *loop)
```

### wl_event_source_check

```c
void wl_event_source_check(struct wl_event_source *source)
```

### wl_event_source_fd_update

```c
int wl_event_source_fd_update(struct wl_event_source *source, uint32_t mask)
```

### wl_event_source_remove

```c
int wl_event_source_remove(struct wl_event_source *source)
```

### wl_event_source_timer_update

```c
int wl_event_source_timer_update(struct wl_event_source *source, int ms_delay)
```

### wl_fixed_from_double

```c
static wl_fixed_t wl_fixed_from_double(double d)
```

### wl_fixed_from_int

```c
static wl_fixed_t wl_fixed_from_int(int i)
```

### wl_fixed_t - 24.8 定点数类型

```c
typedef int32_t wl_fixed_t
```

### wl_fixed_to_double

```c
static double wl_fixed_to_double(wl_fixed_t f)
```

### wl_fixed_to_int

```c
static int wl_fixed_to_int(wl_fixed_t f)
```

### wl_fixes_handle_ack_global_remove

```c
void wl_fixes_handle_ack_global_remove(struct wl_resource *fixes_resource, struct wl_resource *registry_resource, uint32_t global_name)
```

### wl_global_create

```c
struct wl_global * wl_global_create(struct wl_display *display, const struct wl_interface *interface, int version, void *data, wl_global_bind_func_t bind)
```

### wl_global_destroy

```c
void wl_global_destroy(struct wl_global *global)
```

### wl_global_get_display

```c
struct wl_display * wl_global_get_display(const struct wl_global *global)
```

### wl_global_get_interface

```c
const struct wl_interface * wl_global_get_interface(const struct wl_global *global)
```

### wl_global_get_name

```c
uint32_t wl_global_get_name(const struct wl_global *global, const struct wl_client *client)
```

### wl_global_get_user_data

```c
void * wl_global_get_user_data(const struct wl_global *global)
```

### wl_global_get_version

```c
uint32_t wl_global_get_version(const struct wl_global *global)
```

### wl_global_remove

```c
void wl_global_remove(struct wl_global *global)
```

### wl_global_set_user_data

```c
void wl_global_set_user_data(struct wl_global *global, void *data)
```

### wl_global_set_withdrawn_listener

```c
void wl_global_set_withdrawn_listener(struct wl_global *global, wl_global_withdrawn_func_t func)
```

### wl_log_func_t - 日志函数类型别名

```c
typedef void (*wl_log_func_t)(const char *fmt, va_list args)
```

### wl_log_set_handler_server

```c
void wl_log_set_handler_server(wl_log_func_t handler)
```

### wl_protocol_logger_destroy

```c
void wl_protocol_logger_destroy(struct wl_protocol_logger *logger)
```

### wl_protocol_logger_func_t - `wl_display_add_protocol_logger()` 的回调函数类型

```c
typedef void (*wl_protocol_logger_func_t)(void *user_data, enum wl_protocol_logger_type direction, const struct wl_protocol_logger_message *message)
```

### wl_resource_add_destroy_listener

```c
void wl_resource_add_destroy_listener(struct wl_resource *resource, struct wl_listener *listener)
```

### wl_resource_create

```c
struct wl_resource * wl_resource_create(struct wl_client *client, const struct wl_interface *interface, int version, uint32_t id)
```

### wl_resource_destroy

```c
void wl_resource_destroy(struct wl_resource *resource)
```

### wl_resource_find_for_client

```c
struct wl_resource * wl_resource_find_for_client(struct wl_list *list, struct wl_client *client)
```

### wl_resource_from_link

```c
struct wl_resource * wl_resource_from_link(struct wl_list *resource)
```

### wl_resource_get_class

```c
const char * wl_resource_get_class(const struct wl_resource *resource)
```

### wl_resource_get_client

```c
struct wl_client * wl_resource_get_client(struct wl_resource *resource)
```

### wl_resource_get_destroy_listener

```c
struct wl_listener * wl_resource_get_destroy_listener(struct wl_resource *resource, wl_notify_func_t notify)
```

### wl_resource_get_id

```c
uint32_t wl_resource_get_id(const struct wl_resource *resource)
```

### wl_resource_get_interface

```c
const struct wl_interface * wl_resource_get_interface(struct wl_resource *resource)
```

### wl_resource_get_link

```c
struct wl_list * wl_resource_get_link(struct wl_resource *resource)
```

### wl_resource_get_user_data

```c
void * wl_resource_get_user_data(struct wl_resource *resource)
```

### wl_resource_get_version

```c
int wl_resource_get_version(const struct wl_resource *resource)
```

### wl_resource_instance_of

```c
int wl_resource_instance_of(struct wl_resource *resource, const struct wl_interface *interface, const void *implementation)
```

### wl_resource_post_error

```c
void wl_resource_post_error(struct wl_resource *resource, uint32_t code, const char *msg,...)
```

### wl_resource_post_error_vargs

```c
void wl_resource_post_error_vargs(struct wl_resource *resource, uint32_t code, const char *msg, va_list argp)
```

### wl_resource_post_event

```c
void wl_resource_post_event(struct wl_resource *resource, uint32_t opcode,...)
```

### wl_resource_post_event_array

```c
void wl_resource_post_event_array(struct wl_resource *resource, uint32_t opcode, union wl_argument *args)
```

### wl_resource_post_no_memory

```c
void wl_resource_post_no_memory(struct wl_resource *resource)
```

### wl_resource_queue_event

```c
void wl_resource_queue_event(struct wl_resource *resource, uint32_t opcode,...)
```

### wl_resource_queue_event_array

```c
void wl_resource_queue_event_array(struct wl_resource *resource, uint32_t opcode, union wl_argument *args)
```

### wl_resource_set_destructor

```c
void wl_resource_set_destructor(struct wl_resource *resource, wl_resource_destroy_func_t destroy)
```

### wl_resource_set_dispatcher

```c
void wl_resource_set_dispatcher(struct wl_resource *resource, wl_dispatcher_func_t dispatcher, const void *implementation, void *data, wl_resource_destroy_func_t destroy)
```

### wl_resource_set_implementation

```c
void wl_resource_set_implementation(struct wl_resource *resource, const void *implementation, void *data, wl_resource_destroy_func_t destroy)
```

### wl_resource_set_user_data

```c
void wl_resource_set_user_data(struct wl_resource *resource, void *data)
```

### wl_shm_buffer_begin_access

```c
void wl_shm_buffer_begin_access(struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_create

```c
WL_DEPRECATED struct wl_shm_buffer * wl_shm_buffer_create(struct wl_client *client, uint32_t id, int32_t width, int32_t height, int32_t stride, uint32_t format)
```

### wl_shm_buffer_end_access

```c
void wl_shm_buffer_end_access(struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_get

```c
struct wl_shm_buffer * wl_shm_buffer_get(struct wl_resource *resource)
```

### wl_shm_buffer_get_data

```c
void * wl_shm_buffer_get_data(struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_get_format

```c
uint32_t wl_shm_buffer_get_format(const struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_get_height

```c
int32_t wl_shm_buffer_get_height(const struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_get_stride

```c
int32_t wl_shm_buffer_get_stride(const struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_get_width

```c
int32_t wl_shm_buffer_get_width(const struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_ref

```c
struct wl_shm_buffer * wl_shm_buffer_ref(struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_ref_pool

```c
struct wl_shm_pool * wl_shm_buffer_ref_pool(struct wl_shm_buffer *buffer)
```

### wl_shm_buffer_unref

```c
void wl_shm_buffer_unref(struct wl_shm_buffer *buffer)
```

### wl_shm_pool_unref

```c
void wl_shm_pool_unref(struct wl_shm_pool *pool)
```

### wl_signal_emit_mutable

```c
void wl_signal_emit_mutable(struct wl_signal *signal, void *data)
```

### 宏与工具

#### `WL_EXPORT`

可见性属性，用于把符号导出到共享库。

#### `WL_DEPRECATED`

弃用属性，标记不再推荐使用的接口。

#### `WL_PRINTF(x, y)`

printf 风格的参数检查属性；`x` 是格式字符串参数的位置，`y` 是可变参数起始位置。

#### `WL_MAX_MESSAGE_SIZE`

协议消息的最大尺寸。消息超过该值时连接会被断开；服务器会在断开前发送 `invalid_method` 错误。

#### `wl_container_of(ptr, sample, member)`

根据结构体成员的指针 `ptr`，反推出包含该成员的外层结构体指针。`sample` 是外层结构体类型的指针，`member` 是成员名。它常用于在 `wl_listener` 回调中取出自定义的上下文结构体。
