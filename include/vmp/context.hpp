/**
 * @file context.hpp
 * @brief 插件上下文 —— 框架向插件暴露的服务注册表
 *
 * PluginContext 提供两套服务通道：
 *  1. C++ 通道：类型擦除（std::any + std::type_index），供同一编译单元使用。
 *  2. C vtable 通道：按字符串名称注册 void* 服务，通过 c_handle() 返回的
 *     vmp_context_t* 供跨 ABI 插件调用。
 *
 * 跨 DLL 场景只应使用 C vtable 通道，不得将 C++ 类型指针透传给插件。
 */
#pragma once

#include "plugin_api.h"

#include <any>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>

namespace vmp
{

// ---- 错误类型 ---------------------------------------------------------------

enum class ContextError
{
    ServiceNotFound,
    ServiceTypeMismatch,
};

constexpr std::string_view to_string(ContextError e) noexcept
{
    switch (e)
    {
    case ContextError::ServiceNotFound:
        return "service not found";
    case ContextError::ServiceTypeMismatch:
        return "service type mismatch";
    }
    return "unknown";
}

// ---- PluginContext -----------------------------------------------------------

/**
 * @brief 运行时服务容器（C++ 类型安全 + C vtable 双通道）
 *
 * 使用示例：
 * @code
 *   PluginContext ctx;
 *   ctx.emplace<MyLogger>(args...);             // C++ 通道：原地构造
 *   ctx.register_c_service("my.svc", &c_obj);  // C 通道：按名称注册
 *   auto& log = ctx.get<MyLogger>().value();    // C++ 通道：类型安全取回
 *   auto* svc = ctx.get_c_service("my.svc");   // C 通道：取回 void*
 *   vmp_context_t* ch = ctx.c_handle();        // 传给插件工厂
 * @endcode
 */
class PluginContext
{
  public:
    PluginContext()
    {
        c_iface_.struct_size = sizeof(vmp_context_t);
        c_iface_.userdata = this;
        c_iface_.get_service = &PluginContext::get_service_cb;
    }

    // 禁止拷贝
    PluginContext(const PluginContext &) = delete;
    PluginContext &operator=(const PluginContext &) = delete;

    // 移动时须更新 c_iface_.userdata，否则指针失效
    PluginContext(PluginContext &&other) noexcept
        : services_(std::move(other.services_)), c_services_(std::move(other.c_services_)), c_iface_(other.c_iface_)
    {
        c_iface_.userdata = this;
    }

    PluginContext &operator=(PluginContext &&other) noexcept
    {
        if (this != &other)
        {
            services_ = std::move(other.services_);
            c_services_ = std::move(other.c_services_);
            c_iface_ = other.c_iface_;
            c_iface_.userdata = this;
        }
        return *this;
    }

    // ---- C++ 通道 (同一编译单元使用) ----------------------------------------

    /**
     * @brief 原地构造并注册服务 T
     */
    template <typename T, typename... Args> T &emplace(Args &&...args)
    {
        auto &slot = services_[std::type_index(typeid(T))];
        slot.emplace<T>(std::forward<Args>(args)...); // 真正的原地构造
        return std::any_cast<T &>(slot);
    }

    /**
     * @brief 注册已有服务（移动或拷贝）
     */
    template <typename T> void set(T value)
    {
        services_[std::type_index(typeid(T))] = std::move(value);
    }

    /**
     * @brief 获取服务引用
     */
    template <typename T> [[nodiscard]] std::expected<std::reference_wrapper<T>, ContextError> get() noexcept
    {
        auto it = services_.find(std::type_index(typeid(T)));
        if (it == services_.end())
            return std::unexpected(ContextError::ServiceNotFound);
        T *ptr = std::any_cast<T>(&it->second);
        if (!ptr)
            return std::unexpected(ContextError::ServiceTypeMismatch);
        return std::ref(*ptr);
    }

    template <typename T>
    [[nodiscard]] std::expected<std::reference_wrapper<const T>, ContextError> get() const noexcept
    {
        auto it = services_.find(std::type_index(typeid(T)));
        if (it == services_.end())
            return std::unexpected(ContextError::ServiceNotFound);
        const T *ptr = std::any_cast<T>(&it->second);
        if (!ptr)
            return std::unexpected(ContextError::ServiceTypeMismatch);
        return std::cref(*ptr);
    }

    template <typename T> bool remove()
    {
        return services_.erase(std::type_index(typeid(T))) > 0;
    }

    template <typename T> [[nodiscard]] bool has() const noexcept
    {
        return services_.contains(std::type_index(typeid(T)));
    }

    // ---- C vtable 通道（跨 ABI 使用）----------------------------------------

    /**
     * @brief 注册 C 服务（按字符串名称）
     * @param name  服务名称，如 VMP_SERVICE_LOGGER
     * @param ptr   服务指针（生命周期须长于 PluginContext）
     */
    void register_c_service(std::string_view name, void *ptr)
    {
        c_services_[std::string(name)] = ptr;
    }

    /**
     * @brief 查询 C 服务（按字符串名称）
     * @return 服务指针；未找到时返回 nullptr
     */
    [[nodiscard]] void *get_c_service(std::string_view name) const noexcept
    {
        auto it = c_services_.find(std::string(name));
        return it != c_services_.end() ? it->second : nullptr;
    }

    /**
     * @brief 返回供插件工厂函数使用的 C vtable 指针
     */
    [[nodiscard]] vmp_context_t *c_handle() noexcept
    {
        return &c_iface_;
    }

  private:
    // C vtable 回调（captureless，可转换为函数指针）
    static void *get_service_cb(vmp_context_t *self, const char *name)
    {
        return static_cast<PluginContext *>(self->userdata)->get_c_service(name);
    }

    std::unordered_map<std::type_index, std::any> services_; // C++ 通道
    std::unordered_map<std::string, void *> c_services_;     // C 通道
    vmp_context_t c_iface_{};                                // C vtable（userdata 指向 this）
};

} // namespace vmp
