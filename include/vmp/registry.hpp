/**
 * @file registry.hpp
 * @brief 插件注册表 —— 管理多个插件的生命周期
 *
 * PluginRegistry 负责：
 *  - 按名称加载/卸载插件
 *  - 路由方法调用至对应插件
 *  - 以 std::expected 报告所有错误，不抛异常
 */
#pragma once

#include "plugin.hpp"

#include <expected>
#include <flat_map> // C++23
#include <string>
#include <string_view>
#include <vector>

namespace vmp
{

enum class RegistryError
{
    PluginAlreadyLoaded,
    PluginNotFound,
    LoadError,
};

constexpr std::string_view to_string(RegistryError e) noexcept
{
    switch (e)
    {
    case RegistryError::PluginAlreadyLoaded:
        return "plugin already loaded";
    case RegistryError::PluginNotFound:
        return "plugin not found";
    case RegistryError::LoadError:
        return "load error";
    }
    return "unknown";
}

/**
 * @brief 插件注册表
 *
 * 使用示例：
 * @code
 *   PluginContext ctx;
 *   ctx.emplace<MyLogger>();
 *
 *   PluginRegistry registry{ctx};
 *   registry.load("hello", "plugins/hello_plugin.dll");
 *
 *   auto res = registry.invoke("hello", "greet", R"({"name":"world"})");
 *   if (res) std::println("{}", res->result_json);
 * @endcode
 */
class PluginRegistry
{
  public:
    explicit PluginRegistry(PluginContext &ctx) : ctx_(ctx)
    {
    }

    PluginRegistry(const PluginRegistry &) = delete;
    PluginRegistry &operator=(const PluginRegistry &) = delete;

    /**
     * @brief 加载插件并以 name 注册
     *
     * @param name  唯一标识符（用于后续调用/卸载）
     * @param path  动态库路径
     */
    [[nodiscard]]
    std::expected<void, RegistryError> load(std::string name, std::string_view path)
    {
        if (plugins_.contains(name))
        {
            std::println(stderr, "[vmp::registry] '{}' already loaded", name);
            return std::unexpected(RegistryError::PluginAlreadyLoaded);
        }

        auto result = Plugin::load(path, ctx_);
        if (!result)
        {
            return std::unexpected(RegistryError::LoadError);
        }

        std::println("[vmp::registry] loaded '{}' from '{}'", name, path);
        plugins_.emplace(std::move(name), std::move(*result));
        return {};
    }

    /**
     * @brief 卸载插件（析构 Plugin 即释放动态库）
     */
    [[nodiscard]]
    std::expected<void, RegistryError> unload(std::string_view name)
    {
        auto it = plugins_.find(name);
        if (it == plugins_.end())
            return std::unexpected(RegistryError::PluginNotFound);
        std::println("[vmp::registry] unloading '{}'", name);
        plugins_.erase(it);
        return {};
    }

    /**
     * @brief 向指定插件分发方法调用
     */
    [[nodiscard]]
    std::expected<CallResult, PluginError> invoke(std::string_view plugin_name, std::string_view method,
                                                  std::string_view json_args = "") const
    {
        auto it = plugins_.find(plugin_name);
        if (it == plugins_.end())
        {
            std::println(stderr, "[vmp::registry] plugin '{}' not found", plugin_name);
            return std::unexpected(PluginError::PluginNotFound); // 语义正确：插件未找到
        }
        return it->second.invoke(method, json_args);
    }

    /** @brief 是否已加载 */
    [[nodiscard]] bool has(std::string_view name) const noexcept
    {
        return plugins_.contains(name);
    }

    /** @brief 已加载插件名列表（拷贝，不会因 map 变更而失效） */
    [[nodiscard]] std::vector<std::string> loaded_names() const
    {
        std::vector<std::string> names;
        names.reserve(plugins_.size());
        for (const auto &k : plugins_.keys())
            names.emplace_back(k);
        return names;
    }

    /** @brief 访问具体插件（只读） */
    [[nodiscard]]
    const Plugin *find(std::string_view name) const noexcept
    {
        auto it = plugins_.find(name);
        return it != plugins_.end() ? &it->second : nullptr;
    }

  private:
    PluginContext &ctx_;
    std::flat_map<std::string, Plugin, std::less<>> plugins_;
};

} // namespace vmp
