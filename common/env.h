#ifndef COMMON_ENV_H
#define COMMON_ENV_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "base/logging.h"

namespace Common::Env {

// ---------------------------------------------------------------------------
// System / application queries
// ---------------------------------------------------------------------------

int GetCurrentProcessSystemDpi();

long long GetCurrentModuleProductVersionNumber();

std::string GetCurrentModuleProductVersionString();

std::wstring_view GetCurrentModuleFolder();

// ---------------------------------------------------------------------------
// Vars<CharT> – Windows environment-block manager
//
// A Windows environment block is a contiguous memory region of the form:
//
//   KEY=VALUE\0  KEY=VALUE\0 ... \0\0
//
// Two categories of entries are distinguished:
//   • Specials  – raw strings beginning with '=' (e.g. "=C:=C:\Windows").
//                 Windows uses these to track per-drive current directories.
//   • KV pairs  – ordinary KEY=VALUE strings.
//
// Usage:
//   Vars<WCHAR> vars;
//   vars.Parse(inherited_env_ptr);    // import an existing block
//   vars.Set(L"MY_VAR", L"hello");    // add / override a variable
//   CreateProcessW(..., vars.Ptr());  // pass the rebuilt block
// ---------------------------------------------------------------------------
template <typename CharT>
class Vars {
 public:
  using String = std::basic_string<CharT>;
  using StringView = std::basic_string_view<CharT>;

  // Snapshot returned by All().
  struct Snapshot {
    std::vector<String> specials;
    absl::flat_hash_map<String, String> kvs;
  };

  Vars() = default;
  ~Vars() = default;

  // Non-copyable (the block is an opaque byte region); movable.
  Vars(const Vars&) = delete;
  Vars& operator=(const Vars&) = delete;
  Vars(Vars&&) noexcept = default;
  Vars& operator=(Vars&&) noexcept = default;

  // Parse a Windows-style environment block.
  // nullptr is treated as an empty block: state is cleared and true is
  // returned.
  bool Parse(void* env);

  // Return a copy of all stored specials and key-value pairs.
  [[nodiscard]] Snapshot All() const;

  // Look up a variable by key.  Returns std::nullopt when not found.
  [[nodiscard]] std::optional<String> Get(StringView key) const;

  // Append a special entry (must begin with '=').
  // Silently no-ops when an identical entry is already present.
  // Returns false on empty input.
  bool AddSpecial(StringView special);

  // Insert or overwrite the KEY=VALUE mapping for |key|.
  // Returns false when |key| is empty.
  bool Set(StringView key, StringView value);

  // Return a pointer to the environment block, or nullptr when empty.
  // The pointer remains valid until the next mutating call.
  [[nodiscard]] CharT* Ptr();

 private:
  // Split a raw Windows env block into individual entry strings.
  static std::vector<String> SplitBlock(void* env);

  // (Re)build block_ from the current specials_ and kvs_.
  void RebuildBlock();

  std::vector<String> specials_;
  absl::flat_hash_map<String, String> kvs_;
  std::vector<CharT> block_;  // flat, double-null-terminated
  bool dirty_ = true;
};

// ---------------------------------------------------------------------------
// Implementation
// ---------------------------------------------------------------------------

template <typename CharT>
bool Vars<CharT>::Parse(void* env) {
  // Mirror old behavior: nullptr is a no-op that preserves existing state.
  if (env == nullptr) {
    return true;
  }

  const std::vector<String> entries = SplitBlock(env);
  if (entries.empty()) {
    LOGW("Vars::Parse: no entries found in env block");
    return false;
  }

  specials_.clear();
  kvs_.clear();
  block_.clear();
  dirty_ = true;

  for (const String& entry : entries) {
    if (entry.empty()) {
      continue;
    }
    if (entry.front() == CharT('=')) {
      specials_.push_back(entry);
    } else {
      const auto eq = entry.find(CharT('='));
      if (eq == String::npos) {
        LOGW(
            "Vars::Parse: entry has no '=' separator, stored with empty value");
        kvs_.emplace(entry, String{});
      } else {
        kvs_.insert_or_assign(entry.substr(0, eq), entry.substr(eq + 1));
      }
    }
  }

  return true;
}

template <typename CharT>
auto Vars<CharT>::All() const -> Snapshot {
  return {specials_, kvs_};
}

template <typename CharT>
std::optional<typename Vars<CharT>::String> Vars<CharT>::Get(
    StringView key) const {
  if (key.empty()) {
    return std::nullopt;
  }
  const auto it = kvs_.find(String(key));
  if (it == kvs_.end()) {
    return std::nullopt;
  }
  return it->second;
}

template <typename CharT>
bool Vars<CharT>::AddSpecial(StringView special) {
  if (special.empty()) {
    LOGW("Vars::AddSpecial: empty entry ignored");
    return false;
  }
  String s(special);
  if (std::find(specials_.begin(), specials_.end(), s) == specials_.end()) {
    specials_.push_back(std::move(s));
    dirty_ = true;
  }
  return true;
}

template <typename CharT>
bool Vars<CharT>::Set(StringView key, StringView value) {
  if (key.empty()) {
    LOGW("Vars::Set: empty key ignored");
    return false;
  }
  kvs_.insert_or_assign(String(key), String(value));
  dirty_ = true;
  return true;
}

template <typename CharT>
CharT* Vars<CharT>::Ptr() {
  if (dirty_) {
    RebuildBlock();
  }
  return block_.empty() ? nullptr : block_.data();
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

template <typename CharT>
std::vector<typename Vars<CharT>::String> Vars<CharT>::SplitBlock(void* env) {
  std::vector<String> entries;
  const CharT* p = static_cast<const CharT*>(env);
  while (*p != CharT('\0')) {
    const CharT* end = p;
    while (*end != CharT('\0')) {
      ++end;
    }
    entries.emplace_back(p, end);
    p = end + 1;
  }
  return entries;
}

template <typename CharT>
void Vars<CharT>::RebuildBlock() {
  block_.clear();

  auto append = [&](const String& s) {
    block_.insert(block_.end(), s.begin(), s.end());
    block_.push_back(CharT('\0'));
  };

  for (const String& sp : specials_) {
    append(sp);
  }
  for (const auto& [key, value] : kvs_) {
    String entry;
    entry.reserve(key.size() + 1 + value.size());
    entry = key;
    entry += CharT('=');
    entry += value;
    append(entry);
  }

  if (!block_.empty()) {
    block_.push_back(CharT('\0'));  // double-null terminator
  }

  dirty_ = false;
}

}  // namespace Common::Env

#endif