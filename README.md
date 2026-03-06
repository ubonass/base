# aegix

## 1. 项目概述

`aegix` 是一个基于 CMake 的 Windows 游戏多开工具集合，包含核心库、注入工具、示例与测试。

主要模块：
- `base/`： 基础库框架核心实现（断言、日志、核心接口、线程、锁）。
- `hooking/`：hooking的核心函数
- `injection/`：注入相关实现（注入逻辑、辅助函数）。
- `injector/`：注入器可执行程序源代码。
- `samples/`：示例程序，展示如何使用 `hooking`。
- `tests/`：单元测试和集成测试。
- `cmake/`：工程的 CMake 脚本和第三方依赖集成。

功能简介：
- 安装并使用 Detours/低层 API 进行函数拦截。
- 提供注入与注入器示例，便于在目标进程中动态加载 hook 逻辑。
- 包含示例与测试，便于验证 hook 行为与开发调试。

## 2. 生成 CMake 工程与编译

前提：安装 CMake（建议 3.20+）、对应的编译工具（Visual Studio, MinGW-w64 或 Ninja/GCC）。在 Windows 推荐使用 Visual Studio。

以下所有命令均在项目根目录运行（含 `CMakeLists.txt` 的目录）。示例使用 PowerShell 风格命令行。

1) 使用 Visual Studio 生成器（多配置）

- 生成 32-bit (Win32)：

```powershell
cmake -S . -B build_Win32 -G "Visual Studio 17 2022" -A Win32
cmake --build build_Win32 --config Release
```

- 生成 64-bit (x64)：

```powershell
cmake -S . -B build_x64 -G "Visual Studio 17 2022" -A x64
cmake --build build_x64 --config Release
```

- 说明：生成器名视你安装的 Visual Studio 版本而定（例如 `Visual Studio 16 2019`）。`-A` 仅对 Visual Studio 多配置生成器有效。

2) 使用 单配置 生成器（MinGW / Ninja / Makefiles）

- 若在 32-bit MinGW 环境下（或使用 `-m32`）生成 32-bit：

```powershell
cmake -S . -B build_mingw32 -G "MinGW Makefiles" -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32
cmake --build build_mingw32
```

- 64-bit（MinGW-w64 或 默认 x86_64 gcc）：

```powershell
cmake -S . -B build_mingw64 -G "MinGW Makefiles" -DCMAKE_C_FLAGS=-m64 -DCMAKE_CXX_FLAGS=-m64
cmake --build build_mingw64
```

- 更稳妥的做法是提供并使用 `toolchain.cmake`（指定编译器路径与目标位宽）：

```powershell
cmake -S . -B build_x64 -G "Ninja" -DCMAKE_TOOLCHAIN_FILE=path\to\x86_64_toolchain.cmake
cmake --build build_x64
```

3) 使用 CMake GUI

- 打开 CMake GUI，设置 Source Folder 为项目根，设置 Build Folder（如 `build_x64`），选择合适的 Generator（例如 Visual Studio 17 2022），在 Platform 选择 `Win32` 或 `x64`，点击 Configure -> Generate，然后使用 Visual Studio 打开生成的 `.sln` 或使用 `cmake --build` 构建。

4) 常见命令与提示

- 在 Windows 上用 Visual Studio 生成时，构建命令要带上配置：

```powershell
cmake --build build_x64 --config Debug
```

- 打开解决方案：`build_x64\hook_toolkit.sln`（或对应 build 目录下的 `.sln`）。在 VS 中选择平台与配置后构建。
- 如果使用第三方依赖（如 Detours），首次配置会从 `cmake/` 中集成或从子模块/下载目录构建，确保网络与依赖路径可用。

5) Linux下配置
 - 
```
cmake --build build -DCMAKE_POLICY_VERSION_MINIMUM=3.5
```

6) 常见问题

- 如果需要强制 32-bit/64-bit，但使用的是单配置生成器，请确保指定的编译器本身是目标位宽（或使用 `-m32`/`-m64`）。
- Visual Studio 生成器使用 `-A Win32` / `-A x64` 来指定平台；不要传 `x86` 到 `-A`。

---

如果你希望我在当前仓库为 `Win32` / `x64` 实际创建 `build_Win32` 和 `build_x64` 并尝试一次配置（不会上传或改变源码，只在本地生成构建文件），我可以运行相应的 `cmake` 命令并把结果与任何问题反馈给你。
