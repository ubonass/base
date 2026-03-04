# hooking 模块

本文档说明 `HOOK_WRAPPER_BY_ADDRESS_PTR` 的完整执行流程，重点阐明其与 `BY_ADDRESS` 的差异，以及 `FN_NAME_real` 在何处、由谁赋值。

---

## 1. 宏体系总览

`hooking_core.h` 提供三组功能互补的宏。

### 1.1 Wrapper 定义宏

| 宏 | 适用场景 | 展开内容 |
|---|---|---|
| `DEF_WRAPPER(RET, FN, ...)` | 仅在 `.cc` 内使用，无需跨文件共享 | 类型别名 + `FN_real` 变量定义 + `FN_fake` 函数头 |
| `DECL_WRAPPER(RET, FN, ...)` | 放在头文件，供多个 `.cc` 使用 | `extern FN_real` 声明 + `FN_fake` 声明（无定义） |
| `IMPL_WRAPPER(RET, FN, ...)` | 与 `DECL_WRAPPER` 配对，放在 `.cc` | `FN_real` 变量定义 + `FN_fake` 函数头 |

以 `DEF_WRAPPER(int, TargetFuncAddr, int x)` 为例，预处理后等价于：

```cpp
// ① 函数指针类型别名
typedef int(__CALLCONV* TargetFuncAddr_ptr)(int x);

// ② 存储原始函数地址的变量（初始为 nullptr，由框架在安装时填入）
TargetFuncAddr_ptr TargetFuncAddr_real;

// ③ fake 函数定义头，后跟 { ... } 为拦截逻辑
int __CALLCONV TargetFuncAddr_fake(int x)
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

## 2. `HOOK_WRAPPER_BY_ADDRESS_PTR` 适用场景

**适用场景**：目标函数地址在**运行期**才能确定，例如：

- 从内存扫描、模式匹配获得的地址
- 从函数指针变量中读取的地址
- 通过反射或其他动态机制发现的地址

与 `BY_ADDRESS` 的关键区别：`BY_ADDRESS` 通过编译期符号 `(void*)FN_NAME` 获取地址；`BY_ADDRESS_PTR` 则接受一个可在运行期计算的 `addr` 表达式。

**典型代码**：

```cpp
DEF_WRAPPER(int, TargetFuncAddr, int x) {
  base::logInfo("TargetFuncAddr_fake called with {}", x);
  if (TargetFuncAddr_real) return TargetFuncAddr_real(x);
  return 0;
}

hooking::DllHooks hooks;
// 第三参数可以是运行期计算的地址
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, &TargetFuncAddr);
hooks.SetupHooks();
```

---

## 3. `HOOK_WRAPPER_BY_ADDRESS_PTR` 完整执行流程

以下以 `HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, &TargetFuncAddr)` 为例逐步追踪。

### 第一步：宏展开（编译期语法，运行期 addr 值）

`hooking_core.h:92-97`

```cpp
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, &TargetFuncAddr)
// ↓ 展开
hooks.AddFunction(
    hooking::ByDirectAddress((void*)(&TargetFuncAddr), "TargetFuncAddr"),      // addr 参数提供地址
    hooking::ByDirectAddress((hooking::FuncPtr)TargetFuncAddr_fake,
                             "TargetFuncAddr_fake"),                           // fake 地址
    (hooking::FuncPtr*)(&TargetFuncAddr_real)                                  // 回写目标
);
```

> **与 `BY_ADDRESS` 的宏级差异**：
> - `BY_ADDRESS`：`(void*)FN_NAME` —— 对符号名直接取地址
> - `BY_ADDRESS_PTR`：`(void*)addr` —— 对第三参数 `addr` 取地址，`addr` 可以是任意地址表达式

---

### 第二步：`ByDirectAddress` —— 构造 FunctionFinder

`hooking_core.cc:22-26`

```cpp
FunctionFinder ByDirectAddress(void* funcAddr, const char* funcName) {
  FunctionFinder finder(FunctionFinder::MethodType::kDirectAddress, funcName);
  finder.func_addr_ = funcAddr;   // 存储 addr 参数的值
  return finder;
}
```

两个 `FunctionFinder` 对象在此创建：

| 对象 | `method_` | `func_addr_` |
|---|---|---|
| original | `kDirectAddress` | `addr` 参数转换后的地址值 |
| hook | `kDirectAddress` | `TargetFuncAddr_fake` 的地址 |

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
| `original_function_` | `FunctionFinder`（`kDirectAddress`，持有 `addr` 提供的地址） |
| `hook_function_` | `FunctionFinder`（`kDirectAddress`，持有 `TargetFuncAddr_fake` 地址） |
| `new_real_func_ptr_` | `&TargetFuncAddr_real`（指向 `TargetFuncAddr_real` 变量本身） |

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

### 第五步：`RunDetourTransaction` —— 读取原函数地址

`hooking_core.cc:188-200`

```cpp
std::vector<void*> addrTable(hooks_.size());
for (size_t i = 0; i < hooks_.size(); ++i) {
    addrTable[i] = hooks_[i].original_function_.GetFunctionAddress();
    // ↑ kDirectAddress 分支直接返回 func_addr_，即 addr 参数的值
}
```

`GetFunctionAddress()` 进入 `kDirectAddress` 分支（`hooking_core.cc:79-81`）：

```cpp
case MethodType::kDirectAddress: {
    return func_addr_;   // 直接返回存储的 addr 值，无任何系统调用
}
```

`addrTable[i]` 此时存放的是 **`addr` 参数所指向的函数在内存中的真实地址**。

---

### 第六步：Detours 事务 —— 安装 trampoline

`hooking_core.cc:201-220`

```
DetourTransactionBegin()
  │
  ├─ DetourAttach(&addrTable[i], TargetFuncAddr_fake)
  │     │
  │     │  Detours 内部做的事：
  │     │  1. 把目标函数头几条指令复制到新分配的 trampoline 缓冲区
  │     │  2. 在目标函数头写入  JMP → TargetFuncAddr_fake
  │     │  3. trampoline 末尾追加  JMP → 目标函数+N（跳回原指令流）
  │     │  4. 将 addrTable[i] 改写为 trampoline 地址
  │     │
  │     └─ addrTable[i] 现在 = trampoline 地址
  │
DetourTransactionCommit()
```

---

### 第七步：`TargetFuncAddr_real` 赋值 ← 关键点

`hooking_core.cc:224-228`

```cpp
for (size_t i = 0; i < hooks_.size(); ++i) {
    if (hooks_[i].new_real_func_ptr_ != nullptr) {
        *hooks_[i].new_real_func_ptr_ = addrTable[i];
    }
}
```

逐字解析：

- `hooks_[i].new_real_func_ptr_` 是第三步传入的 `&TargetFuncAddr_real`
- `addrTable[i]` 经过 `DetourAttach` 改写，现在是 **trampoline 地址**
- `*(&TargetFuncAddr_real) = trampoline地址` ⟹ **`TargetFuncAddr_real` 被赋值为 trampoline 地址**

> **结论：`TargetFuncAddr_real` 不存放 `addr` 参数的原始值，而存放 Detours 生成的 trampoline 地址。**

---

## 4. 安装后内存布局

```
调用方
  │
  └─→  目标函数（由 addr 参数指向）  ←── 函数头已被 Detours 改写为 JMP
              │
              ↓  (JMP TargetFuncAddr_fake)
       TargetFuncAddr_fake()              ← DEF_WRAPPER 定义的拦截函数
              │  用户逻辑（修改参数、记录日志等）
              │
              └─→  TargetFuncAddr_real(x) ← TargetFuncAddr_real = trampoline 地址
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
  DEF_WRAPPER(int, TargetFuncAddr, int x)
    → 生成 TargetFuncAddr_ptr TargetFuncAddr_real;（初始值 = nullptr）
    → 生成 TargetFuncAddr_fake(int x) { ... }

运行期
  // 地址可在此处动态计算
  void* runtimeAddr = &TargetFuncAddr;  // 或来自扫描/查找的地址

  HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, runtimeAddr)
    → hooks.AddFunction(
          ByDirectAddress((void*)runtimeAddr, "TargetFuncAddr"),  ← 运行期地址
          ByDirectAddress(TargetFuncAddr_fake, ...),
          &TargetFuncAddr_real)
      [仅存储描述，addr 值在 AddFunction 调用时读取并存储]

  hooks.SetupHooks()
    → GetFunctionAddress() 返回 func_addr_（直接，无模块查找）
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], TargetFuncAddr_fake)
        ├─ 写 JMP 到目标函数头
        ├─ 建 trampoline
        └─ addrTable[i] 改写为 trampoline 地址
    → DetourTransactionCommit()
    → TargetFuncAddr_real = addrTable[i]  ← 在此被赋值（trampoline 地址）
```

---

## 6. 与其他安装宏的对比

| 特性 | `BY_ADDRESS` | `BY_ADDRESS_PTR` | `BY_NAME` |
|---|---|---|---|
| 原函数地址来源 | 编译期符号 `(void*)FN_NAME` | 显式 `addr` 参数（可运行期计算） | `GetProcAddress`（运行期） |
| 第三参数 | 无（自动推导） | 必须提供 `addr` | 模块名字符串 |
| 是否需要模块名 | 否 | 否 | 是 |
| 是否需要目标已导出 | 否 | 否 | 是 |
| 典型目标 | 本地/链接函数符号 | 运行期发现的任意地址 | DLL 导出函数 |
| 地址确定时机 | 宏展开时（编译期符号） | `AddFunction` 调用时（运行期表达式求值） | `SetupHooks()` 时 |

---

## 7. 典型使用场景示例

```cpp
// 场景一：地址存储在函数指针变量中
typedef int(*FuncType)(int);
FuncType pFunc = GetTargetFromSomeAPI();
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, pFunc);

// 场景二：地址来自内存扫描结果
void* scannedAddr = ScanForPattern(pattern, region);
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, scannedAddr);

// 场景三：与 BY_ADDRESS 等效写法（地址相同，语义不同）
HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, &TargetFuncAddr);
```

---

## 8. 注意事项

- **地址有效性**：`addr` 必须指向实际可执行代码的起始处，否则 `DetourAttach` 会失败。
- **内联优化**：若目标函数被内联，不存在独立函数体，hook 将失效。
- **作用范围**：hook 仅影响当前进程。
- **不可重用**：`SetupHooks()` 调用后 `hooks_` 被清空，同一 `DllHooks` 实例不可二次使用。

---

## 9. 相关源文件索引

| 文件 | 内容 |
|---|---|
| `hooking/hooking_core.h` | `HOOK_WRAPPER_BY_ADDRESS_PTR` 宏定义（第 92-97 行） |
| `hooking/hooking_core.cc` | `ByDirectAddress`、`DllHooks::RunDetourTransaction` |
| `hooking/samples/hooking_sample.cc` | `TestHookByAddressPtr` 完整示例 |
| `hooking/tests/hooking_test.cpp` | 以子进程驱动 sample 的集成测试 |
