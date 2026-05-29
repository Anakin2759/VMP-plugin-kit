# demo/CMakeLists.txt — VMP Plugin Kit 演示程序
#
# 依赖根目录已定义的：
#   vmp_framework  (header-only 框架)
#   vmp_add_plugin (cmake/VMP.cmake)
# 输出目录继承自根 CMakeLists.txt（CMAKE_RUNTIME_OUTPUT_DIRECTORY）

# ---- 示例插件 ----------------------------------------------------------------
vmp_add_plugin(hello_plugin
    SOURCES plugins/hello_plugin/hello_plugin.cpp
)

# ---- 宿主程序 ----------------------------------------------------------------
add_executable(vmp_host
    host/main.cpp
)
target_link_libraries(vmp_host PRIVATE vmp_framework)

if(UNIX)
    target_link_libraries(vmp_host PRIVATE dl)
endif()

# 确保 DLL/SO 先于宿主编译完成
add_dependencies(vmp_host hello_plugin)
