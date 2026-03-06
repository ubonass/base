#ifndef HOOKING_HOOKING_CORE_H
#define HOOKING_HOOKING_CORE_H

#include <windows.h>

#include <limits>
#include <string>
#include <string_view>
#include <vector>
// clang-format off
#include "base/macros.h"
// clang-format on
#include "base/checks.h"

// Declare a wrapper for functions with decorated (mangled) names
#define DECL_WRAPPER_DECORATED(RETTYPE, DECORATED_STR, FN_ALIAS, ...) \
  typedef RETTYPE(__stdcall* FN_ALIAS##_ptr)(__VA_ARGS__);            \
  extern FN_ALIAS##_ptr FN_ALIAS##_real;                              \
  RETTYPE __stdcall FN_ALIAS##_fake(__VA_ARGS__);                     \
  /* Decorated name string used for GetProcAddress lookups */         \
  extern const char* FN_ALIAS##_decorated;

// Implement the wrapper (definition) for decorated name
#define IMPL_WRAPPER_DECORATED(RETTYPE, DECORATED_STR, FN_ALIAS, ...) \
  FN_ALIAS##_ptr FN_ALIAS##_real = nullptr;                           \
  const char* FN_ALIAS##_decorated = DECORATED_STR;                   \
  RETTYPE __stdcall FN_ALIAS##_fake(__VA_ARGS__)

// Declare a wrapper (in a header file)
#define DECL_WRAPPER(RETTYPE, FN_NAME, ...)                \
  typedef RETTYPE(__CALLCONV* FN_NAME##_ptr)(__VA_ARGS__); \
  extern FN_NAME##_ptr FN_NAME##_real;                     \
  RETTYPE __CALLCONV FN_NAME##_fake(__VA_ARGS__)

// Implement a wrapper that has been declared before with DECL_WRAPPER
#define IMPL_WRAPPER(RETTYPE, FN_NAME, ...) \
  FN_NAME##_ptr FN_NAME##_real;             \
  RETTYPE __CALLCONV FN_NAME##_fake(__VA_ARGS__)

// Define a wrapper (implementation without declaration in a header file)
#define DEF_WRAPPER(RETTYPE, FN_NAME, ...)                 \
  typedef RETTYPE(__CALLCONV* FN_NAME##_ptr)(__VA_ARGS__); \
  FN_NAME##_ptr FN_NAME##_real;                            \
  RETTYPE __CALLCONV FN_NAME##_fake(__VA_ARGS__)

// Declare a wrapper (in a header file) using __fastcall calling convention
#define DECL_WRAPPER_FASTCALL(RETTYPE, FN_NAME, ...)       \
  typedef RETTYPE(__fastcall* FN_NAME##_ptr)(__VA_ARGS__); \
  extern FN_NAME##_ptr FN_NAME##_real;                     \
  RETTYPE __fastcall FN_NAME##_fake(__VA_ARGS__)

// Implement a wrapper that has been declared before with DECL_WRAPPER using
// __fastcall calling convention
#define IMPL_WRAPPER_FASTCALL(RETTYPE, FN_NAME, ...) \
  FN_NAME##_ptr FN_NAME##_real;                      \
  RETTYPE __fastcall FN_NAME##_fake(__VA_ARGS__)

// Define a wrapper (implementation without declaration in a header file) using
// __fastcall calling convention
#define DEF_WRAPPER_FASTCALL(RETTYPE, FN_NAME, ...)        \
  typedef RETTYPE(__fastcall* FN_NAME##_ptr)(__VA_ARGS__); \
  FN_NAME##_ptr FN_NAME##_real;                            \
  RETTYPE __fastcall FN_NAME##_fake(__VA_ARGS__)

// Define a stub (a function imported from a dll that is dereferenced once the
// library is actually loaded)
#define DEF_STUB(RETTYPE, FN_NAME, ...)                                       \
  typedef RETTYPE(__CALLCONV* FN_NAME##_ptr)(__VA_ARGS__);                    \
  __pragma(warning(disable : 4273 4716)) __pragma(optimize("", off))          \
      RETTYPE __CALLCONV                                                      \
      FN_NAME(__VA_ARGS__) {                                                  \
    FATAL() << "Stubbed function " #FN_NAME                                   \
               " was called instead of the real function. Has STUB_FUNCTION " \
               "been called for this function?";                              \
  }                                                                           \
  __pragma(optimize("", on)) __pragma(warning(default : 4273 4716))
// Note: the fatal error also enforce the stub to contain unique instructions,
// which is needed to prevent Release x86 to merge multiple stubs together

// Hook a wrapper to the corresponding real function. The wrapper must have been
// declared before with DECL_WRAPPER or DEF_WRAPPER. This macro should be used
// to hook directly a function for which we know the address.
#define HOOK_WRAPPER_BY_ADDRESS(DllHookInst, FN_NAME)            \
  DllHookInst.AddFunction(                                       \
      hooking::ByDirectAddress((void*)FN_NAME, #FN_NAME),        \
      hooking::ByDirectAddress((hooking::FuncPtr)FN_NAME##_fake, \
                               #FN_NAME "_fake"),                \
      (hooking::FuncPtr*)(&FN_NAME##_real))

// Hook a wrapper to the corresponding real function. The wrapper must have been
// declared before with DECL_WRAPPER or DEF_WRAPPER This macro should be used to
// hook directly a function for which we know the address
#define HOOK_WRAPPER_BY_ADDRESS_PTR(DllHookInst, FN_NAME, addr)  \
  DllHookInst.AddFunction(                                       \
      hooking::ByDirectAddress((void*)addr, #FN_NAME),           \
      hooking::ByDirectAddress((hooking::FuncPtr)FN_NAME##_fake, \
                               #FN_NAME "_fake"),                \
      (hooking::FuncPtr*)(&FN_NAME##_real))

// Hook a wrapper to the corresponding real function. The wrapper must have been
// declared before with DECL_WRAPPER or DEF_WRAPPER This macro should be used to
// hook a function loaded from a module
#define HOOK_WRAPPER_BY_NAME(DllHookInst, hModuleOrModuleName, FN_NAME) \
  DllHookInst.AddFunction(                                              \
      hooking::ByExportName(hModuleOrModuleName, #FN_NAME),             \
      hooking::ByDirectAddress((hooking::FuncPtr)FN_NAME##_fake,        \
                               #FN_NAME "_fake"),                       \
      (hooking::FuncPtr*)(&FN_NAME##_real))

// Hook a wrapper to the corresponding real function. The wrapper must have been
// declared before with DECL_WRAPPER or DEF_WRAPPER This macro should be used to
// hook a function loaded from a module that is exported only by ordinal
#define HOOK_WRAPPER_BY_ORDINAL(DllHookInst, hModuleOrModuleName, ordinal, \
                                FN_NAME)                                   \
  DllHookInst.AddFunction(                                                 \
      hooking::ByExportOrdinal(hModuleOrModuleName, ordinal, #FN_NAME),    \
      hooking::ByDirectAddress((hooking::FuncPtr)FN_NAME##_fake,           \
                               #FN_NAME "_fake"),                          \
      (hooking::FuncPtr*)(&FN_NAME##_real))

// Hook a wrapper to the corresponding real function. The wrapper must have been
// declared before with DECL_WRAPPER or DEF_WRAPPER This macro should be used to
// hook a function that is not directly accessible via export table, but is the
// first function called by another function we can access
#define HOOK_WRAPPER_BY_CALLER_FUNCTION(DllHookInst, CallerFinder, FN_NAME) \
  DllHookInst.AddFunction(                                                  \
      hooking::ByCallerFunction(CallerFinder, #FN_NAME),                    \
      hooking::ByDirectAddress((hooking::FuncPtr)FN_NAME##_fake,            \
                               #FN_NAME "_fake"),                           \
      (hooking::FuncPtr*)(&FN_NAME##_real))

// Hook a wrapper to a virtual function of an instance pointer. The wrapper must
// have been declared before with DECL_WRAPPER or DEF_WRAPPER This macro should
// be used to hook directly virtual functions of existing COM interfaces, when
// implementing a wrapper class is not possible
#define HOOK_WRAPPER_BY_VTABLE(DllHookInst, instance, function, FN_NAME) \
  DllHookInst.AddFunction(                                               \
      hooking::ByVTable(instance, function, #FN_NAME),                   \
      hooking::ByDirectAddress((hooking::FuncPtr)FN_NAME##_fake,         \
                               #FN_NAME "_fake"),                        \
      (hooking::FuncPtr*)(&FN_NAME##_real))

#define HOOK_DECORATED_FUNCTION(DllHookInst, hModuleOrModuleName,   \
                                DECORATED_NAME, ALIAS_NAME)         \
  DllHookInst.AddFunction(                                          \
      hooking::ByExportName(hModuleOrModuleName, DECORATED_NAME),   \
      hooking::ByDirectAddress((hooking::FuncPtr)ALIAS_NAME##_fake, \
                               #ALIAS_NAME "_fake"),                \
      (hooking::FuncPtr*)(&ALIAS_NAME##_real))

// Implement a stub defined with DEF_STUB.
// Use this function to access API from a system dll without having to import it
// or delay-loading it
#define STUB_FUNCTION(DllHookInst, hModuleOrModuleName, FN_NAME) \
  DllHookInst.AddFunction(                                       \
      hooking::ByDirectAddress((void*)FN_NAME, #FN_NAME),        \
      hooking::ByExportName(hModuleOrModuleName, #FN_NAME), nullptr)

namespace hooking {

// ---------------------------------------------------------------------------

namespace internal {
#define FAKE_VIRTUAL_FUNC_000(h, t, u)          \
  virtual unsigned int GetOffset##h##t##u##() { \
    return 0##h##t##u;                          \
  }

#define FAKE_VIRTUAL_FUNC_00X(h, t) \
  FAKE_VIRTUAL_FUNC_000(h, t, 0)    \
  FAKE_VIRTUAL_FUNC_000(h, t, 1)    \
  FAKE_VIRTUAL_FUNC_000(h, t, 2)    \
  FAKE_VIRTUAL_FUNC_000(h, t, 3)    \
  FAKE_VIRTUAL_FUNC_000(h, t, 4)    \
  FAKE_VIRTUAL_FUNC_000(h, t, 5)    \
  FAKE_VIRTUAL_FUNC_000(h, t, 6)    \
  FAKE_VIRTUAL_FUNC_000(h, t, 7)

#define FAKE_VIRTUAL_FUNC_0XX(h) \
  FAKE_VIRTUAL_FUNC_00X(h, 0)    \
  FAKE_VIRTUAL_FUNC_00X(h, 1)    \
  FAKE_VIRTUAL_FUNC_00X(h, 2)    \
  FAKE_VIRTUAL_FUNC_00X(h, 3)    \
  FAKE_VIRTUAL_FUNC_00X(h, 4)    \
  FAKE_VIRTUAL_FUNC_00X(h, 5)    \
  FAKE_VIRTUAL_FUNC_00X(h, 6)    \
  FAKE_VIRTUAL_FUNC_00X(h, 7)

#define FAKE_VIRTUAL_FUNC_XXX \
  FAKE_VIRTUAL_FUNC_0XX(0)    \
  FAKE_VIRTUAL_FUNC_0XX(1)    \
  FAKE_VIRTUAL_FUNC_0XX(2)    \
  FAKE_VIRTUAL_FUNC_0XX(3)    \
  FAKE_VIRTUAL_FUNC_0XX(4)    \
  FAKE_VIRTUAL_FUNC_0XX(5)    \
  FAKE_VIRTUAL_FUNC_0XX(6)    \
  FAKE_VIRTUAL_FUNC_0XX(7)

// A virtual class that contains a large number of virtual functions, each one
// of them returning their index in the vtable
class FakeVTable {
 public:
  // Get the address of the specified virtual function from the vtable of the
  // specified instance
  template <typename TInterface, typename TFunction>
  void* GetVirtualFunctionAddress(TInterface* inst, TFunction func) {
    // Reinterpret the FakeVTable as an instance of TInterface
    TInterface* interfaceThis = reinterpret_cast<TInterface*>(this);
    // Reinterpret the given function as a parameterless function returning an
    // index as uint
    typedef unsigned int (__cdecl TInterface::*GetIndex)();
    GetIndex getIndex = (GetIndex)func;
    // Call the function using the FakeVTable instance, this will use the vtable
    // of FakeVTable and return the index of func in the vtable of TInterface
    unsigned int index = (interfaceThis->*getIndex)();
    // Obtain a pointer to the vtable of the real instance and get the address
    // of the function at the computed index
    void** vtable = *(void***)inst;
    return vtable[index];
  }

  static FakeVTable& Get();

 private:
  // This can retrieve offsets of functions for vtables of size up to 8^3=512
  // entries
  FAKE_VIRTUAL_FUNC_XXX
};
}  // namespace internal

typedef void* FuncPtr;

class FunctionFinder {
 public:
  FunctionFinder(FunctionFinder&& other) noexcept = default;
  FunctionFinder& operator=(FunctionFinder&& other) noexcept = default;
  void* GetFunctionAddress() const;
  std::string_view GetFuncName() const;

 private:
  enum class MethodType {
    kDirectAddress,
    kExportName,
    kExportOrdinal,
    kCallerFunction,
  };

  FunctionFinder(MethodType method, const char* funcName);
  void* GetFunctionAddress(MethodType method,
                           const std::string& funcName) const;
  friend FunctionFinder ByDirectAddress(void* funcAddr, const char* funcName);
  friend FunctionFinder ByExportName(const char* moduleName,
                                     const char* funcName);
  friend FunctionFinder ByExportName(HMODULE hModule, const char* funcName);
  friend FunctionFinder ByExportOrdinal(const char* moduleName,
                                        unsigned int ordinal,
                                        const char* funcName);
  friend FunctionFinder ByExportOrdinal(HMODULE hModule,
                                        unsigned int ordinal,
                                        const char* funcName);
  friend FunctionFinder ByCallerFunction(FunctionFinder callerFunction,
                                         const char* funcName);

 private:
  std::string func_name_;
  void* func_addr_ = nullptr;
  std::string module_name_;
  HMODULE h_module_ = nullptr;
  unsigned int ordinal_ = std::numeric_limits<unsigned int>::max();
  MethodType method_;
  MethodType caller_method_;
  std::string caller_func_name_;
};

FunctionFinder ByDirectAddress(void* funcAddr, const char* funcName);
FunctionFinder ByExportName(const char* moduleName, const char* funcName);
FunctionFinder ByExportName(HMODULE hModule, const char* funcName);
FunctionFinder ByExportOrdinal(const char* moduleName,
                               unsigned int ordinal,
                               const char* funcName);
FunctionFinder ByExportOrdinal(HMODULE hModule,
                               unsigned int ordinal,
                               const char* funcName);
FunctionFinder ByCallerFunction(FunctionFinder callerFunction,
                                const char* funcName);
template <typename TInterface, typename TFunction>
FunctionFinder ByVTable(TInterface* instance,
                        TFunction func,
                        const char* funcName) {
  auto addr =
      internal::FakeVTable::Get().GetVirtualFunctionAddress(instance, func);
  return ByDirectAddress(addr, funcName);
}

class DllHooks {
 public:
  void AddFunction(FunctionFinder originalfunction,
                   FunctionFinder hookfunction,
                   FuncPtr* newRealFunctionPtr);
  bool SetupHooks();

 private:
  bool RunDetourTransaction();

  struct Hook {
    Hook(FunctionFinder originalFunction,
         FunctionFinder hookfunction,
         FuncPtr* newRealFuncPtr)
        : original_function_(std::move(originalFunction)),
          hook_function_(std::move(hookfunction)),
          new_real_func_ptr_(newRealFuncPtr) {}
    FunctionFinder original_function_;
    FunctionFinder hook_function_;
    FuncPtr* new_real_func_ptr_;
  };

  std::vector<Hook> hooks_;
};

}  // namespace hooking

#endif