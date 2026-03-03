#include <gtest/gtest.h>
#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "base/logging.h"
#include "hooking_helper.h"

// Helper to run the sample binary with a single test name and return exit code.
// This implementation launches the sample as a child process using
// CreateProcess, captures its stdout+stderr, and enforces a timeout. It returns
// the child process exit code on success, -1 on failure to start, and -2 if the
// child was terminated due to timeout.
static int RunSampleTest(const std::string& samplePath,
                         const std::string& testName,
                         unsigned int timeoutMs = 10000) {
  // Prepare command line (CreateProcessA requires a mutable char*).
  std::string cmd = std::string("\"") + samplePath + "\" " + testName;
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');

  // Diagnostic: print command and whether the sample path exists
  std::cerr << "RunSampleTest: launching command: " << cmd << "\n";
  std::cerr << "RunSampleTest: samplePath exists? "
            << (std::filesystem::exists(samplePath) ? "yes" : "no") << "\n";

  // Create an inheritable pipe for the child process stdout/stderr.
  SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE childStdOutRead = nullptr;
  HANDLE childStdOutWrite = nullptr;
  if (!CreatePipe(&childStdOutRead, &childStdOutWrite, &sa, 0)) {
    std::cerr << "RunSampleTest: CreatePipe failed, GetLastError="
              << GetLastError() << "\n";
    return -1;
  }
  // Ensure the read handle is not inherited.
  SetHandleInformation(childStdOutRead, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOA si{};
  si.cb = sizeof(si);
  si.dwFlags |= STARTF_USESTDHANDLES;
  si.hStdOutput = childStdOutWrite;
  si.hStdError = childStdOutWrite;

  PROCESS_INFORMATION pi{};
  BOOL created = CreateProcessA(
      nullptr,        // lpApplicationName
      cmdBuf.data(),  // lpCommandLine
      nullptr,        // lpProcessAttributes
      nullptr,        // lpThreadAttributes
      TRUE,           // bInheritHandles (needed so child can use the pipe)
      0,              // dwCreationFlags
      nullptr,        // lpEnvironment
      nullptr,        // lpCurrentDirectory
      &si,            // lpStartupInfo
      &pi             // lpProcessInformation
  );

  // Parent doesn't need the write end.
  CloseHandle(childStdOutWrite);

  if (!created) {
    std::cerr << "RunSampleTest: CreateProcess failed, GetLastError="
              << GetLastError() << "\n";
    CloseHandle(childStdOutRead);
    return -1;
  }

  // Wait for process completion or timeout.
  DWORD waitRes = WaitForSingleObject(pi.hProcess, timeoutMs);
  if (waitRes == WAIT_TIMEOUT) {
    // Kill the process on timeout.
    std::cerr << "RunSampleTest: child process timed out after " << timeoutMs
              << " ms\n";
    TerminateProcess(pi.hProcess, 1);
    // Still collect any available output before returning.
  } else if (waitRes == WAIT_FAILED) {
    std::cerr << "RunSampleTest: WaitForSingleObject failed, GetLastError="
              << GetLastError() << "\n";
  }

  // Read all available output from the pipe.
  std::string output;
  constexpr DWORD kBufSize = 4096;
  char buffer[kBufSize];
  DWORD bytesRead = 0;
  for (;;) {
    BOOL ok = ReadFile(childStdOutRead, buffer, kBufSize, &bytesRead, nullptr);
    if (!ok) {
      DWORD err = GetLastError();
      if (err == ERROR_BROKEN_PIPE)
        break;
      std::cerr << "RunSampleTest: ReadFile failed, GetLastError=" << err
                << "\n";
      break;
    }
    if (bytesRead == 0)
      break;
    output.append(buffer, buffer + bytesRead);
  }

  // Get exit code.
  DWORD exitCode = 0;
  if (!GetExitCodeProcess(pi.hProcess, &exitCode)) {
    std::cerr << "RunSampleTest: GetExitCodeProcess failed, GetLastError="
              << GetLastError() << "\n";
    exitCode = static_cast<DWORD>(-1);
  }

  // Close handles.
  CloseHandle(childStdOutRead);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);

  // Echo child output to test stdout to aid debugging.
  if (!output.empty()) {
    std::cout << output;
  } else {
    std::cerr << "RunSampleTest: no output captured from child process\n";
  }

  // If the process was terminated due to timeout, return distinct code.
  if (waitRes == WAIT_TIMEOUT)
    return -2;
  std::cerr << "RunSampleTest: child exited with code " << exitCode << "\n";
  return static_cast<int>(exitCode);
}

// Attempt to locate the sample executable produced by the build. We assume
// the sample target is named `hooking_sample` and resides on the PATH or in
// the same build tree. The test CMake config will ensure tests run with the
// proper working directory when possible.
static std::string FindSampleExecutable() {
  // Prefer current directory executable
  std::string exe = "hooking_sample.exe";
  // Diagnostic: print current working directory
  try {
    std::cerr << "FindSampleExecutable: cwd="
              << std::filesystem::current_path().string() << "\n";
  } catch (...) {
    std::cerr << "FindSampleExecutable: cwd unknown (exception)\n";
  }
  if (std::filesystem::exists(exe)) {
    std::cerr << "FindSampleExecutable: found executable at (cwd) " << exe
              << "\n";
    return exe;
  }
  // Fallback to build subdir layout commonly used by CMake
  std::vector<std::string> candidates = {
      "../samples/Debug/hooking_sample.exe",
      "../samples/RelWithDebInfo/hooking_sample.exe",
      "../samples/Release/hooking_sample.exe",
      "../../samples/Debug/hooking_sample.exe",
      "../../samples/RelWithDebInfo/hooking_sample.exe",
      "../../samples/Release/hooking_sample.exe"};
  for (auto& c : candidates) {
    if (std::filesystem::exists(c)) {
      std::cerr << "FindSampleExecutable: found executable at " << c << "\n";
      return c;
    }
  }
  std::cerr << "FindSampleExecutable: no candidate found; returning fallback '"
            << exe << "'\n";
  return exe;  // give up and return name; system() will fail if not found
}

TEST(HookCoreSample, ByName) {
  auto exe = FindSampleExecutable();
  int rc = RunSampleTest(exe, "ByName");
  ASSERT_EQ(rc, 0);
}

TEST(HookCoreSample, ByAddress) {
  auto exe = FindSampleExecutable();
  int rc = RunSampleTest(exe, "ByAddress");
  ASSERT_EQ(rc, 0);
}

TEST(HookCoreSample, ByAddressPtr) {
  auto exe = FindSampleExecutable();
  int rc = RunSampleTest(exe, "ByAddressPtr");
  ASSERT_EQ(rc, 0);
}

TEST(HookCoreSample, ByCallerFunction) {
  auto exe = FindSampleExecutable();
  int rc = RunSampleTest(exe, "ByCallerFunction");
  ASSERT_EQ(rc, 0);
}

TEST(HookCoreSample, ByVTable) {
  auto exe = FindSampleExecutable();
  int rc = RunSampleTest(exe, "ByVTable");
  ASSERT_EQ(rc, 0);
}

TEST(HookCoreSample, Stub) {
  auto exe = FindSampleExecutable();
  int rc = RunSampleTest(exe, "Stub");
  ASSERT_EQ(rc, 0);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
