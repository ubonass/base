# injection

Windows-only static library that creates a child process and injects an
architecture-matched DLL into it **before the process entry point runs**,
using [Microsoft Detours](https://github.com/microsoft/detours).

---

## Core Functionality

The library solves the problem of getting custom code into a target process
at the earliest possible moment — before any user code executes.  It does
this by:

1. Always creating the child with `CREATE_SUSPENDED`.
2. Patching the child's import table (via Detours) to load an injector DLL.
3. Resuming the child's main thread only after injection succeeds.

Initialization parameters (session ID, slot index, debugger wait flag, etc.)
are passed to the injector DLL through the child's **environment block** as a
hex-encoded binary struct, so no IPC channel or shared memory is required.

---

## Concepts

### InjectorInitializationData

A 12-byte packed struct written by the launcher and read by the injected DLL:

```
┌──────────────────┬──────────┬───────────────────────────────────────┐
│ Field            │ Size     │ Meaning                               │
├──────────────────┼──────────┼───────────────────────────────────────┤
│ index            │ int16_t  │ Zero-based slot index in the session  │
│ isolated_session │ int32_t  │ Session identifier                    │
│ wait_for_debugger│ uint8_t  │ Non-zero → stall until debugger attach│
│ suspend_after_init│uint8_t  │ Non-zero → stay suspended after init  │
│ create_process_  │ int32_t  │ Timeout (ms) for CreateProcess        │
│   timeout        │          │                                       │
└──────────────────┴──────────┴───────────────────────────────────────┘
```

The struct is serialized as a hex string and stored in the child environment
under the key `CS_INJECTOR_INIT_DATA`.

### Injector DLL selection

The child's architecture is detected with `IsWow64Process2`:

| Child architecture | DLL selected            |
|--------------------|-------------------------|
| x86 (IMAGE_FILE_MACHINE_I386) | `gi_injector_x86.dll` |
| x64 (other)        | `gi_injector_x64.dll`   |

Both DLLs must reside in the **same directory** as the module that links this
library (resolved via `Common::Utilities::GetCurrentModuleFolder()`).

### Detours injection strategy

Injection is attempted in two stages:

```
DetourUpdateProcessWithDll   (in-process: rewrites import table directly)
        │ fails?
        ▼
DetourProcessViaHelperW      (out-of-process: spawns a helper to do the work)
        │ both fail?
        ▼
KillProcessInfo + return ERROR_TIMEOUT
```

---

## Flow Diagram

```
Launcher
  │
  ├─ 1. Parse inherited / caller-supplied environment block
  │       Common::Env::Vars<WCHAR> vars;
  │       vars.Parse(environment);
  │
  ├─ 2. Serialize InjectorInitializationData into env block
  │       CreateInjectorInitializationData(index, ..., &vars, session, ...);
  │       // writes CS_INJECTOR_INIT_DATA=<hex> into vars
  │
  ├─ 3. Create child process (always CREATE_SUSPENDED)
  │       create_process_func(..., vars.Ptr(), ...);
  │
  ├─ 4. Detect child architecture
  │       IsWow64Process2(hProcess, &machine, nullptr);
  │       → select gi_injector_x86.dll or gi_injector_x64.dll
  │
  ├─ 5. Inject DLL via Detours
  │       DetourUpdateProcessWithDll(hProcess, &dll_path, 1)
  │         || DetourProcessViaHelperW(pid, dll_path, create_func)
  │
  └─ 6. Resume main thread (if caller did not request CREATE_SUSPENDED)
          ResumeThread(hThread);

─────────────────────────────────────────────────────────────────
Child process (after DLL is loaded by Detours)
  │
  └─ Injected DLL entry point
       │
       └─ GetInjectorInitializationData(&data);
            // reads CS_INJECTOR_INIT_DATA from own env block
            // → index, session, wait_for_debugger, suspend_after_init, timeout
```

---

## Public API

### `CreateProcessAndInject`

```cpp
DWORD CreateProcessAndInject(
    CreateProcessW_func create_process_func,  // may be a hooked CreateProcessW
    int                 index,
    const wchar_t*      application_name,
    wchar_t*            command_line,
    LPSECURITY_ATTRIBUTES process_attributes,
    LPSECURITY_ATTRIBUTES thread_attributes,
    bool                inherit_handles,
    DWORD               creation_flags,       // CREATE_SUSPENDED added automatically
    LPVOID              environment,          // nullptr → inherit current env
    const wchar_t*      cwd,
    LPSTARTUPINFOW      startup_info,
    LPPROCESS_INFORMATION process_info,       // zeroed on failure
    Common::Sessions::IsolatedSession      session,
    Common::Sessions::WaitForDebugger      wait_for_debugger,
    base::TimeDelta     timeout);
```

Returns `ERROR_SUCCESS` on success, a Win32 error code on failure.

---

### `GetInjectorInitializationData`

Called **inside the injected DLL** to recover the initialization parameters
written by `CreateProcessAndInject`:

```cpp
InjectorInitializationData data;
if (!injection::GetInjectorInitializationData(&data)) {
    // env key missing or malformed — handle error
}
// use data.index, data.isolated_session, data.wait_for_debugger, ...
```

---

### `KillProcessInfo`

Forcefully terminates a suspended child that failed to inject, closes both
handles, and zeroes the `PROCESS_INFORMATION` struct:

```cpp
if (!injection::KillProcessInfo(&process_info)) {
    // process exited with an unexpected code
}
```

---

### `CreateInjectorInitializationData`

Low-level helper (also called internally by `CreateProcessAndInject`).
Useful when building the environment block manually before calling
`CreateProcessAndInject`:

```cpp
Common::Env::Vars<WCHAR> vars;
vars.Parse(existing_env);

injection::CreateInjectorInitializationData(
    /*index*/                0,
    /*suspend_after_init*/   false,
    /*vars*/                 &vars,
    /*session*/              session_id,
    /*wait_for_debugger*/    Common::Sessions::WaitForDebugger::kNo,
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

DWORD result = injection::CreateProcessAndInject(
    ::CreateProcessW,           // standard CreateProcessW
    /*index*/           0,
    /*app*/             L"C:\\MyApp\\target.exe",
    /*cmdline*/         nullptr,
    /*proc_attrs*/      nullptr,
    /*thread_attrs*/    nullptr,
    /*inherit_handles*/ false,
    /*flags*/           0,      // CREATE_SUSPENDED added automatically
    /*env*/             nullptr, // inherit current environment
    /*cwd*/             nullptr,
    /*startup_info*/    &si,
    /*process_info*/    &pi,
    /*session*/         Common::Sessions::IsolatedSession{1},
    /*wait_dbg*/        Common::Sessions::WaitForDebugger::kNo,
    /*timeout*/         base::TimeDelta::FromMilliseconds(5000));

if (result != ERROR_SUCCESS) {
    // pi is already zeroed by CreateProcessAndInject on failure
    LOGE("Injection failed: {}", result);
}
// On success pi.hProcess / pi.hThread are valid and the child is running.
```

---

## Deployment Requirements

The following files must be in the **same directory** as the host module
(DLL or EXE that links `injection`):

```
gi_injector_x86.dll   ← injected into 32-bit child processes
gi_injector_x64.dll   ← injected into 64-bit child processes
```

---

## Dependencies

| Dependency       | Role                                                  |
|------------------|-------------------------------------------------------|
| `base`           | `hex_helper`, `checks`, `macros`, `TimeDelta`         |
| `common`         | `Env::Vars<WCHAR>` (env block), `Sessions` types      |
| `detours`        | `DetourUpdateProcessWithDll`, `DetourProcessViaHelperW`|
| `absl::cleanup`  | RAII cleanup for `GetEnvironmentStringsW`             |
| `shlwapi.lib`    | `PathRemoveFileSpecW`, `PathFileExistsW`              |
| `shell32.lib`    | `CommandLineToArgvW`                                  |

---

## Build

```cmake
add_subdirectory(injection)
target_link_libraries(my_target PRIVATE injection)
```

Windows only. CMake will emit a fatal error on non-Windows platforms.
