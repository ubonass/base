// Compatibility shims for compilers that only provide draft C++17 support
// (e.g. GCC 6 with -std=c++1z).  When __cplusplus >= 201703L the standard
// library already provides these, so the polyfills are no-ops.
#ifndef BASE_CPP17_COMPAT_H_
#define BASE_CPP17_COMPAT_H_

#include <type_traits>

// MSVC reports an outdated __cplusplus value unless /Zc:__cplusplus is
// enabled, while _MSVC_LANG always reflects the active /std: mode.
#if defined(_MSVC_LANG)
#define BASE_CPLUSPLUS _MSVC_LANG
#else
#define BASE_CPLUSPLUS __cplusplus
#endif

// --- Variable templates (C++17 <type_traits>) ---
#if BASE_CPLUSPLUS < 201703L
namespace std {
template <class T>
constexpr bool is_floating_point_v = is_floating_point<T>::value;
template <class T>
constexpr bool is_integral_v = is_integral<T>::value;
template <class T, class U>
constexpr bool is_same_v = is_same<T, U>::value;
template <class T>
constexpr bool is_void_v = is_void<T>::value;
template <class Base, class Derived>
constexpr bool is_base_of_v = is_base_of<Base, Derived>::value;
}  // namespace std
#endif

// --- inline variables (C++17) ---
// GCC < 7 does not accept `inline` on variable declarations.
#if BASE_CPLUSPLUS >= 201703L
#define BASE_INLINE_CONSTEXPR inline constexpr
#define BASE_INLINE_VAR       inline
#else
#define BASE_INLINE_CONSTEXPR constexpr
#define BASE_INLINE_VAR       static
#endif

// --- [[maybe_unused]] (C++17 attribute) ---
// GCC < 7 warns (and -Werror promotes it to an error) on [[maybe_unused]].
#if BASE_CPLUSPLUS >= 201703L
#define BASE_MAYBE_UNUSED [[maybe_unused]]
#elif defined(__GNUC__)
#define BASE_MAYBE_UNUSED __attribute__((unused))
#else
#define BASE_MAYBE_UNUSED
#endif

#endif  // BASE_CPP17_COMPAT_H_
