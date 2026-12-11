# 来源与许可证声明

## 英文原文

本目录中的中文翻译基于 Wayland 官方文档：

- 旧版 HTML 手册：<https://wayland.freedesktop.org/docs/html/>
- 当前 mdbook 文档：<https://wayland.freedesktop.org/docs/book/>
- 核心协议：`protocol/wayland.xml`
- 上游仓库：<https://gitlab.freedesktop.org/wayland/wayland>
- 翻译基准提交：`165504a90edd7d6e51dd42d11f9dd0e8c9384609`（2023-10-09）

原文版权：

```text
Copyright © 2008-2012 Kristian Høgsberg
Copyright © 2010-2012 Intel Corporation
Copyright © 2011 Benjamin Franzke
Copyright © 2012 Collabora, Ltd.
```

原文以 MIT “Expat” 许可证发布，完整文本见本目录的 [`LICENSE`](LICENSE)。

## 中文翻译

### `book/` 和 `protocol/wayland.md`

中文翻译来自：

- 项目：[Jesse205/specs-translations](https://gitcode.com/Jesse205/specs-translations)
- 路径：`wayland/`
- 翻译提交：`d0427503dcabf541399666925c970c52c821d239`（2026-09-09）
- 覆盖范围：`wayland/doc/book/src/` 下的 9 篇正文 + 目录，以及由 `protocol/wayland.xml` 转换翻译的 `protocol/wayland.md`

该翻译项目在其 `NOTICE.md` 中声明：

- `wayland/` 子目录遵循上游 **MIT** 许可证；
- 翻译由 AI 模型完成，全部条目标注为“待人工校对”；
- 项目不主张对翻译内容的额外版权，上游版权归各自版权所有者所有。

### `html/apc.md`

- 原文：[Appendix C. Server API](https://wayland.freedesktop.org/docs/html/apc.html)
- 中文翻译：本仓库补译，AI 辅助（2026-12-11）
- 说明：按原页面结构逐节翻译；函数名、类型名、代码和签名保留英文；“Functions” 章节为原页面的重复签名索引，译文按名称去重后整理为函数索引。
- 许可证：同上，MIT。

## 本目录的改动

- 从上述翻译项目复制 `wayland/doc/book/src/` 到 `book/`；
- 复制 `wayland/protocol/wayland.md` 到 `protocol/wayland.md`；
- 新增 `html/apc.md`，翻译自官方旧版手册 Appendix C；
- 新增本说明、`README.md` 和上游 MIT 许可证副本 `LICENSE`；
- 未修改 Jesse205/specs-translations 的译文正文，仅增加目录说明与来源信息。

## 免责声明

中文译文可能存在术语不统一、语义偏差或版本滞后。涉及协议行为、API 兼容性和实现细节时，请以英文原文为准。原始英文文档的版权归 Wayland 项目贡献者所有。
