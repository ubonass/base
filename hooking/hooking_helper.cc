#include "hooking_helper.h"

#include <Zydis/Zydis.h>
#include <detours.h>

#include "base/logging.h"

using namespace base;

namespace hooking {

namespace internal {
FakeVTable& FakeVTable::Get() {
  static FakeVTable s_fakeVTable;
  return s_fakeVTable;
}
}  // namespace internal

FunctionFinder::FunctionFinder(MethodType method, const char* funcName)
    : method_(method), func_name_(funcName) {}

FunctionFinder ByDirectAddress(void* funcAddr, const char* funcName) {
  FunctionFinder finder(FunctionFinder::MethodType::kDirectAddress, funcName);
  finder.func_addr_ = funcAddr;
  return finder;
}

FunctionFinder ByExportName(const char* moduleName, const char* funcName) {
  FunctionFinder finder(FunctionFinder::MethodType::kExportName, funcName);
  finder.module_name_ = moduleName;
  return finder;
}

FunctionFinder ByExportName(HMODULE hModule, const char* funcName) {
  FunctionFinder finder(FunctionFinder::MethodType::kExportName, funcName);
  finder.h_module_ = hModule;
  return finder;
}

FunctionFinder ByExportOrdinal(const char* moduleName,
                               unsigned int ordinal,
                               const char* funcName) {
  FunctionFinder finder(FunctionFinder::MethodType::kExportOrdinal, funcName);
  finder.module_name_ = moduleName;
  finder.ordinal_ = ordinal;
  return finder;
}

FunctionFinder ByExportOrdinal(HMODULE hModule,
                               unsigned int ordinal,
                               const char* funcName) {
  FunctionFinder finder(FunctionFinder::MethodType::kExportOrdinal, funcName);
  finder.h_module_ = hModule;
  finder.ordinal_ = ordinal;
  return finder;
}

FunctionFinder ByCallerFunction(FunctionFinder callerFunction,
                                const char* funcName) {
  FunctionFinder finder(std::move(callerFunction));
  finder.caller_method_ = finder.method_;
  finder.caller_func_name_ = finder.func_name_;
  finder.method_ = FunctionFinder::MethodType::kCallerFunction;
  finder.func_name_ = funcName;
  return finder;
}

std::string_view FunctionFinder::GetFuncName() const {
  return func_name_;
}

void* FunctionFinder::GetFunctionAddress() const {
  return GetFunctionAddress(method_, func_name_);
}

void* FunctionFinder::GetFunctionAddress(MethodType method,
                                         const std::string& funcName) const {
  switch (method) {
    case MethodType::kDirectAddress: {
      return func_addr_;
    }
    case MethodType::kExportName: {
      HMODULE hModule = h_module_;
      if (hModule == nullptr, nullptr) {
        hModule = ::GetModuleHandleA(module_name_.data());
        R_ECHECK(hModule != nullptr, nullptr)
            << "Unable to get a handle on module" << module_name_ << ": error "
            << ::GetLastError();
      }
      void* addr =
          reinterpret_cast<void*>(::GetProcAddress(hModule, funcName.data()));
      R_ECHECK(addr != nullptr, nullptr)
          << "Unable to get address of function " << funcName << ": error "
          << ::GetLastError();
      return addr;
    }
    case MethodType::kExportOrdinal: {
      HMODULE hModule = h_module_;
      if (hModule == nullptr) {
        hModule = ::GetModuleHandleA(module_name_.data());
        R_ECHECK(hModule != nullptr, nullptr)
            << "Unable to get a handle on module" << module_name_ << ": error "
            << ::GetLastError();
      }
      void* addr = reinterpret_cast<void*>(::GetProcAddress(
          hModule, reinterpret_cast<const char*>((size_t)ordinal_)));
      R_ECHECK(addr != nullptr, nullptr)
          << "Unable to get address of function with ordinal " << ordinal_
          << ": error " << ::GetLastError();
      return addr;
    }
    case MethodType::kCallerFunction: {
      auto callerAddress =
          (BYTE*)GetFunctionAddress(caller_method_, caller_func_name_);
      R_ECHECK(callerAddress != nullptr, nullptr)
          << "Unable to get address of the caller function to hook "
          << caller_func_name_;
      const size_t kMaxDist = 1024;
#ifdef _WIN64
      constexpr ZydisMachineMode kMachineMode = ZYDIS_MACHINE_MODE_LONG_64;
#else
      constexpr ZydisMachineMode kMachineMode = ZYDIS_MACHINE_MODE_LEGACY_32;
#endif
      ZyanU64 runtime_address = (ZyanU64)callerAddress;
      ZyanUSize offset = 0;
      ZydisDisassembledInstruction instruction;
      while (ZYAN_SUCCESS(ZydisDisassembleIntel(kMachineMode, runtime_address,
                                                callerAddress + offset, 32,
                                                &instruction))) {
        R_ECHECK(instruction.info.mnemonic != ZYDIS_MNEMONIC_RET, nullptr)
            << "No function call was found within the specified function "
            << caller_func_name_;
        if (instruction.info.mnemonic == ZYDIS_MNEMONIC_CALL) {
          ZyanU64 functionAddress;
          R_ECHECK(ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(
                       &instruction.info, &instruction.operands[0],
                       instruction.runtime_address, &functionAddress)),
                   nullptr)
              << "Unable to decode function address from CALL instruction "
              << "within function " << caller_func_name_;
          return (void*)functionAddress;
        }
        if (instruction.info.mnemonic == ZYDIS_MNEMONIC_JMP) {
          ZyanU64 functionAddress;
          R_ECHECK(ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(
                       &instruction.info, &instruction.operands[0],
                       instruction.runtime_address, &functionAddress)),
                   nullptr)
              << "Unable to decode function address from JMP instruction "
              << "within function " << caller_func_name_;
          return (void*)functionAddress;
        }
        offset += instruction.info.length;
        runtime_address += instruction.info.length;
        if (offset > kMaxDist) {
          break;
        }
      }
      logError(
          "Couldn't find a CALL instruction within a {} bytes limit of "
          "entering function {}",
          kMaxDist, caller_func_name_);
      return nullptr;
    }
    default: {
      logError("Called FunctionFinder::GetFunctionAddress with invalid method");
      return nullptr;
    }
  }
}

void DllHooks::AddFunction(FunctionFinder originalfunction,
                           FunctionFinder hookfunction,
                           FuncPtr* newRealFunctionPtr) {
  hooks_.emplace_back(std::move(originalfunction), std::move(hookfunction),
                      newRealFunctionPtr);
}

bool DllHooks::SetupHooks() {
  R_WCHECK(hooks_.size() > 0, true)
      << "DllHooks: SetupHooks called but no function has been added with "
         "AddFunction";
  auto result = RunDetourTransaction();
  hooks_.clear();
  return result;
}

bool DllHooks::RunDetourTransaction() {
  std::vector<void*> addrTable(hooks_.size());
  for (size_t i = 0; i < hooks_.size(); ++i) {
    addrTable[i] = hooks_[i].original_function_.GetFunctionAddress();

    R_ECHECK(addrTable[i] != nullptr, false)
        << "Unable to obtain address of original function "
        << hooks_[i].original_function_.GetFuncName();

    R_ECHECK(hooks_[i].hook_function_.GetFunctionAddress() != nullptr, false)
        << "Unable to obtain address of hook function "
        << hooks_[i].hook_function_.GetFuncName();
  }
  auto result = ::DetourTransactionBegin();
  // This can only fail if a transaction is already in progress.
  R_ECHECK(result == NO_ERROR, false)
      << "DllHooks: Starting Detour transaction failed. Is there another "
         "transaction in progress? Error:"
      << result;
  for (size_t i = 0; i < hooks_.size(); ++i) {
    auto hookFunction = hooks_[i].hook_function_.GetFunctionAddress();
    result = ::DetourAttach(&addrTable[i], hookFunction);
    if (result != NO_ERROR) {
      // check meaning of error at
      // https://github.com/microsoft/Detours/wiki/DetourAttach
      logError("DllHooks: Failed to attach hooks for function {}: error {}",
               hooks_[i].original_function_.GetFuncName(), result);
      result = ::DetourTransactionAbort();
      R_ECHECK(result == NO_ERROR, false)
          << "DllHooks: Could not abort Detour transaction";
      return false;
    }
  }
  result = ::DetourTransactionCommit();
  R_ECHECK(result == NO_ERROR, false)
      << "DllHooks: Detour transaction failed at commit with error " << result;
  for (size_t i = 0; i < hooks_.size(); ++i) {
    if (hooks_[i].new_real_func_ptr_ != nullptr) {
      *hooks_[i].new_real_func_ptr_ = addrTable[i];
    }
  }
  return true;
}

}  // namespace hooking
