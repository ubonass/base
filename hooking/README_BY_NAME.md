# hooking 模块

本文档说明 `hooking` 模块的宏体系与 `HOOK_WRAPPER_BY_NAME` 的完整执行流程，重点阐明 `FN_NAME_real`（如 `Sleep_real`）在何处、由谁赋值。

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

## 2. `HOOK_WRAPPER_BY_NAME` 完整执行流程

以下以 `HOOK_WRAPPER_BY_NAME(hooks, "kernel32.dll", Sleep)` 为例，逐步追踪。

### 第一步：宏展开（编译期）

`hooking_core.h:102-107`

```cpp
HOOK_WRAPPER_BY_NAME(hooks, "kernel32.dll", Sleep)
// ↓ 展开
hooks.AddFunction(
    hooking::ByExportName("kernel32.dll", "Sleep"),           // 描述"去哪找原函数"
    hooking::ByDirectAddress((FuncPtr)Sleep_fake, "Sleep_fake"), // fake 地址
    (FuncPtr*)(&Sleep_real)                                   // 回写目标
);
```

> **此时不查找任何地址**，仅构造两个 `FunctionFinder` 描述对象，并将 `&Sleep_real` 的地址传入。

---

### 第二步：`AddFunction` —— 存储 Hook 描述

`hooking_helper.cc:172-177`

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
| `original_function_` | `FunctionFinder`（知道去 kernel32 查 Sleep） |
| `hook_function_` | `FunctionFinder`（直接持有 `Sleep_fake` 地址） |
| `new_real_func_ptr_` | `&Sleep_real`（指向 `Sleep_real` 变量本身） |

---

### 第三步：`SetupHooks()` —— 触发安装

`hooking_helper.cc:179-186`

```cpp
bool DllHooks::SetupHooks() {
    auto result = RunDetourTransaction();
    hooks_.clear();   // 安装后立即清空，不可重用
    return result;
}
```

---

### 第四步：`RunDetourTransaction` —— 解析原函数地址

`hooking_helper.cc:188-200`

```cpp
std::vector<void*> addrTable(hooks_.size());
for (size_t i = 0; i < hooks_.size(); ++i) {
    addrTable[i] = hooks_[i].original_function_.GetFunctionAddress();
    // ↑ 此处才真正执行 GetModuleHandleA + GetProcAddress
}
```

`GetFunctionAddress()` 进入 `kExportName` 分支（`hooking_helper.cc:82-95`）：

```cpp
HMODULE hModule = nullptr;
if (hModule == nullptr) {
    hModule = GetModuleHandleA("kernel32.dll");   // 获取模块句柄
}
void* addr = reinterpret_cast<void*>(
    GetProcAddress(hModule, "Sleep")              // 查导出表，返回真实 Sleep 地址
);
```

`addrTable[i]` 此时存放的是 **Sleep 函数在内存中的真实地址**。
Detours 后续会在这个地址上打 trampoline，并将 `addrTable[i]` 改写为 trampoline 入口地址。

---

### 第五步：Detours 事务 —— 安装 trampoline

`hooking_helper.cc:201-221`

```
DetourTransactionBegin()
  │
  ├─ DetourAttach(&addrTable[i], Sleep_fake)
  │     │
  │     │  Detours 内部做的事：
  │     │  1. 把 Sleep 函数头几条指令复制到新分配的 trampoline 缓冲区
  │     │  2. 在 Sleep 函数头写入  JMP → Sleep_fake
  │     │  3. trampoline 末尾追加  JMP → Sleep+N（跳回原指令流）
  │     │  4. 将 addrTable[i] 改写为 trampoline 地址
  │     │
  │     └─ addrTable[i] 现在 = trampoline 地址（而非原始 Sleep 地址）
  │
DetourTransactionCommit()
```

---

### 第六步：`Sleep_real` 赋值 ← 关键点

`hooking_helper.cc:224-228`

```cpp
for (size_t i = 0; i < hooks_.size(); ++i) {
    if (hooks_[i].new_real_func_ptr_ != nullptr) {
        *hooks_[i].new_real_func_ptr_ = addrTable[i];
    }
}
```

逐字解析：

- `hooks_[i].new_real_func_ptr_` 是第二步传入的 `&Sleep_real`
- `addrTable[i]` 经过 `DetourAttach` 改写，现在是 **trampoline 地址**
- `*(&Sleep_real) = trampoline地址` ⟹ **`Sleep_real` 被赋值为 trampoline 地址**

> **结论：`Sleep_real` 不存放原始 `Sleep` 的地址，而存放 Detours 生成的 trampoline 地址。**
> 通过 trampoline 调用，执行完被复制的原始头部指令后跳回 `Sleep` 原函数的剩余逻辑，从而安全绕过 hook 自身。

---

## 3. 安装后内存布局

```
调用方
  │
  └─→  Sleep()  ←── 函数头已被 Detours 改写为 JMP
           │
           ↓  (JMP Sleep_fake)
        Sleep_fake()                     ← DEF_WRAPPER 定义的拦截函数
           │  用户逻辑（修改参数、记录日志等）
           │
           └─→  Sleep_real(patchedDelay) ← Sleep_real = trampoline 地址
                    │
                    │  执行被复制的原始头部指令
                    │
                    └─→  JMP Sleep+N     ← 跳回 Sleep 原函数剩余部分
                              │
                              ↓
                         Sleep 真正的内核调用
```

---

## 4. 数据流时序总结

```
编译期
  DEF_WRAPPER(VOID, Sleep, DWORD ms)
    → 生成 Sleep_ptr Sleep_real;（初始值 = nullptr）
    → 生成 Sleep_fake() { ... }

运行期
  HOOK_WRAPPER_BY_NAME(hooks, "kernel32.dll", Sleep)
    → hooks.AddFunction(ByExportName(...), ByDirectAddress(Sleep_fake), &Sleep_real)
      [仅存储描述，不查找地址]

  hooks.SetupHooks()
    → GetModuleHandleA("kernel32.dll")  ← 取模块句柄
    → GetProcAddress(hModule, "Sleep")  ← 取原函数地址存入 addrTable[i]
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], Sleep_fake)
        ├─ 写 JMP 到 Sleep 函数头
        ├─ 建 trampoline
        └─ addrTable[i] 改写为 trampoline 地址
    → DetourTransactionCommit()
    → Sleep_real = addrTable[i]         ← Sleep_real 在此被赋值（trampoline 地址）
```

---

## 5. 相关源文件索引

| 文件 | 内容 |
|---|---|
| `hooking/hooking_core.h` | 所有宏定义（`DEF_WRAPPER`、`HOOK_WRAPPER_BY_*` 等） |
| `hooking/hooking_helper.cc` | `FunctionFinder::GetFunctionAddress`、`DllHooks::RunDetourTransaction` |
| `hooking/samples/hooking_sample.cc` | 各类 hook 的完整示例 |
| `hooking/tests/hooking_test.cpp` | 以子进程驱动 sample 的集成测试 |
