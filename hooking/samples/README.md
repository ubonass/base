# hook_samples

这个目录包含多个示例子目录，按功能分组以便阅读与运行：

1) `hook_core_samples` — 使用 `hook_core` 的示例
2) `hook_injector_samples` — 使用 `hook_injector` 的示例（注入可执行体/模块的示例）
3) `hook_injection_samples` — 使用 `hook_injection` 的示例（注入实现/宿主端示例）

下面分别说明每一类样例的位置与运行方式。

## 1. hook_core_samples

位置：`hook_samples/hook_core`（当前实现的 `hook_core_sample` 位于 `hook_samples/hook_core_sample.cc`）

目的：演示如何使用 `hook_core` 提供的挂钩宏（`HOOK_WRAPPER_BY_*` / `HOOK_DECORATED_FUNCTION` / `STUB_FUNCTION`）。

主要示例：
- `hook_core_sample`：支持以下子测试（通过命令行参数运行）：
	- `ByAddress`, `ByAddressPtr`, `ByName`, `ByOrdinal`, `ByCallerFunction`, `ByVTable`, `Decorated`, `Stub`。

运行（示例）：
```powershell
# 在项目根目录
cmake -S . -B build
cmake --build build --config Debug --target hook_core_sample
.\build\hook_samples\Debug\hook_core_sample.exe ByName
```

注意事项：
- 由于 Detours 修改进程全局状态，建议将每个测试在独立进程中运行（本项目的 `hook_tests` 已采用此策略）。
- `ByOrdinal` / `Decorated` 依赖目标 DLL 版本与符号，可能需要额外信息以达到稳定通过。

## 2. hook_injector_samples

位置：`hook_samples/hook_injector`（若目录不存在，可将示例放到该目录）

目的：演示如何构建并运行注入器工具（把钩子/模块注入到目标进程）。

示例内容建议：
- 一个最小注入器可执行文件，展示使用 `OpenProcess`、`CreateRemoteThread` 或其它注入技术（依据项目已有的 `hook_injector` 实现）。

运行（示例）：
```powershell
cmake --build build --config Debug --target hook_injector
.\build\hook_samples\Debug\hook_injector.exe <pid>
```

## 3. hook_injection_samples

位置：`hook_samples/hook_injection`

目的：展示如何在被注入的目标进程里初始化 `hook_core`、注册挂钩与日志回调等。

示例内容建议：
- 一个 DLL 示例（或小型程序）展示如何在 DLLMain/入口处调用注入初始化代码，注册 `hooking::SetLogCallback` 等。

运行（示例）：
```powershell
# 构建被注入模块（DLL）
cmake --build build --config Debug --target hook_injection
# 然后使用注入器把 DLL 注入到目标进程
```

---

如果你希望，我可以：
- 把 `hook_core_sample` 按 `hook_core_samples` 子目录重构（把示例源和 CMakeLists 挪到 `hook_samples/hook_core/`）；
- 为 `hook_injector_samples` 与 `hook_injection_samples` 创建最小可编译示例（包括 `CMakeLists.txt` 与 README 片段）；
- 现在在此环境里编译并运行 `hook_core_sample` 或运行全部测试并把日志发回给你。

告诉我你接下来希望我做哪一步。 
