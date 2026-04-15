#ifndef BASE_CORE_MACROS_H
#define BASE_CORE_MACROS_H

// Default calling convention used by DECL_WRAPPER / IMPL_WRAPPER / DEF_WRAPPER
// / DEF_STUB.  On x64 all calling conventions collapse to the Microsoft x64
// ABI, so the annotation is a no-op.  On x86 we use __cdecl (the standard C
// default); use DECL_WRAPPER_FASTCALL for __fastcall and
// DECL_WRAPPER_DECORATED for __stdcall functions.
#ifndef __CALLCONV
#ifdef _WIN64
#define __CALLCONV __cdecl
#else
#define __CALLCONV __stdcall
#endif
#endif

#if __cplusplus >= 201703L
#define NODISCARD [[nodiscard]]
#else
#define NODISCARD
#endif

#if _HAS_CXX20
#define ENABLE_MAKE_SHARED                                                     \
  template <class _Ty, class... _Types,                                        \
            std::void_t<decltype(::new (static_cast<void*>(                    \
                _STD declval<_Ty*>())) _Ty(_STD declval<_Types>()...))>*>      \
  friend constexpr _Ty*                                                        \
  std::construct_at(_Ty* const _Location, _Types&&... _Args) noexcept(         \
      noexcept(::new (static_cast<void*>(_Location))                           \
                   _Ty(_STD forward<_Types>(_Args)...)));                      \
  template <class _Ty, class... _Types>                                        \
  friend void std::_Construct_in_place(_Ty& _Obj, _Types&&... _Args) noexcept( \
      is_nothrow_constructible_v<_Ty, _Types...>)
#else
#define ENABLE_MAKE_SHARED                                                     \
  template <class _Ty, class... _Types>                                        \
  friend void std::_Construct_in_place(_Ty& _Obj, _Types&&... _Args) noexcept( \
      is_nothrow_constructible_v<_Ty, _Types...>)
#endif  // _HAS_CXX20

#if defined(_MSC_VER)

#define FORCE_INLINE __forceinline
#define NO_INLINE __declspec(noinline)
#define NORETURN __declspec(noreturn)
#elif defined(__GNUC__)

#define FORCE_INLINE __attribute__((__always_inline__))
#define NO_INLINE __attribute__((__noinline__))
#define NORETURN __attribute__((__noreturn__))
#else

#define FORCE_INLINE
#define NO_INLINE
#define NORETURN
#endif

#include "platform.h"

#endif  // BASE_CORE_MACROS_H