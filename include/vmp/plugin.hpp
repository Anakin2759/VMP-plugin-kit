/**
 * @file plugin.hpp
 * @brief 类型擦除的插件句柄与方法分发
 *
 * Plugin 持有从动态库解析出的函数指针，并将 C ABI 调用
 * 包装为现代 C++ 接口（std::expected, std::string_view 等）。
 * 不使用任何虚函数继承。
 *
 * 内存安全：调用结果字符串通过 vmp_plugin_t::free_result 由插件自行释放，
 * 避免跨 CRT 堆 free 问题。
 */
#pragma once

#include "context.hpp"
#include "plugin_api.h"

#include <expected>
#include <memory>
#include <string>
#include <string_view>

// 平台 DL 抽象
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
using DynLib = HMODULE;
inline DynLib dl_open(const char *p)
{
    // LOAD_WITH_ALTERED_SEARCH_PATH：以 DLL 自身目录为首选搜索路径，
    // 配合绝对路径使用可有效缓解 DLL 劫持风险。
    return ::LoadLibraryExA(p, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
}
inline void *dl_sym(DynLib h, const char *s)
{
    return reinterpret_cast<void *>(::GetProcAddress(h, s));
}
inline void dl_close(DynLib h)
{
    ::FreeLibrary(h);
}
inline std::string dl_error()
{
    DWORD e = ::GetLastError();
    char buf[256]{};
    ::FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM, nullptr, e, 0, buf, sizeof(buf), nullptr);
    return buf;
}
#else
#include <dlfcn.h>
using DynLib = void *;
inline DynLib dl_open(const char *p)
{
    return ::dlopen(p, RTLD_NOW | RTLD_LOCAL);
}
inline void *dl_sym(DynLib h, const char *s)
{
    return ::dlsym(h, s);
}
inline void dl_close(DynLib h)
{
    ::dlclose(h);
}
inline std::string dl_error()
{
    // dlerror() 每次调用后会清空，必须只调用一次并保存结果
    const char *e = ::dlerror();
    return e ? e : "";
}
#endif

namespace vmp
{

// ---- 错误类型 ---------------------------------------------------------------

enum class PluginError
{
    LoadFailed,
    SymbolNotFound,
    CreateFailed,
    InvokeFailed,
    MethodNotFound,
    PluginNotFound, ///< registry 未找到指定插件名
    AbiMismatch,    ///< 插件 ABI 版本与宿主不兼容
};

constexpr std::string_view to_string(PluginError e) noexcept
{
    switch (e)
    {
    case PluginError::LoadFailed:
        return "load failed";
    case PluginError::SymbolNotFound:
        return "symbol not found";
    case PluginError::CreateFailed:
        return "create failed";
    case PluginError::InvokeFailed:
        return "invoke failed";
    case PluginError::MethodNotFound:
        return "method not found";
    case PluginError::PluginNotFound:
        return "plugin not found";
    case PluginError::AbiMismatch:
        return "ABI version mismatch";
    }
    return "unknown";
}

// ---- CallResult -------------------------------------------------------------

/** 从插件 C ABI 返回的调用结果（RAII 包装） */
struct CallResult
{
    int32_t error_code{0};
    std::string result_json;
    std::string error_msg;

    [[nodiscard]] bool ok() const noexcept
    {
        return error_code == 0;
    }
};

// ---- Plugin -----------------------------------------------------------------

/**
 * @brief 代表一个已加载的插件
 *
 * 通过 Plugin::load() 工厂函数创建，内部使用类型擦除保存
 * C ABI 函数指针，对上层暴露 invoke() 等现代 C++ 接口。
 */
class Plugin
{
  public:
    ~Plugin()
    {
        if (desc_ && desc_->destroy)
            desc_->destroy(desc_);
        if (lib_)
            dl_close(lib_);
    }

    // 禁止拷贝，允许移动
    Plugin(const Plugin &) = delete;
    Plugin &operator=(const Plugin &) = delete;

    Plugin(Plugin &&o) noexcept
        : lib_(std::exchange(o.lib_, nullptr)), desc_(std::exchange(o.desc_, nullptr)), path_(std::move(o.path_))
    {
    }

    Plugin &operator=(Plugin &&o) noexcept
    {
        if (this != &o)
        {
            if (desc_ && desc_->destroy)
                desc_->destroy(desc_);
            if (lib_)
                dl_close(lib_);
            lib_ = std::exchange(o.lib_, nullptr);
            desc_ = std::exchange(o.desc_, nullptr);
            path_ = std::move(o.path_);
        }
        return *this;
    }

    /**
     * @brief 工厂函数：加载动态库并创建插件实例
     *
     * @param path  动态库路径
     * @param ctx   框架上下文（作为不透明指针传入 C 接口）
     * @return      Plugin 或 PluginError
     */
    [[nodiscard]]
    static std::expected<Plugin, PluginError> load(std::string_view path, PluginContext &ctx)
    {
        Plugin p;
        p.path_ = path;

        p.lib_ = dl_open(p.path_.c_str());
        if (!p.lib_)
        {
            std::println(stderr, "[vmp] load '{}' failed: {}", path, dl_error());
            return std::unexpected(PluginError::LoadFailed);
        }

        // 1. 版本协商：先读取 ABI 版本号，不匹配则拒绝加载
        auto vfn = reinterpret_cast<vmp_version_fn>(dl_sym(p.lib_, VMP_VERSION_SYMBOL));
        if (!vfn)
        {
            std::println(stderr, "[vmp] missing '{}' symbol in '{}' (pre-v2 plugin?)", VMP_VERSION_SYMBOL, path);
            dl_close(p.lib_);
            p.lib_ = nullptr;
            return std::unexpected(PluginError::SymbolNotFound);
        }
        if (const uint32_t plugin_ver = vfn(); plugin_ver != VMP_ABI_VERSION)
        {
            std::println(stderr, "[vmp] ABI mismatch in '{}': plugin={}, host={}", path, plugin_ver, VMP_ABI_VERSION);
            dl_close(p.lib_);
            p.lib_ = nullptr;
            return std::unexpected(PluginError::AbiMismatch);
        }

        // 2. 解析工厂符号
        auto factory = reinterpret_cast<vmp_factory_fn>(dl_sym(p.lib_, VMP_FACTORY_SYMBOL));
        if (!factory)
        {
            std::println(stderr, "[vmp] missing '{}' symbol in '{}'", VMP_FACTORY_SYMBOL, path);
            dl_close(p.lib_);
            p.lib_ = nullptr;
            return std::unexpected(PluginError::SymbolNotFound);
        }

        // 3. 调用工厂，获取插件描述符
        p.desc_ = factory(ctx.c_handle());
        if (!p.desc_)
        {
            std::println(stderr, "[vmp] factory returned null in '{}'", path);
            dl_close(p.lib_);
            p.lib_ = nullptr;
            return std::unexpected(PluginError::CreateFailed);
        }

        // 4. 验证 struct_size（防止旧版插件意外通过版本检查）
        if (p.desc_->struct_size < sizeof(vmp_plugin_t))
        {
            std::println(stderr, "[vmp] plugin struct_size={} < expected={} in '{}'", p.desc_->struct_size,
                         sizeof(vmp_plugin_t), path);
            // 不调用 destroy：结构体布局未知，无法安全调用
            dl_close(p.lib_);
            p.lib_ = nullptr;
            p.desc_ = nullptr;
            return std::unexpected(PluginError::CreateFailed);
        }

        return p;
    }

    /**
     * @brief 调用插件方法
     *
     * @param method     方法名
     * @param json_args  JSON 格式参数（可为空字符串）
     * @return           CallResult 或 PluginError
     */
    /**
     * @brief 调用插件方法
     *
     * 传输层失败（插件未加载等）返回 std::unexpected；
     * 应用层失败（error_code != 0）返回 CallResult，调用方通过 result.ok() 判断。
     */
    [[nodiscard]]
    std::expected<CallResult, PluginError> invoke(std::string_view method, std::string_view json_args = "") const
    {
        if (!desc_ || !desc_->invoke)
            return std::unexpected(PluginError::InvokeFailed);

        vmp_call_args_t args{
            .json_args = json_args.data(),
            .json_len = static_cast<uint32_t>(json_args.size()),
        };

        // 确保方法名以 '\0' 结尾（SSO 对短名称无堆分配）
        const std::string method_str(method);

        vmp_call_result_t raw{};
        desc_->invoke(desc_, method_str.c_str(), &args, &raw);

        // 拷贝数据到 RAII 结构
        CallResult result{
            .error_code = raw.error_code,
            .result_json = raw.json_result ? std::string(raw.json_result, raw.json_len) : "",
            .error_msg = raw.error_msg ? raw.error_msg : "",
        };

        // 通过插件自己的释放函数归还内存，避免跨 CRT 堆问题
        if (desc_->free_result)
            desc_->free_result(desc_, &raw);

        // 注意：此处不再对 error_code != 0 返回 std::unexpected，
        // 应用层错误信息已保存在 result.error_msg，调用方通过 result.ok() 判断。
        return result;
    }

    [[nodiscard]] std::string_view meta_json() const noexcept
    {
        return (desc_ && desc_->meta_json) ? desc_->meta_json : "";
    }
    [[nodiscard]] std::string_view path() const noexcept
    {
        return path_;
    }
    [[nodiscard]] bool valid() const noexcept
    {
        return desc_ != nullptr;
    }

  private:
    Plugin() = default;

    DynLib lib_ = nullptr;
    vmp_plugin_t *desc_ = nullptr;
    std::string path_;
};

} // namespace vmp
