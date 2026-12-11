# Wayland 协议与运行模型

## 基本原则

Wayland 协议是一种异步的面向对象协议。所有请求都是对某个对象的方法调用。
请求中包含一个对象 ID，用于在服务端唯一标识该对象。每个对象都实现了一个
接口，请求中包含一个操作码（opcode），用于标识在该接口中要调用的方法。

该协议是基于消息的。客户端发送给服务端的消息称为 request。服务端发送给
客户端的消息称为 event。一条消息包含若干参数，每个参数都有特定的类型
（参数类型列表请参阅[线缆格式](#线缆格式)）。

此外，协议可以指定 `enum`，它将名称与特定的数值枚举值相关联。这些 `enum`
本质上只是描述性的：在传输线缆格式层面，`enum` 只是整数。但它们还具有
增强类型安全或为语言绑定及其他代码提供上下文的次要作用。后一种用途仅在以下前提下受支持：在这些属性被引入之前编写的代码，在引入之后仍能正常工作；换言之，添加
`enum` 不应破坏 API，否则会危及向后兼容性。

`enum` 可以被定义为一组整数，也可以被定义为位域。这是通过 `enum`
定义中的 `bitfield` 布尔属性来指定的。如果该属性为 true，则该 `enum`
主要通过位运算来访问，例如可以将任意多个 `enum` 值进行 OR 运算；如果该
属性为 false，或者该属性被省略，那么 `enum` 参数就只是一组数值序列。

`enum` 属性可以用于 `uint` 或 `int` 参数，但如果 `enum` 被定义为
`bitfield`，则它只能用于 `uint` 参数。

服务端会将事件发送回客户端，每个事件都是从某个对象发出的。事件也可以是
错误情况。事件包含对象 ID 和事件操作码，客户端可以据此确定事件的类型。
事件既可以在响应请求时生成（在这种情况下，该请求和事件构成一次往返），
也可以在服务端状态发生变化时自发地生成。

- 状态在连接时进行广播，事件则在状态变化时发送。客户端必须监听这些变化
  并缓存状态。没有（也无法）对服务端状态进行查询的机制。

- 服务端会广播若干全局对象的存在，每个全局对象又会广播其当前状态。

## 代码生成

接口、请求和事件在
[protocol/wayland.xml](https://gitlab.freedesktop.org/wayland/wayland/-/blob/main/protocol/wayland.xml)
中定义。该 XML 被用于生成客户端和合成器可以使用的函数原型。

协议入口点被生成为内联函数，这些内联函数只是对 `wl_proxy_*` 函数的封装。
这些内联函数不属于库的 ABI 的一部分，语言绑定应当从 XML 生成它们自己的
协议入口点存根。

## 线缆格式

协议通过 UNIX 域流套接字（stream socket）传输，其端点通常命名为
`wayland-0`（但也可以通过环境变量 _WAYLAND_DISPLAY_ 进行修改）。
从 Wayland 1.15 开始，实现可以选择性地支持位于文件系统任意位置的
服务端套接字端点，方法是将 _WAYLAND_DISPLAY_ 设置为服务端端点监听的
绝对路径。该套接字也可以通过文件描述符继承来提供，此时会设置
_WAYLAND_SOCKET_。

每条消息都按 32 位字（word）进行结构化；值以主机的字节序表示。消息头
包含 2 个字：

- 第一个字是发送者的对象 ID（32 位）。

- 第二个字包含两个 16 位的部分。高 16 位是消息大小（以字节为单位），
  从消息头开始计算（即最小值为 8）。低 16 位是 request/event 的
  操作码。

有效负载（payload）描述 request/event 的参数。每个参数都始终对齐到
32 位。在需要填充（padding）的情况下，填充字节的值是未定义的。协议
中没有任何用于描述类型的前缀，类型是从 XML 规范中隐式推断出来的。

参数类型的表示方法如下：

**int**、**uint**

其值就是有符号/无符号整数的 32 位值。

**fixed**

有符号的 24.8 十进制数。它是一种有符号十进制类型，提供 1 个符号位、
23 位整数精度和 8 位小数精度。在 C API 端，它被暴露为一个不透明的
结构体，并提供与 double 和 int 之间相互转换的辅助函数。

**string**

以一个无符号 32 位长度（包含结尾空字符）开始，后跟 UTF-8 编码的
字符串内容（含结尾空字节），然后填充到 32 位边界。空值用长度 0
表示。不允许内部出现空字节。

**object**

32 位的对象 ID。空值用 ID 0 表示。

**new_id**

32 位的对象 ID。通常，新对象使用的接口从 XML 中推断得出，但如果
XML 中没有指定，则 `new_id` 的前面会有一个 `string` 指定接口名
称，以及一个 `uint` 指定版本号。

**array**

以 32 位的数组大小（以字节为单位）开始，后跟逐字的数组内容，最后
填充到 32 位边界。

**fd**

文件描述符并不存储在消息缓冲区中，而是存储在 UNIX 域套接字消息
的辅助数据（ancillary data）中（msg_control）。

协议并不规定辅助数据在流中的确切位置，只规定文件描述符的顺序与线上
消息以及消息中 `fd` 参数的顺序相同。

特别是，这意味着流中的任何字节（即使是消息头）都可能携带包含文件
描述符的辅助数据。

客户端和合成器应当将传入的数据进行排队，直到它们拥有完整消息可供
处理为止，因为文件描述符可能比相应的数据字节到达得更早或更晚。

## 版本管理

每个接口都是有版本号的，并且每个协议对象都实现其接口的某个特定版本。
对于全局对象，服务端所支持的最大版本会随同该全局对象一起通告，而所
创建协议对象的实际版本则由传递给 `wl_registry.bind()` 的版本参数决定。
对于非全局对象，其版本从创建它们的对象中推断得到。

为了保持版本管理的合理性，这对接口版本有一些隐含的约束：

- 对象的创建层次结构必须是一棵树。否则，从父对象推断对象版本将变得
  难以正确跟踪。

- 当某个接口的版本增加时，其父接口的版本也会增加（递归地一直向上，
  直到全局接口）。

- 一个全局接口的版本号充当其所有子接口的"计数器"。每当某个子接口
  被修改时，其全局父接口的版本号也会增加（见上文）。子接口随后
  取得与其父全局接口新版本相同的版本号。

为了说明以上规则，以 `wl_compositor` 接口为例。它有两个子接口：
`wl_surface` 和 `wl_region`。截至 Wayland 1.2 版本，`wl_surface` 和
`wl_compositor` 都处于版本 3。如果向 `wl_region` 接口添加了内容，那么
`wl_region` 和 `wl_compositor` 都会升级到版本 4。如果随后又修改了
`wl_surface`，那么 `wl_compositor` 和 `wl_surface` 都会处于版本 5。
通过这种方式，全局接口的版本被用作其所有子接口的一种"计数器"。这
使得在已知父接口版本的情况下，可以非常容易地确定子接口的版本。子
接口的版本为小于或等于其父接口版本的最高可能接口版本。

值得指出的是，上述版本方案存在一个特殊例外。`wl_display` 接口
（以及由此延伸的 `wl_registry` 接口）不能被更改，因为它是协议的
核心对象，其版本既不会被通告，也没有任何机制来请求不同的版本。

## 连接时刻

客户端连接时，服务端并不发送数据，而是静默提供 ID 为 1 的 `wl_display`
单例。全局对象通过 `wl_registry` 实例进行管理。

## 安全与认证

- 主要涉及对底层缓冲区的访问，需要新的 drm 认证机制（grant-to ioctl
  的想法），并需要检查命令流（cmd stream）？

- 获取服务端套接字的方式取决于合成器的类型，可以是系统范围的名称，
  也可以通过 session dbus 上的 fd 传递。或者客户端由合成器 fork
  出来，fd 已经被打开。

## 对象的创建

每个对象都有一个唯一的 ID。ID 由创建对象的实体（客户端或服务端）
分配。客户端分配的 ID 范围为 [2, 0xfeffffff]，而服务端分配的 ID
范围为 [0xff000000, 0xffffffff]。ID 0 被保留用于表示空对象或不存在
的对象；ID 1 在客户端连接时自动分配给 `wl_display` 单例。出于效率考虑，
ID 是密集分配的：也就是说，ID N 在 ID N-1 被使用之前不会被使用。这种顺序不仅仅是一个指导原则，而是一个严格
的要求，存在严格强制此规则的协议实现，包括广为使用的 libwayland。

## Display

display 是一个单例全局对象，始终拥有 ID 1。客户端通常在连接到服务端后
调用其 `get_registry` 方法来获取对象注册表。

有关协议描述，请参阅
[wl_display](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_display)。

## Registry

registry 是一个全局对象，使用
[`wl_display.get_registry`](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_display-request-get_registry)
实例化，它充当客户端与服务端之间 Wayland 对象系统的接口：它先向客户端
通知服务端上所有可用的全局对象，在对象被添加到服务端或从服务端移除时
向客户端通告，并允许客户端绑定到这些对象以与之交互。

在实例化一个新的 registry 之后，服务端会使用
[`wl_registry.global`](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_registry-event-global)
向客户端通告所有可用对象。此后，每当有新对象被添加，服务端都会使用
`wl_registry.global` 向客户端通告；每当有对象被移除，这一事实则通过
[`wl_registry.global_remove`](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_registry-event-global_remove)
通告。

有关协议描述，请参阅
[wl_registry](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_registry)。

## Compositor

compositor 是一个全局对象，通过注册表通告。

有关协议描述，请参阅
[wl_compositor](https://wayland.app/protocols/wayland#wl_compositor)。

## Surfaces

一个 surface 管理着一块矩形像素网格，客户端创建它是为了将内容显示到
屏幕上。客户端并不知道其 surface 的全局位置，也无法访问其他客户端
的 surface。

当客户端完成像素写入后，它会"提交"（commit）该缓冲区；这使得合成器
可以访问该缓冲区并读取像素。合成器使用完毕后，会将缓冲区释放回
客户端。

有关协议描述，请参阅
[wl_surface](https://wayland.app/protocols/wayland#wl_surface)。

## 输入

seat 代表一组输入设备，包括鼠标、键盘和触摸屏。它具有键盘焦点和
指针焦点。seat 是全局对象。指针事件以 surface 局部坐标进行传递。

合成器在按下按钮时维持一个隐式 grab（implicit grab），以确保相应
的按钮释放事件被传递给同一个 surface。但客户端没有显式 grab 的
方式。作为替代，surface 可以被映射为 'popup'，它将临时窗口的语义
与指针 grab 结合在一起。

为避免竞态条件，那些很可能触发进一步请求的输入事件（例如按钮按下、
键盘事件、指针移动）会携带序列号（serial number），并且诸如
`wl_surface.set_popup` 这样的请求要求指定触发该请求的事件的序列号。
服务端为这些序列号维护一个单调递增的计数器。

输入事件还带有毫秒粒度的时间戳。其基准是未定义的，因此不能与系统
时间（例如通过 `clock_gettime` 或 `gettimeofday` 获取的时间）进行比较。
但它们之间可以相互比较，例如可以用来将一系列按钮按下识别为双击或
三击。

有关协议描述，请参阅
[wl_seat](https://wayland.app/protocols/wayland#wl_seat)。

进一步讨论：

- 键盘映射、变更事件

- Wayland 上的 xkb

- Wayland 上的多点指针

当 surface 是输入设备的指针焦点时，surface 可以更改指针图像。Wayland
并不会在指针进入 surface 时自动更改指针图像，而是期望应用程序根据
指针焦点和移动事件设置它想要的指针光标。其基本原理是：客户端无论
如何都必须根据移动事件来管理 surface 内 UI 元素的指针图像更改，因
此我们将这种机制作为设置或更改指针图像的唯一方式。如果服务端在
surface 失去指针焦点之后收到设置指针图像的请求，该请求将被忽略。
对客户端来说，这看起来就像它已成功设置了指针图像。

将指针图像设置为 NULL 会导致光标被隐藏。

当没有任何 surface 持有该设备的指针焦点时，合成器会将指针图像恢复
为默认图像。

那么如果指针从一个设置了特殊指针图像的窗口移动到一个不针对该移动
事件设置图像的 surface 上，会发生什么情况？新的 surface 将会一直
保留那个特殊的指针图像。我们不能在离开 surface 时直接恢复指针图像，
因为如果我们立即进入一个设置了不同图像的 surface，图像就会闪烁。
如果客户端在指针进入 surface 时没有设置指针图像，那么指针将保留
上一个更改图像的 surface 所设置的图像，甚至可能是隐藏的。这样的
客户端很可能是存在问题的。

## Output

output 是一个全局对象，通过注册表通告，并可能在服务端生命周期内被添加或移除。

有关协议描述，请参阅
[wl_output](https://wayland.app/protocols/wayland#wl_output)。

- 在一个大的（合成器）坐标系中进行布局

- 基本上是 Wayland 上的 xrandr

- 几何信息需要包含合成器坐标系中的位置

- 用于通告可用模式的事件，以及用于移动和更改模式的请求

## 客户端之间的数据共享

Wayland 协议为客户端提供了一种共享数据的机制，从而可以支持复制粘贴
和拖放操作的实现。提供数据的客户端创建一个 `wl_data_source` 对象，
获取数据的客户端则看到的是一个 `wl_data_offer` 对象。该接口允许各
客户端就双方都支持的 MIME 类型达成一致，并通过协议传递的文件描述符
来传输数据。

下一节将解释数据源对象和数据提供对象之间的协商过程。[数据设备](#数据设备)
一节则解释这些对象是如何被创建，并通过实现复制粘贴和拖放功能的
`wl_data_device` 接口传递给不同客户端的。

有关协议描述，请参阅
[wl_data_offer](https://wayland.app/protocols/wayland#wl_data_offer)、
[wl_data_source](https://wayland.app/protocols/wayland#wl_data_source)、
[wl_data_device](https://wayland.app/protocols/wayland#wl_data_device) 和
[wl_data_device_manager](https://wayland.app/protocols/wayland#wl_data_device_manager)。

MIME 在 RFC 2045-2049 中定义。[MIME 类型注册表](https://www.iana.org/assignments/media-types/media-types.xhtml)
由互联网号码分配机构（IANA）维护。

### 数据协商

向其他客户端提供数据的客户端会创建一个 `wl_data_source` 对象，并通过
`wl_data_source.offer` 请求通告它所支持的该数据格式的 MIME 类型。在
接收端，数据提供对象会针对每个支持的 MIME 类型生成一个
`wl_data_offer.offer` 事件。

实际的数据传输发生在接收客户端发送 `wl_data_offer.receive` 请求时。
该请求接受一个 MIME 类型和一个文件描述符作为参数。该请求将在发送
端客户端上生成一个具有相同参数的 `wl_data_source.send` 事件，后者
客户端应当使用所选择的 MIME 类型将其数据写入给定的文件描述符。

### 数据设备

数据设备将数据源和数据提供对象粘合在一起。数据设备与一个 `wl_seat`
相关联，客户端通过 `wl_data_device_manager` 工厂对象获取它，该工厂
对象也负责创建数据源。

客户端通过 `wl_data_device.data_offer` 事件被通知新的数据提供对象
的到达。在生成此事件之后，数据提供对象将通告可用的 MIME 类型。新的
数据提供对象会在其被用于复制粘贴或拖放操作之前被引入。

#### 选区（Selection）

每个数据设备都有一个选区数据源。客户端使用设备管理器创建一个数据
源对象，并可以将其设置为给定数据设备的当前选区。每当当前选区发生
更改时，拥有键盘焦点的客户端就会收到一个 `wl_data_device.selection`
事件。该事件也会在客户端获得键盘焦点之前立即被生成。

数据提供对象会在选区事件之前通过 `wl_data_device.data_offer` 事件
被引入。

#### 拖放（Drag and Drop）

拖放操作通过 `wl_data_device.start_drag` 请求发起。该请求会触发一
个指针 grab（pointer grab），它会在数据设备上生成 enter、motion 和
leave 事件。`start_drag` 的参数中会提供一个数据源，与之相关联的数
据提供对象会通过 `wl_data_device.enter` 事件提供给指针下方的客户
端 surface。数据提供对象会在 enter 事件之前通过
`wl_data_device.data_offer` 事件被引入客户端。

客户端应当通过使用其所接受的 MIME 类型调用 `wl_data_offer.accept`
请求，来向发送数据的客户端提供反馈。如果所通告的 MIME 类型均不
被接收客户端支持，则它应当向 accept 请求传入 NULL。accept 请求会
导致发送端客户端收到一个带有所选 MIME 类型的 `wl_data_source.target`
事件。

当拖放结束时，接收客户端会收到一个 `wl_data_device.drop` 事件，此
时它应当通过 `wl_data_offer.receive` 请求来传输数据。
