#ifndef CORE_UTILITY_H
#define CORE_UTILITY_H

#include <string>
#include <string_view>

namespace core {

// ---------------------------------------------------------------------------
// System / application queries
// ---------------------------------------------------------------------------

int GetCurrentProcessSystemDpi();

long long GetCurrentModuleProductVersionNumber();

std::string GetCurrentModuleProductVersionString();

std::wstring_view GetCurrentModuleFolder();

}  // namespace core

#endif  // CORE_UTILITY_H
