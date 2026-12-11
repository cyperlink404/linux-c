# 消息定义语言

## 概述

Wayland 协议的基础内容在 [Wayland 协议与运行模型](Protocol.md) 中进行了介绍。本章正式定义用于描述 Wayland 协议的语言。

Wayland 是一种面向对象的协议。每个对象都恰好遵循一个接口。接口是消息和枚举定义的集合。消息可以是请求（由客户端发送）或事件（由服务端发送）。消息可以带有参数。所有参数都带有类型。

## XML 元素

### protocol

```text
protocol ::= (copyright?, description? interface+)
```

`protocol` 是 Wayland 协议 XML 文件中的根元素。代码生成工具可以选择性地在 API 符号名中使用协议的 `name`。XML 文件名应当与协议名类似。

`description` 元素应当用于记录协议的预期用途、给出总体概览，并在适用时提供任何开发阶段说明。

`copyright` 元素应当用于指明 XML 文件的版权信息和许可证。

**必需属性**

**`name`="`cname`"**

协议的名称（也称为 protocol extension）。名称必须以 ASCII 字符 a-z、A-Z 或下划线之一开头，后续字符还可以包含数字 0-9。

名称应当在全局范围内唯一。要被纳入
[wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols)
的协议必须遵循其中规定的命名规则。其他协议应当为名称使用一个唯一的前缀，例如引用所属项目的名称。

### copyright

父元素：protocol

```text
copyright ::= #PCDATA
```

包含用于版权和许可证声明的自由格式、预格式化文本。

### description

父元素：protocol、interface、request、event、arg、enum、entry

```text
description ::= #PCDATA
```

包含父元素的可读文档。可以包含格式化文本，包括段落和项目符号列表。

**可选属性**

**`summary`="`summary`"**

对所记录元素的简短描述（至多半行）。

当使用 `description` 元素时，建议不要在父元素上使用 `summary` 属性。

### interface

父元素：protocol

```text
interface ::= (description?, (request|event|enum)+)
```

`interface` 元素包含构成该接口的请求和事件。枚举也可以通过 `enum` 元素定义。这些都归属于该接口的命名空间。代码生成工具可以在 API 符号名中使用接口的 `name`。

接口构成一棵继承树。除了
[wl_display](https://wayland.app/protocols/wayland#wl_display) 之外，新的协议对象总是通过一个已有的协议对象创建，后者可以称为 *工厂对象*。这可以通过以下两种方式之一发生：工厂对象的接口定义了新对象的接口，或者没有定义。

当工厂接口定义了新对象的接口时，新对象同时继承工厂对象的接口版本号。该数字定义了新对象的接口版本。工厂对象被称为 *父对象*，工厂接口被称为 *父接口*。这就形成了接口的继承树。

当工厂接口没有定义新对象的接口时，接口的名称和版本都必须被显式地传递。这方面最典型的例子是
[wl_registry.bind](https://wayland.app/protocols/wayland#wl_registry:request:bind)。
在这种情况下不使用"父"或"祖先"这样的术语。通过
[wl_registry](https://wayland.app/protocols/wayland#wl_registry) 通告的接口被称为 *全局接口*（global interface），简称为全局（global）。

如果具有该接口的对象可能引发协议错误，协议错误代码必须使用 `name` 设为 `"error"` 的 `enum` 元素在该接口内定义。协议错误代码总是特定于
[wl_display.error](https://wayland.app/protocols/wayland#wl_display:event:error) 中所引用的对象所属的接口。

`description` 元素应当用于描述接口的用途和一般使用方式。

**必需属性**

**`name`="`cname`"**

接口的名称。名称必须以 ASCII 字符 a-z、A-Z 或下划线之一开头，后续字符还可以包含数字 0-9。名称在协议内必须唯一，为了避免在多个协议的语言绑定中出现 API 冲突，理想情况下它也应当在全局范围内唯一。

要被纳入
[wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols)
的协议必须遵循其中规定的接口命名规则。其他协议应当为名称使用一个唯一的前缀，例如引用所属项目的名称。

**`version`="`V`"**

接口的最新版本号 `V` 必须是大于零的整数。`interface` 元素定义了从 1 到 `V`（含）的接口的所有版本。每个接口版本的内容由 `request`、`event`、`enum` 和 `entry` 元素使用 `since` 与 `deprecated-since` 属性以及规范文本来定义。

当一个接口被扩展时，必须将位于同一接口继承树中的所有接口的版本号递增。该规则的例外是那些永远固定在版本 1 的接口，这通常是因为具有多个父接口，而这些父接口各自具有独立的上游全局接口。在这种情况下，应当使用下文描述的 `frozen="true"` 属性。

一个协议对象可以拥有该接口的任何已定义版本。对象的版本在运行时由另一个协议对象继承而来，或显式确定。

协议对象的版本有可能高于其接口所定义的版本。当接口按上述方式固定在版本 1 时，可能会出现这种情况。当协议 XML 文件未按要求进行充分更新时，也可能出现这种情况。在这些情况下，对象应按最高已定义的接口版本运行。

**可选属性**

**`frozen`="`true`"**

该接口被冻结并永远固定在版本 1。

该属性应当应用于具有多个父接口且父接口各自具有独立上游全局接口的接口，例如
`wl_buffer` 和 `wl_callback`。

### request

父元素：interface

```text
request ::= (description?, arg*)
```

定义一个 request，一种从客户端发送到服务端的消息。请求始终与某个特定的协议对象相关联。

请求的 opcode 会按照它们在 `interface` 元素中出现的顺序被自动分配。因此向接口添加请求时，唯一向后兼容的方式是将它们添加到末尾。`event` 元素不会干扰请求的 opcode 分配。

`arg` 元素声明请求的参数。一个请求可以包含 0 到 20 个参数。`arg` 元素在 `request` 元素中的顺序定义了它们在传输线上的顺序。所有声明的参数都是必填的，并且在传输线不允许出现额外的参数。

`description` 元素应当用于记录该请求。

**必需属性**

**`name`="`cname`"**

请求的名称。名称必须以 ASCII 字符 a-z、A-Z 或下划线之一开头，后续字符还可以包含数字 0-9。名称在所属接口内的所有请求和事件中必须唯一。

代码和语言绑定生成器可以在其生成的 API 中使用该名称。所属接口的 `name` 为请求提供命名空间。

**可选属性**

**`type`="`destructor`"**

当出现该属性时，请求是一个 destructor：它应销毁其被发送到的协议对象。协议 IPC 库可以借此对协议对象的生命周期进行簿记管理。

libwayland-client 使用此信息来忽略已销毁协议对象的传入事件。出现这种情况的原因可能是客户端销毁一个协议对象与服务端在处理销毁请求之前发送事件之间的自然竞态条件。

**`since`="`S`"**

`S` 必须是大于零的整数。如果未指定 `since`，则假定 `since="1"`。

该请求是在接口 `version` 为 `S` 时添加的。如果协议对象所绑定的版本小于 `S`，则该请求不存在。在这种情况下尝试使用它应引发协议错误
`wl_display.error.invalid_method`。

**`deprecated-since`="`D`"**

`D` 必须是大于 `since` 值的整数。如果未指定 `deprecated-since`，则该请求在所属接口的任何版本中均未弃用。

该请求在接口 `version` 为 `D` 及以上时已被弃用，不建议在具有该版本及以上的协议对象上发送。此信息仅供参考。除非另有说明，合成器仍必须准备好处理该请求。

### event

父元素：interface

```text
event ::= (description?, arg*)
```

定义一个 event，一种从服务端发送到客户端的消息。事件始终与某个特定的协议对象相关联。

事件的 opcode 会按照它们在 `interface` 元素中出现的顺序被自动分配。因此向接口添加事件时，唯一向后兼容的方式是将它们添加到末尾。`request` 元素不会干扰事件的 opcode 分配。

`arg` 元素声明事件的参数。一个事件可以包含 0 到 20 个参数。`arg` 元素在 `event` 元素中的顺序定义了它们在传输线上的顺序。所有声明的参数都是必填的，并且在传输线不允许出现额外的参数。

`description` 元素应当用于记录该事件。

**必需属性**

**`name`="`cname`"**

事件的名称。名称必须以 ASCII 字符 a-z、A-Z 或下划线之一开头，后续字符还可以包含数字 0-9。名称在所属接口内的所有请求和事件中必须唯一。

代码和语言绑定生成器可以在其生成的 API 中使用该名称。所属接口的 `name` 为事件提供命名空间。

**可选属性**

**`type`="`destructor`"**

当出现该属性时，事件是一个 destructor：它应销毁其被发送到的协议对象。协议 IPC 库可以借此对协议对象的生命周期进行簿记管理。

> [!WARNING]
>
> Destructor 事件是 Wayland 中尚未成熟的功能。它们只能用于客户端创建的协议对象，协议设计者有责任设计一种消息交换方式，使得竞态条件不会发生。主要的问题在于客户端在服务端发送 destructor 事件的同时发送一个请求。服务端在继续处理该请求时，会认为该协议对象已经失效，甚至可能已经被重新使用。这通常会导致协议错误，但在特定情况下也可能导致不易察觉的静默错误行为。
>
> 在新协议中不建议使用 destructor 事件。如果确实需要 destructor 事件，避免这些问题的最简单方法是让该接口不包含任何请求。

**`since`="`S`"**

`S` 必须是大于零的整数。如果未指定 `since`，则假定 `since="1"`。

该事件是在接口 `version` 为 `S` 时添加的。如果协议对象所绑定的版本小于 `S`，则该事件不存在。

**`deprecated-since`="`D`"**

`D` 必须是大于 `since` 值的整数。如果未指定 `deprecated-since`，则该事件在所属接口的任何版本中均未弃用。

该事件在接口 `version` 为 `D` 及以上时已被弃用，不建议在具有该版本及以上的协议对象上发送。此信息仅供参考。除非另有说明，客户端仍必须准备好接收此事件。

### arg

父元素：request、event

```text
arg ::= description?
```

该元素为 request 或 event 声明一个参数。

**必需属性**

**`name`="`cname`"**

参数的名称。名称必须以 ASCII 字符 a-z、A-Z 或下划线之一开头，后续字符还可以包含数字 0-9。名称在父元素的所有参数中必须唯一。

**`type`="`T`"**

参数数据的类型 `T` 必须是以下之一：

- **`int`**

  32 位有符号整数。

- **`uint`**

  32 位无符号整数。

- **`fixed`**

  有符号的 24.8 位定点数值。

- **`string`**

  UTF-8 编码的字符串值，以 NUL 字节结束。内部不允许出现 NUL 字节。

- **`array`**

  任意数据的字节数组。

- **`fd`**

  一个文件描述符。

  发送时该文件描述符必须处于打开状态且有效。不可能传递一个空值。

- **`new_id`**

  创建一个新的协议对象。一个 request 或 event 最多只能有一个 `new_id` 参数。

  如果指定了 `interface`，新协议对象应具有指定的接口，新对象的（接口）版本应是发送该 request 或 event 的对象的版本。

  如果未指定 `interface`，则该 request 应隐式地具有两个额外的参数：一个 `string` 类型的接口名，以及一个 `uint` 类型的新对象版本。将 interface 留空是为特殊用途保留的，例如
  [wl_registry.bind](https://wayland.app/protocols/wayland#wl_registry:request:bind)。

  > [!NOTE]
  >
  > 事件的参数必须始终指定 `new_id` 的 `interface`。

- **`object`**

  对一个已有协议对象的引用。

  应当指定 `interface` 属性。否则 IPC 库无法强制检查接口，对接口的检查将落到用户代码和规范文本上。

**可选属性**

**`summary`="`summary`"**

简短描述（至多半行）。如果使用了 `description`，则不建议使用此属性。

**`interface`="`iface`"**

如果给出该属性，`iface` 必须是某个接口的 `name`，并且本参数的 `type` 必须是 `"object"` 或 `"new_id"` 之一。这表明已有对象或新对象必须具有接口 `iface`。禁止用于其他参数类型。

> [!NOTE]
>
> 如果使用了另一个协议中的接口，则会在协议之间建立依赖关系。如果应用程序为一个协议生成代码，则必须为所有依赖的协议一并生成代码。因此，这种做法不属于向后兼容的修改。

**`allow-null`="`true`" | "`false`"**

参数值在发送时是否可以为 null。默认值为 `"false"`，即发送 null 值是非法的。仅当 `type` 为 `"string"` 或 `"object"` 时才能使用。

> [!NOTE]
>
> 即使该属性可以用于禁止合成器将 null 对象作为事件参数发送，IPC 库的实现也可能无法保护客户端免于收到 null 对象。当客户端在分发一个引用了某个协议对象的事件之前已将该协议对象销毁时，使用 libwayland-client 就可能发生这种情况。

**`enum`="`enum-cname-suffix`"**

如果指定该属性，则表明参数值应来自名为 `enum-cname-suffix` 的枚举。如果该枚举是位域，则 `type` 必须为 `"uint"`。否则 `type` 必须为 `"uint"` 或 `"int"` 之一。

名称 `enum-cname-suffix` 默认指向同一接口中的一个枚举。如果需要引用其他接口的枚举，可以使用英文句号给出接口名：

```text
`enum`="`iface`.`enum-cname-suffix`"
```

> [!NOTE]
>
> 该属性本身不会自动限制此参数的合法取值范围。如果需要禁止使用枚举之外的值，必须在文档中显式说明。
>
> 一种常见的设计模式是让服务端通过事件通告所支持的枚举值或位值，并显式禁止客户端在请求中使用其他任何值。这还需要通过 `error` 枚举来定义一个协议错误代码，以便在客户端使用非法值时引发该错误，参见 [interface](#interface)。

### enum

父元素：protocol

```text
enum ::= (description?, entry*)
```

此标签定义一个整数值的枚举。枚举只是一种语法结构，用于为任意整数常量赋予名称。每个常量都以 entry 形式列出，并带有其名称。枚举有两种类型：常规枚举和位域。

常规枚举不使用 `bitfield` 属性，或将其设置为 `"false"`。属于常规枚举的预定义值集合，正是在考虑协议对象版本之后，作为 entry 元素列出的那些值的集合。请参见 entry 属性的 `since` 和 `deprecated-since`。

位域将 `bitfield` 设为 `"true"`。属于位域枚举的值集合，是所有可以由 entry 元素列出的值集合经按位或运算形成的值，正如常规枚举中那样。通常零值也会被隐式包含在内。

常规枚举中的所有值必须为有符号或无符号的 32 位整数。位域枚举中的所有值必须为无符号的 32 位整数。

**必需属性**

**`name`="`cname-suffix`"**

枚举的名称。名称只能包含 ASCII 字符 a-z、A-Z、0-9 或下划线。名称不能为空。名称在所属接口内的所有枚举中必须唯一。该名称用作其所包含的所有 entry 元素的命名空间。

**可选属性**

**`since`="`S`"**

`S` 必须是大于零的整数。如果未指定 `since`，则假定 `since="1"`。

该枚举是在接口 `version` 为 `S` 时添加的。如果协议对象所绑定的版本小于 `S`，则该枚举不存在。

**`bitfield`="`true`" | "`false`"**

指明此枚举是否为位域。默认值为 `"false"`。

### entry

父元素：enum

```text
entry ::= description?
```

为一个整数常量定义一个名称，并将其纳入所属枚举的值集合中。

**必需属性**

**`name`="`cname-suffix`"**

枚举中一个值的名称。名称只能包含 ASCII 字符 a-z、A-Z、0-9 或下划线。名称不能为空。名称在所属 enum 的所有 entry 元素中必须唯一。

**`value`="`V`"**

一个整数值。可以以十进制、十六进制或八进制表示法给出。

**可选属性**

**`summary`="`summary`"**

简短描述（至多半行）。如果使用了 `description`，则不建议使用此属性。

**`since`="`S`"**

`S` 必须是大于零的整数。如果未指定 `since`，则假定 `since="1"`。

该值是在接口 `version` 为 `S` 时添加的。

**`deprecated-since`="`D`"**

`D` 必须是大于 `since` 值的整数。如果未指定 `deprecated-since`，则该值在所属接口的任何版本中均未弃用。

该值在接口 `version` 为 `D` 时被移除。这并不会自动使该值不可使用，参见 [arg](#arg) 的 `enum` 属性。
