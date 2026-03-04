#include "injection.h"

#include <shellapi.h>
#include <shlwapi.h>
#include <windows.h>

#include <cstring>
#include <string>

// Detours provides DetourUpdateProcessWithDll and DetourProcessViaHelperW.
#include <detours.h>

#include "absl/cleanup/cleanup.h"
#include "base/checks.h"
#include "base/hex_helper.h"
#include "base/string_utils.h"
#include "core/utility.h"

namespace injection {

namespace {

// Constructs the full path to the injector DLL for the requested architecture.
// The filename is: <folder><dll_prefix>_x86.dll  or
// <folder><dll_prefix>_x64.dll where <folder> is the directory of the host
// module (with trailing backslash).
std::wstring GetInjectorDllPath(const wchar_t* dll_prefix, bool is_x86) {
  std::wstring path = std::wstring(core::GetCurrentModuleFolder());
  path += dll_prefix;
  path += is_x86 ? L"_x86.dll" : L"_x64.dll";
  return path;
}

// ---------------------------------------------------------------------------
// CEF command-line patching (disabled: IsCefApp always returns false)
// ---------------------------------------------------------------------------

bool IsCefApp(const std::wstring& /*dir*/) {
  return false;
}

bool NeedUpdateCommandLine(const wchar_t* dir,
                           wchar_t* command_line,
                           std::wstring& cl_data) {
  if (!IsCefApp(dir)) {
    return false;
  }
  LOGI("Cef app detected");
  cl_data = command_line;
  cl_data += L" --in-process-gpu";
  return true;
}

// Extracts a working-directory string from the available hints and, if the
// target is a CEF app, appends --in-process-gpu to |cl_data|.
// Returns true when |cl_data| should replace |command_line|.
bool ModifyCommandLine(const wchar_t* application_name,
                       wchar_t* command_line,
                       const wchar_t* cwd,
                       std::wstring& cl_data) {
  if (!command_line) {
    return false;
  }

  // Preferred: use the caller-supplied working directory directly.
  if (cwd) {
    return NeedUpdateCommandLine(cwd, command_line, cl_data);
  }

  // Strips the filename component from |src| into |dir|.
  // Returns false if the path contained no backslash (nothing to strip).
  auto strip_dir = [](const wchar_t* src, std::wstring& dir) -> bool {
    dir = src;
    const BOOL removed = PathRemoveFileSpecW(dir.data());
    dir.resize(wcslen(dir.data()));  // resync size after in-place edit
    return removed == TRUE;
  };

  // Second choice: derive the directory from the application name.
  if (application_name) {
    std::wstring dir;
    if (!strip_dir(application_name, dir)) {
      return false;
    }
    return NeedUpdateCommandLine(dir.c_str(), command_line, cl_data);
  }

  // Last resort: parse the command line to extract argv[0].
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(command_line, &argc);
  if (argc == 0 || !argv) {
    return false;
  }
  std::wstring dir;
  const bool ok = strip_dir(argv[0], dir);
  LocalFree(argv);
  if (!ok) {
    return false;
  }
  return NeedUpdateCommandLine(dir.c_str(), command_line, cl_data);
}

}  // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

BOOL CreateInjectorInitializationData(int index,
                                      bool suspend_after_init,
                                      core::EnvBlock<WCHAR>* vars,
                                      core::IsolatedSession session,
                                      core::WaitForDebugger wait_for_debugger,
                                      base::TimeDelta create_process_timeout) {
  if (!vars) {
    LOGE("CreateInjectorInitializationData: vars is nullptr");
    return FALSE;
  }

  InjectorInitializationData data;
  data.index = static_cast<int16_t>(index);
  data.isolated_session = static_cast<int32_t>(session);
  data.wait_for_debugger = static_cast<uint8_t>(wait_for_debugger);
  data.suspend_after_init = static_cast<uint8_t>(suspend_after_init);
  data.create_process_timeout =
      static_cast<int32_t>(create_process_timeout.ms());

  // base::BytesToHexString returns a narrow string; EnvBlock<WCHAR>::Set
  // expects a wide string. Hex chars are all ASCII so widening is safe.
  const std::string hex_a = base::BytesToHexString(
      std::string_view(reinterpret_cast<const char*>(&data), sizeof(data)));
  const std::wstring hex_w(hex_a.begin(), hex_a.end());

  if (!vars->Set(L"CS_INJECTOR_INIT_DATA", hex_w)) {
    LOGE("CreateInjectorInitializationData: Set CS_INJECTOR_INIT_DATA failed");
    return FALSE;
  }
  return TRUE;
}

BOOL GetInjectorInitializationData(InjectorInitializationData* data) {
  R_ECHECK((data != nullptr), false)
      << "getInjectorInitializationData param data is nullptr";

  LPWCH env_block = GetEnvironmentStringsW();
  absl::Cleanup cleanup = [&env_block] {
    if (env_block != nullptr) {
      FreeEnvironmentStringsW(env_block);
    }
  };

  auto err = GetLastError();
  R_ECHECK((env_block != nullptr), false)
      << "GetEnvironmentStringsW failed; last err " << err;

  core::EnvBlock<WCHAR> vars;
  const bool parsed = vars.Parse(env_block);
  R_ECHECK(parsed, false) << "GetInjectorInitializationData: Parse env failed";

  const auto hex = vars.Get(L"CS_INJECTOR_INIT_DATA");
  R_ECHECK(hex, false)
      << "GetInjectorInitializationData: CS_INJECTOR_INIT_DATA not found";

  // EnvBlock<WCHAR>::Get returns a wide string; convert to narrow for
  // base::HexStringToBytes. Hex chars are all ASCII so the result is identical.
  const std::string hex_a = base::ToUtf8(*hex);
  const auto bytes = base::HexStringToBytes(hex_a);

  bool contidion = bytes && bytes->size() == sizeof(*data);
  R_ECHECK(contidion, false)
      << "GetInjectorInitializationData: hex decode failed";

  std::memcpy(data, bytes->data(), sizeof(*data));
  return TRUE;
}

bool KillProcessInfo(LPPROCESS_INFORMATION process_info) {
  constexpr DWORD k_expected_exit_code = static_cast<DWORD>(-499);

  ::TerminateProcess(process_info->hProcess, k_expected_exit_code);
  ::WaitForSingleObject(process_info->hProcess, 500);

  DWORD exit_code = 0;
  ::GetExitCodeProcess(process_info->hProcess, &exit_code);
  const DWORD pid = process_info->dwProcessId;

  ::CloseHandle(process_info->hThread);
  ::CloseHandle(process_info->hProcess);
  ::memset(process_info, 0, sizeof(*process_info));

  R_ECHECK(exit_code == k_expected_exit_code, false)
      << "KillProcessInfo: process " << pid << " exited with unexpected code "
      << exit_code;

  return true;
}

DWORD CreateProcessAndInject(const CreateProcessAndInjectParams& params,
                             LPPROCESS_INFORMATION process_info) {
#if 0
  std::wstring cl_data;
  if (ModifyCommandLine(params.application_name, params.command_line,
                        params.cwd, cl_data)) {
    // params.command_line = cl_data.data();  // needs local mutable pointer
  }
#endif

  LOGI("Starting process [{}] args [{}] cwd [{}] session {}",
       base::ToUtf8(params.application_name), base::ToUtf8(params.command_line),
       base::ToUtf8(params.current_work_directory), params.session);

  // Record whether the caller originally requested CREATE_SUSPENDED.
  // The injector will re-suspend the main thread after its own init if true.
  const bool requested_suspended =
      (params.creation_flags & CREATE_SUSPENDED) != 0;

  // Build the environment block and embed the initialization record.
  // Always performed — even when injection is skipped — because the child
  // process reads CS_INJECTOR_INIT_DATA to obtain its session index and
  // other startup parameters.
  core::EnvBlock<WCHAR> vars;
  LPVOID environment = params.environment;  // local copy: may be reassigned
  LPWCH owned_env = nullptr;
  absl::Cleanup cleanup = [&owned_env] {
    if (owned_env != nullptr) {
      FreeEnvironmentStringsW(owned_env);
    }
  };

  if (!environment) {
    owned_env = GetEnvironmentStringsW();
    environment = owned_env;
  }

  const bool parse_ok = vars.Parse(environment);
  if (!parse_ok) {
    LOGE("CreateProcessAndInject: parse environment failed");
    return ERROR_INVALID_PARAMETER;
  }

  if (!CreateInjectorInitializationData(
          params.index, requested_suspended, &vars, params.session,
          params.wait_for_debugger, params.timeout)) {
    LOGE("CreateProcessAndInject: CreateInjectorInitializationData failed");
    return ERROR_INVALID_PARAMETER;
  }

  // CREATE_UNICODE_ENVIRONMENT is always required because vars.Ptr() is wide.
  // Local copy so we can append flags without mutating params.
  DWORD creation_flags = params.creation_flags | CREATE_UNICODE_ENVIRONMENT;

  // No injector DLL: launch with the modified environment
  // (CS_INJECTOR_INIT_DATA is present for the child to read) but without
  // forcing CREATE_SUSPENDED.
  if (!params.injector_dll_name) {
    LOGI(
        "CreateProcessAndInject: no injector DLL, launching without injection");
    const BOOL created = params.create_process_func(
        params.application_name, /*[in, optional] The name of the application to
                                    execute*/
        params.command_line,     /*[in, out, optional] Command line string
                                    (including arguments)*/
        params
            .process_attributes,  /*[in, optional] Process security attributes*/
        params.thread_attributes, /*[in, optional] Thread security attributes*/
        params.inherit_handles,   /*[in] Whether to inherit handles*/
        creation_flags,           /*[in] Process creation flags*/
        vars.Ptr(),               /*[in, optional] Environment variables block*/
        params.current_work_directory, /*[in, optional] Current working
                                          directory*/
        params.startup_info,           /*[in] Startup information*/
        process_info /*[out] Process information*/);
    if (!created) {
      const DWORD err = GetLastError();
      LOGE("CreateProcessAndInject: CreateProcess failed, error {}", err);
      return err;
    }
    return ERROR_SUCCESS;
  }

  // Injection is requested: force CREATE_SUSPENDED so Detours can patch the
  // import table before any user code executes.
  creation_flags |= CREATE_SUSPENDED;

  const BOOL created = params.create_process_func(
      params.application_name, /*[in, optional] The name of the application to
                                  execute*/
      params.command_line, /*[in, out, optional] Command line string (including
                              arguments)*/
      params.process_attributes, /*[in, optional] Process security attributes*/
      params.thread_attributes,  /*[in, optional] Thread security attributes*/
      params.inherit_handles,    /*[in] Whether to inherit handles*/
      creation_flags,            /*[in] Process creation flags*/
      vars.Ptr(),                /*[in, optional] Environment variables block*/
      params
          .current_work_directory, /*[in, optional] Current working directory*/
      params.startup_info,         /*[in] Startup information*/
      process_info /*[out] Process information*/);
  if (!created) {
    const DWORD err = GetLastError();
    LOGE("CreateProcessAndInject: CreateProcess failed, error {}", err);
    return err;
  }

  // Detect the child's architecture to select the correct injector DLL.
  USHORT process_machine = IMAGE_FILE_MACHINE_UNKNOWN;
  if (!::IsWow64Process2(process_info->hProcess, &process_machine, nullptr)) {
    const DWORD err = GetLastError();
    LOGE("CreateProcessAndInject: IsWow64Process2 failed, error {}", err);
    KillProcessInfo(process_info);
    return err;
  }
  const bool is_x86 = (process_machine == IMAGE_FILE_MACHINE_I386);

  // Inject the matching DLL: try in-process first, fall back to the
  // out-of-process helper.
  const std::wstring injector_path_w =
      GetInjectorDllPath(params.injector_dll_name, is_x86);
  // If the DLL is absent, warn and fall through to the resume logic below so
  // the child starts normally (no injection, no kill).
  bool skip_injection = false;
  if (!PathFileExistsW(injector_path_w.c_str())) {
    LOGW(
        "CreateProcessAndInject: injector DLL not found: {}, launching without "
        "injection",
        base::ToUtf8(injector_path_w.c_str()));
    skip_injection = true;
  }

  if (!skip_injection) {
    const std::string injector_path_a = base::ToUtf8(injector_path_w);
    // DetourUpdateProcessWithDll expects LPCSTR* (non-const pointer), so the
    // local variable must not be const-qualified.
    LPCSTR injector_path_c = injector_path_a.c_str();

    const bool injected = ::DetourUpdateProcessWithDll(process_info->hProcess,
                                                       &injector_path_c, 1) ||
                          ::DetourProcessViaHelperW(
                              process_info->dwProcessId, injector_path_c,
                              reinterpret_cast<PDETOUR_CREATE_PROCESS_ROUTINEW>(
                                  params.create_process_func));
    if (!injected) {
      LOGE("CreateProcessAndInject: Detours injection failed");
      if (!KillProcessInfo(process_info)) {
        LOGE("CreateProcessAndInject: KillProcessInfo also failed");
      }
      return ERROR_TIMEOUT;
    }
  }

  LOGI("Process created: [{}] / [{}]", base::ToUtf8(params.application_name),
       base::ToUtf8(params.command_line));

  if (!requested_suspended) {
    const DWORD resume_ret = ::ResumeThread(process_info->hThread);
    if (resume_ret == static_cast<DWORD>(-1)) {
      const DWORD err = GetLastError();
      LOGE("CreateProcessAndInject: ResumeThread failed, error {}", err);
      if (!KillProcessInfo(process_info)) {
        LOGE("CreateProcessAndInject: KillProcessInfo also failed");
      }
      return err;
    }
  }

  return ERROR_SUCCESS;
}

}  // namespace injection
