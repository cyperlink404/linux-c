# Wayland 架构

## X 与 Wayland 架构对比

理解 Wayland 架构以及它与 X 的不同的一个好办法，是跟踪一个事件：从输入设备开始，直到该事件引起的最终变化出现在屏幕上。

下面是我们当前使用 X 时的情形：

**X 架构图**

![X 架构图](images/x-architecture.png)

1. 内核从输入设备获取事件，并通过 evdev 输入驱动程序将其发送给 X。内核承担了所有繁重的工作：驱动设备，并将各种设备特有的事件协议转换为标准的 linux evdev 输入事件。

2. X 服务端确定该事件影响哪个窗口，并将其发送给那些已选择在该窗口上接收该事件的客户端。X 服务端实际上并不能正确地完成这件事，因为窗口在屏幕上的位置由合成器控制，并可能以多种 X 服务端无法理解的方式进行变换（缩小、旋转、抖动等）。

3. 客户端查看该事件并决定如何处理。通常 UI 必须根据该事件进行变化——可能是某个复选框被点击，或者指针进入了一个需要高亮显示的按钮。因此，客户端会向 X 服务端回送一个渲染请求。

4. 当 X 服务端收到渲染请求时，它会将该请求发送给驱动程序，让驱动程序编程硬件完成渲染。X 服务端还会计算渲染的边界区域，并将其作为损伤事件（damage event）发送给合成器。

5. 损伤事件告诉合成器，窗口中的某些内容发生了变化，必须重新合成屏幕上该窗口可见的部分。合成器负责根据其场景图和 X 窗口的内容来渲染整个屏幕。然而，它必须经过 X 服务端才能完成这一渲染。

6. X 服务端接收来自合成器的渲染请求，然后要么将合成器的后台缓冲复制到前台缓冲，要么执行一次页面翻转。在一般情况下，X 服务端必须执行此步骤，以便处理重叠窗口的情况，这种情况可能需要裁剪，并需要判断是否可以执行页面翻转。然而，对于始终全屏运行的合成器来说，这是又一处不必要的上下文切换。

如上所述，这种方式存在一些问题。X 服务端既没有足够的信息来决定哪个窗口应该接收事件，也无法将屏幕坐标变换为窗口本地坐标。而且，即使 X 已经将屏幕的最终绘制工作交给了合成管理器（compositing manager），它仍然控制着前台缓冲和模式设置。X 服务端曾经处理的大部分复杂性，如今都可以在内核或自给自足的库中找到（KMS、evdev、mesa、fontconfig、freetype、cairo、Qt 等）。总的来说，X 服务端如今只是一个中间人，它在应用程序与合成器之间、以及合成器与硬件之间各引入了一个额外的步骤。

在 Wayland 中，合成器就是显示服务器（display server）。我们将 KMS 和 evdev 的控制权移交给合成器。Wayland 协议允许合成器将输入事件直接发送给客户端，并允许客户端将损伤事件直接发送给合成器：

**Wayland 架构图**

![Wayland 架构图](images/wayland-architecture.png)

1. 内核获取事件并将其发送给合成器。这与 X 的情况类似，非常理想，这样我们就可以复用内核中所有的输入驱动程序。

2. 合成器遍历其场景图，以确定哪个窗口应该接收该事件。场景图与屏幕上显示的内容相对应，合成器理解它可能对场景图中的元素施加的各种变换。因此，合成器可以选取正确的窗口，并通过应用逆向变换，将屏幕坐标转换为窗口本地坐标。可以对窗口施加的变换类型，仅受限于合成器自身的能力，只要它能为输入事件计算出对应的逆变换即可。

3. 与 X 的情况一样，客户端在收到事件后会更新 UI 以做出响应。但在 Wayland 的情况下，渲染发生在客户端内部，客户端只需向合成器发送一个请求，指出已更新的区域。

4. 合成器从其各客户端收集损伤请求，然后重新合成屏幕。接着，合成器可以直接通过 ioctl 调用 KMS 来调度一次页面翻转。

## Wayland 渲染

在上面的概述中，我略去了一个细节：客户端在 Wayland 下究竟如何进行渲染。在将 X 服务端移出画面后，我们也去除了 X 客户端通常使用的渲染机制。但还有另一种我们已经在 X 下使用 DRI2 时就用到过的机制：直接渲染（direct rendering）。在使用直接渲染时，客户端与服务端共享一段显存缓冲区。客户端链接到一个渲染库（例如 OpenGL），该渲染库知道如何编程硬件，并直接渲染到缓冲区中。反过来，合成器可以取出该缓冲区，并在合成桌面时将其作为纹理使用。在初始设置之后，客户端只需要告诉合成器使用哪个缓冲区，以及在何时何处向其中渲染了新内容即可。

这为应用程序更新其窗口内容提供了两种方式：

1. 将新内容渲染到一个新的缓冲区中，并告诉合成器使用这个新缓冲区来代替旧缓冲区。应用程序既可以在每次需要更新窗口内容时分配一个新缓冲区，也可以保留两个（或更多）缓冲区并在它们之间循环使用。缓冲区管理完全由应用程序控制。

2. 将新内容渲染到它之前告诉合成器正在使用的那块缓冲区中。虽然可以直接渲染到与合成器共享的缓冲区中，但这样做可能与合成器产生竞争。可能出现的情况是：窗口内容的重绘会被合成器重绘桌面所打断。如果应用程序恰好在清空窗口之后、渲染内容之前被中断，合成器就会从一个空缓冲区中进行纹理采样。其结果是，应用程序窗口会在空白窗口和半渲染内容之间闪烁。避免这一问题的传统方法是：先将新内容渲染到一个后台缓冲区，再从那里复制到合成器表面。这个后台缓冲区既可以按需临时分配，只需足够容纳新内容即可，也可以由应用程序长期保留。同样，这也由应用程序自行控制。

无论采用哪种方式，应用程序都必须告诉合成器：表面的哪些区域包含新的内容。当应用程序直接渲染到共享缓冲区时，需要通知合成器已有新内容。但在交换缓冲区时，合成器也不会假定任何内容发生了变化，需要应用程序主动发出请求，合成器才会重绘桌面。其基本思想是：即使应用程序将一个新的缓冲区传递给合成器，其中可能也只有一小部分发生了变化，例如闪烁的光标或旋转的加载指示器。

## 加速的 GPU 缓冲区交换

客户端以 dma-buf 文件描述符的形式与合成器[交换](https://docs.kernel.org/userspace-api/dma-buf-alloc-exchange.html)GPU 缓冲区，这些文件描述符是与具体渲染 API 或内存分配器无关的通用句柄。[linux-dmabuf-v1](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/stable/linux-dmabuf/linux-dmabuf-v1.xml) 协议用于将一个或多个 dma-buf FD 转换为 [wl_buffer](https://wayland.app/protocols/wayland#wl_buffer)。

如果客户端使用 [Vulkan](https://docs.vulkan.org/spec/latest/chapters/VK_KHR_surface/wsi.html) 或 [EGL](https://registry.khronos.org/EGL/extensions/EXT/EGL_EXT_platform_wayland.txt)（通过 [wayland-egl](https://gitlab.freedesktop.org/wayland/wayland/-/tree/main/egl)） 窗口系统集成（WSI），此过程由 WSI 透明地完成。

客户端也可以选择使用 GBM 库、Vulkan、udmabuf 或 dma-buf heaps 自行分配并导入 dma-buf。

- 使用 GBM 时，客户端可以分配一个 gbm_bo，并从中导出一个或多个 dma-buf FD。

- 使用 Vulkan 时，客户端可以创建一个 VkDeviceMemory 对象，并使用 [VK_EXT_external_memory_dma_buf](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_external_memory_dma_buf.html) 和 [VK_EXT_image_drm_format_modifier](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_image_drm_format_modifier.html) 从中导出 dma-buf FD。

- [udmabuf](https://lwn.net/Articles/749206/) 可用于从线性主机内存创建 dma-buf FD。

- [Dma-buf heaps](https://docs.kernel.org/userspace-api/dma-buf-heaps.html) 可供特权应用程序在嵌入式设备上创建 dma-buf FD。

合成器使用 [VK_EXT_external_memory_dma_buf](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_external_memory_dma_buf.html) 和 [VK_EXT_image_drm_format_modifier](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_image_drm_format_modifier.html)，或 [EGL_EXT_image_dma_buf_import](https://registry.khronos.org/EGL/extensions/EXT/EGL_EXT_image_dma_buf_import.txt) 和 [EGL_EXT_image_dma_buf_import_modifiers](https://registry.khronos.org/EGL/extensions/EXT/EGL_EXT_image_dma_buf_import_modifiers.txt)，将客户端提供的 dma-buf 导入到它们自己的 Vulkan 或 EGL 渲染器中。

客户端在向合成器提交 dma-buf 之前，不需要等待 GPU 完成渲染。客户端可以使用 [linux-drm-syncobj-v1](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/linux-drm-syncobj/linux-drm-syncobj-v1.xml) 协议与合成器交换 DRM 同步对象。这些对象用于异步地通知缓冲区所有权从客户端转移到合成器，以及从合成器转移到客户端。各 WSI 会透明地完成此过程。

如果合成器不支持 linux-drm-syncobj-v1 协议，客户端和合成器可以使用 [DMA_BUF_IOCTL_EXPORT_SYNC_FILE](https://docs.kernel.org/driver-api/dma-buf.html#c.dma_buf_export_sync_file) 和 [DMA_BUF_IOCTL_IMPORT_SYNC_FILE](https://docs.kernel.org/driver-api/dma-buf.html#c.dma_buf_import_sync_file) 这两个 ioctl 来访问和创建隐式同步屏障。

## 显示编程

合成器使用 [udev](https://en.wikipedia.org/wiki/Udev) 来枚举 DRM KMS 设备。Udev 还会向合成器通知 KMS 设备的热插拔事件以及显示设备的热插拔事件。

对 DRM KMS 设备 ioctl 的访问是受限的特权操作。由于合成器通常以非特权应用程序的方式运行，它们通常通过 logind 提供的 [TakeDevice](https://www.freedesktop.org/software/systemd/man/latest/org.freedesktop.login1.html#Session%20Objects) 方法来获取一个特权文件描述符。

获得该文件描述符后，合成器使用 KMS [ioctls](https://docs.kernel.org/gpu/drm-kms.html) 来枚举可用的显示器。

合成器使用[原子模式设置](https://docs.kernel.org/gpu/drm-kms.html#atomic-mode-setting)来更改显示器所显示的缓冲区、更改显示器的分辨率、启用或禁用 HDR 等。
