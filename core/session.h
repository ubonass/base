#ifndef CORE_SESSION_H
#define CORE_SESSION_H

#include <cstdint>

namespace core {

typedef unsigned int IsolatedSession;
constexpr IsolatedSession InvalidIsolatedSession = 0;

typedef unsigned int StartupId;
constexpr StartupId InvalidStartupId = 0;

constexpr unsigned int kMaxIsolatedSessions =
    200;  // This must be lower than PIPE_UNLIMITED_INSTANCES

constexpr unsigned int kMaxProcessPerSession =
    1024;  // This affect the size of the shared memory of each session

enum class WaitForDebugger : std::uint8_t { Off, On, OnRecursive };

}  // namespace core

#endif  // CORE_SESSION_H
