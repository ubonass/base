# base

一个跨平台（Windows / Linux / macOS）C++17 基础工具库，提供日志、断言、线程、事件循环、网络（Socket / WebSocket）等常用基础设施。

## 1. 项目结构

```
base/
├── CMakeLists.txt          # 主构建脚本
├── cmake/                  # 第三方依赖的 FetchContent 脚本
│   ├── absl.cmake
│   ├── boringssl.cmake
│   ├── fmt.cmake
│   ├── gtest.cmake
│   ├── IXWebSocket.cmake
│   ├── libevent.cmake
│   ├── libuv.cmake
│   ├── uWebSockets.cmake
│   └── zlib.cmake
├── io/                     # 事件循环与执行器
│   ├── event_loop.h        # 事件循环接口
│   ├── event_loop_win.cc/h # Windows IOCP/消息队列实现
│   ├── event_loop_libevent # libevent 实现（Linux/macOS）
│   ├── executor.h/cc       # 任务执行器
│   ├── task_queue_base.h/cc
│   ├── delayed_task.h
│   └── multimedia_timer.h  # Windows 高精度定时器
├── task_queue/             # 跨平台任务队列
│   ├── task_queue_stdlib   # std::thread 实现
│   ├── task_queue_gcd      # Apple GCD 实现
│   └── task_queue_win      # Windows 线程池实现
├── units/                  # 时间单位
│   ├── time_delta.h/cc
│   ├── timestamp.h/cc
│   └── unit_base.h
├── numerics/               # 数值安全工具
│   ├── safe_compare.h
│   ├── safe_conversions.h
│   └── divide_round.h
├── samples/                # 示例程序
│   ├── async_demo.cc
│   ├── client_ws.cc        # WebSocket 客户端示例
│   ├── server_ws.cc        # WebSocket 服务端示例
│   ├── socket_demo.cc
│   ├── logging_demo.cc
│   └── type_reflect_demo.cc
├── tests/                  # 单元测试
│   ├── checks_test.cc
│   ├── event_test.cc
│   ├── executor_test.cc
│   ├── socket_test.cc
│   ├── task_queue_test.cc
│   └── type_reflect_test.cc
├── logging.h/cc            # 日志系统（基于 fmt）
├── checks.h/cc             # 断言与检查
├── event.h/cc              # 事件（Event/AutoReset）
├── socket.h/cc             # 跨平台 Socket
├── socket_address.h/cc     # 地址封装
├── ip_address.h/cc         # IP 地址
├── platform_thread.h/cc    # 线程封装
├── mutex.h                 # absl::Mutex 封装
├── async.h                 # 异步工具
├── buffer.h                # 缓冲区
├── type_reflect.h          # 类型反射
├── string_utils.h/cc
├── time_utils.h/cc
└── ...
```

## 2. 主要功能

| 模块 | 说明 |
|------|------|
| **logging** | 基于 `{fmt}` 的结构化日志，支持级别过滤 |
| **checks** | `CHECK` / `DCHECK` 断言宏，失败时打印调用栈 |
| **event** | 手动重置 / 自动重置事件，可用于线程同步 |
| **platform_thread** | 跨平台线程创建与优先级设置 |
| **mutex** | 基于 `absl::Mutex` 的互斥锁封装 |
| **event_loop** | 跨平台事件循环（Windows: 消息队列；Linux/macOS: libevent）|
| **executor** | 在事件循环上投递/调度任务 |
| **task_queue** | 跨平台任务队列（stdlib / GCD / Windows 线程池）|
| **socket** | 跨平台 TCP/UDP Socket，基于 `absl::Status` 错误处理 |
| **WebSocket** | uWebSockets（服务端）+ IXWebSocket（客户端）|
| **units** | `TimeDelta` / `Timestamp` 时间单位，类型安全 |
| **numerics** | 安全整数比较与转换 |
| **type_reflect** | 轻量级运行时类型反射 |
| **buffer** | 字节缓冲区 |
| **async** | 异步原语 |

## 3. 依赖项

| 依赖 | 用途 | 平台 |
|------|------|------|
| [abseil-cpp](https://github.com/abseil/abseil-cpp) | 字符串、状态码、容器、同步原语 | 全平台 |
| [{fmt}](https://github.com/fmtlib/fmt) | 日志格式化 | 全平台 |
| [GoogleTest](https://github.com/google/googletest) | 单元测试 | 全平台 |
| [libevent](https://libevent.org/) | 事件循环 | Linux / macOS |
| [zlib](https://zlib.net/) | 压缩（WebSocket 依赖）| 全平台（WebSocket 启用时）|
| [BoringSSL](https://boringssl.googlesource.com/boringssl) | TLS（WebSocket 依赖）| 全平台（WebSocket 启用时）|
| [libuv](https://libuv.org/) | 异步 I/O（uWebSockets 依赖）| 全平台（WebSocket 启用时）|
| [uWebSockets](https://github.com/uNetworking/uWebSockets) | 高性能 WebSocket 服务端 | 全平台（WebSocket 启用时）|
| [IXWebSocket](https://github.com/machinezone/IXWebSocket) | WebSocket 客户端 | 全平台（WebSocket 启用时）|

所有依赖默认通过 CMake `FetchContent` 在首次配置时自动下载编译，无需手动安装。若已有预装版本，可通过 `-DBASE_<DEP>_EXTERNAL=ON` 跳过 FetchContent。

## 4. 构建

### 前提

- CMake 3.24+
- C++17 编译器（MSVC 2019+、GCC 10+、Clang 12+）
- 网络连接（首次构建时 FetchContent 下载依赖）

### Windows（Visual Studio）

```powershell
# x64
cmake -S . -B build_x64 -G "Visual Studio 17 2022" -A x64
cmake --build build_x64 --config Release

# x86
cmake -S . -B build_Win32 -G "Visual Studio 17 2022" -A Win32
cmake --build build_Win32 --config Release
```

### Linux / macOS

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

### 常用 CMake 选项

| 选项 | 默认 | 说明 |
|------|------|------|
| `BASE_BUILD_WEBSOCKETS` | `ON` | 编译 WebSocket 支持（zlib、BoringSSL、uWebSockets、IXWebSocket）|
| `BASE_BUILD_SAMPLES` | `ON` | 编译示例程序 |
| `BASE_BUILD_TESTS` | `ON` | 编译单元测试 |
| `BASE_ABSL_EXTERNAL` | `OFF` | 使用系统/外部 abseil-cpp |
| `BASE_FMT_EXTERNAL` | `OFF` | 使用系统/外部 {fmt} |
| `BASE_GTEST_EXTERNAL` | `OFF` | 使用系统/外部 GoogleTest |
| `BASE_ZLIB_EXTERNAL` | `OFF` | 使用系统/外部 zlib |
| `BASE_BORINGSSL_EXTERNAL` | `OFF` | 使用系统/外部 BoringSSL |
| `BASE_UV_EXTERNAL` | `OFF` | 使用系统/外部 libuv |
| `BASE_UWEBSOCKETS_EXTERNAL` | `OFF` | 使用系统/外部 uWebSockets |
| `BASE_IXWEBSOCKET_EXTERNAL` | `OFF` | 使用系统/外部 IXWebSocket |

### 运行测试

```bash
cd build
ctest --output-on-failure
```

## 5. 作为子模块使用

在父项目的 `CMakeLists.txt` 中：

```cmake
add_subdirectory(base)
target_link_libraries(my_target PRIVATE base)
```

`base` 的公共头文件目录已通过 `target_include_directories(base PUBLIC ...)` 导出，消费方直接 `#include` 即可，例如：

```cpp
#include "base/logging.h"
#include "base/socket.h"
#include "base/io/event_loop.h"
```
