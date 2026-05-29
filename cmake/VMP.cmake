# cmake/VMP.cmake — VMP Plugin Kit CMake 辅助函数

#[=======================================================================[.rst:
vmp_add_plugin
--------------

为 VMP 插件创建共享库目标，自动处理：
  - 链接 vmp_framework
  - Windows/非 Windows 平台的 VMP_EXPORT 宏
  - Windows 不加 lib 前缀

用法::

  vmp_add_plugin(<name> SOURCES src1 [src2...])

示例::

  vmp_add_plugin(my_plugin SOURCES plugins/my_plugin/my_plugin.cpp)

#]=======================================================================]

function(vmp_add_plugin name)
    cmake_parse_arguments(ARG "" "" "SOURCES" ${ARGN})

    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "vmp_add_plugin: SOURCES 是必填参数")
    endif()

    add_library(${name} SHARED ${ARG_SOURCES})
    target_link_libraries(${name} PRIVATE vmp_framework)

    # 平台导出宏
    target_compile_definitions(${name} PRIVATE
        $<$<PLATFORM_ID:Windows>:VMP_EXPORT=__declspec\(dllexport\)>
        $<$<NOT:$<PLATFORM_ID:Windows>>:VMP_EXPORT=__attribute__\(\(visibility\("default"\)\)\)>
    )

    # Windows: 不生成 lib 前缀，与 LoadLibraryA("xxx.dll") 对齐
    if(WIN32)
        set_target_properties(${name} PROPERTIES PREFIX "")
    endif()
endfunction()
