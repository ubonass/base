#include "shmem.h"

#include <string>

// clang-format off
#include "base/macros.h"
// clang-format on

#include "base/checks.h"
#include "base/logging.h"
#include "base/string_utils.h"

namespace core {

namespace {

// ---------------------------------------------------------------------------
// Cross-process init guard
//
// Acquires a named kernel mutex on construction and releases it on
// destruction.  Used to serialize the create-then-initialize sequence across
// processes: only the first mapper calls the init functor; all others simply
// attach to the already-populated segment.
// ---------------------------------------------------------------------------
class InitGuard {
 public:
  explicit InitGuard(const wchar_t* name)
      : handle_(::CreateMutexW(nullptr, /*bInitialOwner=*/FALSE, name)) {
    if (handle_) {
      ::WaitForSingleObject(handle_, INFINITE);
    } else {
      LOGW("InitGuard: CreateMutexW failed ({}), proceeding without init lock",
           ::GetLastError());
    }
  }

  ~InitGuard() {
    if (handle_) {
      ::ReleaseMutex(handle_);
      ::CloseHandle(handle_);
    }
  }

  InitGuard(const InitGuard&) = delete;
  InitGuard& operator=(const InitGuard&) = delete;

 private:
  HANDLE handle_;
};

// ---------------------------------------------------------------------------
// Name helpers
// ---------------------------------------------------------------------------

// Build the full kernel-object name: "Global\<name>" or "Local\<name>".
std::wstring MakeFullName(std::string_view name, bool global) {
  std::string full = global ? "Global\\" : "Local\\";
  full += name;
  return base::ToUtf16(full);
}

// Build the init-guard mutex name so it never collides with the mapping name.
std::wstring MakeInitMutexName(std::string_view name, bool global) {
  std::string full = global ? "Global\\__shmem_init_" : "Local\\__shmem_init_";
  full += name;
  return base::ToUtf16(full);
}

}  // namespace

// ---------------------------------------------------------------------------
// SharedMemoryBase — construction / destruction
// ---------------------------------------------------------------------------

// Open-only constructor: delegates to the create-or-open constructor with a
// sentinel initializer that fatals if the segment doesn't exist yet.
SharedMemoryBase::SharedMemoryBase(std::string_view name, bool global)
    : SharedMemoryBase(
          name,
          global,
          sizeof(void*),  // ignored when the segment already exists
          [this](void*) {
            FATAL() << "SharedMemory [" << log_name_
                    << "] opened with no-init constructor but the segment does "
                       "not exist yet; create it with the init constructor "
                       "first";
          }) {}

SharedMemoryBase::SharedMemoryBase(std::string_view name,
                                   bool global,
                                   size_t size,
                                   std::function<void(void*)> init)
    : full_name_(MakeFullName(name, global)), log_name_(std::string(name)) {
  CHECK(init != nullptr) << "SharedMemory [" << log_name_ << "]: null init";

  // Serialize create+init across processes so only the first caller runs init.
  const std::wstring mutex_name = MakeInitMutexName(name, global);
  InitGuard guard(mutex_name.c_str());

  HANDLE mapping = ::CreateFileMappingW(
      INVALID_HANDLE_VALUE, /*lpAttributes=*/nullptr, PAGE_READWRITE,
      /*dwMaximumSizeHigh=*/0, static_cast<DWORD>(size), full_name_.c_str());
  const DWORD create_err = ::GetLastError();
  CHECK(mapping != nullptr)
      << "CreateFileMappingW [" << log_name_ << "] failed: " << create_err;
  mapping_ = mapping;

  void* view = ::MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS,
                               /*dwFileOffsetHigh=*/0, /*dwFileOffsetLow=*/0,
                               /*dwNumberOfBytesToMap=*/0);
  CHECK(view != nullptr) << "MapViewOfFile [" << log_name_
                         << "] failed: " << ::GetLastError();
  view_ = view;

  // Run the initializer only when we created the segment for the first time.
  if (create_err != ERROR_ALREADY_EXISTS) {
    init(view_);
  }
}

SharedMemoryBase::SharedMemoryBase(SharedMemoryBase&& o) noexcept
    : full_name_(std::move(o.full_name_)),
      log_name_(std::move(o.log_name_)),
      mapping_(o.mapping_),
      view_(o.view_) {
  o.mapping_ = nullptr;
  o.view_ = nullptr;
}

SharedMemoryBase::~SharedMemoryBase() {
  if (view_) {
    ::UnmapViewOfFile(view_);
    view_ = nullptr;
  }
  if (mapping_) {
    ::CloseHandle(mapping_);
    mapping_ = nullptr;
  }
}

// ---------------------------------------------------------------------------
// SharedMemoryBase — accessors
// ---------------------------------------------------------------------------

bool SharedMemoryBase::IsValid() const noexcept {
  return view_ != nullptr;
}

void* SharedMemoryBase::Ptr() {
  return view_;
}

const void* SharedMemoryBase::Ptr() const {
  return view_;
}

}  // namespace core
