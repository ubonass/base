

#ifndef BASE_SYNCHRONIZATION_MUTEX_H_
#define BASE_SYNCHRONIZATION_MUTEX_H_

#include "absl/base/attributes.h"
#include "absl/synchronization/mutex.h"

namespace aegix::base {

class MutexImpl final {
 public:
  MutexImpl() = default;
  MutexImpl(const MutexImpl&) = delete;
  MutexImpl& operator=(const MutexImpl&) = delete;

  void Lock() { mutex_.Lock(); }
  ABSL_MUST_USE_RESULT bool TryLock() { return mutex_.TryLock(); }
  void AssertHeld() const {
#if DCHECK_IS_ON
    mutex_.AssertHeld();
#endif
  }
  void Unlock() { mutex_.Unlock(); }

 private:
  absl::Mutex mutex_;
};

// The Mutex guarantees exclusive access and aims to follow Abseil semantics
// (i.e. non-reentrant etc).
class Mutex final {
 public:
  Mutex() = default;
  Mutex(const Mutex&) = delete;
  Mutex& operator=(const Mutex&) = delete;

  void Lock() { impl_.Lock(); }
  ABSL_MUST_USE_RESULT bool TryLock() { return impl_.TryLock(); }
  // Return immediately if this thread holds the mutex, or DCHECK_IS_ON==0.
  // Otherwise, may report an error (typically by crashing with a diagnostic),
  // or may return immediately.
  void AssertHeld() const { impl_.AssertHeld(); }
  void Unlock() { impl_.Unlock(); }

 private:
  MutexImpl impl_;
};

// MutexLock, for serializing execution through a scope.
class MutexLock final {
 public:
  MutexLock(const MutexLock&) = delete;
  MutexLock& operator=(const MutexLock&) = delete;

  explicit MutexLock(Mutex* mutex) : mutex_(mutex) { mutex->Lock(); }
  ~MutexLock() { mutex_->Unlock(); }

 private:
  Mutex* mutex_;
};

}  // namespace aegix::base

#endif  // BASE_SYNCHRONIZATION_MUTEX_H_
