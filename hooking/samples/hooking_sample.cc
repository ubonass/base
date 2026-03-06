#include <windows.h>

#include <chrono>
#include <iostream>

#include "base/logging.h"
#include "hooking_core.h"

namespace {

// Convert a `base::LogLevel` enum value to a human-readable string.
//
// This helper is used by `ConsoleLogger` to prefix log messages with a
// short severity label. It is intentionally simple and returns string
// literals with static storage duration.
const char* ToString(base::LogLevel level) {
  switch (level) {
    case base::LogLevel::kInfo:
      return "INFO";
    case base::LogLevel::kWarning:
      return "WARN";
    case base::LogLevel::kError:
      return "ERROR";
    default:
      return "UNKNOWN";
  }
}

// A simple log callback that writes formatted messages to stdout.
//
// Parameters:
// - `level`: severity of the message.
// - `file`: source filename (basename only), or "" if not available.
// - `line`: source line number, or 0 if not available.
// - `func`: enclosing function name, or "" if not available.
// - `message`: the log message text.
//
// This callback is registered with `base::SetLogCallback` in `main`.
void ConsoleLogger(base::LogLevel level, const char* file, int line,
                   const char* func, const char* message, bool /*flush*/) {
  if (file && file[0]) {
    std::cout << "[hook_core][" << ToString(level) << "] (" << file << ":"
              << line << " " << func << "): " << message << '\n';
  } else {
    std::cout << "[hook_core][" << ToString(level) << "] " << message << '\n';
  }
}

constexpr DWORD kSleepCapMs = 500;

// Fake implementation of `Sleep` used to demonstrate a typical wrapper.
//
// The `DEF_WRAPPER` macro expands to define two symbols used by the
// hooking framework:
// - `Sleep_real` (function pointer to the original implementation, filled
//    by the hooking runtime when the hook is attached)
// - `Sleep_fake` (this function; installed in place of the original)
//
// Behavior:
// - Clamp any requested sleep above `kSleepCapMs` down to that cap.
// - Log the interception via `LOGI`.
// - If the original `Sleep` address is available in `Sleep_real`, call it
//   with the (possibly) patched delay.
//
// Notes:
// - This demonstrates how to inspect/modify parameters before forwarding
//   to the real function. The macro-generated symbol names are relied on
//   by the `HOOK_WRAPPER_BY_*` macros elsewhere in this file.
DEF_WRAPPER(VOID, Sleep, DWORD dwMilliseconds) {
  const DWORD patchedDelay =
      (dwMilliseconds > kSleepCapMs) ? kSleepCapMs : dwMilliseconds;
  LOGI("Sleep intercepted: {} ms -> {} ms", dwMilliseconds, patchedDelay);

  if (Sleep_real != nullptr) {
    Sleep_real(patchedDelay);
  }
}

// --- Helpers and targets used by the various tests ---

// A trivial target function used to demonstrate hooking by direct address.
// Returns `x + 100` so callers can differentiate between real and fake
// behavior by observing the return value.
int TargetFuncAddr(int x) {
  return x + 100;
}

// Fake wrapper for `TargetFuncAddr` used by `TestHookByAddress*` tests.
// Logs calls and forwards to `TargetFuncAddr_real` if available.
DEF_WRAPPER(int, TargetFuncAddr, int x) {
  LOGI("TargetFuncAddr_fake called with {}", x);
  if (TargetFuncAddr_real) {
    return TargetFuncAddr_real(x);
  }
  return 0;
}

// A small helper function used to demonstrate the "ByCallerFunction"
// mode: `CallerFunctionForFinder` calls this function and the framework
// locates it by inspecting the caller code.
int CalleeForCaller(int x) {
  return x + 7;
}

// Fake wrapper for `CalleeForCaller`. Demonstrates forwarding semantics and
// basic logging inside a fake implementation.
DEF_WRAPPER(int, CalleeForCaller, int x) {
  LOGI("CalleeForCaller_fake called with {}", x);
  if (CalleeForCaller_real) {
    return CalleeForCaller_real(x);
  }
  return 0;
}

// Minimal interface used to demonstrate `HOOK_WRAPPER_BY_VTABLE`. The
// interface has a single virtual `Foo` method so we can locate the vtable
// entry and replace it with a fake implementation at runtime.
struct IExample {
  virtual int Foo() = 0;
  virtual ~IExample() = default;
};

// Concrete implementation of `IExample` used as the runtime instance whose
// vtable will be inspected and hooked in `TestHookByVTable`.
struct ExampleImpl : IExample {
  int Foo() override { return 12345; }
} example_impl;

// Fake implementation for the `IExample::Foo` virtual function.
//
// Notes on the signature:
// - The wrapper uses `void* thisptr` so the fake can be attached to a raw
//   vtable entry (which is a plain function pointer) instead of a C++ member
//   function pointer. The macro `HOOK_WRAPPER_BY_VTABLE` expects the fake to
//   be a direct addressable function.
// - Calling through `IExample_Foo_real` requires casting the stored pointer
//   back to a compatible function signature. This cast is platform-dependent
//   and assumes the target ABI uses a single `this` pointer parameter.
DEF_WRAPPER(int, IExample_Foo, void* thisptr) {
  LOGI("IExample_Foo_fake called");
  if (IExample_Foo_real) {
    // Call through the real function pointer by casting it to the expected
    // signature. This is best-effort and platform-dependent.
    auto real_fn = reinterpret_cast<int(__cdecl*)(void*)>(IExample_Foo_real);
    return real_fn(thisptr);
  }
  return 0;
}

// --- Test functions, one per API ---

// Demo: Hooking by direct function address (detailed)
//
// Purpose: Replace the local function `TargetFuncAddr` with the fake
// implementation generated by `DEF_WRAPPER` (`TargetFuncAddr_fake`) so calls
// to `TargetFuncAddr` can be intercepted and inspected.
//
// Steps:
// 1) Create a `hooking::DllHooks hooks` transaction object (collects hooks
//    and installs them in a single operation).
// 2) Register the hook with `HOOK_WRAPPER_BY_ADDRESS(hooks, TargetFuncAddr)`
//    (registers by symbol/address). The runtime will store the original
//    function pointer into `TargetFuncAddr_real` when installing.
// 3) Call `hooks.SetupHooks()` to perform the actual installation (e.g.
//    create trampolines via Detours). The call returns a boolean indicating
//    success.
// 4) Call `TargetFuncAddr(1)` to verify behavior. If the hook was installed
//    the call enters `TargetFuncAddr_fake`, which logs the call and forwards
//    to `TargetFuncAddr_real` when available.
//
// Observable logs when successful:
// - `[hook_core][INFO] TestHookByAddress: SetupHooks -> true`
// - `[hook_core][INFO] TargetFuncAddr_fake called with 1`
// - `[hook_core][INFO] TargetFuncAddr(1) -> 101`
//
// Return value: the function returns the result of `SetupHooks()` (`ok`).
// `main` maps this boolean into the process exit code (0 = success, 1 =
// failure).
//
// Notes / limitations:
// - If the target function is inlined or removed by the compiler there may
//   be no separate address to hook; to avoid inlining use
//   `__declspec(noinline)` on the target.
// - Hooks affect only the current process.
// - Installing hooks depends on the underlying hooking implementation
//   (e.g., Detours) and required privileges; protected functions or
//   environments may prevent successful installation.
//
// Run locally: `hook_core_sample.exe ByAddress` (exit code 0 indicates
// success).
bool TestHookByAddress() {
  hooking::DllHooks hooks;
  HOOK_WRAPPER_BY_ADDRESS(hooks, TargetFuncAddr);
  bool ok = hooks.SetupHooks();
  LOGI("TestHookByAddress: SetupHooks -> {}", ok);
  int r = TargetFuncAddr(1);
  LOGI("TargetFuncAddr(1) -> {}", r);
  return ok;
}

// Demo: Hooking by explicit address pointer (detailed)
//
// Purpose: Register a hook by supplying an explicit pointer/address value
// (for example, an address stored in a variable or a function pointer).
// This is useful when the hook target isn't known as a direct symbol at
// compile time or when you want to pass an address discovered at runtime.
//
// Steps:
// 1) Create `hooking::DllHooks hooks`.
// 2) Register the hook with `HOOK_WRAPPER_BY_ADDRESS_PTR(hooks,
//    TargetFuncAddr, &TargetFuncAddr)` where the third parameter is the
//    address to hook.
// 3) Call `hooks.SetupHooks()` to perform installation; it returns a
//    boolean success value.
// 4) Call `TargetFuncAddr(2)` to verify: on success the call will enter
//    `TargetFuncAddr_fake` and be forwarded to `TargetFuncAddr_real`.
//
// Observable logs when successful:
// - `[hook_core][INFO] TestHookByAddressPtr: SetupHooks -> true`
// - `[hook_core][INFO] TargetFuncAddr_fake called with 2`
// - `[hook_core][INFO] TargetFuncAddr(2) -> 102`
//
// Return value: returns the boolean result of `SetupHooks()`.
//
// Notes:
// - Useful for dynamic scenarios where the hook target address is known
//   only at runtime.
// - Same limitations apply as other address-based hooks (inlining,
//   process-local effect, required privileges).
//
// Run locally: `hook_core_sample.exe ByAddressPtr` (exit code 0 indicates
// success).
bool TestHookByAddressPtr() {
  hooking::DllHooks hooks;
  HOOK_WRAPPER_BY_ADDRESS_PTR(hooks, TargetFuncAddr, &TargetFuncAddr);
  bool ok = hooks.SetupHooks();
  LOGI("TestHookByAddressPtr: SetupHooks -> {}", ok);
  int r = TargetFuncAddr(2);
  LOGI("TargetFuncAddr(2) -> {}", r);
  return ok;
}

// Demo: Hooking an exported function by name (detailed)
//
// Purpose: Resolve and replace an exported function at runtime using the
// module export name. In this example we attempt to replace `Sleep` in
// `kernel32.dll` with the local `Sleep_fake` implementation, storing the
// original function pointer into `Sleep_real`.
//
// Steps:
// 1) Create a `hooking::DllHooks hooks` transaction object.
// 2) Register a hook with `HOOK_WRAPPER_BY_NAME(hooks, "kernel32.dll", Sleep)`.
//    The macro captures the target module and export name; the runtime will
//    resolve the address at install time (e.g. via `GetModuleHandle` +
//    `GetProcAddress` or equivalent).
// 3) Call `hooks.SetupHooks()` to perform the installation and obtain a
//    boolean success result.
// 4) Call `::Sleep(10)` to verify behavior. If the hook is active, the call
//    will enter `Sleep_fake`, which logs the interception and forwards to
//    `Sleep_real` when appropriate.
//
// Observable logs when successful:
// - `[hook_core][INFO] TestHookByName(Sleep): SetupHooks -> true`
// - `[hook_core][INFO] Sleep intercepted: 10 ms -> 10 ms`
//
// Notes:
// - The target module must be loaded (`kernel32.dll` is normally loaded).
//   If the module is not present or the export name does not match, the
//   resolution will fail.
// - Name-based hooks are convenient for cross-module API hooking but still
//   depend on export availability and system privileges (protected system
//   DLLs may not be hookable).
// - This hook affects all `Sleep` calls in the current process.
//
// Run locally: `hook_core_sample.exe ByName` (exit code 0 indicates
// `SetupHooks()` succeeded).
bool TestHookByName() {
  hooking::DllHooks hooks;
  HOOK_WRAPPER_BY_NAME(hooks, "kernel32.dll", Sleep);
  bool ok = hooks.SetupHooks();
  LOGI("TestHookByName(Sleep): SetupHooks -> {}", ok);
  ::Sleep(10);
  return ok;
}

// Test hooking by export ordinal. Ordinal-based hooks are fragile across OS
// versions and are included here only to illustrate the API; the example
// ordinal is intentionally a placeholder and will likely fail on real
// systems.
// Demo: Hooking an exported function by ordinal (detailed)
//
// Purpose: Illustrate the API for hooking a module export identified by an
// ordinal instead of a name. Ordinal-based resolution is platform and
// version dependent and therefore fragile; this function demonstrates the
// call pattern but uses a placeholder ordinal.
//
// Steps:
// 1) Create `hooking::DllHooks hooks`.
// 2) Use `HOOK_WRAPPER_BY_ORDINAL(hooks, "kernel32.dll", kOrdinal, Sleep)`
//    where `kOrdinal` is the desired export ordinal.
// 3) Call `hooks.SetupHooks()` to attempt installation.
//
// Observable behavior:
// - If the ordinal resolves, installation may succeed and the target will
//   be hooked like a name-based hook.
// - If the ordinal does not exist in the target module/version, the
//   resolution will fail and `SetupHooks()` will return false.
//
// Notes:
// - Ordinal values vary between OS versions and compiler/linker settings.
//   Use this mode only when you have a stable, documented ordinal to target.
// - Prefer name-based hooks where possible because they are more stable.
//
// Run locally: `hook_core_sample.exe ByOrdinal` (exit code 0 indicates
// success).
bool TestHookByOrdinal() {
  // Attempt to hook an export by ordinal from kernel32. Ordinals vary by
  // platform/version; this test demonstrates the API call but may fail at
  // runtime depending on the chosen ordinal.
  hooking::DllHooks hooks;
  // dumpbin /exports "$env:WINDIR\System32\kernel32.dll"
  // ordinal hint RVA      name
  // 123    7 0001A2BC CreateFileA
  constexpr unsigned int kOrdinal = 1;  // likely invalid, kept as example
  HOOK_WRAPPER_BY_ORDINAL(hooks, "kernel32.dll", kOrdinal, Sleep);
  bool ok = hooks.SetupHooks();
  LOGI("TestHookByOrdinal: SetupHooks -> {}", ok);
  return ok;
}

// A small wrapper that calls `CalleeForCaller`. This function's body is
// scanned by `FunctionFinder::FromCallerFunction` (used indirectly by the
// macro `HOOK_WRAPPER_BY_CALLER_FUNCTION`) to locate the callee's
// instruction that performs the CALL and thus determine the callee's
// runtime address.
int CallerFunctionForFinder() {
  return CalleeForCaller(10);
}

// Demo: Hooking a callee by inspecting a caller function (detailed)
//
// Purpose: Locate and hook a function that is not directly exported or
// easily addressable by inspecting the machine code of a known caller
// function. This uses the `FunctionFinder` concept to find the CALL
// instruction inside the caller and extract the callee address.
//
// Steps:
// 1) Create `hooking::DllHooks hooks`.
// 2) Build a `FunctionFinder` that points to the caller function
//    (`CallerFunctionForFinder`) using `ByDirectAddress`.
// 3) Register the hook with `HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks,
//    std::move(callerFinder), CalleeForCaller)`. The macro will instruct
//    the finder to disassemble the caller and locate the callee address.
// 4) Call `hooks.SetupHooks()` to install the fake for the discovered
//    callee. Verify by invoking `CallerFunctionForFinder()` which calls the
//    (now-hooked) callee.
//
// Observable logs when successful:
// - `[hook_core][INFO] TestHookByCallerFunction: SetupHooks -> true`
// - `[hook_core][INFO] CalleeForCaller_fake called with <n>` (from the fake)
// - `[hook_core][INFO] CallerFunctionForFinder() -> <value>`
//
// Notes:
// - This technique relies on the ability to disassemble the caller and on
//   stable call sites; compiler optimizations can change code layout and
//   break heuristics.
// - Use this when the callee cannot be resolved by name/address but a
//   caller reliably performs the call.
//
// Run locally: `hook_core_sample.exe ByCallerFunction` (exit code 0 indicates
// success).
bool TestHookByCallerFunction() {
  hooking::DllHooks hooks;
  // Build a FunctionFinder that points to the caller; the macro will ask
  // the FunctionFinder to find the function called by that caller.
  auto callerFinder = hooking::ByDirectAddress((void*)CallerFunctionForFinder,
                                               "CallerFunctionForFinder");
  HOOK_WRAPPER_BY_CALLER_FUNCTION(hooks, std::move(callerFinder),
                                  CalleeForCaller);
  bool ok = hooks.SetupHooks();
  LOGI("TestHookByCallerFunction: SetupHooks -> {}", ok);
  int r = CallerFunctionForFinder();
  LOGI("CallerFunctionForFinder() -> {}", r);
  return ok;
}

// Demo: Hooking a virtual function via vtable replacement (detailed)
//
// Purpose: Replace a virtual function entry in an object's vtable so that
// method calls on that object route through a fake implementation. This is
// useful for intercepting C++ virtual calls without modifying callers.
//
// Steps:
// 1) Create `hooking::DllHooks hooks`.
// 2) Provide an instance `inst` whose vtable will be inspected (here
//    `example_impl`).
// 3) Register the hook with `HOOK_WRAPPER_BY_VTABLE(hooks, inst,
//    &IExample::Foo, IExample_Foo)` which locates the vtable slot for
//    `Foo` and installs `IExample_Foo` as the fake function.
// 4) Call `hooks.SetupHooks()` to perform the replacement and then call
//    `inst->Foo()` to verify the fake was invoked.
//
// Observable logs when successful:
// - `[hook_core][INFO] TestHookByVTable: SetupHooks -> true`
// - `[hook_core][INFO] IExample_Foo_fake called`
// - `[hook_core][INFO] inst->Foo() -> <value>`
//
// Notes:
// - The fake uses a non-member signature (`void* thisptr`) to be
//   attachable directly to the raw vtable function pointer. Calling the
//   real function requires a cast back to the expected ABI.
// - This technique changes behavior for all calls that dispatch through
//   that vtable slot for the given object type.
//
// Run locally: `hook_core_sample.exe ByVTable` (exit code 0 indicates success).
bool TestHookByVTable() {
  hooking::DllHooks hooks;
  IExample* inst = &example_impl;
  HOOK_WRAPPER_BY_VTABLE(hooks, inst, &IExample::Foo, IExample_Foo);
  bool ok = hooks.SetupHooks();
  LOGI("TestHookByVTable: SetupHooks -> {}", ok);
  int r = inst->Foo();
  LOGI("inst->Foo() -> {}", r);
  return ok;
}

// Demo: Hooking by decorated (mangled) symbol name (detailed)
//
// Purpose: Replace a function identified by its compiler-decorated/mangled
// name. Decorated names include signature information and are compiler
// specific; use this mode when the unmangled name is not sufficient.
//
// Steps:
// 1) Create `hooking::DllHooks hooks`.
// 2) Provide the exact decorated symbol name (mangled) as present in the
//    target module's export table.
// 3) Register the hook with `HOOK_DECORATED_FUNCTION(hooks, module,
//    decorated, TargetFuncAddr)` and call `hooks.SetupHooks()`.
//
// Notes:
// - Decorated names vary by compiler, CRT, and build settings. This example
//   uses a placeholder and will likely fail unless replaced with a real
//   decorated symbol from the target.
// - Prefer name-based or ordinal-based hooks when possible; decorated-name
//   hooks are niche and brittle.
//
// Run locally: `hook_core_sample.exe Decorated` (exit code 0 indicates
// success).
bool TestHookDecoratedFunction() {
  // Demonstration-only: to use HOOK_DECORATED_FUNCTION you need the exact
  // decorated symbol name as exported by the target module. This example
  // shows the call pattern but uses a placeholder decorated name; it will
  // most likely fail at runtime unless replaced with a correct symbol.
  hooking::DllHooks hooks;
  const char* decorated = "?Placeholder@Decorated@@YA?AV1@XZ";  // example
  HOOK_DECORATED_FUNCTION(hooks, "kernel32.dll", decorated, TargetFuncAddr);
  bool ok = hooks.SetupHooks();
  LOGI("TestHookDecoratedFunction: SetupHooks -> {}", ok);
  return ok;
}

// Demo: Using `STUB_FUNCTION` to map a local symbol to a DLL export (detailed)
//
// Purpose: Create a local stub that maps to a named export in a DLL. This
// allows calling an external API without linking against it at compile
// time, which can be useful for late binding or optional imports.
//
// Steps:
// 1) Create `hooking::DllHooks hooks`.
// 2) Register the stub with `STUB_FUNCTION(hooks, "kernel32.dll",
//    GetTickCount)` which prepares a local symbol to call the external
//    export.
// 3) Call `hooks.SetupHooks()` to resolve and bind the stub.
// 4) Call the API (here `::GetTickCount()`) and observe behavior/logs.
//
// Observable logs when successful:
// - `[hook_core][INFO] TestStubFunction(GetTickCount): SetupHooks -> true`
// - `[hook_core][INFO] GetTickCount() -> <value>`
//
// Notes:
// - STUB_FUNCTION is a convenience for late-bound calls; if the export is
//   not present the setup will fail but calls can be guarded.
// - This technique is safe for optional dependencies or to avoid linking
//   heavy libraries into the binary.
//
// Run locally: `hook_core_sample.exe Stub` (exit code 0 indicates success).
bool TestStubFunction() {
  hooking::DllHooks hooks;
  // Use a well-known API name as stub target; this maps a direct address to
  // the named export. It is safe to call even if the stub setup fails.
  STUB_FUNCTION(hooks, "kernel32.dll", GetTickCount);
  bool ok = hooks.SetupHooks();
  LOGI("TestStubFunction(GetTickCount): SetupHooks -> {}", ok);
  DWORD t = ::GetTickCount();
  LOGI("GetTickCount() -> {}", t);
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  base::SetLogCallback(&ConsoleLogger);

  // If an argument is provided, run the corresponding single test and return
  // success/failure via exit code. This makes the binary easy to drive from
  // external test runners such as Google Test.
  if (argc > 1) {
    std::string cmd = argv[1];
    bool ok = false;
    if (cmd == "ByAddress") {
      ok = TestHookByAddress();
    } else if (cmd == "ByAddressPtr") {
      ok = TestHookByAddressPtr();
    } else if (cmd == "ByName") {
      ok = TestHookByName();
    } else if (cmd == "ByOrdinal") {
      ok = TestHookByOrdinal();
    } else if (cmd == "ByCallerFunction") {
      ok = TestHookByCallerFunction();
    } else if (cmd == "ByVTable") {
      ok = TestHookByVTable();
    } else if (cmd == "Decorated") {
      ok = TestHookDecoratedFunction();
    } else if (cmd == "Stub") {
      ok = TestStubFunction();
    } else {
      std::cerr << "Unknown test name: " << cmd << std::endl;
      return 2;
    }
    return ok ? 0 : 1;
  }

  // Default behavior: run a short demo of Sleep hooking (same as before).
  hooking::DllHooks hooks;
  HOOK_WRAPPER_BY_NAME(hooks, "kernel32.dll", Sleep);

  if (!hooks.SetupHooks()) {
    std::cerr << "Failed to set up hooks. See log output above." << std::endl;
    return 1;
  }

  constexpr DWORD kRequestedSleepMs = 2000;
  const auto begin = std::chrono::steady_clock::now();
  ::Sleep(kRequestedSleepMs);
  const auto end = std::chrono::steady_clock::now();

  const auto elapsedMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(end - begin)
          .count();

  std::cout << "Requested Sleep(" << kRequestedSleepMs << "), actual elapsed "
            << elapsedMs << " ms." << std::endl;
  std::cout << "If hook is active, elapsed time should be close to "
            << kSleepCapMs << " ms." << std::endl;
  return 0;
}
