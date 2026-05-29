/**
 * @file plugin_api.h
 * @brief 插件必须暴露的 C ABI 接口定义（ABI v2）
 *
 * 插件动态库须导出两个符号：
 *  - vmp_abi_version    : 返回编译时的 VMP_ABI_VERSION，供宿主做版本协商
 *  - vmp_create_plugin  : 工厂函数，创建并返回插件描述符
 *
 * ABI v2 相比 v1 的破坏性变更：
 *  - vmp_context_handle_t (void*) 被 vmp_context_t* 替换
 *  - vmp_plugin_t 增加 struct_size 和 free_result 字段
 *  - 新增 vmp_logger_t 标准日志服务 vtable
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /** ABI 版本号 — 任何破坏性变更须递增 */
#define VMP_ABI_VERSION UINT32_C(2)

    /* ---- 上下文 vtable -------------------------------------------------------- */

    /**
     * @brief 宿主服务注册表的稳定 C vtable
     *
     * 宿主将此结构体的指针传给插件工厂函数。
     * 插件只能通过 get_service() 访问服务，不得访问 userdata。
     */
    typedef struct vmp_context_t
    {
        uint32_t struct_size; /**< sizeof(vmp_context_t)，由宿主填写 */
        void *userdata;       /**< 宿主私有，插件禁止访问 */

        /**
         * @brief 按名称查询服务
         * @param name  UTF-8 服务名称（如 VMP_SERVICE_LOGGER）
         * @return      服务指针（类型由服务契约约定）；未找到时返回 NULL
         */
        void *(*get_service)(struct vmp_context_t *self, const char *name);
    } vmp_context_t;

    /* ---- 标准服务契约 --------------------------------------------------------- */

    /** 标准日志服务注册名称 */
#define VMP_SERVICE_LOGGER "vmp.logger.v1"

    /**
     * @brief 标准日志服务 vtable
     *
     * 宿主以 vmp_logger_t* 注册到 context，插件通过以下方式获取：
     *   auto* log = (vmp_logger_t*)ctx->get_service(ctx, VMP_SERVICE_LOGGER);
     */
    typedef struct vmp_logger_t
    {
        /** @param msg UTF-8 消息，len 字节（不含 '\0'） */
        void (*log)(struct vmp_logger_t *self, const char *msg, uint32_t len);
    } vmp_logger_t;

    /* ---- 调用 ABI ------------------------------------------------------------- */

    /** 方法调用参数包（JSON 字符串） */
    typedef struct
    {
        const char *json_args; /**< UTF-8 JSON 参数，可为 NULL */
        uint32_t json_len;     /**< json_args 字节长度，不含 '\0' */
    } vmp_call_args_t;

    /**
     * @brief 方法调用结果
     *
     * json_result 和 error_msg 由插件使用插件自身的堆分配。
     * 宿主在拷贝数据后通过 vmp_plugin_t::free_result 请求插件释放，
     * 不得直接调用 std::free/delete（跨 CRT 堆未定义行为）。
     */
    typedef struct vmp_call_result_t
    {
        char *json_result; /**< 插件堆分配，由 free_result 释放；可为 NULL */
        uint32_t json_len;
        int32_t error_code; /**< 0 = 成功 */
        char *error_msg;    /**< 插件堆分配，由 free_result 释放；可为 NULL */
    } vmp_call_result_t;

    /* ---- 插件描述符 ----------------------------------------------------------- */

    /**
     * @brief 插件描述符 —— 工厂函数返回，框架持有其生命周期
     *
     * struct_size 须由插件设置为 sizeof(vmp_plugin_t)，用于向前兼容扩展。
     */
    typedef struct vmp_plugin_t
    {
        uint32_t struct_size; /**< sizeof(vmp_plugin_t)，由插件填写 */

        /** 分发方法调用 */
        void (*invoke)(struct vmp_plugin_t *self, const char *method, const vmp_call_args_t *args,
                       vmp_call_result_t *result);

        /** 销毁插件（含释放 self 本身） */
        void (*destroy)(struct vmp_plugin_t *self);

        /**
         * @brief 释放 vmp_call_result_t 中由插件分配的字符串
         *
         * 宿主在完成数据拷贝后调用，插件须释放 json_result 和 error_msg。
         * 可为 NULL，表示插件不分配堆内存（结果字符串指向静态数据）。
         */
        void (*free_result)(struct vmp_plugin_t *self, vmp_call_result_t *result);

        /** 静态元信息 JSON，框架不释放；生命周期同插件 */
        const char *meta_json;

        /** 插件私有状态，框架不访问 */
        void *userdata;
    } vmp_plugin_t;

    /* ---- 导出符号类型 --------------------------------------------------------- */

    /** 工厂函数类型 */
    typedef vmp_plugin_t *(*vmp_factory_fn)(vmp_context_t *ctx);

    /** ABI 版本查询函数类型 */
    typedef uint32_t (*vmp_version_fn)(void);

/** 工厂符号名 */
#define VMP_FACTORY_SYMBOL "vmp_create_plugin"

/** ABI 版本符号名 */
#define VMP_VERSION_SYMBOL "vmp_abi_version"

#ifdef __cplusplus
} /* extern "C" */
#endif
