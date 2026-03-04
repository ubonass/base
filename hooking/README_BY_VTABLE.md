# hooking 模块

本文档说明 `HOOK_WRAPPER_BY_VTABLE` 的完整执行流程，重点阐明通过 vtable 定位 C++ 虚函数地址的机制，以及 `FN_NAME_real` 在何处、由谁赋值。

---

## 1. 宏体系总览

`hooking_core.h` 提供三组功能互补的宏。

### 1.1 Wrapper 定义宏

| 宏 | 适用场景 | 展开内容 |
|---|---|---|
| `DEF_WRAPPER(RET, FN, ...)` | 仅在 `.cc` 内使用，无需跨文件共享 | 类型别名 + `FN_real` 变量定义 + `FN_fake` 函数头 |
| `DECL_WRAPPER(RET, FN, ...)` | 放在头文件，供多个 `.cc` 使用 | `extern FN_real` 声明 + `FN_fake` 声明（无定义） |
| `IMPL_WRAPPER(RET, FN, ...)` | 与 `DECL_WRAPPER` 配对，放在 `.cc` | `FN_real` 变量定义 + `FN_fake` 函数头 |

以 `DEF_WRAPPER(int, IExample_Foo, void* thisptr)` 为例，预处理后等价于：

```cpp
// ① 函数指针类型别名
typedef int(__CALLCONV* IExample_Foo_ptr)(void* thisptr);

// ② 存储原始函数地址的变量（初始为 nullptr，由框架在安装时填入）
IExample_Foo_ptr IExample_Foo_real;

// ③ fake 函数定义头，后跟 { ... } 为拦截逻辑
int __CALLCONV IExample_Foo_fake(void* thisptr)
```

> **注意**：vtable 中存储的是裸函数指针，因此 fake 函数的第一个参数必须是 `void* thisptr`（显式 `this` 指针），而非 C++ 成员函数形式。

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

## 2. `HOOK_WRAPPER_BY_VTABLE` 适用场景

**适用场景**：目标是 C++ 对象的**虚函数**，无法直接获取其导出地址，且实现一个完整的包装类（代理模式）不可行或成本过高。典型场景：

- COM 接口虚函数拦截（如 `IDirect3DDevice9::Present`）
- 第三方库 C++ 接口的虚函数监控
- 无源码情况下拦截已知接口的方法调用

**典型代码**：

```cpp
// 目标接口
struct IExample {
  virtual int Foo() = 0;
  virtual ~IExample() = default;
};

struct ExampleImpl : IExample {
  int Foo() override { return 12345; }
} example_impl;

// fake 实现（注意使用 void* thisptr）
DEF_WRAPPER(int, IExample_Foo, void* thisptr) {
  base::logInfo("IExample_Foo_fake called");
  if (IExample_Foo_real) {
    auto real_fn = reinterpret_cast<int(__cdecl*)(void*)>(IExample_Foo_real);
    return real_fn(thisptr);
  }
  return 0;
}

// 安装 hook
hooking::DllHooks hooks;
IExample* inst = &example_impl;
HOOK_WRAPPER_BY_VTABLE(hooks, inst, &IExample::Foo, IExample_Foo);
hooks.SetupHooks();
```

---

## 3. `HOOK_WRAPPER_BY_VTABLE` 完整执行流程

以 `HOOK_WRAPPER_BY_VTABLE(hooks, inst, &IExample::Foo, IExample_Foo)` 为例逐步追踪。

### 第一步：宏展开（编译期）

`hooking_core.h:135-140`

```cpp
HOOK_WRAPPER_BY_VTABLE(hooks, inst, &IExample::Foo, IExample_Foo)
// ↓ 展开
hooks.AddFunction(
    hooking::ByVTable(inst, &IExample::Foo, "IExample_Foo"),                   // vtable 查找
    hooking::ByDirectAddress((hooking::FuncPtr)IExample_Foo_fake,
                             "IExample_Foo_fake"),                             // fake 地址
    (hooking::FuncPtr*)(&IExample_Foo_real)                                    // 回写目标
);
```

> **与其他宏的关键区别**：`ByVTable(...)` 在宏展开时**立即执行** vtable 槽地址解析，而非延迟到 `SetupHooks()`。

---

### 第二步：`ByVTable` —— 立即解析 vtable 槽地址

`hooking_core.h:285-292`

```cpp
template <typename TInterface, typename TFunction>
FunctionFinder ByVTable(TInterface* instance,
                        TFunction func,
                        const char* funcName) {
  auto addr =
      internal::FakeVTable::Get().GetVirtualFunctionAddress(instance, func);
  return ByDirectAddress(addr, funcName);  // 转换为 kDirectAddress 类型
}
```

`ByVTable` 调用 `FakeVTable::GetVirtualFunctionAddress` 来确定虚函数在 vtable 中的**槽索引**，然后读取实例真实 vtable 中该槽的地址。

---

### 第三步：`FakeVTable::GetVirtualFunctionAddress` —— vtable 槽索引计算机制

`hooking_core.h:204-219`

```cpp
template <typename TInterface, typename TFunction>
void* GetVirtualFunctionAddress(TInterface* inst, TFunction func) {
  // ① 将 FakeVTable 自身重解释为目标接口类型
  TInterface* interfaceThis = reinterpret_cast<TInterface*>(this);

  // ② 将成员函数指针重解释为"返回 unsigned int 的无参函数"
  typedef unsigned int (__cdecl TInterface::*GetIndex)();
  GetIndex getIndex = (GetIndex)func;

  // ③ 通过 FakeVTable 的虚表调用该函数
  //    → 实际执行 FakeVTable 的虚函数，返回其在 FakeVTable vtable 中的索引
  unsigned int index = (interfaceThis->*getIndex)();

  // ④ 用此索引读取真实实例的 vtable
  void** vtable = *(void***)inst;
  return vtable[index];
}
```

**为什么这能工作？** `FakeVTable` 类定义了 512 个虚函数（8×8×8），每个虚函数返回自己在 vtable 中的固定序号（0、1、2…511）：

```cpp
// 宏展开后等价于（简化）：
class FakeVTable {
 public:
  virtual unsigned int GetOffset000() { return 000; }  // slot 0
  virtual unsigned int GetOffset001() { return 001; }  // slot 1
  virtual unsigned int GetOffset002() { return 002; }  // slot 2
  // ... 共 512 个虚函数
};
```

当 `(interfaceThis->*getIndex)()` 被调用时：
- `interfaceThis` 实际指向 `FakeVTable` 对象
- C++ 通过 vtable 分发：从 `FakeVTable` 的 vtable 中取出 `func` 对应槽位的函数指针并调用
- 该函数返回自己的槽号，即 `func` 在 `TInterface` 中的 vtable 槽索引

**完整计算示意图**（以 `IExample::Foo` 为例）：

```
IExample 的 vtable 布局：
  slot 0: &IExample::Foo      → ExampleImpl::Foo 实现
  slot 1: &IExample::~IExample  → 析构函数

FakeVTable 的 vtable 布局：
  slot 0: GetOffset000 → return 0
  slot 1: GetOffset001 → return 1
  ...

步骤：
  1. func = &IExample::Foo （成员函数指针，指向 slot 0）
  2. 重解释为 GetIndex，通过 FakeVTable 调用 → 执行 GetOffset000 → 返回 0
  3. index = 0
  4. vtable = *(void***)inst  （inst 的 vtable 指针）
  5. return vtable[0]         → ExampleImpl::Foo 的实际代码地址
```

返回的 `addr` 即为 `ExampleImpl::Foo` 在内存中的**真实函数地址**。

---

### 第四步：`ByDirectAddress` —— 封装为 FunctionFinder

```cpp
return ByDirectAddress(addr, funcName);
// 创建 kDirectAddress 类型的 FunctionFinder，func_addr_ = ExampleImpl::Foo 地址
```

此时 vtable 查找**已完成**，后续流程与 `BY_ADDRESS` 完全相同。

---

### 第五步：`AddFunction` —— 存储 Hook 描述

`hooking_core.cc:172-177`

`hooks_` 是 `vector<Hook>`，每个条目持有：

| 字段 | 内容 |
|---|---|
| `original_function_` | `FunctionFinder`（`kDirectAddress`，持有 `ExampleImpl::Foo` 地址） |
| `hook_function_` | `FunctionFinder`（`kDirectAddress`，持有 `IExample_Foo_fake` 地址） |
| `new_real_func_ptr_` | `&IExample_Foo_real` |

---

### 第六步：`SetupHooks()` 与 Detours 事务

与 `BY_ADDRESS` 完全相同，此处不再重复。`GetFunctionAddress()` 直接返回第三步中存储的 `func_addr_`（`ExampleImpl::Foo` 地址），无额外查找。

```
DetourTransactionBegin()
  │
  ├─ DetourAttach(&addrTable[i], IExample_Foo_fake)
  │     ├─ 把 ExampleImpl::Foo 头部指令复制到 trampoline
  │     ├─ 在 ExampleImpl::Foo 头写入  JMP → IExample_Foo_fake
  │     ├─ trampoline 末尾追加  JMP → ExampleImpl::Foo+N
  │     └─ addrTable[i] = trampoline 地址
  │
DetourTransactionCommit()

IExample_Foo_real = addrTable[i]  ← trampoline 地址
```

---

## 4. 安装后内存布局

```
inst->Foo() 调用
  │
  └─→  vtable[0]  →  ExampleImpl::Foo()  ←── 函数头已被 Detours 改写为 JMP
                              │
                              ↓  (JMP IExample_Foo_fake)
                       IExample_Foo_fake(thisptr)        ← 拦截函数
                              │  用户逻辑
                              │
                              └─→  real_fn(thisptr)      ← IExample_Foo_real = trampoline
                                         │
                                         │  执行被复制的原始头部指令
                                         │
                                         └─→  JMP ExampleImpl::Foo+N
                                                    │
                                                    ↓
                                            ExampleImpl::Foo 真正逻辑（return 12345）
```

---

## 5. 数据流时序总结

```
编译期
  DEF_WRAPPER(int, IExample_Foo, void* thisptr)
    → 生成 IExample_Foo_ptr IExample_Foo_real;（初始值 = nullptr）
    → 生成 IExample_Foo_fake(void* thisptr) { ... }

运行期（宏展开时立即执行 vtable 查找）
  HOOK_WRAPPER_BY_VTABLE(hooks, inst, &IExample::Foo, IExample_Foo)
    → ByVTable(inst, &IExample::Foo, "IExample_Foo")
        → FakeVTable::GetVirtualFunctionAddress(inst, &IExample::Foo)
            → 通过 FakeVTable 确定 Foo 在 vtable 中的索引 = 0
            → 读取 inst->vtable[0] = ExampleImpl::Foo 地址
        → ByDirectAddress(ExampleImpl::Foo地址, "IExample_Foo")
    → hooks.AddFunction(
          ByDirectAddress(ExampleImpl::Foo地址, ...),  ← 已解析
          ByDirectAddress(IExample_Foo_fake, ...),
          &IExample_Foo_real)

  hooks.SetupHooks()
    → GetFunctionAddress() 直接返回 func_addr_（ExampleImpl::Foo 地址）
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], IExample_Foo_fake)
        ├─ 写 JMP 到 ExampleImpl::Foo 函数头
        ├─ 建 trampoline
        └─ addrTable[i] 改写为 trampoline 地址
    → DetourTransactionCommit()
    → IExample_Foo_real = addrTable[i]  ← 在此被赋值（trampoline 地址）
```

---

## 6. 与其他安装宏的对比

| 特性 | `BY_VTABLE` | `BY_ADDRESS` | `BY_NAME` |
|---|---|---|---|
| 目标类型 | C++ 虚函数 / COM 接口方法 | 普通函数（有符号） | DLL 导出函数 |
| 原函数定位方式 | vtable 槽读取（运行期） | 编译期符号地址 | `GetProcAddress`（运行期） |
| 需要接口实例 | 是 | 否 | 否 |
| 需要导出名 | 否 | 否 | 是 |
| fake 签名特殊性 | 第一参数必须是 `void* thisptr` | 与原函数相同 | 与原函数相同 |
| 地址确定时机 | 宏展开时（`ByVTable` 立即执行） | 宏展开时 | `SetupHooks()` 时 |
| 调用 real 时的注意 | 需要手动 cast 回正确 ABI | 直接调用 | 直接调用 |

---

## 7. fake 函数签名与 real 的调用约定

由于 vtable 槽存储的是裸函数指针（非成员函数指针），fake 必须使用 `void* thisptr` 显式接收 `this`：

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

**ABI 注意事项**：

| 平台 | 成员函数调用约定 | thisptr 传递方式 |
|---|---|---|
| x64 Windows | `__fastcall`（统一约定） | 第一个寄存器参数 `RCX` |
| x86 Windows | `__thiscall` | `ECX` 寄存器 |
| x86 GCC/Clang | `__cdecl`（this 为第一个参数） | 栈上第一个参数 |

在 x64 平台，`void* thisptr` 作为第一个参数与原始调用约定兼容，cast 到 `int(__cdecl*)(void*)` 通常可以正常工作。

---

## 8. 注意事项

- **vtable 查找时机**：`ByVTable` 在**宏展开时立即**读取 vtable，要求此时 `inst` 指向一个已完整构造的对象（vtable 指针已设置）。
- **多继承**：若目标接口位于多继承链中，`inst` 必须是指向该接口的**正确子对象**指针，而非最派生类指针，否则 vtable 偏移可能计算错误。
- **vtable 范围**：`FakeVTable` 支持最多 512 个虚函数槽（8³），超过此限制的接口将无法使用本方法。
- **作用范围**：hook 通过 Detours 修改目标函数体，影响所有通过该 vtable 槽调用该函数的代码（不仅限于 `inst`），即影响同类型所有实例。
- **不可重用**：`SetupHooks()` 调用后 `hooks_` 被清空，同一 `DllHooks` 实例不可二次使用。

---

## 9. 相关源文件索引

| 文件 | 内容 |
|---|---|
| `hooking/hooking_core.h` | `HOOK_WRAPPER_BY_VTABLE` 宏定义（第 135-140 行）；`FakeVTable` 类（第 200-227 行）；`ByVTable` 模板（第 285-292 行） |
| `hooking/hooking_core.cc` | `FakeVTable::Get()`（第 13-16 行）；`ByDirectAddress`（第 22-26 行）；`RunDetourTransaction`（第 188-229 行） |
| `hooking/samples/hooking_sample.cc` | `IExample`、`ExampleImpl`、`IExample_Foo_fake`、`TestHookByVTable` 完整示例 |
| `hooking/tests/hooking_test.cpp` | 以子进程驱动 sample 的集成测试 |
