#ifndef BASE_ASYNC_H_
#define BASE_ASYNC_H_

#include <functional>
#include <future>
#include <type_traits>
#include <utility>

#include "cpp17_compat.h"
#include "type_reflect.h"
#include "units/time_delta.h"

namespace base {

// ----------------------------------------------------------------
// Trait: HasIsCurrent<E>
// ----------------------------------------------------------------
DEFINE_HAS_METHOD(IsCurrent)

// ----------------------------------------------------------------
// Trait: PostTaskExpr<E>
// ----------------------------------------------------------------
template <typename E>
using PostTaskExpr =
    decltype(std::declval<E>().PostTask(std::declval<std::function<void()>>()));

// ----------------------------------------------------------------
// Trait: PostDelayedTaskExpr<E>
// ----------------------------------------------------------------
template <typename E>
using PostDelayedTaskExpr = decltype(std::declval<E>().PostDelayedTask(
    std::declval<std::function<void()>>(),
    std::declval<TimeDelta>()));

#if __cplusplus >= 201703L
// =================================================================
// C++17 path — uses if constexpr and std::invoke_result_t
// =================================================================

template <typename Executor, typename Func>
auto sync_call(Executor& executor, Func&& func) {
  static_assert(IsDetectedV<Executor, PostTaskExpr>,
                "Executor must provide a PostTask(callable) method");

  using RetType = std::invoke_result_t<Func>;

  if constexpr (HasIsCurrent<Executor>::value) {
    if (executor.IsCurrent()) {
      return func();
    }
  }

  std::promise<RetType> promise;
  auto future = promise.get_future();

  executor.PostTask(
      [p = std::move(promise), f = std::forward<Func>(func)]() mutable {
        try {
          if constexpr (std::is_void_v<RetType>) {
            f();
            p.set_value();
          } else {
            p.set_value(f());
          }
        } catch (...) {
          p.set_exception(std::current_exception());
        }
      });

  return future.get();
}

#else
// =================================================================
// Pre-C++17 path (GCC 6) — SFINAE overloads instead of if constexpr
// =================================================================

namespace internal {

template <typename Executor>
bool is_on_executor_thread(Executor& e, std::true_type) {
  return e.IsCurrent();
}

template <typename Executor>
bool is_on_executor_thread(Executor&, std::false_type) {
  return false;
}

}  // namespace internal

// sync_call — non-void overload
template <typename Executor, typename Func,
          typename std::enable_if<
              !std::is_void<decltype(std::declval<Func>()())>::value,
              int>::type = 0>
auto sync_call(Executor& executor, Func&& func) -> decltype(func()) {
  static_assert(IsDetectedV<Executor, PostTaskExpr>,
                "Executor must provide a PostTask(callable) method");

  if (internal::is_on_executor_thread(executor, HasIsCurrent<Executor>{}))
    return func();

  using RetType = decltype(func());
  std::promise<RetType> promise;
  auto future = promise.get_future();

  executor.PostTask(
      [&promise, f = std::forward<Func>(func)]() mutable {
        try {
          promise.set_value(f());
        } catch (...) {
          promise.set_exception(std::current_exception());
        }
      });

  return future.get();
}

// sync_call — void overload
template <typename Executor, typename Func,
          typename std::enable_if<
              std::is_void<decltype(std::declval<Func>()())>::value,
              int>::type = 0>
void sync_call(Executor& executor, Func&& func) {
  static_assert(IsDetectedV<Executor, PostTaskExpr>,
                "Executor must provide a PostTask(callable) method");

  if (internal::is_on_executor_thread(executor, HasIsCurrent<Executor>{})) {
    func();
    return;
  }

  std::promise<void> promise;
  auto future = promise.get_future();

  executor.PostTask(
      [&promise, f = std::forward<Func>(func)]() mutable {
        try {
          f();
          promise.set_value();
        } catch (...) {
          promise.set_exception(std::current_exception());
        }
      });

  future.get();
}

#endif  // __cplusplus >= 201703L

// ----------------------------------------------------------------
// async_call(executor, func)
// ----------------------------------------------------------------
template <typename Executor, typename Func>
void async_call(Executor& executor, Func&& func) {
  static_assert(IsDetectedV<Executor, PostTaskExpr>,
                "Executor must provide a PostTask(callable) method");
  executor.PostTask(std::forward<Func>(func));
}

// ----------------------------------------------------------------
// async_call(executor, func, delay)
// ----------------------------------------------------------------
template <typename Executor, typename Func>
void async_call(Executor& executor, Func&& func, TimeDelta delay) {
  static_assert(
      IsDetectedV<Executor, PostDelayedTaskExpr>,
      "Executor must provide a PostDelayedTask(callable, TimeDelta) method");
  executor.PostDelayedTask(std::forward<Func>(func), delay);
}
}  // namespace base

#endif  // BASE_ASYNC_H_
