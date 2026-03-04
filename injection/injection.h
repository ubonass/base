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
// CreateProcessAndInject
//
// Creates a child process via |create_process_func| and injects the matching
// architecture injector DLL before the process entry point runs.
//
// The injector DLL filename is constructed from |injector_dll_name| and the
// detected child architecture:
//   |injector_dll_name| = L"my_injector"
//     → child is x86: my_injector_x86.dll
//     → child is x64: my_injector_x64.dll
// Both DLL files must reside in the same directory as the host module.
//
// The function always passes CREATE_SUSPENDED to the underlying CreateProcess
// so that injection can occur before any user code executes.  If the original
// |creation_flags| did not include CREATE_SUSPENDED the main thread is resumed
// after successful injection.
//
// Initialization parameters (session, wait_for_debugger, etc.) are embedded
// in the child's environment block as a hex-encoded struct and consumed by the
// injected DLL via GetInjectorInitializationData.
//
// Parameters:
//   create_process_func - CreateProcessW-compatible function used to spawn the
//                         child; may be a hooked implementation.
//   index               - Zero-based slot index of the new process within its
//                         session.
//   injector_dll_name   - Name prefix of the injector DLL (without architecture
//                         suffix or extension), e.g. L"my_injector".
//                         The actual file loaded is <prefix>_x86.dll or
//                         <prefix>_x64.dll depending on the child's bitness.
//   application_name    - Passed directly to CreateProcessW (may be null).
//   command_line        - Passed directly to CreateProcessW (may be null).
//   process_attributes  - Security attributes for the process handle, or null.
//   thread_attributes   - Security attributes for the thread handle, or null.
//   inherit_handles     - Whether the child inherits open handles.
//   creation_flags      - Process creation flags (e.g. CREATE_NEW_CONSOLE).
//                         CREATE_SUSPENDED and CREATE_UNICODE_ENVIRONMENT are
//                         added automatically.
//   environment         - Environment block for the child, or null to inherit
//                         the current process's environment.
//   cwd                 - Working directory for the child, or null to inherit.
//   startup_info        - STARTUPINFOW passed to CreateProcessW.
//   process_info        - Receives the handles and IDs of the new process and
//                         its primary thread.  On failure the handles are
//                         closed and the struct is zeroed.
//   session             - Isolated session the new process belongs to.
//   wait_for_debugger   - Whether the injected code should stall until a
//                         debugger attaches.
//   timeout             - Timeout for the CreateProcess operation conveyed to
//                         the injector DLL.
//
// Returns ERROR_SUCCESS on success, or a Win32 error code on failure.
// ---------------------------------------------------------------------------
NODISCARD DWORD CreateProcessAndInject(CreateProcessW_func create_process_func,
                                       int index,
                                       const wchar_t* injector_dll_name,
                                       const wchar_t* application_name,
                                       wchar_t* command_line,
                                       LPSECURITY_ATTRIBUTES process_attributes,
                                       LPSECURITY_ATTRIBUTES thread_attributes,
                                       bool inherit_handles,
                                       DWORD creation_flags,
                                       LPVOID environment,
                                       const wchar_t* cwd,
                                       LPSTARTUPINFOW startup_info,
                                       LPPROCESS_INFORMATION process_info,
                                       core::IsolatedSession session,
                                       core::WaitForDebugger wait_for_debugger,
                                       base::TimeDelta timeout);

}  // namespace injection

#endif
