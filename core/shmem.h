#ifndef CORE_SHMEM_H
#define CORE_SHMEM_H

#include <functional>
#include <string>
#include <string_view>

// clang-format off
#include "base/macros.h"
// clang-format on

#if defined(__OS_WIN__)
#include <windows.h>
#endif

#include "base/checks.h"
#include "base/mutex.h"

namespace core {

// ---------------------------------------------------------------------------
// SharedMemoryBase
//
// Owns a Windows named file-mapping and its mapped view.
// Create-or-open semantics: on first open the `init` functor is called to
// populate the segment; subsequent openers skip the call.  Move-only.
// ---------------------------------------------------------------------------
class SharedMemoryBase {
 public:
  bool IsValid() const noexcept;

  NODISCARD void* Ptr();
  NODISCARD const void* Ptr() const;

 protected:
  // Create-or-open.  `name` is a UTF-8 logical identifier; `global` selects
  // the "Global\" vs "Local\" kernel-object namespace.
  SharedMemoryBase(std::string_view name,
                   bool global,
                   size_t size,
                   std::function<void(void*)> init);

  // Open-only.  Fatals if the segment does not already exist.
  SharedMemoryBase(std::string_view name, bool global);

  SharedMemoryBase(const SharedMemoryBase&) = delete;
  SharedMemoryBase& operator=(const SharedMemoryBase&) = delete;

  SharedMemoryBase(SharedMemoryBase&&) noexcept;
  ~SharedMemoryBase();

 private:
  std::wstring full_name_;  // Kernel-object name, e.g. L"Global\\Foo".
  std::string log_name_;    // UTF-8 copy for diagnostics.
  HANDLE mapping_ = nullptr;
  void* view_ = nullptr;
};

// ---------------------------------------------------------------------------
// SharedMemory<T>
//
// Type-safe wrapper: provides operator*/-> returning T* / T&.
// ---------------------------------------------------------------------------
template <typename T>
class SharedMemory : public SharedMemoryBase {
 public:
  SharedMemory(std::string_view name,
               bool global,
               std::function<void(void*)> init)
      : SharedMemoryBase(name, global, sizeof(T), std::move(init)) {}

  SharedMemory(std::string_view name, bool global)
      : SharedMemoryBase(name, global) {}

  SharedMemory(SharedMemory&&) noexcept = default;

  NODISCARD T* operator->() { return static_cast<T*>(Ptr()); }
  NODISCARD T& operator*() { return *static_cast<T*>(Ptr()); }
  NODISCARD const T* operator->() const { return static_cast<const T*>(Ptr()); }
  NODISCARD const T& operator*() const { return *static_cast<const T*>(Ptr()); }
};

// ---------------------------------------------------------------------------
// LockableSharedMemory<T>
//
// SharedMemory<T> with an embedded in-process base::Mutex.
// The nested Locked RAII guard provides exclusive access to the mapped data;
// call Lock() to acquire or TryLock() for a non-blocking attempt.
//
// NOTE: The mutex is in-process only.  For cross-process synchronisation use
// a separate named kernel mutex on top of SharedMemory<T>.
// ---------------------------------------------------------------------------
template <typename T>
class LockableSharedMemory {
 public:
  // ---- Access guard -------------------------------------------------------
  // Holds the mutex while alive; releases on Unlock() or destruction.
  class Locked {
   public:
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;

    Locked(Locked&& o) noexcept
        : mutex_(o.mutex_), held_(o.held_), mem_(o.mem_) {
      o.held_ = false;
      o.mutex_ = nullptr;
    }

    Locked& operator=(Locked&& o) noexcept {
      if (held_ && mutex_) {
        mutex_->Unlock();
      }
      mutex_ = o.mutex_;
      held_ = o.held_;
      mem_ = o.mem_;
      o.held_ = false;
      o.mutex_ = nullptr;
      return *this;
    }

    ~Locked() {
      if (held_ && mutex_) {
        mutex_->Unlock();
      }
    }

    bool IsLocked() const noexcept { return held_; }

    void Unlock() {
      if (held_ && mutex_) {
        mutex_->Unlock();
        held_ = false;
      }
    }

    NODISCARD T& operator*() {
      DCHECK(IsLocked()) << "Dereferencing an unlocked Locked guard";
      return **mem_;
    }
    NODISCARD T* operator->() {
      DCHECK(IsLocked()) << "Dereferencing an unlocked Locked guard";
      return mem_->operator->();
    }

   private:
    friend class LockableSharedMemory;

    // Default: empty / not holding the lock (used by EmptyLock()).
    Locked() = default;

    // Blocking acquire.
    Locked(base::Mutex* mutex, SharedMemory<T>* mem)
        : mutex_(mutex), held_(true), mem_(mem) {
      mutex_->Lock();
    }

    // Non-blocking attempt; held_ is true only if TryLock() succeeded.
    // The extra `bool` parameter disambiguates from the blocking constructor.
    Locked(base::Mutex* mutex, SharedMemory<T>* mem, bool /*try_tag*/)
        : mutex_(mutex), held_(mutex->TryLock()), mem_(mem) {}

    base::Mutex* mutex_ = nullptr;
    bool held_ = false;
    SharedMemory<T>* mem_ = nullptr;
  };

  // ---- Construction -------------------------------------------------------

  LockableSharedMemory(std::string_view name,
                       bool global,
                       std::function<void(void*)> init)
      : mem_(name, global, std::move(init)) {}

  LockableSharedMemory(std::string_view name, bool global)
      : mem_(name, global) {}

  LockableSharedMemory(const LockableSharedMemory&) = delete;
  LockableSharedMemory& operator=(const LockableSharedMemory&) = delete;

  // ---- Lock operations ----------------------------------------------------

  // Returns a Locked in the released state; useful as a "no result" sentinel.
  NODISCARD static Locked EmptyLock() { return Locked{}; }

  // Blocks until the lock is acquired.
  NODISCARD Locked Lock() { return Locked(&mutex_, &mem_); }

  // Returns a guard only if the lock is immediately available; IsLocked()==
  // false when the mutex was already held by another thread.
  NODISCARD Locked TryLock() {
    return Locked(&mutex_, &mem_, /*try_tag=*/true);
  }

 private:
  base::Mutex mutex_;
  SharedMemory<T> mem_;
};

}  // namespace core

#endif  // CORE_SHMEM_H
