# injection

Windows-only static library that creates a child process and injects an
architecture-matched DLL into it **before the process entry point runs**,
using [Microsoft Detours](https://github.com/microsoft/detours).

---

## Core Functionality

The library solves the problem of getting custom code into a target process
at the earliest possible moment — before any user code executes.  When an
injector DLL is specified and present on disk, it does this by:

1. Always creating the child with `CREATE_SUSPENDED`.
2. Verifying the injector DLL exists on disk before proceeding.
3. Patching the child's import table (via Detours) to load the injector DLL.
4. Resuming the child's main thread only after injection succeeds.

Initialization parameters (session ID, slot index, debugger wait flag, etc.)
are passed to the injector DLL through the child's **environment block** as a
hex-encoded binary struct, so no IPC channel or shared memory is required.

When injection is not needed, the library gracefully degrades into a **plain
process launcher** — no DLL is loaded, the environment block is not modified,
and `CREATE_SUSPENDED` is not forced — in two situations:

- `injector_dll_name` is `nullptr`: injection is explicitly skipped.
- The DLL file is not found on disk: a warning is logged and the child starts
  normally without injection.

---

## Concepts

### InjectorInitializationData

A 12-byte packed struct written by the launcher and read by the injected DLL:

```
┌────────────────────┬──────────┬───────────────────────────────────────────┐
│ Field              │ Type     │ Meaning                                   │
├────────────────────┼──────────┼───────────────────────────────────────────┤
│ index              │ int16_t  │ Zero-based slot index in the session       │
│ isolated_session   │ int32_t  │ Session identifier                        │
│ wait_for_debugger  │ uint8_t  │ Non-zero → stall until debugger attaches  │
│ suspend_after_init │ uint8_t  │ Non-zero → stay suspended after init      │
│ create_process_    │ int32_t  │ Timeout (ms) conveyed to the injector DLL │
│   timeout          │          │                                           │
└────────────────────┴──────────┴───────────────────────────────────────────┘
Total: 12 bytes (packed, no padding — safe for raw byte round-trip)
```

The struct is serialized as a hex string and stored in the child's environment
under the key `CS_INJECTOR_INIT_DATA`.  Example value:

```
CS_INJECTOR_INIT_DATA=0000010000000000E8030000
```

### Injector DLL naming

The DLL name prefix is supplied by the caller at runtime.  The actual filename
is assembled from the prefix and the detected child architecture:

| Prefix passed in        | Child architecture             | DLL loaded              |
|-------------------------|--------------------------------|-------------------------|
| `L"my_injector"`        | x86 (`IMAGE_FILE_MACHINE_I386`)| `my_injector_x86.dll`   |
| `L"my_injector"`        | x64 (any other machine type)   | `my_injector_x64.dll`   |

Both DLLs must reside in the **same directory** as the module that links this
library (resolved via `core::GetCurrentModuleFolder()`).  The library checks
for the file's existence with `PathFileExistsW` and aborts injection (killing
the suspended child) if it is missing.

### Architecture detection

The child's bitness is determined with `IsWow64Process2` on the still-suspended
process handle.  `IMAGE_FILE_MACHINE_I386` means the child is 32-bit; any
other value selects the 64-bit DLL.

### Detours injection strategy

Injection is attempted in two stages:

```
DetourUpdateProcessWithDll   (in-process: rewrites the child's import table directly)
        │ fails?
        ▼
DetourProcessViaHelperW      (out-of-process: spawns a Detours helper process)
        │ both fail?
        ▼
KillProcessInfo + return ERROR_TIMEOUT
```

### Suspend / resume lifecycle

`CREATE_SUSPENDED` is always added to `creation_flags` internally.  If the
original caller did **not** include `CREATE_SUSPENDED`, the library resumes the
main thread after successful injection.  If the caller **did** include
`CREATE_SUSPENDED`, the thread is left suspended — the injected DLL will also
honor this by not resuming it after its own initialization
(`suspend_after_init` field).

---

## Flow Diagram

```
Launcher (CreateProcessAndInject)
  │
  ├─ 1. Parse inherited / caller-supplied environment block
  │       core::EnvBlock<WCHAR> vars;
  │       vars.Parse(environment);
  │
  ├─ 2. Serialize InjectorInitializationData into env block
  │       CreateInjectorInitializationData(index, ..., &vars, session, ...);
  │       // writes CS_INJECTOR_INIT_DATA=<hex> into vars
  │
  ├─ 3. Create child process (always CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT)
  │       create_process_func(..., vars.Ptr(), ...);
  │
  ├─ 3b. injector_dll_name == nullptr → plain launcher fallback
  │        create_process_func(..., vars.Ptr(), original flags | UNICODE_ENV, ...);
  │        return ERROR_SUCCESS          ← child has CS_INJECTOR_INIT_DATA in env
  │
  ├─ 4. Force CREATE_SUSPENDED, then create child process
  │       creation_flags |= CREATE_SUSPENDED;
  │       create_process_func(..., vars.Ptr(), ...);
  │
  ├─ 5. Detect child architecture
  │       IsWow64Process2(hProcess, &machine, nullptr);
  │       → machine == IMAGE_FILE_MACHINE_I386 → use <prefix>_x86.dll
  │       → otherwise                          → use <prefix>_x64.dll
  │
  ├─ 5. Check injector DLL exists on disk
  │       PathFileExistsW(<prefix>_{x86|x64}.dll)
  │       → not found → LOGW + skip_injection = true  ← plain launcher fallback
  │
  ├─ 6. Inject DLL via Detours  (skipped when skip_injection == true)
  │       DetourUpdateProcessWithDll(hProcess, &dll_path, 1)   [in-process]
  │         || DetourProcessViaHelperW(pid, dll_path, create_func) [out-of-process]
  │       → both fail → KillProcessInfo + return ERROR_TIMEOUT
  │
  └─ 7. Resume main thread (only if caller did not request CREATE_SUSPENDED)
          ResumeThread(hThread);

─────────────────────────────────────────────────────────────────────────────
Child process (after DLL is loaded by the Detours import-table patch)
  │
  └─ Injected DLL entry point
       │
       └─ injection::GetInjectorInitializationData(&data);
            // reads CS_INJECTOR_INIT_DATA from own environment block
            // → data.index, data.isolated_session,
            //   data.wait_for_debugger, data.suspend_after_init, data.timeout
```

---

## Public API

### `CreateProcessAndInjectParams`

All parameters are collected into a single struct with sensible defaults:

```cpp
struct CreateProcessAndInjectParams {
  // --- Process creation (mirrors CreateProcessW) ---------------------------
  const wchar_t*        application_name   = nullptr;
  wchar_t*              command_line        = nullptr;
  LPSECURITY_ATTRIBUTES process_attributes = nullptr;
  LPSECURITY_ATTRIBUTES thread_attributes  = nullptr;
  bool                  inherit_handles    = false;
  DWORD                 creation_flags     = 0;      // flags added automatically: see below
  LPVOID                environment        = nullptr; // nullptr → inherit current env
  const wchar_t*        cwd               = nullptr; // nullptr → inherit current dir
  LPSTARTUPINFOW        startup_info       = nullptr; // required, must not be null

  // --- Injection options ---------------------------------------------------
  CreateProcessW_func   create_process_func  = ::CreateProcessW;
  const wchar_t*        injector_dll_name   = nullptr; // nullptr → no injection
  int                   index               = 0;
  core::IsolatedSession session             = {};
  core::WaitForDebugger wait_for_debugger   = {};
  base::TimeDelta       timeout             = {};
};
```

`CREATE_UNICODE_ENVIRONMENT` is always OR-ed into `creation_flags` internally
(the rebuilt env block is always wide).  `CREATE_SUSPENDED` is added only when
`injector_dll_name` is non-null and the DLL exists on disk.

### `CreateProcessAndInject`

```cpp
NODISCARD DWORD CreateProcessAndInject(const CreateProcessAndInjectParams& params,
                                       LPPROCESS_INFORMATION process_info);
```

**Return values:**

| Code                      | Meaning                                                                      |
|---------------------------|------------------------------------------------------------------------------|
| `ERROR_SUCCESS`           | Child started successfully (with or without injection)                       |
| `ERROR_INVALID_PARAMETER` | Environment parse failed or init-data serialization failed                   |
| `ERROR_TIMEOUT`           | Detours injection failed (both in-process and helper stages)                 |
| other Win32 code          | `CreateProcessW` or `IsWow64Process2` failure                                |

> `ERROR_MOD_NOT_FOUND` is **not** returned when the injector DLL is absent.
> Instead a warning is logged and the child starts normally without injection.

On `ERROR_TIMEOUT` or a `CreateProcessW`/`IsWow64Process2` failure the child
process is terminated, both handles are closed, and `*process_info` is zeroed.
On `ERROR_SUCCESS` the child is always running (or suspended, if requested)
regardless of whether injection occurred.

#### Implementation walkthrough

**Step 0 — Skip injection when no injector DLL is specified**

This check happens **after** the environment block is built and
`CS_INJECTOR_INIT_DATA` is written (Steps 1–3 below), so the child process
always receives its session/index parameters regardless of whether a DLL is
injected.

```cpp
// Steps 1–3 always run first (env parse + CS_INJECTOR_INIT_DATA serialization)
creation_flags |= CREATE_UNICODE_ENVIRONMENT;   // always needed (wide env block)

if (!injector_dll_name) {
    LOGI("CreateProcessAndInject: no injector DLL, launching without injection");
    const BOOL created =
        create_process_func(application_name, command_line, process_attributes,
                            thread_attributes, inherit_handles, creation_flags,
                            vars.Ptr(), cwd, startup_info, process_info);
    if (!created) { /* LOGE + return GetLastError() */ }
    return ERROR_SUCCESS;
}
// Only reached when injection is requested:
creation_flags |= CREATE_SUSPENDED;
```

When `injector_dll_name` is `nullptr`:
- `CS_INJECTOR_INIT_DATA` **is** written into the child's environment — the
  child can still read its session index, wait-for-debugger flag, etc.
- `CREATE_SUSPENDED` is **not** forced — the child runs immediately.
- `CREATE_UNICODE_ENVIRONMENT` **is** added — the rebuilt env block is always wide.
- No architecture detection, no DLL existence check, no Detours injection.

---

**Step 1 — Snapshot the caller's suspend intent**

```cpp
const bool requested_suspended = (creation_flags & CREATE_SUSPENDED) != 0;
```

The caller's original `creation_flags` are inspected *before* any modification.
`requested_suspended` is later forwarded inside `InjectorInitializationData` as
`suspend_after_init`, so the injected DLL knows whether to leave the main thread
suspended after its own initialization completes.

---

**Step 2 — Build the child's environment block**

```cpp
core::EnvBlock<WCHAR> vars;
LPWCH owned_env;
absl::Cleanup cleanup = [&owned_env] {
    if (owned_env != nullptr) FreeEnvironmentStringsW(owned_env);
};

if (!environment) {
    owned_env = GetEnvironmentStringsW();   // snapshot current process env
    environment = owned_env;
}
vars.Parse(environment);
```

If the caller passes `environment = nullptr` the function calls
`GetEnvironmentStringsW()` to capture the current process's environment and
takes ownership of it via an `absl::Cleanup` RAII guard (ensures
`FreeEnvironmentStringsW` is always called).  The raw block is then parsed
into a `core::EnvBlock<WCHAR>` key-value store for manipulation.

---

**Step 3 — Serialize `InjectorInitializationData` into the env block**

```cpp
CreateInjectorInitializationData(index, requested_suspended, &vars,
                                 session, wait_for_debugger, timeout);
// Internally:
//   InjectorInitializationData data{ index, session, wait_for_debugger,
//                                    suspend_after_init, timeout };
//   hex = BytesToHexString(raw bytes of data);   // e.g. "0000010000000000E8030000"
//   vars.Set(L"CS_INJECTOR_INIT_DATA", hex);
```

The 12-byte packed struct is reinterpreted as a raw byte sequence and encoded
as a uppercase hex string.  Hex chars are all ASCII, so widening to `wchar_t`
is safe.  The key-value pair is inserted into `vars`; `vars.Ptr()` later
returns the rebuilt double-null-terminated block that `CreateProcessW` expects.

---

**Step 4 — Force `CREATE_SUSPENDED` and `CREATE_UNICODE_ENVIRONMENT`**

```cpp
creation_flags |= CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT;
```

`CREATE_SUSPENDED` guarantees the child's main thread has not executed a single
instruction when the function returns from `CreateProcessW`, giving Detours
time to patch the import table.  `CREATE_UNICODE_ENVIRONMENT` is required
because `vars.Ptr()` always produces a wide (`WCHAR`) environment block.

---

**Step 5 — Create the child process**

```cpp
const BOOL created =
    create_process_func(application_name, command_line,
                        process_attributes, thread_attributes,
                        inherit_handles, creation_flags,
                        vars.Ptr(), cwd, startup_info, process_info);
```

The caller-supplied `create_process_func` is used instead of a direct call to
`::CreateProcessW`, allowing callers to supply a hooked or intercepted variant
(e.g. one that already routes through the injection infrastructure for
recursive child creation).  On failure the Win32 error code is returned
directly; `process_info` is untouched (no handles to close).

---

**Step 6 — Detect the child's architecture**

```cpp
USHORT process_machine = IMAGE_FILE_MACHINE_UNKNOWN;
::IsWow64Process2(process_info->hProcess, &process_machine, nullptr);
const bool is_x86 = (process_machine == IMAGE_FILE_MACHINE_I386);
```

`IsWow64Process2` is called on the **still-suspended** child process handle.
It returns the machine type from the child's PE header.
`IMAGE_FILE_MACHINE_I386` → 32-bit child → `_x86.dll` suffix;
any other value (e.g. `IMAGE_FILE_MACHINE_AMD64`) → 64-bit → `_x64.dll`.
On failure the child is killed before returning the error.

---

**Step 7 — Check the injector DLL exists on disk**

```cpp
const std::wstring injector_path_w = GetInjectorDllPath(injector_dll_name, is_x86);
// e.g. C:\MyApp\my_injector_x64.dll

bool skip_injection = false;
if (!PathFileExistsW(injector_path_w.c_str())) {
    LOGW("CreateProcessAndInject: injector DLL not found: {}, launching without injection", ...);
    skip_injection = true;
}
```

`GetInjectorDllPath` concatenates `core::GetCurrentModuleFolder()` +
`injector_dll_name` + `_x86.dll` / `_x64.dll`.  `PathFileExistsW` checks the
filesystem before any injection attempt.  If the file is absent a warning is
logged, `skip_injection` is set to `true`, and execution falls through to the
resume step — the child starts normally without injection.  The child is
**not** killed; `ERROR_MOD_NOT_FOUND` is **not** returned.

This makes deployment more forgiving: a missing injector DLL is treated as
"run without instrumentation" rather than a hard failure, which is useful
during development or when injection is optional.

---

**Step 8 — Two-stage Detours injection**

```cpp
const std::string injector_path_a = base::ToUtf8(injector_path_w);
LPCSTR injector_path_c = injector_path_a.c_str();   // non-const: Detours API requirement

const bool injected =
    ::DetourUpdateProcessWithDll(process_info->hProcess, &injector_path_c, 1)
    || ::DetourProcessViaHelperW(process_info->dwProcessId, injector_path_c,
           reinterpret_cast<PDETOUR_CREATE_PROCESS_ROUTINEW>(create_process_func));
```

The DLL path is converted to a narrow (`char`) string because the Detours API
`DetourUpdateProcessWithDll` accepts `LPCSTR*` (narrow), not `LPCWSTR*`.

| Stage | API | Mechanism |
|-------|-----|-----------|
| 1st (preferred) | `DetourUpdateProcessWithDll` | Directly rewrites the child's PE import table in memory from the current process — fastest, no extra process needed |
| 2nd (fallback) | `DetourProcessViaHelperW` | Spawns a small Detours helper process that performs the import-table patch out-of-process — used when the host bitness differs from the child's or when the in-process approach fails |

If both stages fail the child is killed and `ERROR_TIMEOUT` is returned
(Detours does not expose a more specific error code for this condition).

---

**Step 9 — Conditional resume**

```cpp
if (!requested_suspended) {
    const DWORD resume_ret = ::ResumeThread(process_info->hThread);
    // on failure: kill + return error
}
```

If the original caller did **not** pass `CREATE_SUSPENDED`, the main thread is
resumed here and the child begins executing normally (with the injected DLL
already mapped and initialized).  If the caller **did** request
`CREATE_SUSPENDED`, the thread is left suspended — the caller is responsible
for calling `ResumeThread` when ready.  The injected DLL reads
`suspend_after_init` from `CS_INJECTOR_INIT_DATA` and mirrors this behavior
on its side.

---

**Disabled extension: CEF command-line patching**

The file contains a `#if 0`-disabled `ModifyCommandLine` / `IsCefApp` block.
When re-enabled it would append `--in-process-gpu` to the child's command line
for Chromium Embedded Framework targets to avoid GPU-process sandboxing issues.
`IsCefApp` currently returns `false` unconditionally; the infrastructure is
preserved for future use.

---

### `GetInjectorInitializationData`

Called **inside the injected DLL** to recover the initialization parameters
written by `CreateProcessAndInject`:

```cpp
#include "injection/injection.h"

InjectorInitializationData data;
if (!injection::GetInjectorInitializationData(&data)) {
    // CS_INJECTOR_INIT_DATA missing or malformed — handle error
}
// use data.index, data.isolated_session, data.wait_for_debugger, ...
```

---

### `KillProcessInfo`

Forcefully terminates a suspended child that failed to inject, waits up to
500 ms for exit, closes both handles, and zeroes `PROCESS_INFORMATION`:

```cpp
if (!injection::KillProcessInfo(&process_info)) {
    // process exited with an unexpected exit code
}
// process_info is now all-zeros
```

---

### `CreateInjectorInitializationData`

Low-level helper also called internally by `CreateProcessAndInject`.
Useful when constructing the environment block manually before calling
`CreateProcessAndInject`:

```cpp
core::EnvBlock<WCHAR> vars;
vars.Parse(existing_env);

BOOL ok = injection::CreateInjectorInitializationData(
    /*index*/                  0,
    /*suspend_after_init*/     false,
    /*vars*/                   &vars,
    /*session*/                session_id,
    /*wait_for_debugger*/      core::WaitForDebugger::kNo,
    /*create_process_timeout*/ base::TimeDelta::FromMilliseconds(5000));

// vars now contains CS_INJECTOR_INIT_DATA; pass vars.Ptr() to CreateProcess
```

---

## Usage Example

```cpp
#include "injection/injection.h"

STARTUPINFOW si = {};
si.cb = sizeof(si);
PROCESS_INFORMATION pi = {};

injection::CreateProcessAndInjectParams params;
params.application_name  = L"C:\\MyApp\\target.exe";
params.startup_info      = &si;
params.injector_dll_name = L"my_injector"; // → my_injector_x86.dll or _x64.dll
params.session           = core::IsolatedSession{1};
params.wait_for_debugger = core::WaitForDebugger::kNo;
params.timeout           = base::TimeDelta::FromMilliseconds(5000);
// All other fields keep their defaults:
//   create_process_func = ::CreateProcessW
//   command_line        = nullptr
//   environment         = nullptr  (inherits current env)
//   cwd                 = nullptr  (inherits current dir)
//   creation_flags      = 0
//   index               = 0

DWORD result = injection::CreateProcessAndInject(params, &pi);

if (result != ERROR_SUCCESS) {
    // pi is already zeroed by CreateProcessAndInject on failure
    LOGE("Injection failed, error {}", result);
}
// On success: pi.hProcess / pi.hThread are valid and the child is running.
// The injected DLL has already executed its entry point before reaching here.
```

### Plain launcher (no injection)

```cpp
injection::CreateProcessAndInjectParams params;
params.application_name = L"C:\\MyApp\\game.exe";
params.startup_info     = &si;
params.session          = core::IsolatedSession{0};
// injector_dll_name left as nullptr → CS_INJECTOR_INIT_DATA is still written,
// but no DLL is injected and CREATE_SUSPENDED is not forced.

DWORD result = injection::CreateProcessAndInject(params, &pi);
```

---

## Deployment Requirements

The following files must reside in the **same directory** as the host module
(the DLL or EXE that links `injection`).  The exact filenames depend on the
`injector_dll_name` prefix passed to `CreateProcessAndInject`:

```
<prefix>_x86.dll   ← injected into 32-bit (x86) child processes
<prefix>_x64.dll   ← injected into 64-bit (x64) child processes
```

Example with `injector_dll_name = L"my_injector"`:

```
my_injector_x86.dll
my_injector_x64.dll
```

The host module directory is resolved at runtime by `core::GetCurrentModuleFolder()`
using `GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, ...)`, which
always returns the directory of the **module that was linked with the
`injection` library** — not the process working directory.

---

## Dependencies

| Dependency       | Role                                                         |
|------------------|--------------------------------------------------------------|
| `base`           | `hex_helper`, `checks`, `macros`, `TimeDelta`, `string_utils`|
| `core`           | `EnvBlock<WCHAR>` (env block manager), session types, `GetCurrentModuleFolder` |
| `detours`        | `DetourUpdateProcessWithDll`, `DetourProcessViaHelperW`      |
| `absl::cleanup`  | RAII cleanup for `GetEnvironmentStringsW` / `FreeEnvironmentStringsW` |
| `shlwapi.lib`    | `PathFileExistsW`                                            |
| `shell32.lib`    | `CommandLineToArgvW`                                         |

---

## Build

```cmake
add_subdirectory(injection)
target_link_libraries(my_target PRIVATE injection)
```

Windows only. CMake will emit a fatal error on non-Windows platforms.
