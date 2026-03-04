# hooking 模块

本文档说明 `HOOK_WRAPPER_BY_ORDINAL` 的完整执行流程，重点阐明按导出序号（Ordinal）定位函数的机制，以及 `FN_NAME_real` 在何处、由谁赋值。

---

## 1. 宏体系总览

`hooking_core.h` 提供三组功能互补的宏。

### 1.1 Wrapper 定义宏

| 宏 | 适用场景 | 展开内容 |
|---|---|---|
| `DEF_WRAPPER(RET, FN, ...)` | 仅在 `.cc` 内使用，无需跨文件共享 | 类型别名 + `FN_real` 变量定义 + `FN_fake` 函数头 |
| `DECL_WRAPPER(RET, FN, ...)` | 放在头文件，供多个 `.cc` 使用 | `extern FN_real` 声明 + `FN_fake` 声明（无定义） |
| `IMPL_WRAPPER(RET, FN, ...)` | 与 `DECL_WRAPPER` 配对，放在 `.cc` | `FN_real` 变量定义 + `FN_fake` 函数头 |

以 `DEF_WRAPPER(VOID, Sleep, DWORD dwMilliseconds)` 为例，预处理后等价于：

```cpp
// ① 函数指针类型别名
typedef VOID(__CALLCONV* Sleep_ptr)(DWORD dwMilliseconds);

// ② 存储原始函数地址的变量（初始为 nullptr，由框架在安装时填入）
Sleep_ptr Sleep_real;

// ③ fake 函数定义头，后跟 { ... } 为拦截逻辑
VOID __CALLCONV Sleep_fake(DWORD dwMilliseconds)
```

### 1.2 Hook 安装宏

| 宏 | 查找原函数的方式 |
|---|---|
| `HOOK_WRAPPER_BY_NAME(inst, module, FN)` | `GetModuleHandle` + `GetProcAddress`（按导出名） |
| `HOOK_WRAPPER_BY_ADDRESS(inst, FN)` | 直接使用符号地址 |
| `HOOK_WRAPPER_BY_ADDRESS_PTR(inst, FN, addr)` | 使用运行时已知的指针值 |
| `HOOK_WRAPPER_BY_ORDINAL(inst, module, ordinal, FN)` | 按导出序号 |
| `HOOK_WRAPPER_BY_CALLER_FUNCTION(inst, finder, FN)` | 反汇编 caller，定位 CALL 指令 |
| `HOOK_WRAPPER_BY_VTABLE(inst, obj, method, FN)` | 读取对象 vtable 指定槽 |

---

## 2. `HOOK_WRAPPER_BY_ORDINAL` 适用场景

**适用场景**：目标函数仅通过**导出序号**（Export Ordinal）暴露，没有导出名称（或导出名称不稳定），例如：

- 部分系统 DLL 的私有或未文档化接口
- 自定义 DLL 中仅按序号导出的函数（`.def` 文件中使用 `NONAME` 选项）

**与 `BY_NAME` 的关键区别**：`BY_NAME` 使用字符串名称通过 `GetProcAddress(hModule, "FuncName")` 查找；`BY_ORDINAL` 使用整数序号通过 `GetProcAddress(hModule, (LPCSTR)ordinal)` 查找。

**典型代码**：

```cpp
DEF_WRAPPER(VOID, Sleep, DWORD dwMilliseconds) {
  // 拦截逻辑
  if (Sleep_real) Sleep_real(dwMilliseconds);
}

hooking::DllHooks hooks;
constexpr unsigned int kOrdinal = 123;  // 用 dumpbin /exports 获取真实序号
HOOK_WRAPPER_BY_ORDINAL(hooks, "kernel32.dll", kOrdinal, Sleep);
hooks.SetupHooks();
```

> **查询导出序号的工具命令**：
> ```
> dumpbin /exports %WINDIR%\System32\kernel32.dll
> ```
> 输出格式：`ordinal  hint  RVA      name`

---

## 3. `HOOK_WRAPPER_BY_ORDINAL` 完整执行流程

以下以 `HOOK_WRAPPER_BY_ORDINAL(hooks, "kernel32.dll", 123, Sleep)` 为例逐步追踪。

### 第一步：宏展开（编译期）

`hooking_core.h:112-118`

```cpp
HOOK_WRAPPER_BY_ORDINAL(hooks, "kernel32.dll", 123, Sleep)
// ↓ 展开
hooks.AddFunction(
    hooking::ByExportOrdinal("kernel32.dll", 123, "Sleep"),                    // 描述"按序号去哪找"
    hooking::ByDirectAddress((hooking::FuncPtr)Sleep_fake, "Sleep_fake"),      // fake 地址
    (hooking::FuncPtr*)(&Sleep_real)                                           // 回写目标
);
```

> **此时不查找任何地址**，仅构造描述对象，将序号和模块名存入 `FunctionFinder`。

---

### 第二步：`ByExportOrdinal` —— 构造 FunctionFinder（按序号）

`hooking_core.cc:40-56`

```cpp
// 按模块名字符串构造
FunctionFinder ByExportOrdinal(const char* moduleName,
                               unsigned int ordinal,
                               const char* funcName) {
  FunctionFinder finder(FunctionFinder::MethodType::kExportOrdinal, funcName);
  finder.module_name_ = moduleName;  // 存储模块名
  finder.ordinal_ = ordinal;         // 存储序号
  return finder;
}

// 按模块句柄构造（重载）
FunctionFinder ByExportOrdinal(HMODULE hModule,
                               unsigned int ordinal,
                               const char* funcName) {
  FunctionFinder finder(FunctionFinder::MethodType::kExportOrdinal, funcName);
  finder.h_module_ = hModule;        // 存储已有句柄
  finder.ordinal_ = ordinal;         // 存储序号
  return finder;
}
```

创建的 `FunctionFinder` 对象：

| 字段 | 值 |
|---|---|
| `method_` | `kExportOrdinal` |
| `module_name_` | `"kernel32.dll"`（若按名称）|
| `h_module_` | 模块句柄（若按句柄重载）|
| `ordinal_` | `123` |
| `func_name_` | `"Sleep"`（仅用于日志） |

---

### 第三步：`AddFunction` —— 存储 Hook 描述

`hooking_core.cc:172-177`

```cpp
void DllHooks::AddFunction(FunctionFinder original,
                           FunctionFinder hook,
                           FuncPtr* newRealFunctionPtr) {
    hooks_.emplace_back(std::move(original), std::move(hook), newRealFunctionPtr);
}
```

`hooks_` 是 `vector<Hook>`，每个条目持有：

| 字段 | 内容 |
|---|---|
| `original_function_` | `FunctionFinder`（`kExportOrdinal`，持有模块名和序号 123） |
| `hook_function_` | `FunctionFinder`（`kDirectAddress`，持有 `Sleep_fake` 地址） |
| `new_real_func_ptr_` | `&Sleep_real`（指向 `Sleep_real` 变量本身） |

---

### 第四步：`SetupHooks()` —— 触发安装

`hooking_core.cc:179-186`

```cpp
bool DllHooks::SetupHooks() {
    auto result = RunDetourTransaction();
    hooks_.clear();   // 安装后立即清空，不可重用
    return result;
}
```

---

### 第五步：`RunDetourTransaction` —— 按序号解析原函数地址

`hooking_core.cc:188-200`

```cpp
std::vector<void*> addrTable(hooks_.size());
for (size_t i = 0; i < hooks_.size(); ++i) {
    addrTable[i] = hooks_[i].original_function_.GetFunctionAddress();
    // ↑ 此处才真正执行 GetModuleHandleA + GetProcAddress(ordinal)
}
```

`GetFunctionAddress()` 进入 `kExportOrdinal` 分支（`hooking_core.cc:97-110`）：

```cpp
case MethodType::kExportOrdinal: {
    HMODULE hModule = h_module_;
    if (hModule == nullptr) {
        hModule = ::GetModuleHandleA(module_name_.data());  // 获取模块句柄
        // 错误检查...
    }
    void* addr = reinterpret_cast<void*>(::GetProcAddress(
        hModule,
        reinterpret_cast<const char*>((size_t)ordinal_)  // 序号转为 LPCSTR
    ));
    // 错误检查...
    return addr;
}
```

**序号传递的关键细节**：`GetProcAddress` 在 `lpProcName` 参数值小于 `0x10000` 时将其解释为序号（而非字符串指针）：

```cpp
reinterpret_cast<const char*>((size_t)ordinal_)
// ordinal = 123  →  lpProcName = (LPCSTR)123
// Windows API 约定：低16位整数值 = 按序号查找
```

`addrTable[i]` 此时存放的是**序号 123 对应的函数在内存中的真实地址**。

---

### 第六步：Detours 事务 —— 安装 trampoline

`hooking_core.cc:201-220`

```
DetourTransactionBegin()
  │
  ├─ DetourAttach(&addrTable[i], Sleep_fake)
  │     │
  │     │  Detours 内部做的事：
  │     │  1. 把目标函数头几条指令复制到新分配的 trampoline 缓冲区
  │     │  2. 在目标函数头写入  JMP → Sleep_fake
  │     │  3. trampoline 末尾追加  JMP → 目标函数+N（跳回原指令流）
  │     │  4. 将 addrTable[i] 改写为 trampoline 地址
  │     │
  │     └─ addrTable[i] 现在 = trampoline 地址
  │
DetourTransactionCommit()
```

---

### 第七步：`Sleep_real` 赋值 ← 关键点

`hooking_core.cc:224-228`

```cpp
for (size_t i = 0; i < hooks_.size(); ++i) {
    if (hooks_[i].new_real_func_ptr_ != nullptr) {
        *hooks_[i].new_real_func_ptr_ = addrTable[i];
    }
}
```

逐字解析：

- `hooks_[i].new_real_func_ptr_` 是第三步传入的 `&Sleep_real`
- `addrTable[i]` 经过 `DetourAttach` 改写，现在是 **trampoline 地址**
- `*(&Sleep_real) = trampoline地址` ⟹ **`Sleep_real` 被赋值为 trampoline 地址**

> **结论：`Sleep_real` 不存放序号 123 解析出的原始函数地址，而存放 Detours 生成的 trampoline 地址。**

---

## 4. 安装后内存布局

```
调用方
  │
  └─→  序号123对应的函数  ←── 函数头已被 Detours 改写为 JMP
              │
              ↓  (JMP Sleep_fake)
       Sleep_fake()                       ← DEF_WRAPPER 定义的拦截函数
              │  用户逻辑（修改参数、记录日志等）
              │
              └─→  Sleep_real(args)       ← Sleep_real = trampoline 地址
                         │
                         │  执行被复制的原始头部指令
                         │
                         └─→  JMP 目标函数+N  ← 跳回原函数剩余部分
                                    │
                                    ↓
                            原函数真正的逻辑
```

---

## 5. 数据流时序总结

```
编译期
  DEF_WRAPPER(VOID, Sleep, DWORD ms)
    → 生成 Sleep_ptr Sleep_real;（初始值 = nullptr）
    → 生成 Sleep_fake() { ... }

运行期
  HOOK_WRAPPER_BY_ORDINAL(hooks, "kernel32.dll", 123, Sleep)
    → hooks.AddFunction(
          ByExportOrdinal("kernel32.dll", 123, "Sleep"),  ← 仅存储模块名和序号
          ByDirectAddress(Sleep_fake, ...),
          &Sleep_real)
      [仅存储描述，不查找地址]

  hooks.SetupHooks()
    → GetModuleHandleA("kernel32.dll")    ← 取模块句柄
    → GetProcAddress(hModule, (LPCSTR)123) ← 按序号取函数地址存入 addrTable[i]
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], Sleep_fake)
        ├─ 写 JMP 到目标函数头
        ├─ 建 trampoline
        └─ addrTable[i] 改写为 trampoline 地址
    → DetourTransactionCommit()
    → Sleep_real = addrTable[i]           ← Sleep_real 在此被赋值（trampoline 地址）
```

---

## 6. 与其他安装宏的对比

| 特性 | `BY_ORDINAL` | `BY_NAME` | `BY_ADDRESS` |
|---|---|---|---|
| 原函数定位方式 | `GetProcAddress(hModule, (LPCSTR)ordinal)` | `GetProcAddress(hModule, "name")` | 直接符号地址 |
| 需要模块名/句柄 | 是 | 是 | 否 |
| 需要导出名 | 否 | 是 | 否 |
| 需要序号 | 是 | 否 | 否 |
| 跨版本稳定性 | 低（序号可能随版本变化） | 中（名称较稳定） | 高（地址确定） |
| 地址确定时机 | `SetupHooks()` 时 | `SetupHooks()` 时 | 宏展开时 |

---

## 7. 注意事项

- **序号稳定性**：导出序号可能随 Windows 版本、补丁或 DLL 版本变化，优先使用 `BY_NAME`，仅在函数确实无名称导出时使用 `BY_ORDINAL`。
- **模块必须已加载**：`GetModuleHandleA` 只能找到已加载的模块，若目标模块尚未加载则返回 `NULL`。可用 `LoadLibrary` 预先加载。
- **句柄重载**：若已持有 `HMODULE`，可直接传入以避免 `GetModuleHandleA` 开销：
  ```cpp
  HMODULE hKernel = GetModuleHandle("kernel32.dll");
  HOOK_WRAPPER_BY_ORDINAL(hooks, hKernel, kOrdinal, Sleep);
  ```
- **作用范围**：hook 仅影响当前进程。
- **不可重用**：`SetupHooks()` 调用后 `hooks_` 被清空，同一 `DllHooks` 实例不可二次使用。

---

## 8. 相关源文件索引

| 文件 | 内容 |
|---|---|
| `hooking/hooking_core.h` | `HOOK_WRAPPER_BY_ORDINAL` 宏定义（第 112-118 行） |
| `hooking/hooking_core.cc` | `ByExportOrdinal`（第 40-56 行）、`kExportOrdinal` 分支（第 97-110 行） |
| `hooking/samples/hooking_sample.cc` | `TestHookByOrdinal` 完整示例 |
| `hooking/tests/hooking_test.cpp` | 以子进程驱动 sample 的集成测试 |
