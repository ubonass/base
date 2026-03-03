#ifndef BASE_ASYNC_H_
#define BASE_ASYNC_H_

#include <functional>
#include <future>
#include <type_traits>
#include <utility>

#include "type_reflect.h"
#include "units/time_delta.h"

namespace base {

// ----------------------------------------------------------------
// Trait: HasIsCurrent<E>
//
// True when Executor provides a no-arg IsCurrent() method.
// Used by sync_call to detect same-thread calls and avoid deadlock.
// ----------------------------------------------------------------
DEFINE_HAS_METHOD(IsCurrent)

// ----------------------------------------------------------------
// Trait: PostTaskExpr<E>
//
// Expression template that checks whether E::PostTask can accept
// a std::function<void()>.  Works for both template PostTask(F&&)
// and concrete PostTask(std::function<void()>) overloads.
// ----------------------------------------------------------------
template <typename E>
using PostTaskExpr =
    decltype(std::declval<E>().PostTask(std::declval<std::function<void()>>()));

// ----------------------------------------------------------------
// Trait: PostDelayedTaskExpr<E>
//
// Expression template that checks whether E::PostDelayedTask is
// callable with a task and a TimeDelta.  The actual signature is:
//
//   void PostDelayedTask(absl::AnyInvocable<void() &&> task,
//                        TimeDelta delay,
//                        std::optional<Timestamp> start_time = ...,
//                        const Location& location = ...);
//
// std::function<void()> is used as the task argument because it is
// implicitly convertible to absl::AnyInvocable<void() &&>, so the
// detection is accurate without pulling in absl headers here.
// The two trailing defaulted parameters are omitted from the check.
// ----------------------------------------------------------------
template <typename E>
using PostDelayedTaskExpr = decltype(std::declval<E>().PostDelayedTask(
    std::declval<std::function<void()>>(),
    std::declval<TimeDelta>()));

// ----------------------------------------------------------------
// sync_call(executor, func)
//
// Posts `func` to `executor` and blocks the calling thread until
// the task completes, propagating any exception thrown by `func`.
// Returns whatever `func` returns (void included).
//
// Deadlock protection
//   If Executor provides IsCurrent() and sync_call is called from
//   the executor's own thread, func() is invoked directly without
//   posting, avoiding a guaranteed deadlock.
//
// Executor requirements
//   void PostTask(callable)   — schedule a void() work item
//   bool IsCurrent() const    — optional; enables same-thread shortcut
// ----------------------------------------------------------------
template <typename Executor, typename Func>
auto sync_call(Executor& executor, Func&& func) {
  static_assert(IsDetectedV<Executor, PostTaskExpr>,
                "Executor must provide a PostTask(callable) method");

  using RetType = std::invoke_result_t<Func>;

  // Same-thread shortcut: detected at compile time via HasIsCurrent,
  // checked at runtime only when the method actually exists.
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

// ----------------------------------------------------------------
// async_call(executor, func)
//
// Fire-and-forget: posts `func` to `executor` and returns immediately.
// The return value of `func` (if any) is discarded.
// Exceptions thrown by `func` propagate inside the executor thread
// and are not observed by the caller.
//
// Executor requirements
//   void PostTask(callable)   — schedule a void() work item
// ----------------------------------------------------------------
template <typename Executor, typename Func>
void async_call(Executor& executor, Func&& func) {
  static_assert(IsDetectedV<Executor, PostTaskExpr>,
                "Executor must provide a PostTask(callable) method");
  executor.PostTask(std::forward<Func>(func));
}

// ----------------------------------------------------------------
// async_call(executor, func, delay)
//
// Fire-and-forget with a delay: schedules `func` to run on `executor`
// after `delay` and returns immediately.
// The return value of `func` (if any) is discarded.
// Exceptions thrown by `func` propagate inside the executor thread
// and are not observed by the caller.
//
// Executor requirements
//   void PostDelayedTask(callable, TimeDelta)   — schedule a delayed task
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
