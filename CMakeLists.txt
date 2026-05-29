cmake_minimum_required(VERSION 3.28)
project(VMP-plugin-kit LANGUAGES CXX)

# ---- 全局标准 ----------------------------------------------------------------
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 输出目录统一到 build/bin & build/lib
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)  # .so/.dll 同目录

# ---- 接口库（header-only 框架）----------------------------------------------
add_library(vmp_framework INTERFACE)
target_include_directories(vmp_framework INTERFACE
    ${CMAKE_SOURCE_DIR}/include
)
target_compile_features(vmp_framework INTERFACE cxx_std_23)

if(MSVC)
    target_compile_options(vmp_framework INTERFACE
        /W4 /permissive- /Zc:__cplusplus
        /wd4996  # disable deprecated warnings
    )
else()
    target_compile_options(vmp_framework INTERFACE
        -Wall -Wextra -Wpedantic
    )
endif()

# ---- CMake 辅助函数 ----------------------------------------------------------
include(cmake/VMP.cmake)

# ---- 演示程序（宿主 + 示例插件）---------------------------------------------
add_subdirectory(demo)

# ---- 安装规则（可选）---------------------------------------------------------
include(GNUInstallDirs)
install(TARGETS vmp_framework EXPORT vmpTargets)
install(DIRECTORY include/vmp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

