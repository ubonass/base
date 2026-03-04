# hooking 模块完整参考手册

本文档覆盖 `hooking` 模块的全部宏体系与执行流程，包括六种 Hook 安装宏的原理、逐步追踪、内存布局、注意事项与对比。

---

## 目录

1. [宏体系总览](#1-宏体系总览)
   - [1.1 Wrapper 定义宏](#11-wrapper-定义宏)
   - [1.2 Hook 安装宏](#12-hook-安装宏)
2. [公共执行基础](#2-公共执行基础)
   - [2.1 FunctionFinder 类](#21-functionfinder-类)
   - [2.2 DllHooks 与 Detours 事务](#22-dllhooks-与-detours-事务)
   - [2.3 `FN_real` 赋值机制（核心结论）](#23-fn_real-赋值机制核心结论)
3. [HOOK\_WRAPPER\_BY\_NAME](#3-hook_wrapper_by_name)
4. [HOOK\_WRAPPER\_BY\_ADDRESS](#4-hook_wrapper_by_address)
5. [HOOK\_WRAPPER\_BY\_ADDRESS\_PTR](#5-hook_wrapper_by_address_ptr)
6. [HOOK\_WRAPPER\_BY\_ORDINAL](#6-hook_wrapper_by_ordinal)
7. [HOOK\_WRAPPER\_BY\_CALLER\_FUNCTION](#7-hook_wrapper_by_caller_function)
8. [HOOK\_WRAPPER\_BY\_VTABLE](#8-hook_wrapper_by_vtable)
9. [六种安装宏横向对比](#9-六种安装宏横向对比)
10. [注意事项汇总](#10-注意事项汇总)
11. [相关源文件索引](#11-相关源文件索引)

---

## 1. 宏体系总览

`hooking_core.h` 提供两组功能互补的宏：**Wrapper 定义宏**（声明拦截所需的类型和符号）和 **Hook 安装宏**（将 wrapper 绑定到目标函数）。

### 1.1 Wrapper 定义宏

使用前必须先用其中一个定义宏为目标函数创建三件套：函数指针类型、`FN_real` 变量、`FN_fake` 函数头。

| 宏 | 适用场景 | 展开内容 |
|---|---|---|
| `DEF_WRAPPER(RET, FN, ...)` | 仅在单个 `.cc` 内使用 | 类型别名 + `FN_real` 变量定义 + `FN_fake` 函数头 |
| `DECL_WRAPPER(RET, FN, ...)` | 放在头文件，供多个 `.cc` 共享 | `extern FN_real` 声明 + `FN_fake` 声明（无函数体） |
| `IMPL_WRAPPER(RET, FN, ...)` | 与 `DECL_WRAPPER` 配对，放在 `.cc` | `FN_real` 变量定义 + `FN_fake` 函数头 |
| `DEF_WRAPPER_FASTCALL(RET, FN, ...)` | 同 `DEF_WRAPPER`，但调用约定为 `__fastcall` | 同上，使用 `__fastcall` |
| `DECL_WRAPPER_FASTCALL(RET, FN, ...)` | 同 `DECL_WRAPPER`，但调用约定为 `__fastcall` | 同上，使用 `__fastcall` |
| `IMPL_WRAPPER_FASTCALL(RET, FN, ...)` | 同 `IMPL_WRAPPER`，但调用约定为 `__fastcall` | 同上，使用 `__fastcall` |
| `DECL_WRAPPER_DECORATED(RET, DECORATED_STR, ALIAS, ...)` | 修饰名（mangled name）导出，需别名 | 同 `DECL_WRAPPER`，额外生成 `ALIAS_decorated` 常量 |
| `IMPL_WRAPPER_DECORATED(RET, DECORATED_STR, ALIAS, ...)` | 与上配对 | 同 `IMPL_WRAPPER`，额外定义 `ALIAS_decorated` |

**展开示例**

#### `DEF_WRAPPER` —— 单文件内直接定义（最常用）

以 `DEF_WRAPPER(VOID, Sleep, DWORD dwMilliseconds)` 为例，预处理后等价于：

```cpp
// ① 函数指针类型别名
typedef VOID(__CALLCONV* Sleep_ptr)(DWORD dwMilliseconds);

// ② 存储 trampoline 地址的变量（初始 nullptr，SetupHooks 后由框架填入）
Sleep_ptr Sleep_real;

// ③ fake 函数定义头，后跟 { ... } 写拦截逻辑
VOID __CALLCONV Sleep_fake(DWORD dwMilliseconds)
```

用户在 `{ }` 内写拦截逻辑：

```cpp
DEF_WRAPPER(VOID, Sleep, DWORD dwMilliseconds) {
  const DWORD capped = (dwMilliseconds > 500) ? 500 : dwMilliseconds;
  base::logInfo("Sleep intercepted: {} ms -> {} ms", dwMilliseconds, capped);
  if (Sleep_real) Sleep_real(capped);   // 通过 trampoline 调用原始逻辑
}
```

#### `DECL_WRAPPER` + `IMPL_WRAPPER` —— 跨多个 `.cc` 共享

当多个源文件需要引用同一个 wrapper 时，在**头文件**中用 `DECL_WRAPPER` 声明，在**某个 `.cc`** 中用 `IMPL_WRAPPER` 定义。

以 `DECL_WRAPPER(VOID, Sleep, DWORD dwMilliseconds)` 为例（放在 `.h` 内），预处理后等价于：

```cpp
// ① 函数指针类型别名（供所有 include 本头文件的 .cc 使用）
typedef VOID(__CALLCONV* Sleep_ptr)(DWORD dwMilliseconds);

// ② FN_real 的 extern 声明（变量定义在某个 .cc 里，由 IMPL_WRAPPER 提供）
extern Sleep_ptr Sleep_real;

// ③ FN_fake 的函数声明（无函数体，函数体在对应 .cc 的 IMPL_WRAPPER 后跟 { ... }）
VOID __CALLCONV Sleep_fake(DWORD dwMilliseconds);
```

对应的 `IMPL_WRAPPER(VOID, Sleep, DWORD dwMilliseconds)` 放在**某个 `.cc`** 中，预处理后等价于：

```cpp
// ① FN_real 变量定义（与头文件中 extern 声明对应）
Sleep_ptr Sleep_real;

// ② fake 函数定义头，后跟 { ... } 写拦截逻辑
VOID __CALLCONV Sleep_fake(DWORD dwMilliseconds)
```

典型文件布局：

```
sleep_hook.h
  DECL_WRAPPER(VOID, Sleep, DWORD dwMilliseconds);    // 声明

sleep_hook.cc
  #include "sleep_hook.h"
  IMPL_WRAPPER(VOID, Sleep, DWORD dwMilliseconds) {   // 定义
    const DWORD capped = (dwMilliseconds > 500) ? 500 : dwMilliseconds;
    if (Sleep_real) Sleep_real(capped);
  }

other.cc
  #include "sleep_hook.h"
  // 可直接引用 Sleep_real / Sleep_fake
```

#### `DEF_WRAPPER_FASTCALL` —— 单文件内，`__fastcall` 调用约定

以 `DEF_WRAPPER_FASTCALL(int, FastFunc, int x)` 为例，预处理后等价于：

```cpp
// ① 函数指针类型别名（__fastcall）
typedef int(__fastcall* FastFunc_ptr)(int x);

// ② 存储 trampoline 地址的变量
FastFunc_ptr FastFunc_real;

// ③ fake 函数定义头（__fastcall），后跟 { ... }
int __fastcall FastFunc_fake(int x)
```

用法与 `DEF_WRAPPER` 完全一致，区别仅在于调用约定从 `__CALLCONV` 改为 `__fastcall`：

```cpp
DEF_WRAPPER_FASTCALL(int, FastFunc, int x) {
  base::logInfo("FastFunc_fake called with {}", x);
  if (FastFunc_real) return FastFunc_real(x);
  return 0;
}
```

#### `DECL_WRAPPER_FASTCALL` + `IMPL_WRAPPER_FASTCALL` —— 跨文件，`__fastcall`

以 `DECL_WRAPPER_FASTCALL(int, FastFunc, int x)` 为例（放在 `.h` 内），预处理后等价于：

```cpp
// ① 函数指针类型别名（__fastcall）
typedef int(__fastcall* FastFunc_ptr)(int x);

// ② FN_real 的 extern 声明
extern FastFunc_ptr FastFunc_real;

// ③ FN_fake 的函数声明（__fastcall，无函数体）
int __fastcall FastFunc_fake(int x);
```

对应的 `IMPL_WRAPPER_FASTCALL(int, FastFunc, int x)` 放在 `.cc` 中，预处理后等价于：

```cpp
// ① FN_real 变量定义
FastFunc_ptr FastFunc_real;

// ② fake 函数定义头（__fastcall），后跟 { ... }
int __fastcall FastFunc_fake(int x)
```

#### `DECL_WRAPPER_DECORATED` + `IMPL_WRAPPER_DECORATED` —— 修饰名（mangled name）导出

用于目标函数以 C++ 修饰名导出、没有稳定的非修饰导出名的情形。需提供一个别名 `ALIAS`，同时生成 `ALIAS_decorated` 字符串常量供 `HOOK_DECORATED_FUNCTION` 查询使用。

以 `DECL_WRAPPER_DECORATED(VOID, "?Foo@Bar@@YAXXZ", Bar_Foo)` 为例（放在 `.h` 内），预处理后等价于：

```cpp
// ① 函数指针类型别名（修饰名导出使用 __stdcall）
typedef VOID(__stdcall* Bar_Foo_ptr)();

// ② FN_real 的 extern 声明
extern Bar_Foo_ptr Bar_Foo_real;

// ③ FN_fake 的函数声明（__stdcall，无函数体）
VOID __stdcall Bar_Foo_fake();

// ④ 修饰名字符串常量的 extern 声明（供 HOOK_DECORATED_FUNCTION 传入 GetProcAddress）
extern const char* Bar_Foo_decorated;
```

对应的 `IMPL_WRAPPER_DECORATED(VOID, "?Foo@Bar@@YAXXZ", Bar_Foo)` 放在 `.cc` 中，预处理后等价于：

```cpp
// ① FN_real 变量定义（初始化为 nullptr）
Bar_Foo_ptr Bar_Foo_real = nullptr;

// ② 修饰名字符串常量定义
const char* Bar_Foo_decorated = "?Foo@Bar@@YAXXZ";

// ③ fake 函数定义头（__stdcall），后跟 { ... }
VOID __stdcall Bar_Foo_fake()
```

完整用法示例：

```cpp
// my_hook.h
DECL_WRAPPER_DECORATED(VOID, "?Foo@Bar@@YAXXZ", Bar_Foo);

// my_hook.cc
#include "my_hook.h"
IMPL_WRAPPER_DECORATED(VOID, "?Foo@Bar@@YAXXZ", Bar_Foo) {
  base::logInfo("Bar::Foo intercepted");
  if (Bar_Foo_real) Bar_Foo_real();
}

// 安装 hook（配合 HOOK_DECORATED_FUNCTION）
hooking::DllHooks hooks;
HOOK_DECORATED_FUNCTION(hooks, "target.dll", Bar_Foo_decorated, Bar_Foo);
hooks.SetupHooks();
```

---

### 1.2 Hook 安装宏

六种安装宏共同签名结构：`HOOK_WRAPPER_BY_XXX(DllHookInst, ..., FN_NAME)`

最终均调用 `DllHookInst.AddFunction(original, hook, &FN_NAME_real)`，差异只在 `original`（描述如何找原函数）的构造方式。

| 宏 | 参数 | 原函数查找方式 | 地址确定时机 |
|---|---|---|---|
| `HOOK_WRAPPER_BY_NAME(inst, module, FN)` | 模块名或句柄 + 函数名 | `GetModuleHandle` + `GetProcAddress`（按导出名） | `SetupHooks()` 时 |
| `HOOK_WRAPPER_BY_ADDRESS(inst, FN)` | 仅函数名 | 编译期符号 `(void*)FN` | 宏展开时 |
| `HOOK_WRAPPER_BY_ADDRESS_PTR(inst, FN, addr)` | 函数名 + 运行期地址 | 直接使用 `addr` 参数值 | `AddFunction` 调用时 |
| `HOOK_WRAPPER_BY_ORDINAL(inst, module, ordinal, FN)` | 模块名或句柄 + 序号 + 函数名 | `GetProcAddress(hModule, (LPCSTR)ordinal)` | `SetupHooks()` 时 |
| `HOOK_WRAPPER_BY_CALLER_FUNCTION(inst, callerFinder, FN)` | `FunctionFinder` + 函数名 | 反汇编 caller，定位第一条 CALL/JMP 指令 | `SetupHooks()` 时 |
| `HOOK_WRAPPER_BY_VTABLE(inst, instance, method, FN)` | 实例指针 + 成员函数指针 + 函数名 | 读取对象 vtable 指定槽 | 宏展开时（立即） |

另有两个辅助宏：

| 宏 | 说明 |
|---|---|
| `HOOK_DECORATED_FUNCTION(inst, module, DECORATED_NAME, ALIAS)` | 使用修饰名（mangled name）通过 `GetProcAddress` 查找，配合 `DECL_WRAPPER_DECORATED` 使用 |
| `STUB_FUNCTION(inst, module, FN)` | 将一个本地 stub 符号重定向到 DLL 导出函数，用于不链接 DLL 的延迟绑定场景 |

---

## 2. 公共执行基础

所有六种安装宏共享同一套底层执行基础：`AddFunction` → `SetupHooks` → `RunDetourTransaction` → `FN_real` 赋值。本节统一说明一次，后续各宏章节只说明各自的差异部分。

### 2.1 FunctionFinder 类

`hooking_core.h:232-272`

`FunctionFinder` 是一个描述对象，记录"如何找到某个函数地址"，不在构造时立即查找（`BY_VTABLE` 是唯一例外，见第 8 节）。

```cpp
class FunctionFinder {
  enum class MethodType {
    kDirectAddress,     // 直接使用存储的指针
    kExportName,        // GetProcAddress 按名称
    kExportOrdinal,     // GetProcAddress 按序号
    kCallerFunction,    // 反汇编 caller 找 callee
  };

  void* func_addr_;          // kDirectAddress 用
  std::string module_name_;  // kExportName / kExportOrdinal 用
  HMODULE h_module_;         // kExportName / kExportOrdinal 用（已有句柄时）
  unsigned int ordinal_;     // kExportOrdinal 用
  MethodType method_;        // 当前对象的查找方式
  MethodType caller_method_; // kCallerFunction 用：caller 的查找方式
  std::string caller_func_name_; // kCallerFunction 用：caller 的名称
};
```

构造 `FunctionFinder` 的工厂函数：

```cpp
FunctionFinder ByDirectAddress(void* funcAddr, const char* funcName);
FunctionFinder ByExportName(const char* moduleName, const char* funcName);
FunctionFinder ByExportName(HMODULE hModule, const char* funcName);
FunctionFinder ByExportOrdinal(const char* moduleName, unsigned int ordinal, const char* funcName);
FunctionFinder ByExportOrdinal(HMODULE hModule, unsigned int ordinal, const char* funcName);
FunctionFinder ByCallerFunction(FunctionFinder callerFunction, const char* funcName);

template <typename TInterface, typename TFunction>
FunctionFinder ByVTable(TInterface* instance, TFunction func, const char* funcName);
// ByVTable 立即执行 vtable 槽读取，内部调用 ByDirectAddress 返回
```

`GetFunctionAddress()` 在 `SetupHooks()` 时被调用，根据 `method_` 分支执行实际查找：

`hooking_core.cc:76-170`

```cpp
void* FunctionFinder::GetFunctionAddress(MethodType method,
                                         const std::string& funcName) const {
  switch (method) {
    case kDirectAddress:
      return func_addr_;                                        // 直接返回，无系统调用

    case kExportName: {
      HMODULE hMod = h_module_ ?: GetModuleHandleA(module_name_);
      return (void*)GetProcAddress(hMod, funcName.c_str());    // 按名称查导出表
    }

    case kExportOrdinal: {
      HMODULE hMod = h_module_ ?: GetModuleHandleA(module_name_);
      return (void*)GetProcAddress(hMod,
          reinterpret_cast<const char*>((size_t)ordinal_));    // (LPCSTR)ordinal 按序号查
    }

    case kCallerFunction: {
      auto* callerAddr = (BYTE*)GetFunctionAddress(caller_method_, caller_func_name_);
      // 用 Zydis 反汇编 callerAddr，找第一条 CALL/JMP，提取绝对目标地址
      // 最多扫描 kMaxDist = 1024 字节，遇到 RET 则失败
      ...
      return (void*)functionAddress;
    }
  }
}
```

---

### 2.2 DllHooks 与 Detours 事务

`hooking_core.cc:172-229`

#### `AddFunction` —— 存储 Hook 描述（不执行任何查找）

```cpp
void DllHooks::AddFunction(FunctionFinder original,
                           FunctionFinder hook,
                           FuncPtr* newRealFunctionPtr) {
    hooks_.emplace_back(std::move(original), std::move(hook), newRealFunctionPtr);
}
```

每条 `Hook` 持有三个字段：

| 字段 | 类型 | 内容 |
|---|---|---|
| `original_function_` | `FunctionFinder` | 描述如何找原函数地址 |
| `hook_function_` | `FunctionFinder` | 描述 fake 函数地址（始终是 `kDirectAddress`） |
| `new_real_func_ptr_` | `FuncPtr*` | 指向 `FN_real` 变量自身，用于回写 trampoline 地址 |

#### `SetupHooks()` —— 触发安装，调用后实例不可重用

```cpp
bool DllHooks::SetupHooks() {
    R_WCHECK(hooks_.size() > 0, true) << "no function added";
    auto result = RunDetourTransaction();
    hooks_.clear();   // 安装后立即清空，同一实例不可二次使用
    return result;
}
```

#### `RunDetourTransaction()` —— 解析地址 + Detours 事务

`hooking_core.cc:188-229`

**阶段一：解析所有原函数地址**

```cpp
std::vector<void*> addrTable(hooks_.size());
for (size_t i = 0; i < hooks_.size(); ++i) {
    addrTable[i] = hooks_[i].original_function_.GetFunctionAddress();
    // 此处才真正执行 GetProcAddress / 反汇编等查找
    // 所有原函数地址必须全部成功，否则中止
}
```

**阶段二：Detours 事务**

```
DetourTransactionBegin()
  │
  └─ 对每个 hook_i：
       DetourAttach(&addrTable[i], hookFunction)
         │
         │  Detours 内部：
         │  1. 将原函数头部若干条指令复制到新分配的 trampoline 缓冲区
         │  2. 在原函数头写入  JMP → fake 函数
         │  3. trampoline 末尾追加  JMP → 原函数+N（跳回原指令流）
         │  4. 将 addrTable[i] 改写为 trampoline 地址
         │
         └─ addrTable[i] 现在 = trampoline 地址（不再是原函数地址）
  │
DetourTransactionCommit()
```

若任何一个 `DetourAttach` 失败，整个事务被 `DetourTransactionAbort()` 回滚，所有 hook 均不生效。

---

### 2.3 `FN_real` 赋值机制（核心结论）

`hooking_core.cc:224-228`

```cpp
for (size_t i = 0; i < hooks_.size(); ++i) {
    if (hooks_[i].new_real_func_ptr_ != nullptr) {
        *hooks_[i].new_real_func_ptr_ = addrTable[i];
    }
}
```

- `new_real_func_ptr_` 是 `AddFunction` 时传入的 `&FN_real`
- `addrTable[i]` 经过 `DetourAttach` 改写后，存放的是 **trampoline 地址**，不是原始函数地址

> **统一结论：所有安装宏中，`FN_real` 存放的是 Detours 生成的 trampoline 地址，而非目标函数的原始地址。**
>
> 通过 trampoline 调用时，先执行被复制的原始头部指令，再通过 `JMP 原函数+N` 跳回原函数剩余逻辑，从而安全地绕过 hook 自身。

**安装后通用内存布局**：

```
调用方
  │
  └─→  目标函数()  ←── 函数头已被 Detours 改写为 JMP
           │
           ↓  JMP FN_fake
       FN_fake()                ← DEF_WRAPPER 定义的拦截函数
           │  用户拦截逻辑
           │
           └─→  FN_real(...)   ← FN_real = trampoline 地址
                    │
                    │  执行被复制的原始头部指令
                    │
                    └─→  JMP 目标函数+N  ← 跳回原函数剩余部分
                               │
                               ↓
                          目标函数真正的逻辑
```

---

## 3. HOOK\_WRAPPER\_BY\_NAME

### 3.1 适用场景

目标函数通过 DLL 导出名称可访问，是最常用的跨模块 API 拦截方式。

```cpp
HOOK_WRAPPER_BY_NAME(DllHookInst, hModuleOrModuleName, FN_NAME)
```

### 3.2 宏展开

`hooking_core.h:102-107`

```cpp
HOOK_WRAPPER_BY_NAME(hooks, "kernel32.dll", Sleep)
// ↓ 展开
hooks.AddFunction(
    hooking::ByExportName("kernel32.dll", "Sleep"),              // 按名称查找
    hooking::ByDirectAddress((FuncPtr)Sleep_fake, "Sleep_fake"), // fake 地址
    (FuncPtr*)(&Sleep_real)                                      // 回写目标
);
```

此时不查找任何地址，仅存储模块名和函数名字符串。

### 3.3 `ByExportName` —— 构造 FunctionFinder

`hooking_core.cc:28-38`

```cpp
// 按模块名字符串构造
FunctionFinder ByExportName(const char* moduleName, const char* funcName) {
  FunctionFinder finder(MethodType::kExportName, funcName);
  finder.module_name_ = moduleName;
  return finder;
}

// 按已有句柄构造（重载）
FunctionFinder ByExportName(HMODULE hModule, const char* funcName) {
  FunctionFinder finder(MethodType::kExportName, funcName);
  finder.h_module_ = hModule;
  return finder;
}
```

| 字段 | 值 |
|---|---|
| `method_` | `kExportName` |
| `module_name_` | `"kernel32.dll"`（按字符串） 或空（按句柄） |
| `h_module_` | 模块句柄（按句柄重载时） |
| `func_name_` | `"Sleep"` |

### 3.4 `SetupHooks()` 时的地址解析

`hooking_core.cc:82-95`

```cpp
case MethodType::kExportName: {
    HMODULE hModule = h_module_;
    if (hModule == nullptr)
        hModule = ::GetModuleHandleA(module_name_.data()); // 获取模块句柄
    void* addr = (void*)::GetProcAddress(hModule, funcName.data()); // 查导出表
    return addr;
}
```

`addrTable[i]` 存放 `Sleep` 在内存中的真实地址，随后进入公共 Detours 流程。

### 3.5 完整数据流时序

```
编译期
  DEF_WRAPPER(VOID, Sleep, DWORD ms)
    → Sleep_ptr Sleep_real = nullptr
    → VOID __CALLCONV Sleep_fake(DWORD ms) { ... }

运行期
  HOOK_WRAPPER_BY_NAME(hooks, "kernel32.dll", Sleep)
    → hooks.AddFunction(
          ByExportName("kernel32.dll", "Sleep"),  ← 仅存储字符串，不查找
          ByDirectAddress(Sleep_fake, ...),
          &Sleep_real)

  hooks.SetupHooks()
    → GetModuleHandleA("kernel32.dll")
    → GetProcAddress(hModule, "Sleep")  ← 此处才查导出表，写入 addrTable[i]
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], Sleep_fake)
        ├─ 写 JMP 到 Sleep 函数头
        ├─ 建 trampoline
        └─ addrTable[i] = trampoline 地址
    → DetourTransactionCommit()
    → Sleep_real = addrTable[i]  ← Sleep_real = trampoline 地址
```

### 3.6 安装后内存布局

```
调用方
  │
  └─→  Sleep()  ←── 函数头已被改写为 JMP
           │
           ↓  JMP Sleep_fake
       Sleep_fake(dwMilliseconds)
           │  cap 逻辑、日志
           │
           └─→  Sleep_real(cappedMs)  ← = trampoline
                    │  原始头部指令
                    └─→  JMP Sleep+N → 内核调用
```

### 3.7 注意事项

- 模块必须在 `SetupHooks()` 时已加载；未加载的模块 `GetModuleHandleA` 返回 `NULL`，可用 `LoadLibrary` 预先加载。
- 若传入 `HMODULE` 重载，可避免 `GetModuleHandleA` 的字符串查找开销。
- 函数名区分大小写，须与导出表完全一致。

---

## 4. HOOK\_WRAPPER\_BY\_ADDRESS

### 4.1 适用场景

目标函数在当前编译单元或已链接的库中，符号地址在**编译期**即可直接取得（如本地函数、静态函数、已链接的导入函数）。

```cpp
HOOK_WRAPPER_BY_ADDRESS(DllHookInst, FN_NAME)
```

### 4.2 宏展开

`hooking_core.h:82-87`

```cpp
HOOK_WRAPPER_BY_ADDRESS(hooks, TargetFuncAddr)
// ↓ 展开
hooks.AddFunction(
    hooking::ByDirectAddress((void*)TargetFuncAddr, "TargetFuncAddr"),   // 编译期符号直接取址
    hooking::ByDirectAddress((FuncPtr)TargetFuncAddr_fake, "TargetFuncAddr_fake"),
    (FuncPtr*)(&TargetFuncAddr_real)
);
```

> **与 `BY_NAME` 的核心区别**：`(void*)FN_NAME` 在编译期即将函数符号的地址嵌入代码，无需任何运行期查找。

### 4.3 `ByDirectAddress` —— 构造 FunctionFinder

`hooking_core.cc:22-26`

```cpp
FunctionFinder ByDirectAddress(void* funcAddr, const char* funcName) {
  FunctionFinder finder(MethodType::kDirectAddress, funcName);
  finder.func_addr_ = funcAddr;   // 存入编译期符号地址
  return finder;
}
```

| 字段 | 值 |
|---|---|
| `method_` | `kDirectAddress` |
| `func_addr_` | `TargetFuncAddr` 的符号地址（编译期确定） |

### 4.4 `SetupHooks()` 时的地址解析

`hooking_core.cc:79-81`

```cpp
case MethodType::kDirectAddress:
    return func_addr_;   // 直接返回，零系统调用
```

### 4.5 完整数据流时序

```
编译期
  DEF_WRAPPER(int, TargetFuncAddr, int x)
    → TargetFuncAddr_ptr TargetFuncAddr_real = nullptr
    → int __CALLCONV TargetFuncAddr_fake(int x) { ... }

运行期
  HOOK_WRAPPER_BY_ADDRESS(hooks, TargetFuncAddr)
    → hooks.AddFunction(
          ByDirectAddress((void*)TargetFuncAddr, ...),  ← 编译期地址，立即存入
          ByDirectAddress(TargetFuncAddr_fake, ...),
          &TargetFuncAddr_real)

  hooks.SetupHooks()
    → GetFunctionAddress() → 直接返回 func_addr_，无查找
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], TargetFuncAddr_fake)
        ├─ 写 JMP 到 TargetFuncAddr 函数头
        ├─ 建 trampoline
        └─ addrTable[i] = trampoline 地址
    → DetourTransactionCommit()
    → TargetFuncAddr_real = addrTable[i]  ← trampoline 地址
```

### 4.6 注意事项

- **内联优化**：若编译器将目标函数内联，则不存在独立的函数体和地址，hook 将失效。需在目标函数上加 `__declspec(noinline)`。
- `(void*)FN_NAME` 要求 `FN_NAME` 是一个可寻址的符号，不能是 lambda 或编译器合成的函数。

---

## 5. HOOK\_WRAPPER\_BY\_ADDRESS\_PTR

### 5.1 适用场景

目标函数地址在**运行期**才能确定，例如：

- 从内存扫描、模式匹配获得的地址
- 存储在函数指针变量中的地址
- 通过反射或其他动态机制发现的地址

```cpp
HOOK_WRAPPER_BY_ADDRESS_PTR(DllHookInst, FN_NAME, addr)
```

`addr` 是第三个参数，可以是任意在调用时求值的地址表达式。

### 5.2 宏展开

`hooking_core.h:92-97`

```cpp
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, &TargetFuncAddr)
// ↓ 展开
hooks.AddFunction(
    hooking::ByDirectAddress((void*)(&TargetFuncAddr), "TargetFuncAddr"), // addr 参数的值
    hooking::ByDirectAddress((FuncPtr)TargetFuncAddr_fake, "TargetFuncAddr_fake"),
    (FuncPtr*)(&TargetFuncAddr_real)
);
```

> **与 `BY_ADDRESS` 的宏级差异**：
> - `BY_ADDRESS`：`(void*)FN_NAME` —— 对**符号名**直接取地址，编译期常量
> - `BY_ADDRESS_PTR`：`(void*)addr` —— 对**第三参数**求值，运行期表达式

### 5.3 `ByDirectAddress` 构造与后续流程

与 `BY_ADDRESS` 完全相同，`func_addr_` 存储 `addr` 参数的值，`GetFunctionAddress()` 直接返回它。后续 Detours 流程和 `FN_real` 赋值与公共基础一致。

### 5.4 完整数据流时序

```
编译期
  DEF_WRAPPER(int, TargetFuncAddr, int x)
    → TargetFuncAddr_ptr TargetFuncAddr_real = nullptr
    → int __CALLCONV TargetFuncAddr_fake(int x) { ... }

运行期
  void* runtimeAddr = ScanForPattern(...);  // 运行期动态计算

  HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, runtimeAddr)
    → hooks.AddFunction(
          ByDirectAddress((void*)runtimeAddr, "TargetFuncAddr"),  ← 运行期值，此刻存入
          ByDirectAddress(TargetFuncAddr_fake, ...),
          &TargetFuncAddr_real)

  hooks.SetupHooks()
    → GetFunctionAddress() → 直接返回 func_addr_（runtimeAddr 的值）
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], TargetFuncAddr_fake)
    → DetourTransactionCommit()
    → TargetFuncAddr_real = addrTable[i]  ← trampoline 地址
```

### 5.5 典型使用场景

```cpp
// 场景一：地址存储在函数指针变量中
typedef int(*FuncType)(int);
FuncType pFunc = GetTargetFromSomeAPI();
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, pFunc);

// 场景二：地址来自内存扫描结果
void* scannedAddr = ScanForPattern(pattern, region);
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, scannedAddr);

// 场景三：与 BY_ADDRESS 等效写法（结果相同，语义不同）
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, &TargetFuncAddr);
```

### 5.6 注意事项

- `addr` 必须指向实际可执行代码的起始处，否则 `DetourAttach` 会失败（错误码 `ERROR_INVALID_BLOCK`）。
- `addr` 的值在 `AddFunction` 调用时被读取并固定存储，之后修改 `addr` 变量不影响已注册的 hook。

---

## 6. HOOK\_WRAPPER\_BY\_ORDINAL

### 6.1 适用场景

目标函数仅通过**导出序号**（Export Ordinal）暴露，没有导出名称，或导出名称不稳定：

- 部分系统 DLL 的私有或未文档化接口
- 自定义 DLL 中仅按序号导出的函数（`.def` 文件中使用 `NONAME` 选项）

```cpp
HOOK_WRAPPER_BY_ORDINAL(DllHookInst, hModuleOrModuleName, ordinal, FN_NAME)
```

> **查询导出序号**：`dumpbin /exports %WINDIR%\System32\kernel32.dll`
> 输出格式：`ordinal  hint  RVA      name`

### 6.2 宏展开

`hooking_core.h:112-118`

```cpp
HOOK_WRAPPER_BY_ORDINAL(hooks, "kernel32.dll", 123, Sleep)
// ↓ 展开
hooks.AddFunction(
    hooking::ByExportOrdinal("kernel32.dll", 123, "Sleep"),      // 按序号查找
    hooking::ByDirectAddress((FuncPtr)Sleep_fake, "Sleep_fake"),
    (FuncPtr*)(&Sleep_real)
);
```

此时不查找任何地址，仅存储模块名和序号整数。

### 6.3 `ByExportOrdinal` —— 构造 FunctionFinder

`hooking_core.cc:40-56`

```cpp
// 按模块名字符串构造
FunctionFinder ByExportOrdinal(const char* moduleName, unsigned int ordinal,
                               const char* funcName) {
  FunctionFinder finder(MethodType::kExportOrdinal, funcName);
  finder.module_name_ = moduleName;
  finder.ordinal_ = ordinal;
  return finder;
}

// 按已有句柄构造（重载）
FunctionFinder ByExportOrdinal(HMODULE hModule, unsigned int ordinal,
                               const char* funcName) {
  FunctionFinder finder(MethodType::kExportOrdinal, funcName);
  finder.h_module_ = hModule;
  finder.ordinal_ = ordinal;
  return finder;
}
```

| 字段 | 值 |
|---|---|
| `method_` | `kExportOrdinal` |
| `module_name_` | `"kernel32.dll"`（按字符串时） |
| `h_module_` | 模块句柄（按句柄重载时） |
| `ordinal_` | `123` |
| `func_name_` | `"Sleep"`（仅用于日志和错误信息） |

### 6.4 `SetupHooks()` 时的地址解析

`hooking_core.cc:97-110`

```cpp
case MethodType::kExportOrdinal: {
    HMODULE hModule = h_module_;
    if (hModule == nullptr)
        hModule = ::GetModuleHandleA(module_name_.data());
    void* addr = (void*)::GetProcAddress(
        hModule,
        reinterpret_cast<const char*>((size_t)ordinal_)   // 整数序号转 LPCSTR
    );
    return addr;
}
```

**序号传递的关键细节**：`GetProcAddress` 当 `lpProcName` 值小于 `0x10000` 时，将其解释为序号（而非字符串指针）。这是 Windows API 的约定：

```
GetProcAddress(hModule, (LPCSTR)123)
  ↑ 整数 123 < 0x10000，触发按序号查找路径
```

### 6.5 完整数据流时序

```
编译期
  DEF_WRAPPER(VOID, Sleep, DWORD ms)
    → Sleep_ptr Sleep_real = nullptr
    → VOID __CALLCONV Sleep_fake(DWORD ms) { ... }

运行期
  HOOK_WRAPPER_BY_ORDINAL(hooks, "kernel32.dll", 123, Sleep)
    → hooks.AddFunction(
          ByExportOrdinal("kernel32.dll", 123, "Sleep"),  ← 仅存储模块名和序号
          ByDirectAddress(Sleep_fake, ...),
          &Sleep_real)

  hooks.SetupHooks()
    → GetModuleHandleA("kernel32.dll")               ← 取模块句柄
    → GetProcAddress(hModule, (LPCSTR)123)           ← 按序号查找，写入 addrTable[i]
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], Sleep_fake)
        ├─ 写 JMP 到序号123对应函数的函数头
        ├─ 建 trampoline
        └─ addrTable[i] = trampoline 地址
    → DetourTransactionCommit()
    → Sleep_real = addrTable[i]  ← trampoline 地址
```

### 6.6 注意事项

- **序号稳定性**：导出序号可能随 Windows 版本、服务包或 DLL 版本变化，优先使用 `BY_NAME`，仅在函数确实无名称导出时才用 `BY_ORDINAL`。
- **模块必须已加载**：`GetModuleHandleA` 只能找到已加载的模块，未加载时返回 `NULL`，需先 `LoadLibrary`。
- **句柄重载优化**：若已持有 `HMODULE`，可直接传入避免 `GetModuleHandleA` 开销：
  ```cpp
  HMODULE hKernel = GetModuleHandle("kernel32.dll");
  HOOK_WRAPPER_BY_ORDINAL(hooks, hKernel, kOrdinal, Sleep);
  ```

---

## 7. HOOK\_WRAPPER\_BY\_CALLER\_FUNCTION

### 7.1 适用场景

目标函数（callee）**无法直接寻址**——没有导出名、没有导出序号、也无法直接获取其符号——但存在另一个**可访问的 caller 函数**会调用它。

框架通过反汇编 caller 的机器码，定位第一条 CALL 或 JMP 指令，提取绝对跳转目标地址来找到 callee。

**典型场景**：

- 系统 DLL 内部的非导出辅助函数，被某个可访问的导出函数调用
- 第三方库内部私有函数，通过其上层 wrapper 函数间接定位

```cpp
HOOK_WRAPPER_BY_CALLER_FUNCTION(DllHookInst, CallerFinder, FN_NAME)
```

`CallerFinder` 本身是一个 `FunctionFinder`，可以用任何查找方式构建。

### 7.2 宏展开

`hooking_core.h:124-129`

```cpp
auto callerFinder = hooking::ByDirectAddress(
    (void*)CallerFunctionForFinder, "CallerFunctionForFinder");

HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks, std::move(callerFinder), CalleeForCaller)
// ↓ 展开
hooks.AddFunction(
    hooking::ByCallerFunction(callerFinder, "CalleeForCaller"),   // 反汇编查找
    hooking::ByDirectAddress((FuncPtr)CalleeForCaller_fake, "CalleeForCaller_fake"),
    (FuncPtr*)(&CalleeForCaller_real)
);
```

此时不执行任何反汇编，仅将 `callerFinder` 的内容复制并存入新的 `FunctionFinder`。

### 7.3 `ByCallerFunction` —— 构造复合 FunctionFinder

`hooking_core.cc:58-66`

```cpp
FunctionFinder ByCallerFunction(FunctionFinder callerFunction,
                                const char* funcName) {
  FunctionFinder finder(std::move(callerFunction)); // 复制 caller 的所有字段
  finder.caller_method_    = finder.method_;        // 保存 caller 的查找方式
  finder.caller_func_name_ = finder.func_name_;     // 保存 caller 的名称
  finder.method_    = MethodType::kCallerFunction;  // 标记为"反汇编"模式
  finder.func_name_ = funcName;                     // callee 的名称
  return finder;
}
```

生成的 `FunctionFinder` 关键字段：

| 字段 | 值 | 含义 |
|---|---|---|
| `method_` | `kCallerFunction` | 标识使用反汇编模式 |
| `func_name_` | `"CalleeForCaller"` | callee 名称（用于日志） |
| `caller_method_` | `kDirectAddress`（来自 callerFinder） | caller 的查找方式 |
| `caller_func_name_` | `"CallerFunctionForFinder"` | caller 名称 |
| `func_addr_` | `CallerFunctionForFinder` 地址 | caller 的机器码起始地址 |

### 7.4 `SetupHooks()` 时的地址解析

`hooking_core.cc:112-164`

进入 `kCallerFunction` 分支，分两个子步骤：

**子步骤 1：解析 caller 地址**

```cpp
auto callerAddress =
    (BYTE*)GetFunctionAddress(caller_method_, caller_func_name_);
// caller_method_ = kDirectAddress → 直接返回 func_addr_（CallerFunctionForFinder 地址）
```

**子步骤 2：反汇编扫描，定位 callee**

```cpp
const size_t kMaxDist = 1024;
ZyanU64 runtime_address = (ZyanU64)callerAddress;
ZyanUSize offset = 0;
ZydisDisassembledInstruction instruction;

while (ZYAN_SUCCESS(ZydisDisassembleIntel(kMachineMode, runtime_address,
                                          callerAddress + offset, 32,
                                          &instruction))) {
    // 遇到 RET → 函数内未找到 CALL，失败
    if (instruction.info.mnemonic == ZYDIS_MNEMONIC_RET) return nullptr;

    // 遇到 CALL → 提取绝对目标地址并返回
    if (instruction.info.mnemonic == ZYDIS_MNEMONIC_CALL) {
        ZyanU64 functionAddress;
        ZydisCalcAbsoluteAddress(&instruction.info, &instruction.operands[0],
                                 instruction.runtime_address, &functionAddress);
        return (void*)functionAddress;
    }

    // 遇到 JMP → 同样提取（支持尾调用优化为 JMP 的情形）
    if (instruction.info.mnemonic == ZYDIS_MNEMONIC_JMP) {
        ZyanU64 functionAddress;
        ZydisCalcAbsoluteAddress(&instruction.info, &instruction.operands[0],
                                 instruction.runtime_address, &functionAddress);
        return (void*)functionAddress;
    }

    offset += instruction.info.length;
    runtime_address += instruction.info.length;
    if (offset > kMaxDist) break;   // 超出 1024 字节扫描范围，放弃
}
```

**反汇编示意图（x64）**：

```
CallerFunctionForFinder 机器码（从 0x1000 开始）：
  0x1000:  push rbp
  0x1001:  mov  rbp, rsp
  0x1004:  mov  ecx, 0Ah          ; 参数 10
  0x1009:  call 0x2000            ; ← 第一条 CALL，目标 = CalleeForCaller
  0x100E:  pop  rbp
  0x100F:  ret

ZydisCalcAbsoluteAddress 计算：
  指令：E8 xx xx xx xx（call rel32）
  target = 0x100E + sign_extend(rel32) = 0x2000
```

`addrTable[i]` 存放 `CalleeForCaller` 的真实地址 `0x2000`。

### 7.5 CallerFinder 可以是任意 FunctionFinder

```cpp
// 方式一：caller 地址已知（最常用）
auto callerFinder = hooking::ByDirectAddress(
    (void*)CallerFunctionForFinder, "CallerFunctionForFinder");

// 方式二：caller 是某模块的导出函数
auto callerFinder = hooking::ByExportName("some.dll", "ExportedCaller");

// 方式三：caller 通过序号导出
auto callerFinder = hooking::ByExportOrdinal("some.dll", 42, "Caller42");

HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks, std::move(callerFinder), TargetCallee);
```

### 7.6 完整数据流时序

```
编译期
  DEF_WRAPPER(int, CalleeForCaller, int x)
    → CalleeForCaller_ptr CalleeForCaller_real = nullptr
    → int __CALLCONV CalleeForCaller_fake(int x) { ... }

运行期
  auto callerFinder = hooking::ByDirectAddress(
      (void*)CallerFunctionForFinder, "CallerFunctionForFinder");

  HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks, std::move(callerFinder), CalleeForCaller)
    → hooks.AddFunction(
          ByCallerFunction(callerFinder, "CalleeForCaller"),  ← 存储 caller 信息
          ByDirectAddress(CalleeForCaller_fake, ...),
          &CalleeForCaller_real)
      [仅存储描述，不执行反汇编]

  hooks.SetupHooks()
    → GetFunctionAddress(kDirectAddress) → CallerFunctionForFinder 地址   ← 先找 caller
    → ZydisDisassembleIntel(callerAddr, ...)                              ← 反汇编 caller
    → 发现 CALL 指令 → ZydisCalcAbsoluteAddress → CalleeForCaller 地址   ← 提取 callee
    → addrTable[i] = CalleeForCaller 地址
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], CalleeForCaller_fake)
        ├─ 写 JMP 到 CalleeForCaller 函数头
        ├─ 建 trampoline
        └─ addrTable[i] = trampoline 地址
    → DetourTransactionCommit()
    → CalleeForCaller_real = addrTable[i]  ← trampoline 地址
```

### 7.7 安装后内存布局

```
CallerFunctionForFinder()
  │
  └─→  CALL CalleeForCaller  ←── CalleeForCaller 头已被改写为 JMP
              │
              ↓  JMP CalleeForCaller_fake
       CalleeForCaller_fake(x)        ← 拦截函数
              │  用户逻辑
              │
              └─→  CalleeForCaller_real(x)  ← = trampoline
                         │  原始头部指令
                         └─→  JMP CalleeForCaller+N → 原函数剩余（return x+7）
```

### 7.8 注意事项

- **内联优化**：若编译器将 callee 内联到 caller 中，caller 中不存在独立的 CALL 指令，反汇编会在遇到 `RET` 前失败并返回 `nullptr`。对 caller 和 callee 均应加 `__declspec(noinline)`。
- **扫描范围**：最多扫描 `kMaxDist = 1024` 字节。若 caller 在 CALL 指令之前有超过 1024 字节的前序代码，定位失败。
- **第一条 CALL/JMP**：框架只提取遇到的**第一条** CALL 或 JMP 指令目标。若 caller 在目标 callee 之前还有其他 CALL，将定位到错误的函数。
- **尾调用优化**：编译器可能将尾调用优化为 JMP，框架同样处理 JMP 指令以支持此情形。

---

## 8. HOOK\_WRAPPER\_BY\_VTABLE

### 8.1 适用场景

目标是 C++ 对象的**虚函数**，无法直接获取导出地址，且实现完整的包装类（代理模式）不可行或成本过高：

- COM 接口虚函数拦截（如 `IDirect3DDevice9::Present`）
- 第三方库 C++ 接口的虚函数监控
- 无源码情况下拦截已知接口的方法调用

```cpp
HOOK_WRAPPER_BY_VTABLE(DllHookInst, instance, function, FN_NAME)
```

> **重要**：vtable 中存储的是裸函数指针，因此 `DEF_WRAPPER` 中 fake 函数的第一个参数必须是 `void* thisptr`（显式 `this`），而非 C++ 成员函数形式。

### 8.2 宏展开

`hooking_core.h:135-140`

```cpp
IExample* inst = &example_impl;
HOOK_WRAPPER_BY_VTABLE(hooks, inst, &IExample::Foo, IExample_Foo)
// ↓ 展开
hooks.AddFunction(
    hooking::ByVTable(inst, &IExample::Foo, "IExample_Foo"),      // 立即执行 vtable 查找
    hooking::ByDirectAddress((FuncPtr)IExample_Foo_fake, "IExample_Foo_fake"),
    (FuncPtr*)(&IExample_Foo_real)
);
```

> **与其他宏的关键区别**：`ByVTable(...)` 在宏展开时**立即**读取 vtable 槽地址，而非延迟到 `SetupHooks()`。

### 8.3 `ByVTable` —— 立即解析 vtable 槽地址

`hooking_core.h:285-292`

```cpp
template <typename TInterface, typename TFunction>
FunctionFinder ByVTable(TInterface* instance, TFunction func, const char* funcName) {
  auto addr =
      internal::FakeVTable::Get().GetVirtualFunctionAddress(instance, func);
  return ByDirectAddress(addr, funcName);   // 转换为 kDirectAddress，后续与 BY_ADDRESS 相同
}
```

### 8.4 `FakeVTable::GetVirtualFunctionAddress` —— vtable 槽索引计算机制

`hooking_core.h:204-219`

```cpp
template <typename TInterface, typename TFunction>
void* GetVirtualFunctionAddress(TInterface* inst, TFunction func) {
  // ① 将 FakeVTable 自身重解释为目标接口类型
  TInterface* interfaceThis = reinterpret_cast<TInterface*>(this);

  // ② 将成员函数指针重解释为"返回 unsigned int 的无参函数"
  typedef unsigned int (__cdecl TInterface::*GetIndex)();
  GetIndex getIndex = (GetIndex)func;

  // ③ 通过 FakeVTable 的 vtable 调用该函数
  //    → 实际执行 FakeVTable 中对应槽位的虚函数，返回槽号
  unsigned int index = (interfaceThis->*getIndex)();

  // ④ 用槽号读取真实实例的 vtable，返回目标函数地址
  void** vtable = *(void***)inst;
  return vtable[index];
}
```

**`FakeVTable` 的实现原理**

`FakeVTable` 通过三层宏展开定义了 512 个（8³）虚函数，每个虚函数**返回自己在 vtable 中的固定序号**（八进制表示）：

```cpp
// 宏展开后等价于：
class FakeVTable {
 public:
  virtual unsigned int GetOffset000() { return 0000; }  // slot 0
  virtual unsigned int GetOffset001() { return 0001; }  // slot 1
  virtual unsigned int GetOffset002() { return 0002; }  // slot 2
  // ... 共 512 个，支持 vtable 槽号 0–511
};
```

**为什么这能工作？**

当 `(interfaceThis->*getIndex)()` 被调用时，C++ 通过 vtable 分发：由于 `interfaceThis` 实际指向 `FakeVTable` 对象，分发到 `FakeVTable` 的 vtable 中对应槽位的虚函数，该函数返回自己的槽号——即 `func` 在 `TInterface` vtable 中的槽索引。

**完整计算示意图**（以 `IExample::Foo` 为例）：

```
IExample 的 vtable 布局：
  slot 0: &IExample::Foo        → ExampleImpl::Foo 实现地址
  slot 1: &IExample::~IExample  → 析构函数地址

FakeVTable 的 vtable 布局：
  slot 0: GetOffset000  → return 0
  slot 1: GetOffset001  → return 1
  ...

计算步骤：
  1. func = &IExample::Foo  （成员函数指针，对应 slot 0）
  2. 重解释为 GetIndex，通过 FakeVTable 调用 → 执行 GetOffset000 → 返回 0
  3. index = 0
  4. vtable = *(void***)inst  （inst 的 vtable 指针）
  5. return vtable[0]         → ExampleImpl::Foo 的真实代码地址
```

### 8.5 fake 函数签名与调用约定

vtable 槽存储裸函数指针，fake 必须使用 `void* thisptr` 显式接收 `this`：

```cpp
DEF_WRAPPER(int, IExample_Foo, void* thisptr) {
  base::logInfo("IExample_Foo_fake called");
  if (IExample_Foo_real) {
    // 必须 cast 回与目标 ABI 匹配的签名
    auto real_fn = reinterpret_cast<int(__cdecl*)(void*)>(IExample_Foo_real);
    return real_fn(thisptr);
  }
  return 0;
}
```

**各平台 ABI 参考**：

| 平台 | 成员函数调用约定 | `this` 传递方式 |
|---|---|---|
| x64 Windows | `__fastcall`（统一约定） | 第一个寄存器参数 `RCX` |
| x86 Windows | `__thiscall` | `ECX` 寄存器 |
| x86 GCC/Clang | `__cdecl`（this 为第一个参数） | 栈上第一个参数 |

在 x64 平台，`void* thisptr` 作为第一个参数与原始调用约定兼容，cast 到 `int(__cdecl*)(void*)` 通常可以正常工作。

### 8.6 完整数据流时序

```
编译期
  DEF_WRAPPER(int, IExample_Foo, void* thisptr)
    → IExample_Foo_ptr IExample_Foo_real = nullptr
    → int __CALLCONV IExample_Foo_fake(void* thisptr) { ... }

运行期（HOOK_WRAPPER_BY_VTABLE 宏展开时立即执行 vtable 查找）
  HOOK_WRAPPER_BY_VTABLE(hooks, inst, &IExample::Foo, IExample_Foo)
    → ByVTable(inst, &IExample::Foo, "IExample_Foo")
        → FakeVTable::GetVirtualFunctionAddress(inst, &IExample::Foo)
            → (interfaceThis->*getIndex)() → 返回槽号 = 0
            → vtable = *(void***)inst
            → addr = vtable[0] = ExampleImpl::Foo 地址
        → ByDirectAddress(addr, "IExample_Foo")  ← 转为 kDirectAddress
    → hooks.AddFunction(
          ByDirectAddress(ExampleImpl::Foo地址, ...),   ← 已解析，存储备用
          ByDirectAddress(IExample_Foo_fake, ...),
          &IExample_Foo_real)

  hooks.SetupHooks()
    → GetFunctionAddress() → 直接返回 func_addr_（ExampleImpl::Foo 地址）
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], IExample_Foo_fake)
        ├─ 把 ExampleImpl::Foo 头部指令复制到 trampoline
        ├─ 在 ExampleImpl::Foo 头写入  JMP → IExample_Foo_fake
        ├─ trampoline 末尾追加  JMP → ExampleImpl::Foo+N
        └─ addrTable[i] = trampoline 地址
    → DetourTransactionCommit()
    → IExample_Foo_real = addrTable[i]  ← trampoline 地址
```

### 8.7 安装后内存布局

```
inst->Foo() 调用
  │
  └─→  vtable[0] → ExampleImpl::Foo()  ←── 函数头已被改写为 JMP
                          │
                          ↓  JMP IExample_Foo_fake
                   IExample_Foo_fake(thisptr)      ← 拦截函数
                          │  用户逻辑
                          │
                          └─→  real_fn(thisptr)    ← IExample_Foo_real = trampoline
                                   │  原始头部指令
                                   └─→  JMP ExampleImpl::Foo+N
                                              │
                                              ↓
                                      真正逻辑（return 12345）
```

### 8.8 注意事项

- **vtable 查找时机**：`ByVTable` 在**宏展开时立即**读取 vtable，`inst` 必须已完整构造（vtable 指针已设置）。
- **多继承**：若目标接口位于多继承链中，`inst` 必须是指向**该接口子对象**的正确指针，而非最派生类的指针，否则 vtable 偏移计算错误。
- **vtable 槽上限**：`FakeVTable` 最多支持 512 个虚函数槽（8³）。超过此限制的接口无法使用本方法。
- **影响范围**：hook 通过 Detours 修改目标函数体本身，影响**所有**通过该 vtable 槽调用该函数的代码（不只是 `inst`），即影响同类型的所有实例。

---

## 9. 六种安装宏横向对比

### 9.1 核心特性对比

| 特性 | `BY_NAME` | `BY_ADDRESS` | `BY_ADDRESS_PTR` | `BY_ORDINAL` | `BY_CALLER_FUNCTION` | `BY_VTABLE` |
|---|---|---|---|---|---|---|
| 原函数定位方式 | `GetProcAddress`（名称） | 编译期符号 | 运行期 `addr` 参数 | `GetProcAddress`（序号） | 反汇编 caller 找 CALL/JMP | vtable 槽读取 |
| 地址确定时机 | `SetupHooks()` 时 | 宏展开时 | `AddFunction` 调用时 | `SetupHooks()` 时 | `SetupHooks()` 时（反汇编） | 宏展开时（立即） |
| 目标类型 | DLL 导出函数 | 有符号的普通函数 | 运行期任意地址 | DLL 序号导出函数 | 不可直接访问的私有函数 | C++ 虚函数 / COM 接口方法 |
| 需要模块名/句柄 | 是 | 否 | 否 | 是 | 取决于 callerFinder | 否 |
| 需要导出名 | 是 | 否 | 否 | 否 | 否 | 否 |
| 需要接口实例 | 否 | 否 | 否 | 否 | 否 | 是 |
| 依赖 Windows API | `GetModuleHandle` + `GetProcAddress` | 无 | 无 | `GetModuleHandle` + `GetProcAddress` | 取决于 callerFinder | 无 |
| 依赖第三方库 | 无 | 无 | 无 | 无 | Zydis 反汇编库 | 无 |
| fake 签名特殊性 | 与原函数相同 | 与原函数相同 | 与原函数相同 | 与原函数相同 | 与原函数相同 | 第一参数须为 `void* thisptr` |
| 调用 `FN_real` 时 | 直接调用 | 直接调用 | 直接调用 | 直接调用 | 直接调用 | 须手动 cast 回正确 ABI |

### 9.2 稳定性与适用场景对比

| 宏 | 跨版本稳定性 | 编译器优化风险 | 典型用途 |
|---|---|---|---|
| `BY_NAME` | 中（名称较稳定） | 低 | 常规 DLL API 拦截（最常用） |
| `BY_ADDRESS` | 高（地址固定） | 中（内联风险） | 本地函数、静态函数拦截 |
| `BY_ADDRESS_PTR` | 高（同 `BY_ADDRESS`） | 中（内联风险） | 运行期动态发现地址 |
| `BY_ORDINAL` | 低（序号随版本变化） | 低 | 无名称导出的 DLL 函数 |
| `BY_CALLER_FUNCTION` | 低（依赖代码布局） | 高（内联、尾调用均影响） | 私有/不可导出函数 |
| `BY_VTABLE` | 中（依赖 vtable 布局） | 低 | COM 接口、C++ 虚函数 |

### 9.3 `FunctionFinder` 内部 method 类型映射

| 安装宏 | `original_function_.method_` | `hook_function_.method_` |
|---|---|---|
| `BY_NAME` | `kExportName` | `kDirectAddress` |
| `BY_ADDRESS` | `kDirectAddress` | `kDirectAddress` |
| `BY_ADDRESS_PTR` | `kDirectAddress` | `kDirectAddress` |
| `BY_ORDINAL` | `kExportOrdinal` | `kDirectAddress` |
| `BY_CALLER_FUNCTION` | `kCallerFunction` | `kDirectAddress` |
| `BY_VTABLE` | `kDirectAddress`（`ByVTable` 内已转换） | `kDirectAddress` |

---

## 10. 注意事项汇总

### 10.1 所有宏通用

- **作用范围**：所有 hook 仅影响当前进程，不影响其他进程。
- **`DllHooks` 不可重用**：`SetupHooks()` 调用后 `hooks_.clear()` 会清空所有已注册的 hook 描述，同一 `DllHooks` 实例不可二次调用 `SetupHooks()`。
- **`FN_real` 存放 trampoline 地址**：`FN_real` 不是原始函数地址，而是 Detours 建立的 trampoline 入口。通过 trampoline 可安全调用原始逻辑。
- **事务原子性**：`RunDetourTransaction` 使用 Detours 事务，若任一 `DetourAttach` 失败，整个事务回滚，所有 hook 均不生效。

### 10.2 各宏特有注意事项

| 宏 | 注意事项 |
|---|---|
| `BY_NAME` | 模块必须在 `SetupHooks()` 时已加载；函数名区分大小写 |
| `BY_ADDRESS` | 目标函数不能被内联（加 `__declspec(noinline)` 防止） |
| `BY_ADDRESS_PTR` | `addr` 必须指向可执行代码起始处；`addr` 在 `AddFunction` 时固定，之后修改原变量无效 |
| `BY_ORDINAL` | 序号可能随 OS 版本变化；模块必须已加载 |
| `BY_CALLER_FUNCTION` | callee 不能被内联进 caller；caller 中第一条 CALL/JMP 必须是目标 callee；扫描上限 1024 字节 |
| `BY_VTABLE` | 宏展开时 `inst` 必须已构造完毕；多继承时须传正确的接口子对象指针；影响同类型所有实例；vtable 槽号上限 511 |

---

## 11. 相关源文件索引

| 文件 | 内容 |
|---|---|
| `hooking/hooking_core.h` | 所有宏定义；`FakeVTable` 类（第 200–227 行）；`FunctionFinder` 类（第 232–272 行）；`ByVTable` 模板（第 285–292 行）；`DllHooks` 类（第 294–317 行） |
| `hooking/hooking_core.cc` | `FakeVTable::Get()`（第 13–16 行）；`ByDirectAddress`（第 22–26 行）；`ByExportName`（第 28–38 行）；`ByExportOrdinal`（第 40–56 行）；`ByCallerFunction`（第 58–66 行）；`GetFunctionAddress` 各分支（第 76–170 行）；`AddFunction`（第 172–177 行）；`SetupHooks`（第 179–186 行）；`RunDetourTransaction`（第 188–229 行） |
| `hooking/samples/hooking_sample.cc` | 所有安装宏的完整示例：`TestHookByName`、`TestHookByAddress`、`TestHookByAddressPtr`、`TestHookByOrdinal`、`TestHookByCallerFunction`、`TestHookByVTable`、`TestHookDecoratedFunction`、`TestStubFunction` |
| `hooking/tests/hooking_test.cpp` | 以子进程驱动 `hooking_sample` 的集成测试，通过进程退出码验证各 hook 是否成功安装 |
