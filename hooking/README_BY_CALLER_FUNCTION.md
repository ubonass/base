# hooking 模块

本文档说明 `HOOK_WRAPPER_BY_CALLER_FUNCTION` 的完整执行流程，重点阐明通过反汇编 caller 函数来定位目标函数地址的机制，以及 `FN_NAME_real` 在何处、由谁赋值。

---

## 1. 宏体系总览

`hooking_core.h` 提供三组功能互补的宏。

### 1.1 Wrapper 定义宏

| 宏 | 适用场景 | 展开内容 |
|---|---|---|
| `DEF_WRAPPER(RET, FN, ...)` | 仅在 `.cc` 内使用，无需跨文件共享 | 类型别名 + `FN_real` 变量定义 + `FN_fake` 函数头 |
| `DECL_WRAPPER(RET, FN, ...)` | 放在头文件，供多个 `.cc` 使用 | `extern FN_real` 声明 + `FN_fake` 声明（无定义） |
| `IMPL_WRAPPER(RET, FN, ...)` | 与 `DECL_WRAPPER` 配对，放在 `.cc` | `FN_real` 变量定义 + `FN_fake` 函数头 |

以 `DEF_WRAPPER(int, CalleeForCaller, int x)` 为例，预处理后等价于：

```cpp
// ① 函数指针类型别名
typedef int(__CALLCONV* CalleeForCaller_ptr)(int x);

// ② 存储原始函数地址的变量（初始为 nullptr，由框架在安装时填入）
CalleeForCaller_ptr CalleeForCaller_real;

// ③ fake 函数定义头，后跟 { ... } 为拦截逻辑
int __CALLCONV CalleeForCaller_fake(int x)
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

## 2. `HOOK_WRAPPER_BY_CALLER_FUNCTION` 适用场景

**适用场景**：目标函数（callee）**无法直接寻址**——没有导出名、没有导出序号、也不能直接获取其符号地址——但有另一个**可访问的 caller 函数**会调用它。此时通过反汇编 caller 的机器码，定位第一条 CALL/JMP 指令，提取绝对跳转目标地址来找到 callee。

**典型场景**：

- 系统 DLL 内部的非导出辅助函数，被某个可访问的导出函数调用
- 第三方库内部私有函数，通过其上层 wrapper 函数间接定位

**典型代码**：

```cpp
// callee：目标函数，不可直接寻址
int CalleeForCaller(int x) { return x + 7; }

DEF_WRAPPER(int, CalleeForCaller, int x) {
  base::logInfo("CalleeForCaller_fake called with {}", x);
  if (CalleeForCaller_real) return CalleeForCaller_real(x);
  return 0;
}

// caller：可访问的函数，其代码中包含对 callee 的 CALL 指令
int CallerFunctionForFinder() {
  return CalleeForCaller(10);
}

// 使用方式
hooking::DllHooks hooks;
auto callerFinder = hooking::ByDirectAddress(
    (void*)CallerFunctionForFinder, "CallerFunctionForFinder");
HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks, std::move(callerFinder), CalleeForCaller);
hooks.SetupHooks();
```

---

## 3. `HOOK_WRAPPER_BY_CALLER_FUNCTION` 完整执行流程

以 `HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks, callerFinder, CalleeForCaller)` 为例逐步追踪。

### 第一步：宏展开（编译期）

`hooking_core.h:124-129`

```cpp
HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks, callerFinder, CalleeForCaller)
// ↓ 展开
hooks.AddFunction(
    hooking::ByCallerFunction(callerFinder, "CalleeForCaller"),                // 描述"从 caller 中找 callee"
    hooking::ByDirectAddress((hooking::FuncPtr)CalleeForCaller_fake,
                             "CalleeForCaller_fake"),                          // fake 地址
    (hooking::FuncPtr*)(&CalleeForCaller_real)                                 // 回写目标
);
```

> **此时不执行任何反汇编**，仅构造描述对象，将 `callerFinder` 和 callee 名称存入新的 `FunctionFinder`。

---

### 第二步：`ByCallerFunction` —— 构造复合 FunctionFinder

`hooking_core.cc:58-66`

```cpp
FunctionFinder ByCallerFunction(FunctionFinder callerFunction,
                                const char* funcName) {
  FunctionFinder finder(std::move(callerFunction));  // 复制 caller 的所有字段
  finder.caller_method_ = finder.method_;            // 保存 caller 的查找方式
  finder.caller_func_name_ = finder.func_name_;      // 保存 caller 的名称
  finder.method_ = FunctionFinder::MethodType::kCallerFunction;  // 改为 callerFunction 模式
  finder.func_name_ = funcName;                      // 改为 callee 名称
  return finder;
}
```

创建的 `FunctionFinder` 对象的关键字段：

| 字段 | 值 | 含义 |
|---|---|---|
| `method_` | `kCallerFunction` | 标识此对象用反汇编方式查找 |
| `func_name_` | `"CalleeForCaller"` | callee 名称（用于日志） |
| `caller_method_` | `kDirectAddress`（来自 callerFinder） | caller 的查找方式 |
| `caller_func_name_` | `"CallerFunctionForFinder"` | caller 名称 |
| `func_addr_` | `CallerFunctionForFinder` 地址 | caller 的地址（来自 callerFinder） |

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
| `original_function_` | 复合 `FunctionFinder`（`kCallerFunction`，持有 caller 信息） |
| `hook_function_` | `FunctionFinder`（`kDirectAddress`，持有 `CalleeForCaller_fake` 地址） |
| `new_real_func_ptr_` | `&CalleeForCaller_real` |

---

### 第四步：`SetupHooks()` —— 触发安装

`hooking_core.cc:179-186`

```cpp
bool DllHooks::SetupHooks() {
    auto result = RunDetourTransaction();
    hooks_.clear();
    return result;
}
```

---

### 第五步：`RunDetourTransaction` —— 反汇编定位 callee 地址

`hooking_core.cc:188-200`

```cpp
std::vector<void*> addrTable(hooks_.size());
for (size_t i = 0; i < hooks_.size(); ++i) {
    addrTable[i] = hooks_[i].original_function_.GetFunctionAddress();
    // ↑ 进入 kCallerFunction 分支，执行反汇编
}
```

`GetFunctionAddress()` 进入 `kCallerFunction` 分支（`hooking_core.cc:112-164`），分为两个子步骤：

#### 子步骤 5.1：解析 caller 地址

```cpp
auto callerAddress =
    (BYTE*)GetFunctionAddress(caller_method_, caller_func_name_);
// caller_method_ = kDirectAddress → 直接返回 func_addr_
// callerAddress = CallerFunctionForFinder 的机器码起始地址
```

#### 子步骤 5.2：反汇编扫描，定位第一条 CALL/JMP 指令

```cpp
const size_t kMaxDist = 1024;   // 最多扫描 1024 字节

ZyanU64 runtime_address = (ZyanU64)callerAddress;
ZyanUSize offset = 0;
ZydisDisassembledInstruction instruction;

while (ZYAN_SUCCESS(ZydisDisassembleIntel(
           kMachineMode,          // x64 或 x86
           runtime_address,
           callerAddress + offset,
           32,                    // 最大指令长度
           &instruction))) {
    // 遇到 RET 则失败（callee 未在函数内找到）
    if (instruction.info.mnemonic == ZYDIS_MNEMONIC_RET) return nullptr;

    // 遇到 CALL → 提取目标地址
    if (instruction.info.mnemonic == ZYDIS_MNEMONIC_CALL) {
        ZyanU64 functionAddress;
        ZydisCalcAbsoluteAddress(
            &instruction.info,
            &instruction.operands[0],
            instruction.runtime_address,
            &functionAddress);
        return (void*)functionAddress;   // callee 地址
    }

    // 遇到 JMP → 同样提取目标地址（处理 thunk 情形）
    if (instruction.info.mnemonic == ZYDIS_MNEMONIC_JMP) {
        ZyanU64 functionAddress;
        ZydisCalcAbsoluteAddress(...);
        return (void*)functionAddress;
    }

    offset += instruction.info.length;
    runtime_address += instruction.info.length;
    if (offset > kMaxDist) break;   // 超过 1024 字节则放弃
}
```

**反汇编示意图（x64）**：

```
CallerFunctionForFinder 机器码：
  地址 0x1000:  push rbp
  地址 0x1001:  mov rbp, rsp
  地址 0x1004:  mov ecx, 0Ah         ; 参数 10
  地址 0x1009:  call 0x2000          ; ← 第一条 CALL，目标 = CalleeForCaller
  地址 0x100E:  pop rbp
  地址 0x100F:  ret

ZydisCalcAbsoluteAddress 计算：
  call rel32 = E8 xx xx xx xx
  target = 0x100E + sign_extend(rel32) = 0x2000
```

`addrTable[i]` 此时存放的是 **`CalleeForCaller` 函数在内存中的真实地址（0x2000）**。

---

### 第六步：Detours 事务 —— 安装 trampoline

`hooking_core.cc:201-220`

```
DetourTransactionBegin()
  │
  ├─ DetourAttach(&addrTable[i], CalleeForCaller_fake)
  │     │
  │     │  Detours 内部做的事：
  │     │  1. 把 CalleeForCaller 函数头几条指令复制到 trampoline 缓冲区
  │     │  2. 在 CalleeForCaller 函数头写入  JMP → CalleeForCaller_fake
  │     │  3. trampoline 末尾追加  JMP → CalleeForCaller+N
  │     │  4. 将 addrTable[i] 改写为 trampoline 地址
  │     │
  │     └─ addrTable[i] 现在 = trampoline 地址
  │
DetourTransactionCommit()
```

---

### 第七步：`CalleeForCaller_real` 赋值 ← 关键点

`hooking_core.cc:224-228`

```cpp
for (size_t i = 0; i < hooks_.size(); ++i) {
    if (hooks_[i].new_real_func_ptr_ != nullptr) {
        *hooks_[i].new_real_func_ptr_ = addrTable[i];
    }
}
```

- `hooks_[i].new_real_func_ptr_` = `&CalleeForCaller_real`
- `addrTable[i]` = trampoline 地址
- `*(&CalleeForCaller_real) = trampoline地址` ⟹ **`CalleeForCaller_real` 被赋值为 trampoline 地址**

---

## 4. 安装后内存布局

```
调用方（CallerFunctionForFinder）
  │
  └─→  CALL CalleeForCaller  ←── CalleeForCaller 函数头已被改写为 JMP
              │
              ↓  (JMP CalleeForCaller_fake)
       CalleeForCaller_fake()             ← DEF_WRAPPER 定义的拦截函数
              │  用户逻辑（记录日志等）
              │
              └─→  CalleeForCaller_real(x) ← CalleeForCaller_real = trampoline 地址
                         │
                         │  执行被复制的原始头部指令
                         │
                         └─→  JMP CalleeForCaller+N  ← 跳回原函数剩余部分
                                    │
                                    ↓
                            CalleeForCaller 真正的逻辑（return x + 7）
```

---

## 5. 数据流时序总结

```
编译期
  DEF_WRAPPER(int, CalleeForCaller, int x)
    → 生成 CalleeForCaller_ptr CalleeForCaller_real;（初始值 = nullptr）
    → 生成 CalleeForCaller_fake(int x) { ... }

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
    → GetFunctionAddress(kDirectAddress) → CallerFunctionForFinder 地址  ← 先找 caller
    → ZydisDisassembleIntel(callerAddr ...)                               ← 反汇编 caller
    → 发现 CALL 指令 → ZydisCalcAbsoluteAddress → CalleeForCaller 地址   ← 提取 callee 地址
    → addrTable[i] = CalleeForCaller 地址
    → DetourTransactionBegin()
    → DetourAttach(&addrTable[i], CalleeForCaller_fake)
        ├─ 写 JMP 到 CalleeForCaller 函数头
        ├─ 建 trampoline
        └─ addrTable[i] 改写为 trampoline 地址
    → DetourTransactionCommit()
    → CalleeForCaller_real = addrTable[i]  ← 在此被赋值（trampoline 地址）
```

---

## 6. 与其他安装宏的对比

| 特性 | `BY_CALLER_FUNCTION` | `BY_ADDRESS` | `BY_NAME` |
|---|---|---|---|
| 原函数是否需要导出 | 否 | 否 | 是 |
| 是否需要直接符号 | 否（通过 caller 间接定位） | 是 | 否 |
| 地址解析方式 | 反汇编 caller 找 CALL/JMP | 直接符号地址 | `GetProcAddress` |
| 依赖工具 | Zydis 反汇编库 | 无 | Windows API |
| 编译器优化风险 | 高（内联/尾调用优化影响结果） | 中（内联风险） | 低 |
| 地址确定时机 | `SetupHooks()` 时（反汇编） | 宏展开时 | `SetupHooks()` 时 |

---

## 7. CallerFinder 可以是任意 FunctionFinder

`CallerFinder` 参数本身就是一个 `FunctionFinder`，可以用任意查找方式构建：

```cpp
// 方式一：caller 地址已知（最常用）
auto callerFinder = hooking::ByDirectAddress(
    (void*)CallerFunctionForFinder, "CallerFunctionForFinder");

// 方式二：caller 是某模块的导出函数
auto callerFinder = hooking::ByExportName("some.dll", "ExportedCaller");

// 方式三：caller 通过序号导出
auto callerFinder = hooking::ByExportOrdinal("some.dll", 42, "Caller42");

// 传入宏时移动语义
HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks, std::move(callerFinder), TargetCallee);
```

---

## 8. 注意事项

- **编译器优化**：若编译器将 callee 内联到 caller 中，则 caller 中不存在独立的 CALL 指令，反汇编将在遇到 `RET` 前失败。可对 caller 和 callee 同时添加 `__declspec(noinline)` 防止内联。
- **扫描范围限制**：反汇编最多扫描 1024 字节（`kMaxDist`）。若 caller 函数在 CALL 指令之前有超过 1024 字节的代码，定位将失败。
- **第一条 CALL/JMP**：框架仅提取 caller 中遇到的**第一条** CALL 或 JMP 指令目标。若 caller 函数体中在目标 callee 之前还有其他 CALL，会定位到错误的函数。
- **尾调用（JMP 形式的 CALL）**：框架也处理 JMP 指令，以支持编译器将尾递归调用优化为 JMP 的情形。
- **作用范围**：hook 仅影响当前进程。
- **不可重用**：`SetupHooks()` 调用后 `hooks_` 被清空，同一 `DllHooks` 实例不可二次使用。

---

## 9. 相关源文件索引

| 文件 | 内容 |
|---|---|
| `hooking/hooking_core.h` | `HOOK_WRAPPER_BY_CALLER_FUNCTION` 宏定义（第 124-129 行） |
| `hooking/hooking_core.cc` | `ByCallerFunction`（第 58-66 行）、`kCallerFunction` 分支（第 112-164 行） |
| `hooking/samples/hooking_sample.cc` | `CalleeForCaller`、`CallerFunctionForFinder`、`TestHookByCallerFunction` 完整示例 |
| `hooking/tests/hooking_test.cpp` | 以子进程驱动 sample 的集成测试 |
