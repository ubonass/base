#ifndef COMMON_SESSIONS_H
#define COMMON_SESSIONS_H

namespace Common::Sessions {

typedef unsigned int IsolatedSession;
constexpr IsolatedSession InvalidIsolatedSession = 0;

typedef unsigned int StartupInfo;
constexpr StartupInfo InvalidStartupInfo = 0;

constexpr unsigned int kMaxIsolatedSessions =
    200;  // This must be lower than PIPE_UNLIMITED_INSTANCES

constexpr unsigned int kMaxProcessPerSession =
    1024;  // This affect the size of the shared memory of each session

enum class WaitForDebugger : std::uint8_t { Off, On, OnRecursive };

}  // namespace Common::Sessions

#endif  // COMMON_SESSIONS_H