# VMP Plugin Kit — 架构说明

## 总体设计

VMP Plugin Kit 采用 **C ABI 边界 + 现代 C++ 包装** 的插件架构，确保插件（DLL/SO）与宿主程序可以独立编译、独立部署。

```
宿主进程 (vmp_host)
├── PluginContext   ── 服务容器（C++ 类型安全 + C vtable 双通道）
├── PluginRegistry  ── 插件生命周期管理
└── Plugin          ── 单个插件句柄（RAII）
        │
        │  C ABI 边界（vmp_plugin_t / vmp_context_t / vmp_call_*）
        ▼
插件动态库 (*.dll / *.so)
└── vmp_abi_version()    ── ABI 版本协商
└── vmp_create_plugin()  ── 唯一工厂，返回 vmp_plugin_t*
```

---

## ABI 约定

### 版本协商

- 每个插件须导出 `vmp_abi_version()` 返回其编译时的 `VMP_ABI_VERSION`。
- 宿主在调用工厂函数之前先读取版本号；版本不匹配则拒绝加载。
- 符号名由 `VMP_VERSION_SYMBOL` 宏定义，防止拼写错误。

### `struct_size` 向前兼容

- `vmp_plugin_t` 第一个字段为 `struct_size`，插件须将其设置为 `sizeof(vmp_plugin_t)`。
- 未来版本在结构体末尾追加字段时，宿主可通过 `struct_size` 判断字段是否存在，从而实现向前兼容。

### 内存所有权（跨堆问题）

**背景**：Windows 下 DLL 与 EXE 各自拥有独立的 CRT 堆。插件 `malloc` 的内存必须由插件 `free`，宿主不得直接释放。

**规则**：
- `vmp_call_result_t` 中的字符串（`json_result`、`error_msg`）由**插件**分配。
- 宿主拷贝完数据后，调用 `vmp_plugin_t::free_result(self, &result)` 请求插件释放。
- `free_result` 为 NULL 时，宿主不释放任何内存（适用于结果字符串指向静态数据的场景）。
- **禁止** 宿主直接 `std::free()` / `delete` 插件分配的内存。

### 上下文服务（C vtable）

- 宿主通过 `vmp_context_t` C vtable 向插件暴露服务，按**字符串名称**注册与查询。
- 返回类型为 `void*`；类型安全由双方约定的"服务契约"（C 结构体定义）保证。
- 标准服务名称定义在 `plugin_api.h`（如 `VMP_SERVICE_LOGGER = "vmp.logger.v1"`）。
- **禁止** 将宿主 C++ 类型指针（如 `vmp::PluginContext*`）直接通过 ABI 传递，否则会造成 ODR/RTTI 跨模块不稳定。

---

## ABI 版本历史

| 版本 | 变更 |
|------|------|
| 1    | 初始设计（已废弃）：`void*` context 句柄；宿主/插件各自 `std::free` 结果字符串；无版本协商 |
| 2    | `vmp_context_t` C vtable；`vmp_plugin_t::free_result` fn ptr；`struct_size` 字段；`vmp_abi_version` 导出；`vmp_logger_t` 标准日志服务契约 |

---

## 错误处理

- 所有公共 API 返回 `std::expected<T, E>`，不抛出异常。
- **传输层错误**（插件未加载、符号缺失、ABI 版本不匹配等）：`Plugin::load()` 返回 `std::unexpected(PluginError::...)`。
- **应用层错误**（插件方法返回 `error_code != 0`）：`Plugin::invoke()` 返回 `CallResult`（`result.ok() == false`），调用方通过 `result.error_msg` 获取详情。
- 错误枚举：`PluginError`（Plugin/Registry 层）、`ContextError`（Context 层）。

---

## 线程安全

当前实现**非线程安全**。不要从多个线程并发访问同一 `PluginRegistry` 或 `Plugin` 实例。
计划：在 `PluginRegistry` 层加 `std::shared_mutex`；`Plugin::invoke` 持读锁，`unload` 持写锁。

---

## 添加新插件

在 `CMakeLists.txt` 中使用 `vmp_add_plugin()` 宏：

```cmake
vmp_add_plugin(my_plugin SOURCES plugins/my_plugin/my_plugin.cpp)
```

插件源文件须实现以下两个导出符号：

```cpp
// ABI 版本查询（框架加载时先检查此值）
extern "C" VMP_EXPORT uint32_t vmp_abi_version()
{
    return VMP_ABI_VERSION;
}

// 工厂函数
extern "C" VMP_EXPORT vmp_plugin_t *vmp_create_plugin(vmp_context_t *ctx)
{
    // ... 创建并返回插件描述符
}
```

参见 [hello_plugin.cpp](../plugins/hello_plugin/hello_plugin.cpp) 为完整示例。

---

## 安全说明

- 使用绝对路径或可执行文件相对路径加载插件，防止 DLL 劫持。
- Windows 上使用 `LoadLibraryExA` + `LOAD_WITH_ALTERED_SEARCH_PATH`。
- 生产环境建议对插件 DLL 进行签名校验（当前框架未实现，可在 `Plugin::load()` 加载前扩展）。
