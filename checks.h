#ifndef BASE_CHECKS_H
#define BASE_CHECKS_H

// If you for some reason need to know if DCHECKs are on, test the value of
// DCHECK_IS_ON. (Test its value, not if it's defined; it'll always be
// defined, to either a true or a false value.)
#if !defined(NDEBUG) || defined(DCHECK_ALWAYS_ON)
#define DCHECK_IS_ON 1
#else
#define DCHECK_IS_ON 0
#endif

#define RET_VOID \
  ::base::checks_impl::VoidReturn {}

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>

// clang-format off
#include "macros.h"
// clang-format on

#include "absl/base/config.h"
// absl/strings/has_absl_stringify.h was introduced in absl LTS 20240116.
// Older LTS versions (e.g. 20220623) don't ship the header.
#if defined(ABSL_LTS_RELEASE_VERSION) && ABSL_LTS_RELEASE_VERSION >= 20240116
#  include "absl/strings/has_absl_stringify.h"
#  define BASE_HAS_ABSL_STRINGIFY 1
#else
#  define BASE_HAS_ABSL_STRINGIFY 0
   // Provide a fallback that is always false so the enum->underlying_type
   // overload is always selected on older absl builds.
   namespace absl {
   template <typename T> struct HasAbslStringify : std::false_type {};
   }  // namespace absl
#endif
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "logging.h"
#include "numerics/safe_compare.h"


namespace base {
namespace checks_impl {

enum class CheckArgType : int8_t {
  kEnd = 0,
  kInt,
  kLong,
  kLongLong,
  kUInt,
  kULong,
  kULongLong,
  kDouble,
  kLongDouble,
  kCharP,
  kStdString,
  kStringView,
  kVoidP,

  // kCheckOp doesn't represent an argument type. Instead, it is sent as the
  // first argument from CHECK_OP to make FatalLog use the next two
  // arguments to build the special CHECK_OP error message
  // (the "a == b (1 vs. 2)" bit).
  kCheckOp,
};

// These two functions are public so they can be overridden from
// webrtc_overrides in chromium.
void WriteMessageLog(LogLevel level,
                     const char* file,
                     int line,
                     absl::string_view output,
                     bool error_abort = false);

void WriteMessageLog(LogLevel level,
                     absl::string_view output,
                     bool error_abort = false);

void WriteMessageLogV(LogLevel level,
                      const char* file,
                      int line,
                      const char* message,
                      bool error_abort,
                      const CheckArgType* fmt,
                      ...);

// Wrapper for log arguments. Only ever make values of this type with the
// MakeVal() functions.
template <CheckArgType N, typename T>
struct Val {
  static constexpr CheckArgType Type() { return N; }
  T GetVal() const { return val; }
  T val;
};

// Case for when we need to construct a temp string and then print that.
// (We can't use Val<CheckArgType::kStdString, const std::string*>
// because we need somewhere to store the temp string.)
struct ToStringVal {
  static constexpr CheckArgType Type() { return CheckArgType::kStdString; }
  const std::string* GetVal() const { return &val; }
  std::string val;
};

inline Val<CheckArgType::kInt, int> MakeVal(int x) {
  return {x};
}

inline Val<CheckArgType::kLong, long> MakeVal(long x) {
  return {x};
}

inline Val<CheckArgType::kLongLong, long long> MakeVal(long long x) {
  return {x};
}

inline Val<CheckArgType::kUInt, unsigned int> MakeVal(unsigned int x) {
  return {x};
}

inline Val<CheckArgType::kULong, unsigned long> MakeVal(unsigned long x) {
  return {x};
}

inline Val<CheckArgType::kULongLong, unsigned long long> MakeVal(
    unsigned long long x) {
  return {x};
}

inline Val<CheckArgType::kDouble, double> MakeVal(double x) {
  return {x};
}

inline Val<CheckArgType::kLongDouble, long double> MakeVal(long double x) {
  return {x};
}

inline Val<CheckArgType::kCharP, const char*> MakeVal(const char* x) {
  return {x};
}

inline Val<CheckArgType::kStdString, const std::string*> MakeVal(
    const std::string& x) {
  return {&x};
}

inline Val<CheckArgType::kStringView, const absl::string_view*> MakeVal(
    const absl::string_view& x) {
  return {&x};
}

inline Val<CheckArgType::kVoidP, const void*> MakeVal(const void* x) {
  return {x};
}

template <typename T>
inline Val<CheckArgType::kVoidP, const void*> MakeVal(
    const std::shared_ptr<T>& p) {
  return {p.get()};
}

// The enum class types are not implicitly convertible to arithmetic types.
template <typename T,
          std::enable_if_t<std::is_enum<T>::value &&
                           !absl::HasAbslStringify<T>::value &&
                           !std::is_arithmetic<T>::value>* = nullptr>
inline decltype(MakeVal(std::declval<std::underlying_type_t<T>>())) MakeVal(
    T x) {
  return {static_cast<std::underlying_type_t<T>>(x)};
}

template <typename T,
          std::enable_if_t<absl::HasAbslStringify<T>::value>* = nullptr>
ToStringVal MakeVal(const T& x) {
  return {absl::StrCat(x)};
}

// Ephemeral type that represents the result of the logging << operator.
template <typename... Ts>
class LogStreamer;

// Base case: Before the first << argument.
template <>
class LogStreamer<> final {
 public:
  template <typename U,
            typename V = decltype(MakeVal(std::declval<U>())),
            std::enable_if_t<std::is_arithmetic<U>::value ||
                             std::is_enum<U>::value>* = nullptr>
  FORCE_INLINE LogStreamer<V> operator<<(U arg) const {
    return LogStreamer<V>(MakeVal(arg), this);
  }

  template <typename U,
            typename V = decltype(MakeVal(std::declval<U>())),
            std::enable_if_t<!std::is_arithmetic<U>::value &&
                             !std::is_enum<U>::value>* = nullptr>
  FORCE_INLINE LogStreamer<V> operator<<(const U& arg) const {
    return LogStreamer<V>(MakeVal(arg), this);
  }

  template <typename... Us>
  FORCE_INLINE static void Call(LogLevel level,
                                const char* file,
                                const int line,
                                const char* message,
                                bool error_abort,
                                const Us&... args) {
    static constexpr CheckArgType t[] = {Us::Type()..., CheckArgType::kEnd};
    WriteMessageLogV(level, file, line, message, error_abort, t,
                     args.GetVal()...);
  }

  template <typename... Us>
  FORCE_INLINE static void CallCheckOp(LogLevel level,
                                       const char* file,
                                       const int line,
                                       const char* message,
                                       bool error_abort,
                                       const Us&... args) {
    static constexpr CheckArgType t[] = {CheckArgType::kCheckOp, Us::Type()...,
                                         CheckArgType::kEnd};
    WriteMessageLogV(level, file, line, message, error_abort, t,
                     args.GetVal()...);
  }
};

// Inductive case: We've already seen at least one << argument. The most recent
// one had type `T`, and the earlier ones had types `Ts`.
template <typename T, typename... Ts>
class LogStreamer<T, Ts...> final {
 public:
  FORCE_INLINE LogStreamer(T arg, const LogStreamer<Ts...>* prior)
      : arg_(arg), prior_(prior) {}

  template <typename U,
            typename V = decltype(MakeVal(std::declval<U>())),
            std::enable_if_t<std::is_arithmetic<U>::value ||
                             std::is_enum<U>::value>* = nullptr>
  FORCE_INLINE LogStreamer<V, T, Ts...> operator<<(U arg) const {
    return LogStreamer<V, T, Ts...>(MakeVal(arg), this);
  }

  template <typename U,
            typename V = decltype(MakeVal(std::declval<U>())),
            std::enable_if_t<!std::is_arithmetic<U>::value &&
                             !std::is_enum<U>::value>* = nullptr>
  FORCE_INLINE LogStreamer<V, T, Ts...> operator<<(const U& arg) const {
    return LogStreamer<V, T, Ts...>(MakeVal(arg), this);
  }

  template <typename... Us>
  FORCE_INLINE void Call(LogLevel level,
                         const char* file,
                         const int line,
                         const char* message,
                         bool error_abort,
                         const Us&... args) const {
    prior_->Call(level, file, line, message, error_abort, arg_, args...);
  }

  template <typename... Us>
  FORCE_INLINE void CallCheckOp(LogLevel level,
                                const char* file,
                                const int line,
                                const char* message,
                                bool error_abort,
                                const Us&... args) const {
    prior_->CallCheckOp(level, file, line, message, error_abort, arg_, args...);
  }

 private:
  // The most recent argument.
  T arg_;

  // Earlier arguments.
  const LogStreamer<Ts...>* prior_;
};

// Sentinel type used by R_ECHECK to represent a void return.
// RET_VOID expands to an instance of this type; the VoidReturn
// specialization of CheckOrReturnHelper then issues a void return.
struct VoidReturn {};

// Helper that makes R_ECHECK support the << streaming syntax.
//
// When the check fails the macro expands to:
//   return CheckOrReturnHelper<T>(val, ...) & LogStreamer<>() << extra...
// Operator precedence ensures << binds tighter than &, so the full
// LogStreamer chain is built first and then passed to operator&, which
// logs the message (non-fatally) and returns the stored value.
template <typename ReturnType>
class CheckOrReturnHelper final {
 public:
  CheckOrReturnHelper(ReturnType return_val,
                      LogLevel level,
                      const char* file,
                      int line,
                      const char* message)
      : return_val_(return_val),
        level_(level),
        file_(file),
        line_(line),
        message_(message) {}

  template <typename... Ts>
  FORCE_INLINE ReturnType operator&(const LogStreamer<Ts...>& streamer) const {
    streamer.Call(level_, file_, line_, message_, /*error_abort=*/false);
    return return_val_;
  }

 private:
  ReturnType return_val_;
  LogLevel level_;
  const char* file_;
  int line_;
  const char* message_;
};

// Void specialization: operator& returns void so that
//   return CheckOrReturnHelper<VoidReturn>(...) & LogStreamer<>()
// is a valid return statement in a void function.
template <>
class CheckOrReturnHelper<VoidReturn> final {
 public:
  CheckOrReturnHelper(VoidReturn,
                      LogLevel level,
                      const char* file,
                      int line,
                      const char* message)
      : level_(level), file_(file), line_(line), message_(message) {}

  template <typename... Ts>
  FORCE_INLINE void operator&(const LogStreamer<Ts...>& streamer) const {
    streamer.Call(level_, file_, line_, message_, /*error_abort=*/false);
  }

 private:
  LogLevel level_;
  const char* file_;
  int line_;
  const char* message_;
};

template <bool isCheckOp>
class FatalLogCall final {
 public:
  FatalLogCall(LogLevel level,
               const char* file,
               int line,
               const char* message,
               bool error_abort = false)
      : level_(level),
        file_(file),
        line_(line),
        message_(message),
        error_abort_(error_abort) {}

  // This can be any binary operator with precedence lower than <<.
  template <typename... Ts>
  FORCE_INLINE void operator&(const LogStreamer<Ts...>& streamer) {
    isCheckOp
        ? streamer.CallCheckOp(level_, file_, line_, message_, error_abort_)
        : streamer.Call(level_, file_, line_, message_, error_abort_);
  }

 private:
  LogLevel level_;
  const char* file_;
  int line_;
  const char* message_;
  bool error_abort_;
};

#if DCHECK_IS_ON

// Be helpful, and include file and line in the CHECK_NOTREACHED error
// message.
#define UNREACHABLE_FILE_AND_LINE_CALL_ARGS __FILE__, __LINE__
void UnreachableCodeReached(const char* file, int line);

#else

// Be mindful of binary size, and don't include file and line in the
// CHECK_NOTREACHED error message.
#define UNREACHABLE_FILE_AND_LINE_CALL_ARGS
void UnreachableCodeReached();

#endif

}  // namespace checks_impl

// The actual stream used isn't important. We reference `ignored` in the code
// but don't evaluate it; this is to avoid "unused variable" warnings (we do so
// in a particularly convoluted way with an extra ?: because that appears to be
// the simplest construct that keeps Visual Studio from complaining about
// condition being unused).
#define EAT_STREAM_PARAMETERS(condition)                                       \
  (condition)                                                                  \
      ? static_cast<void>(0)                                                   \
      : ::base::checks_impl::FatalLogCall<false>(                              \
            ::base::LogLevel::kError, __FILE__, __LINE__, #condition, false) & \
            ::base::checks_impl::LogStreamer<>()

// Call EAT_STREAM_PARAMETERS with an argument that fails to compile if
// values of the same types as `a` and `b` can't be compared with the given
// operation, and that would evaluate `a` and `b` if evaluated.
#define EAT_STREAM_PARAMETERS_OP(op, val1, val2)          \
  ::base::Safe##op((val1), (val2))                        \
      ? static_cast<void>(0)                              \
      : ::base::checks_impl::FatalLogCall<true>(          \
            ::base::LogLevel::kError, __FILE__, __LINE__, \
            #val1 " " #op " " #val2, false) &             \
            ::base::checks_impl::LogStreamer<>() << (val1) << (val2)

// CHECK dies with a fatal error if condition is not true. It is *not*
// controlled by NDEBUG or anything else, so the check will be executed
// regardless of compilation mode.
//
// We make sure CHECK et al. always evaluates `condition`, as
// doing CHECK(FunctionWithSideEffect()) is a common idiom.
//
// CHECK_OP is a helper macro for binary operators.
// Don't use this macro directly in your code, use CHECK_EQ et al below.
#define CHECK(condition)                                                      \
  (condition)                                                                 \
      ? static_cast<void>(0)                                                  \
      : ::base::checks_impl::FatalLogCall<false>(                             \
            ::base::LogLevel::kError, __FILE__, __LINE__, #condition, true) & \
            ::base::checks_impl::LogStreamer<>()

#define CHECK_OP(name, op, val1, val2)                    \
  ::base::Safe##name((val1), (val2))                      \
      ? static_cast<void>(0)                              \
      : ::base::checks_impl::FatalLogCall<true>(          \
            ::base::LogLevel::kError, __FILE__, __LINE__, \
            #val1 " " #op " " #val2, true) &              \
            ::base::checks_impl::LogStreamer<>() << (val1) << (val2)

#define CHECK_EQ(val1, val2) CHECK_OP(Eq, ==, val1, val2)
#define CHECK_NE(val1, val2) CHECK_OP(Ne, !=, val1, val2)
#define CHECK_LE(val1, val2) CHECK_OP(Le, <=, val1, val2)
#define CHECK_LT(val1, val2) CHECK_OP(Lt, <, val1, val2)
#define CHECK_GE(val1, val2) CHECK_OP(Ge, >=, val1, val2)
#define CHECK_GT(val1, val2) CHECK_OP(Gt, >, val1, val2)

// The DCHECK macro is equivalent to CHECK except that it only generates
// code in debug builds. It does reference the condition parameter in all cases,
// though, so callers won't risk getting warnings about unused variables.
#if DCHECK_IS_ON
#define DCHECK(condition) CHECK(condition)
#define DCHECK_EQ(v1, v2) CHECK_EQ(v1, v2)
#define DCHECK_NE(v1, v2) CHECK_NE(v1, v2)
#define DCHECK_LE(v1, v2) CHECK_LE(v1, v2)
#define DCHECK_LT(v1, v2) CHECK_LT(v1, v2)
#define DCHECK_GE(v1, v2) CHECK_GE(v1, v2)
#define DCHECK_GT(v1, v2) CHECK_GT(v1, v2)
#else
#define DCHECK(condition) EAT_STREAM_PARAMETERS(condition)
#define DCHECK_EQ(v1, v2) EAT_STREAM_PARAMETERS_OP(Eq, v1, v2)
#define DCHECK_NE(v1, v2) EAT_STREAM_PARAMETERS_OP(Ne, v1, v2)
#define DCHECK_LE(v1, v2) EAT_STREAM_PARAMETERS_OP(Le, v1, v2)
#define DCHECK_LT(v1, v2) EAT_STREAM_PARAMETERS_OP(Lt, v1, v2)
#define DCHECK_GE(v1, v2) EAT_STREAM_PARAMETERS_OP(Ge, v1, v2)
#define DCHECK_GT(v1, v2) EAT_STREAM_PARAMETERS_OP(Gt, v1, v2)
#endif

#define UNREACHABLE_CODE_HIT false
#define DCHECK_NOTREACHED() DCHECK(UNREACHABLE_CODE_HIT)

// Kills the process with an error message. Never returns. Use when you wish to
// assert that a point in the code is never reached.
#define CHECK_NOTREACHED()                       \
  do {                                           \
    ::base::checks_impl::UnreachableCodeReached( \
        UNREACHABLE_FILE_AND_LINE_CALL_ARGS);    \
  } while (0)

#define FATAL()                                                                \
  ::base::checks_impl::FatalLogCall<false>(::base::LogLevel::kError, __FILE__, \
                                           __LINE__, "FATAL()", true) &        \
      ::base::checks_impl::LogStreamer<>()

// Performs the integer division a/b and returns the result. CHECKs that the
// remainder is zero.
template <typename T>
inline T CheckedDivExact(T a, T b) {
  CHECK_EQ(a % b, 0) << a << " is not evenly divisible by " << b;
  return a / b;
}

// R_ECHECK(condition, returnValue) logs a non-fatal message and returns
// returnValue when condition is false; falls through silently when true.
//
// The << operator is supported for extra context, just like CHECK:
//   R_ECHECK(ptr != nullptr, false) << "ptr was null";
//
// For void functions use the RET_VOID sentinel:
//   R_ECHECK(ok, RET_VOID) << "something went wrong";
//
// Implementation note: the `for` loop (which executes its body at most once)
// lets the return statement be an expression, so the << chain is parsed as
// part of that expression before the semicolon.  This avoids the dangling-else
// problem that a bare `if` would introduce.
// clang-format off
#define R_CHECK_IMPL(level, condition, returnValue, ...)                       \
  for (bool _check_cond_ = static_cast<bool>(condition); !_check_cond_;)       \
    return ::base::checks_impl::CheckOrReturnHelper<                             \
              std::decay_t<decltype(returnValue)>>((returnValue), (level),      \
                                                    __FILE__, __LINE__,          \
                                                    #condition, ##__VA_ARGS__) & \
          ::base::checks_impl::LogStreamer<>()
// clang-format on

#define R_ECHECK(condition, returnValue, ...) \
  R_CHECK_IMPL(::base::LogLevel::kError, condition, returnValue, ##__VA_ARGS__)

#define R_WCHECK(condition, returnValue, ...)                      \
  R_CHECK_IMPL(::base::LogLevel::kWarning, condition, returnValue, \
               ##__VA_ARGS__)
}  // namespace base

#endif  // BASE_CHECKS_H
