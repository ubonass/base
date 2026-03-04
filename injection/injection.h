#ifndef INJECTION_INJECTION_H
#define INJECTION_INJECTION_H

#include <windows.h>

#include <cstdint>

#include "base/macros.h"
#include "base/units/time_delta.h"
#include "core/env.h"
#include "core/session.h"

namespace injection {

// Initialization parameters serialized into the target process's environment
// block by CreateInjectorInitializationData and recovered inside the injected
// DLL by GetInjectorInitializationData.
//
// The struct is packed (no padding) so it can be round-tripped through the
// environment block as a raw byte sequence without ambiguity.
#pragma pack(push, 1)
struct InjectorInitializationData {
  // Zero-based slot index identifying this process within its session.
  int16_t index = 0;

  // The isolated session this process belongs to.
  int32_t isolated_session = 0;

  // Non-zero if the injected code should stall until a debugger attaches.
  uint8_t wait_for_debugger = 0;

  // Non-zero if the process should remain suspended after injector init.
  uint8_t suspend_after_init = 0;

  // Deadline for the CreateProcess call, in milliseconds.
  int32_t create_process_timeout = 0;
};
#pragma pack(pop)
static_assert(sizeof(InjectorInitializationData) == 12,
              "InjectorInitializationData must be exactly 12 bytes");

// ---------------------------------------------------------------------------
// CreateInjectorInitializationData
//
// Fills an InjectorInitializationData struct from the supplied parameters,
// serializes it as a hex string, and stores the result in the environment
// block under the key "CS_INJECTOR_INIT_DATA".  The target process's injector
// DLL reads this key on startup via GetInjectorInitializationData.
//
// Parameters:
//   index                  - Zero-based slot index of this process within its
//                            session.  Cast to int16_t internally.
//   suspend_after_init     - When true the injector will leave the main thread
//                            suspended after completing its own initialization,
//                            mirroring a CREATE_SUSPENDED request from the
//                            original caller.
//   vars                   - Non-null pointer to the environment block that
//                            will be passed to CreateProcess.  The
//                            "CS_INJECTOR_INIT_DATA" key is written into this
//                            block.
//   session                - Identifies the isolated session this process
//                            belongs to.
//   wait_for_debugger      - Controls whether the injected code should stall
//                            until a debugger attaches before proceeding.
//   create_process_timeout - Maximum time the injector should wait for the
//                            CreateProcess operation to complete.
//
// Returns TRUE on success, FALSE if |vars| is null or the Set call fails.
// ---------------------------------------------------------------------------
NODISCARD BOOL
CreateInjectorInitializationData(int index,
                                 bool suspend_after_init,
                                 core::EnvBlock<WCHAR>* vars,
                                 core::IsolatedSession session,
                                 core::WaitForDebugger wait_for_debugger,
                                 base::TimeDelta create_process_timeout);

// ---------------------------------------------------------------------------
// GetInjectorInitializationData
//
// Reads the "CS_INJECTOR_INIT_DATA" key from the current process's environment
// block, hex-decodes it, and writes the result into |data|.  Intended to be
// called from inside the injected DLL immediately after it is loaded.
//
// Parameters:
//   data - Non-null pointer to the struct that receives the deserialized
//          initialization parameters.
//
// Returns TRUE on success.  Returns FALSE if |data| is null, the environment
// block cannot be read, the key is missing, or the hex payload does not match
// sizeof(InjectorInitializationData).
// ---------------------------------------------------------------------------
NODISCARD BOOL GetInjectorInitializationData(InjectorInitializationData* data);

// ---------------------------------------------------------------------------
// KillProcessInfo
//
// Forcefully terminates the process identified by |process_info|, waits up to
// 500 ms for it to exit, closes both the process and thread handles, and
// zeroes the structure.
//
// Parameters:
//   process_info - Pointer to a PROCESS_INFORMATION struct returned by a
//                  prior CreateProcess call.  Both hProcess and hThread are
//                  closed and the struct is zeroed before the function returns.
//
// Returns true if the process exited with the expected internal exit code,
// false if it exited with a different code (indicates it may have been
// terminated externally or had already exited).
// ---------------------------------------------------------------------------
NODISCARD bool KillProcessInfo(LPPROCESS_INFORMATION process_info);

// Function-pointer type matching the signature of CreateProcessW.
// Passed to CreateProcessAndInject to allow callers to supply a hooked or
// alternative implementation of process creation.
typedef BOOL(__CALLCONV* CreateProcessW_func)(
    LPCWSTR application_name,
    LPWSTR command_line,
    LPSECURITY_ATTRIBUTES process_attributes,
    LPSECURITY_ATTRIBUTES thread_attributes,
    BOOL inherit_handles,
    DWORD creation_flags,
    LPVOID environment,
    LPCWSTR cwd,
    LPSTARTUPINFOW startup_info,
    LPPROCESS_INFORMATION process_info);

// ---------------------------------------------------------------------------
// CreateProcessAndInjectParams
//
// All parameters for CreateProcessAndInject bundled into a single struct.
// Fields are grouped into two sections:
//   • Process creation — mirror the CreateProcessW arguments and are passed
//     through to the underlying create_process_func call.
//   • Injection options — control DLL injection and session initialisation.
//
// CS_INJECTOR_INIT_DATA is always appended to the child's environment block,
// even when injector_dll_name is null, so the child can always read its
// session index and other startup parameters.
// ---------------------------------------------------------------------------
struct CreateProcessAndInjectParams {
  // --- Process creation (mirrors CreateProcessW) ---------------------------

  // Executable path.  May be null when command_line contains the full path.
  const wchar_t* application_name = nullptr;

  // Command line.  CreateProcessW may modify this buffer in place; the caller
  // must ensure it is writable (not a string literal).
  wchar_t* command_line = nullptr;

  LPSECURITY_ATTRIBUTES process_attributes = nullptr;
  LPSECURITY_ATTRIBUTES thread_attributes = nullptr;
  bool inherit_handles = false;

  // Process creation flags (e.g. CREATE_NEW_CONSOLE).
  // CREATE_SUSPENDED and CREATE_UNICODE_ENVIRONMENT are added automatically
  // when injection is requested; CREATE_UNICODE_ENVIRONMENT is always added.
  DWORD creation_flags = 0;

  // Environment block for the child.  nullptr → inherit the current process
  // environment.  CS_INJECTOR_INIT_DATA is appended regardless.
  LPVOID environment = nullptr;

  // Working directory.  nullptr → inherit the current directory.
  const wchar_t* cwd = nullptr;

  // Required: must be set to a valid STARTUPINFOW with cb =
  // sizeof(STARTUPINFOW).
  LPSTARTUPINFOW startup_info = nullptr;

  // --- Injection options ---------------------------------------------------

  // CreateProcessW-compatible function used to spawn the child.
  // Defaults to the system ::CreateProcessW.
  CreateProcessW_func create_process_func = ::CreateProcessW;

  // Name prefix of the injector DLL (without architecture suffix or extension),
  // e.g. L"my_injector".  The actual file loaded is <prefix>_x86.dll or
  // <prefix>_x64.dll depending on the child's architecture.
  // nullptr → no DLL injection; CS_INJECTOR_INIT_DATA is still written.
  const wchar_t* injector_dll_name = nullptr;

  // Zero-based slot index of this process within its session.
  int index = 0;

  core::IsolatedSession session = {};
  core::WaitForDebugger wait_for_debugger = {};
  base::TimeDelta timeout = {};
};

// ---------------------------------------------------------------------------
// CreateProcessAndInject
//
// Creates a child process and, when params.injector_dll_name is set and the
// DLL is present on disk, injects the architecture-matched DLL before the
// process entry point runs.
//
// CS_INJECTOR_INIT_DATA is always written into the child's environment block
// so the child can read its session/index parameters regardless of whether
// injection occurs.
//
// When injection is requested (injector_dll_name != nullptr):
//   • CREATE_SUSPENDED is added to creation_flags so Detours can patch the
//     import table before any user code executes.
//   • The main thread is resumed after injection unless the caller originally
//     included CREATE_SUSPENDED in creation_flags.
//
// When injection is skipped (injector_dll_name == nullptr, or DLL not found):
//   • The child starts normally without CREATE_SUSPENDED being forced.
//
// params.process_info receives the handles and IDs of the new process and its
// primary thread.  On failure the handles are closed and the struct is zeroed.
//
// Returns ERROR_SUCCESS on success, or a Win32 error code on failure.
// ---------------------------------------------------------------------------
NODISCARD DWORD
CreateProcessAndInject(const CreateProcessAndInjectParams& params,
                       LPPROCESS_INFORMATION process_info);

}  // namespace injection

#endif
