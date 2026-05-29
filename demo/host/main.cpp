/**
 * @file main.cpp
 * @brief 框架宿主演示程序
 *
 * 演示流程：
 *  1. 构建 PluginContext，注册标准 C 日志服务（vmp_logger_t）
 *  2. 通过 PluginRegistry 加载插件（使用可执行文件相对路径）
 *  3. 调用插件方法并打印结果
 *  4. 卸载插件
 */

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <filesystem>
#include <print>
#include <string_view>
#include <vmp/vmp.hpp>

// ---------------------------------------------------------------------------
// 标准日志服务的具体实现（满足 vmp_logger_t C vtable）
// iface 须为第一个成员，保证 (vmp_logger_t*)&impl == &impl.iface
// ---------------------------------------------------------------------------
struct VmpLoggerImpl
{
    vmp_logger_t iface; // 必须是第一个成员

    static void log_fn(vmp_logger_t * /*self*/, const char *msg, uint32_t len)
    {
        std::println("[HostLogger] {}", std::string_view(msg, len));
    }
};

// ---------------------------------------------------------------------------
// 工具函数：解析可执行文件所在目录（防御 DLL 劫持）
// ---------------------------------------------------------------------------
static std::filesystem::path exe_dir()
{
#ifdef _WIN32
    char buf[MAX_PATH];
    ::GetModuleFileNameA(nullptr, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path();
#else
    return std::filesystem::read_symlink("/proc/self/exe").parent_path();
#endif
}

int main()
{
    using namespace vmp;

    // ------------------------------------------------------------------
    // 1. 构建上下文，注册 C 日志服务
    // ------------------------------------------------------------------
    PluginContext ctx;

    VmpLoggerImpl logger_impl{{&VmpLoggerImpl::log_fn}};
    ctx.register_c_service(VMP_SERVICE_LOGGER, &logger_impl.iface);

    // ------------------------------------------------------------------
    // 2. 加载插件（可执行文件目录相对路径，规避 DLL 劫持）
    // ------------------------------------------------------------------
    PluginRegistry registry{ctx};

#ifdef _WIN32
    const auto plugin_path = (exe_dir() / "hello_plugin.dll").string();
#else
    const auto plugin_path = (exe_dir() / "libhello_plugin.so").string();
#endif

    if (auto r = registry.load("hello", plugin_path); !r)
    {
        std::println(stderr, "Failed to load plugin: {}", to_string(r.error()));
        return 1;
    }

    // 打印元信息
    if (auto *p = registry.find("hello"))
        std::println("Plugin meta: {}", p->meta_json());

    // ------------------------------------------------------------------
    // 3. 调用方法
    //    invoke 现在始终返回 CallResult（传输层成功）；
    //    调用方通过 result->ok() 判断应用层成功。
    // ------------------------------------------------------------------

    // greet
    auto greet = registry.invoke("hello", "greet", R"({"name":"VMP"})");
    if (greet)
    {
        if (greet->ok())
            std::println("greet result: {}", greet->result_json);
        else
            std::println(stderr, "greet app error [{}]: {}", greet->error_code, greet->error_msg);
    }
    else
        std::println(stderr, "greet transport error: {}", to_string(greet.error()));

    // add
    auto add = registry.invoke("hello", "add", R"({"a":21,"b":21})");
    if (add)
    {
        if (add->ok())
            std::println("add result:   {}", add->result_json);
        else
            std::println(stderr, "add app error [{}]: {}", add->error_code, add->error_msg);
    }
    else
        std::println(stderr, "add transport error: {}", to_string(add.error()));

    // 调用不存在的方法（应用层错误，error_code != 0）
    auto bad = registry.invoke("hello", "nonexistent", "{}");
    if (bad && !bad->ok())
        std::println("invoke 'nonexistent' correctly failed: {}", bad->error_msg);

    // ------------------------------------------------------------------
    // 4. 卸载插件
    // ------------------------------------------------------------------
    if (auto r = registry.unload("hello"); !r)
        std::println(stderr, "unload failed: {}", to_string(r.error()));

    std::println("Done.");
    return 0;
}
