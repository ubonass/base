# hook_tests

本目录包含对 `hook_core` 示例的 GoogleTest 测试（`hook_core_tests`）。
测试通过以子进程方式运行 `hook_core_sample` 可执行文件来验证各类挂钩 API（以保证每个测试在独立进程中运行，避免 Detours/全局钩子互相影响）。

**主要内容**
- `test_hook_core.cpp`：基于 GoogleTest 的测试套件，调用样例可执行程序运行单个测试项（ByName、ByAddress、ByAddressPtr、ByCallerFunction、ByVTable、Stub）。
- CMake 配置会通过 `FetchContent` 自动拉取 GoogleTest（无需手工安装）。

**前置条件**
- Windows（项目仅支持 Windows）
- 已安装合适的 Visual Studio / MSVC 工具链和 Windows SDK
- `cmake` 可在命令行中访问

**构建（在项目根目录执行 PowerShell）**
```powershell
cmake -S . -B build
cmake --build build --config Debug --target hook_core_sample
cmake --build build --config Debug --target hook_core_tests
```

或者一次构建所有目标：
```powershell
cmake --build build --config Debug
```

**运行测试**
- 使用 CTest（更适合集成 CI）：
```powershell
cd build
ctest -C Debug -V
```

- 或直接运行 GoogleTest 可执行文件：
```powershell
.\build\hook_tests\Debug\hook_core_tests.exe
```

**如何单独运行 `hook_core_sample` 中的某个测试（示例）**
`hook_core_sample` 支持通过命令行参数运行单个内置测试（设计用于被测试框架以子进程方式调用）：
```powershell
.\build\hook_samples\Debug\hook_core_sample.exe ByName
.\build\hook_samples\Debug\hook_core_sample.exe ByAddress
.\build\hook_samples\Debug\hook_core_sample.exe ByAddressPtr
.\build\hook_samples\Debug\hook_core_sample.exe ByCallerFunction
.\build\hook_samples\Debug\hook_core_sample.exe ByVTable
.\build\hook_samples\Debug\hook_core_sample.exe Stub
```
返回值约定：返回 `0` 表示该子测试成功，非零表示失败。

**注意事项与限制**
- 若测试依赖“按序号（ordinal）”或“装饰名（decorated name）”的导出符号，这类用例高度依赖目标 DLL 版本/平台，可能需要你提供确定的 ordinal 或 装饰名 才能稳定通过；默认测试没有包含这些不稳定项。
- 使用子进程运行可以避免钩子（Detours）跨测试污染，但也意味着测试只能通过进程级别的输入/输出与返回码进行断言。
- 如果你希望获得更丰富的断言（例如捕获子进程 stdout/stderr、超时、输出解析），可以将测试的 `std::system` 调用替换为基于 `CreateProcess` 的实现以便捕获进程输出与超时控制，我可以帮你实现。

**如果测试失败**
- 查看 `hook_core_sample` 的 stdout/stderr 输出以定位失败原因。
- 对于 `ByVTable`、`Decorated`、`ByOrdinal` 等用例，检查目标平台的 ABI、符号装饰规则和目标模块的导出表。

如果你希望，我可以：
- 把测试中的 `std::system` 调用换成 Windows `CreateProcess` + 输出捕获与超时支持（更可靠）；
- 把 ByOrdinal / Decorated 测试补充为可运行状态（请提供稳定的 ordinal/装饰名）；
- 现在在当前环境执行一次构建并运行测试，把输出贴回给你。
