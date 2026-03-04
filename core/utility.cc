#include "utility.h"

#include <windows.h>

#include <mutex>
#include <string>
#include <vector>

#include "base/logging.h"
#include "base/mutex.h"
#include "base/checks.h"

namespace core {

int GetCurrentProcessSystemDpi() {
  HMODULE dll = GetModuleHandle(TEXT("user32.dll"));
  if (dll == nullptr) {
    LOGE("GetModuleHandle for user32.dll failed, last error is {}",
         GetLastError());
    return 96;
  }

  using GetSystemDpiForProcessFunc = UINT(WINAPI*)(HANDLE);
  auto func = reinterpret_cast<GetSystemDpiForProcessFunc>(
      GetProcAddress(dll, "GetSystemDpiForProcess"));
  if (func == nullptr) {
    LOGE("GetProcAddress for GetSystemDpiForProcess failed, last error is {}",
         GetLastError());
    return 96;
  }

  return static_cast<int>(func(GetCurrentProcess()));
}

// ---------------------------------------------------------------------------
// Version cache — loaded exactly once on first use, thread-safe via
// std::call_once.  Both the numeric and string forms are computed together
// so the two public accessors share a single initialization.
// ---------------------------------------------------------------------------

namespace {

struct VersionCache {
  static std::once_flag s_once;
  static long long s_number;
  static std::string s_string;

  // Read the product version from the current exe's VERSIONINFO resource.
  // Returns 0 on any failure; errors are logged but not fatal.
  static long long ReadNumber() {
    char exe[MAX_PATH] = {};
    DWORD ret =
        GetModuleFileNameA(nullptr, exe, static_cast<DWORD>(sizeof(exe)));
    if (ret == 0 || ret == static_cast<DWORD>(sizeof(exe))) {
      LOGE("GetModuleFileNameA failed with {}, last error {}", ret,
           GetLastError());
      return 0;
    }

    const DWORD info_size = GetFileVersionInfoSizeA(exe, nullptr);
    if (info_size == 0) {
      LOGE("GetFileVersionInfoSizeA failed, last error {}", GetLastError());
      return 0;
    }

    std::vector<BYTE> info(info_size);
    if (!GetFileVersionInfoA(exe, 0, info_size, info.data())) {
      LOGE("GetFileVersionInfoA failed, last error {}", GetLastError());
      return 0;
    }

    VS_FIXEDFILEINFO* fi = nullptr;
    UINT fi_size = 0;
    if (!VerQueryValueA(info.data(), "\\", reinterpret_cast<LPVOID*>(&fi),
                        &fi_size)) {
      LOGE("VerQueryValueA failed");
      return 0;
    }

    return static_cast<long long>(HIWORD(fi->dwProductVersionMS)) * 1'000'000 +
           static_cast<long long>(LOWORD(fi->dwProductVersionMS)) * 1'000 +
           static_cast<long long>(HIWORD(fi->dwProductVersionLS));
  }

  static void Load() {
    s_number = ReadNumber();
    s_string = std::to_string(s_number / 1'000'000) + "." +
               std::to_string((s_number % 1'000'000) / 1'000) + "." +
               std::to_string(s_number % 1'000);
  }
};

std::once_flag VersionCache::s_once;
long long VersionCache::s_number = 0;
std::string VersionCache::s_string;

}  // namespace

long long GetCurrentModuleProductVersionNumber() {
  std::call_once(VersionCache::s_once, VersionCache::Load);
  return VersionCache::s_number;
}

std::string GetCurrentModuleProductVersionString() {
  std::call_once(VersionCache::s_once, VersionCache::Load);
  return VersionCache::s_string;
}

// ---------------------------------------------------------------------------
// GetCurrentModuleFolder
//
// Returns the directory of the DLL or EXE that was linked with this function,
// always with a trailing backslash.
//
// Because 'core' is a static library, the machine code of this function is
// embedded directly into whichever DLL or EXE links it.  At runtime the
// function uses its own code address to ask Windows "which file contains this
// instruction?" and then strips the filename to produce the directory.
//
// NOTE: The result is the on-disk location of the DLL/EXE file, NOT the
// process's current working directory (GetCurrentDirectory).
//
// Examples:
//   A.exe             links core, located at C:\MyApp\bin\A.exe
//     GetCurrentModuleFolder() -> L"C:\\MyApp\\bin\\"
//     // Typical use: resolve a sibling resource file
//     std::wstring cfg = std::wstring(folder) + L"config.ini";
//     // -> L"C:\\MyApp\\bin\\config.ini"
//
//   injector_x64.dll  links core, located at C:\MyApp\bin\injector_x64.dll
//     GetCurrentModuleFolder() -> L"C:\\MyApp\\bin\\"
//
// Return value:
//   A std::wstring_view backed by a static std::wstring that lives for the
//   lifetime of the process.  The view is always valid; callers do not need
//   to manage the underlying memory.  The result is computed once on the
//   first call and cached; subsequent calls return the cached value.
//   Thread-safe: writes use an exclusive lock, reads use a shared lock.
//
// Error handling:
//   If any underlying Win32 API call fails, FATAL is invoked and the
//   function does not return.  An empty or partial path is never returned.
// ---------------------------------------------------------------------------
std::wstring_view GetCurrentModuleFolder() {
  static base::Mutex s_mutex;
  static std::wstring s_folder;

  // Fast path: already initialized — shared lock, no contention.
  {
    base::ReaderMutexLock lock(&s_mutex);
    if (!s_folder.empty()) {
      return s_folder;
    }
  }

  // Slow path: compute once under exclusive lock.
  base::MutexLock lock(&s_mutex);
  if (s_folder.empty()) {  // re-check after acquiring exclusive lock
    HMODULE mod = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&GetCurrentModuleFolder),
                            &mod)) {
      FATAL() << "GetModuleHandleExW failed, last error is " << GetLastError();
    }
    wchar_t path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(mod, path, ARRAYSIZE(path));
    if (length == ARRAYSIZE(path) &&
        GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
      FATAL() << "Unable to compute path for calling module";
    }
    // Null-terminate just after the last backslash to strip the filename
    // while keeping the trailing backslash (e.g. "C:\MyApp\").
    wchar_t* const sep = wcsrchr(path, L'\\');
    if (sep) {
      *(sep + 1) = L'\0';
    }
    s_folder = path;
  }
  return s_folder;
}

}  // namespace core
