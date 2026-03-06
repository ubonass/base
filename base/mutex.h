

#ifndef BASE_SYNCHRONIZATION_MUTEX_H_
#define BASE_SYNCHRONIZATION_MUTEX_H_

#include "absl/base/attributes.h"
#include "absl/synchronization/mutex.h"

namespace base {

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

  void ReaderLock() { mutex_.ReaderLock(); }
  ABSL_MUST_USE_RESULT bool TryReaderLock() { return mutex_.ReaderTryLock(); }
  void AssertReaderHeld() const {
#if DCHECK_IS_ON
    mutex_.AssertReaderHeld();
#endif
  }
  void ReaderUnlock() { mutex_.ReaderUnlock(); }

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

  void ReaderLock() { impl_.ReaderLock(); }
  ABSL_MUST_USE_RESULT bool TryReaderLock() { return impl_.TryReaderLock(); }
  void AssertReaderHeld() const { impl_.AssertReaderHeld(); }
  void ReaderUnlock() { impl_.ReaderUnlock(); }

 private:
  MutexImpl impl_;
};

// MutexLock acquires exclusive (write) access for the duration of a scope.
class MutexLock final {
 public:
  MutexLock(const MutexLock&) = delete;
  MutexLock& operator=(const MutexLock&) = delete;

  explicit MutexLock(Mutex* mutex) : mutex_(mutex) { mutex->Lock(); }
  ~MutexLock() { mutex_->Unlock(); }

 private:
  Mutex* mutex_;
};

// ReaderMutexLock acquires shared (read) access for the duration of a scope.
// Multiple threads may hold a ReaderMutexLock simultaneously; no thread may
// hold a MutexLock at the same time.
class ReaderMutexLock final {
 public:
  ReaderMutexLock(const ReaderMutexLock&) = delete;
  ReaderMutexLock& operator=(const ReaderMutexLock&) = delete;

  explicit ReaderMutexLock(Mutex* mutex) : mutex_(mutex) {
    mutex->ReaderLock();
  }
  ~ReaderMutexLock() { mutex_->ReaderUnlock(); }

 private:
  Mutex* mutex_;
};

// RAII helper that temporarily releases a Mutex, then reacquires it on
// destruction. Use inside a base::MutexLock scope to yield the lock during a
// blocking OS wait without losing RAII safety on early returns.
//
//   MutexLock guard(&lock_);
//   // ... set up I/O ...
//   { ScopedUnlock unlock(&lock_); ::WaitForSingleObject(ev, INFINITE); }
//   // lock_ is held again here
class ScopedUnlock {
 public:
  explicit ScopedUnlock(Mutex* mutex) : mutex_(mutex) { mutex_->Unlock(); }
  ~ScopedUnlock() { mutex_->Lock(); }
  ScopedUnlock(const ScopedUnlock&) = delete;
  ScopedUnlock& operator=(const ScopedUnlock&) = delete;
 private:
  Mutex* mutex_;
};

}  // namespace base

#endif  // BASE_SYNCHRONIZATION_MUTEX_H_
