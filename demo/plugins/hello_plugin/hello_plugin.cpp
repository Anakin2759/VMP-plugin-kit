/**
 * @file hello_plugin.cpp
 * @brief 示例插件：演示如何实现满足 VMP C ABI v2 的插件
 *
 * 导出两个符号：
 *  - vmp_abi_version    : 返回 VMP_ABI_VERSION（版本协商）
 *  - vmp_create_plugin  : 工厂函数
 *
 * 暴露两个方法：
 *  - "greet" : 读取 args.name，返回问候语
 *  - "add"   : 读取 args.a + args.b，返回求和结果
 *
 * 注意：
 *  - 通过 vmp_context_t::get_service 获取日志服务，不直接持有宿主 C++ 类型指针。
 *  - 实现 free_result，确保 json_result/error_msg 由本插件自己的 CRT 释放。
 */

#include <vmp/plugin_api.h>

#include <cstdlib>
#include <cstring>
#include <functional>
#include <print>
#include <string>
#include <unordered_map>

// ---------------------------------------------------------------------------
// 插件实例状态
// ---------------------------------------------------------------------------
struct HelloPlugin
{
    using Handler = std::function<vmp_call_result_t(const vmp_call_args_t *)>;

    std::unordered_map<std::string, Handler> methods;
    vmp_logger_t *logger = nullptr; // 从 context 取出的 C 日志 vtable

    explicit HelloPlugin(vmp_context_t *ctx)
    {
        // 通过 C vtable 获取标准日志服务（可选）
        if (ctx)
            logger = static_cast<vmp_logger_t *>(ctx->get_service(ctx, VMP_SERVICE_LOGGER));

        // ---- 注册方法 -------------------------------------------------------
        methods["greet"] = [](const vmp_call_args_t *args) -> vmp_call_result_t {
            std::string name = "stranger";
            if (args && args->json_args)
            {
                std::string raw(args->json_args, args->json_len);
                auto pos = raw.find("\"name\"");
                if (pos != std::string::npos)
                {
                    auto colon = raw.find(':', pos);
                    auto q1 = raw.find('"', colon + 1);
                    auto q2 = raw.find('"', q1 + 1);
                    if (q1 != std::string::npos && q2 != std::string::npos)
                        name = raw.substr(q1 + 1, q2 - q1 - 1);
                }
            }
            std::string json = std::string("{\"message\":\"Hello, ") + name + "!\"}";
            vmp_call_result_t res{};
            res.json_result = static_cast<char *>(std::malloc(json.size() + 1));
            std::memcpy(res.json_result, json.c_str(), json.size() + 1);
            res.json_len = static_cast<uint32_t>(json.size());
            res.error_code = 0;
            return res;
        };

        methods["add"] = [](const vmp_call_args_t *args) -> vmp_call_result_t {
            int a = 0, b = 0;
            if (args && args->json_args)
            {
                std::string raw(args->json_args, args->json_len);
                auto extract = [&](std::string_view key) -> int {
                    auto pos = raw.find(key);
                    if (pos == std::string::npos)
                        return 0;
                    auto colon = raw.find(':', pos);
                    if (colon == std::string::npos)
                        return 0;
                    return std::stoi(raw.substr(colon + 1));
                };
                a = extract("\"a\"");
                b = extract("\"b\"");
            }
            std::string json = "{\"result\":" + std::to_string(a + b) + "}";
            vmp_call_result_t res{};
            res.json_result = static_cast<char *>(std::malloc(json.size() + 1));
            std::memcpy(res.json_result, json.c_str(), json.size() + 1);
            res.json_len = static_cast<uint32_t>(json.size());
            res.error_code = 0;
            return res;
        };
    }

    void log(std::string_view msg) const
    {
        if (logger)
            logger->log(logger, msg.data(), static_cast<uint32_t>(msg.size()));
    }
};

// ---------------------------------------------------------------------------
// C ABI 回调
// ---------------------------------------------------------------------------

static void hello_invoke(vmp_plugin_t *self, const char *method, const vmp_call_args_t *args, vmp_call_result_t *result)
{
    auto *p = static_cast<HelloPlugin *>(self->userdata);
    auto it = p->methods.find(method ? method : "");
    if (it == p->methods.end())
    {
        const char *msg = "method not found";
        result->error_code = -1;
        result->error_msg = static_cast<char *>(std::malloc(std::strlen(msg) + 1));
        std::memcpy(result->error_msg, msg, std::strlen(msg) + 1);
        return;
    }
    *result = it->second(args);
}

static void hello_destroy(vmp_plugin_t *self)
{
    std::println("[hello_plugin] destroyed");
    delete static_cast<HelloPlugin *>(self->userdata);
    delete self;
}

/** 释放本插件分配的结果字符串（确保与插件 CRT 对应） */
static void hello_free_result(vmp_plugin_t * /*self*/, vmp_call_result_t *result)
{
    std::free(result->json_result);
    std::free(result->error_msg);
    result->json_result = nullptr;
    result->error_msg = nullptr;
}

// ---------------------------------------------------------------------------
// 导出符号
// ---------------------------------------------------------------------------

extern "C" VMP_EXPORT uint32_t vmp_abi_version()
{
    return VMP_ABI_VERSION;
}

extern "C" VMP_EXPORT vmp_plugin_t *vmp_create_plugin(vmp_context_t *ctx)
{
    auto *state = new HelloPlugin(ctx);
    state->log("HelloPlugin created");

    auto *desc = new vmp_plugin_t{};
    desc->struct_size = sizeof(vmp_plugin_t); // 向前兼容必填
    desc->invoke = hello_invoke;
    desc->destroy = hello_destroy;
    desc->free_result = hello_free_result; // 跨堆安全释放
    desc->meta_json = R"({"name":"hello_plugin","version":"1.0.0","author":"demo","methods":["greet","add"]})";
    desc->userdata = state;

    std::println("[hello_plugin] created");
    return desc;
}
