<img style="display: block; margin: auto;" src="images/wayland.png">

# 前言

本文档描述了 Wayland 架构以及 Wayland 的工作模型。本文档主要面向 Wayland 开发者以及希望使用 Wayland 进行编程的人员；它并不涵盖应用程序开发。

本文档由众多贡献者共同编写，由于这只是第一版，预计仍会发现不少错误。我们非常欢迎各种更正。

此致，Wayland 开源社区，2012 年 11 月

## 协议文档

本文档并不描述在合成器与客户端之间传输的各个具体消息的语义。请参考以下文档以了解 Wayland 的具体接口、请求和事件。

- [wayland.xml](https://gitlab.freedesktop.org/wayland/wayland/-/blob/main/protocol/wayland.xml) — 核心协议的官方文档。
- [wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols) — 标准化的 Wayland 扩展协议集合。
- [wayland.app](https://wayland.app) — 一个由社区维护的网站，将这些协议以及更多协议渲染为易于访问的 HTML 页面。

## 关于本书

本书使用 Markdown 编写，并使用 [mdbook](https://rust-lang.github.io/mdBook) 转换为 HTML。

它支持 [CommonMark](https://commonmark.org/) 规范的 Markdown，以及若干被广泛支持的扩展：

- `~~删除线~~`

- ```markdown
  footnotes[^note]

  [^note]: text
  ```

- ```markdown
  | Tables | Header2 |
  |--------|---------|
  | abc    | def     |
  ```

- ```markdown
  - [x] 任务列表
  - [ ] 未完成的任务
  ```

- ```markdown
  definition lists
    : This is the definition of a
      definition list
  ```

- ```markdown
  > [!NOTE]
  > Admonitions
  ```

扩展的完整列表见 [此处](https://rust-lang.github.io/mdBook/format/markdown.html#extensions)。

## 版权信息

Copyright © 2012 Kristian Høgsberg

特此免费授予任何获得本软件及其相关文档文件(以下简称"本软件")副本的人,在不受限制的情况下处理本软件的权利,包括但不限于使用、复制、修改、合并、发布、分发、再许可和/或销售本软件副本的权利,以及允许获得本软件的人员这样做,前提是满足以下条件:

上述版权声明和本许可声明(包括下一段)应包含在本软件的所有副本或实质性部分中。

本软件按"原样"提供,不作任何形式的明示或暗示保证,包括但不限于对适销性、特定用途的适用性和非侵权性的保证。在任何情况下,作者或版权持有人均不对因本软件或本软件的使用或其他交易而产生的任何索赔、损害或其他责任负责,无论是在合同诉讼、侵权行为还是其他方面。
