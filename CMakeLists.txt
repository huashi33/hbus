cmake_minimum_required(VERSION 3.10)

project(hbus
    VERSION 1.0.0
    LANGUAGES C
)

set(CMAKE_BUILD_TYPE "Debug")
# 使用 C11 标准
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

# 相当于：
# -Wall -Wextra -g
add_compile_options(
    -Wall
    -Wextra
    -g
)

# 查找 pthread
find_package(Threads REQUIRED)

# 动态库源文件
set(HBUS_SOURCES
    hnode.c
    hmsg.c
    hrb.c
    hshm.c
)

# 生成动态库 libhbus.so
add_library(hbus SHARED
    ${HBUS_SOURCES}
)

# 动态库头文件搜索目录
target_include_directories(hbus
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

# libhbus.so 链接 pthread
target_link_libraries(hbus
    PRIVATE
        Threads::Threads
)

# 生成服务端 echosvr
add_executable(echosvr
    echosvr.c
)

target_link_libraries(echosvr
    PRIVATE
        hbus
        Threads::Threads
)

# 生成客户端 echocli
add_executable(echocli
    echocli.c
)

target_link_libraries(echocli
    PRIVATE
        hbus
        Threads::Threads
)

# 让 echosvr 和 echocli 在运行时从自身所在目录查找 libhbus.so
set_target_properties(echosvr echocli
    PROPERTIES
        BUILD_RPATH "$ORIGIN"
        INSTALL_RPATH "$ORIGIN"
)