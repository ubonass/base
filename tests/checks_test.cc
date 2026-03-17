#include "checks.h"

#include <gtest/gtest.h>

#include <string>

#include "logging.h"

// =============================================================================
// Log capture
// Installs a callback so WriteFatalLog output can be inspected in-process.
// =============================================================================
namespace {
std::string g_last_log;

// Adapter that captures the last log message into g_last_log.
// Implements ILogCallback so it can be passed to base::SetLogCallback().
class CapturingCallback : public base::ILogCallback {
 public:
  void OnLogMessage(base::LogLevel /*level*/, const char* /*file*/,
                    int /*line*/, const char* /*func*/, const char* msg,
                    bool /*flush*/) override {
    g_last_log = msg ? msg : "";
  }
  void OnLogMessage(base::LogLevel /*level*/, const char* msg,
                    bool /*flush*/) override {
    g_last_log = msg ? msg : "";
  }
};

CapturingCallback g_callback;
}  // namespace

class ChecksFixture : public ::testing::Test {
 protected:
  void SetUp() override {
    g_last_log.clear();
    base::SetLogCallback(&g_callback);
  }
  void TearDown() override { base::SetLogCallback(nullptr); }
};

// =============================================================================
// WriteFatalLog – non-aborting path (error_abort = false)
// Verifies the checks ↔ logging integration without killing the process.
// =============================================================================
TEST_F(ChecksFixture, WriteFatalLogCapturesMessage) {
  base::checks_impl::WriteMessageLog(base::LogLevel::kError, "expected content", false);
  EXPECT_NE(g_last_log.find("expected content"), std::string::npos);
}

TEST_F(ChecksFixture, WriteFatalLogWithFileAndLineIncludesDetail) {
  base::checks_impl::WriteMessageLog(base::LogLevel::kError, "src/foo.cc", 99, "detail msg", false);
  EXPECT_NE(g_last_log.find("detail msg"), std::string::npos);
}

// =============================================================================
// DCHECK – passing conditions
// These must compile and not abort in both debug (DCHECK_IS_ON=1)
// and release (DCHECK_IS_ON=0) builds.
// =============================================================================
TEST(DCheck, TrueConditionPasses) {
  DCHECK(true);
}

TEST(DCheck, EqSameValuePasses) {
  DCHECK_EQ(1, 1);
  DCHECK_EQ(0u, 0u);
}

TEST(DCheck, NeDistinctValuesPasses) {
  DCHECK_NE(1, 2);
  DCHECK_NE(0, -1);
}

TEST(DCheck, LePasses) {
  DCHECK_LE(1, 1);  // equal
  DCHECK_LE(1, 2);  // less
}

TEST(DCheck, LtPasses) {
  DCHECK_LT(1, 2);
  DCHECK_LT(-1, 0);
}

TEST(DCheck, GePasses) {
  DCHECK_GE(2, 1);  // greater
  DCHECK_GE(1, 1);  // equal
}

TEST(DCheck, GtPasses) {
  DCHECK_GT(2, 1);
  DCHECK_GT(0, -1);
}

// The condition expression is always evaluated (side effects must run)
// even in release builds where DCHECK is compiled to EAT_STREAM_PARAMETERS.
TEST(DCheck, ConditionSideEffectsAlwaysExecute) {
  int x = 0;
  DCHECK(++x > 0);
  EXPECT_EQ(x, 1);
}

// =============================================================================
// DCHECK – death tests
// Only active in debug builds (DCHECK_IS_ON=1) where DCHECK == CHECK.
// In release builds (DCHECK_IS_ON=0) these are compiled out; a separate
// test below verifies the no-op behaviour instead.
// =============================================================================
#if DCHECK_IS_ON

TEST(DCheckDeathTest, FalseConditionDies) {
  EXPECT_DEATH(DCHECK(false), "");
}

TEST(DCheckDeathTest, EqFailsDies) {
  EXPECT_DEATH(DCHECK_EQ(1, 2), "");
}

TEST(DCheckDeathTest, NeFailsDies) {
  EXPECT_DEATH(DCHECK_NE(1, 1), "");
}

TEST(DCheckDeathTest, LeFailsDies) {
  EXPECT_DEATH(DCHECK_LE(2, 1), "");
}

TEST(DCheckDeathTest, LtFailsDies) {
  EXPECT_DEATH(DCHECK_LT(1, 1), "");
}

TEST(DCheckDeathTest, GeFailsDies) {
  EXPECT_DEATH(DCHECK_GE(1, 2), "");
}

TEST(DCheckDeathTest, GtFailsDies) {
  EXPECT_DEATH(DCHECK_GT(1, 2), "");
}

TEST(DCheckDeathTest, WithStreamMessageDies) {
  const int val = 42;
  EXPECT_DEATH(DCHECK(false) << "extra=" << val, "");
}

TEST(DCheckDeathTest, EqWithStreamMessageDies) {
  EXPECT_DEATH(DCHECK_EQ(3, 4) << "mismatch", "");
}

// Mixed-type integer comparison: signed vs unsigned.
// SafeXxx handles sign extension correctly.
TEST(DCheckDeathTest, EqSignedUnsignedMismatchDies) {
  const int neg = -1;
  const unsigned int pos = 1u;
  EXPECT_DEATH(DCHECK_EQ(neg, pos), "");
}

#else  // DCHECK_IS_ON == 0

// In release builds, failing DCHECK conditions must be no-ops.
// Note: DCHECK_EQ/NE/LE/LT/GE/GT use EAT_STREAM_PARAMETERS_OP which still
// evaluates both operands to preserve side effects.
TEST(DCheck, FalseConditionIsNoOpInRelease) {
  DCHECK(false);  // must not crash
}

#endif  // DCHECK_IS_ON

// =============================================================================
// R_ECHECK
// Non-fatal: returns the supplied value when the condition is false;
// falls through normally when it is true.
// =============================================================================
namespace {

int IntReturn(bool cond) {
  R_ECHECK(cond, -1);
  return 0;
}

std::string StringReturn(bool cond) {
  R_ECHECK(cond, std::string("fail"));
  return "ok";
}

// Multiple sequential guards: first false condition wins.
int MultiGuard(bool a, bool b) {
  R_ECHECK(a, 1);
  R_ECHECK(b, 2);
  return 0;
}

// Void function: use the RET_VOID sentinel.
void VoidGuard(bool cond, bool& body_ran) {
  R_ECHECK(cond, RET_VOID);
  body_ran = true;
}

// << streaming variants — verify the syntax compiles and still returns.
int IntReturnWithMessage(bool cond) {
  R_ECHECK(cond, -1) << "cond was false, value=" << 42;
  return 0;
}

void VoidGuardWithMessage(bool cond, bool& body_ran) {
  R_ECHECK(cond, RET_VOID) << "guard failed";
  body_ran = true;
}

}  // namespace

TEST(CheckOrReturn, FalseConditionReturnsGivenValue) {
  EXPECT_EQ(IntReturn(false), -1);
}

TEST(CheckOrReturn, TrueConditionContinuesExecution) {
  EXPECT_EQ(IntReturn(true), 0);
}

TEST(CheckOrReturn, WorksWithNonTrivialReturnType) {
  EXPECT_EQ(StringReturn(false), "fail");
  EXPECT_EQ(StringReturn(true), "ok");
}

TEST(CheckOrReturn, FirstGuardFalseReturnsImmediately) {
  EXPECT_EQ(MultiGuard(false, true), 1);
}

TEST(CheckOrReturn, SecondGuardFalseReturns) {
  EXPECT_EQ(MultiGuard(true, false), 2);
}

TEST(CheckOrReturn, AllGuardsPassFallsThrough) {
  EXPECT_EQ(MultiGuard(true, true), 0);
}

TEST(CheckOrReturn, VoidReturnSkipsBodyWhenFalse) {
  bool ran = false;
  VoidGuard(false, ran);
  EXPECT_FALSE(ran);
}

TEST(CheckOrReturn, VoidBodyExecutesWhenTrue) {
  bool ran = false;
  VoidGuard(true, ran);
  EXPECT_TRUE(ran);
}

// Condition side effects must always run.
TEST(CheckOrReturn, ConditionIsAlwaysEvaluated) {
  int calls = 0;
  auto fn = [&]() -> int {
    R_ECHECK(++calls > 100, -1);  // calls becomes 1, condition false
    return 0;
  };
  EXPECT_EQ(fn(), -1);
  EXPECT_EQ(calls, 1);
}

// << streaming: syntax compiles and return value is still correct.
TEST(CheckOrReturn, StreamingReturnsFalseConditionValue) {
  EXPECT_EQ(IntReturnWithMessage(false), -1);
}

TEST(CheckOrReturn, StreamingFallsThroughOnTrueCondition) {
  EXPECT_EQ(IntReturnWithMessage(true), 0);
}

TEST(CheckOrReturn, StreamingVoidSkipsBodyWhenFalse) {
  bool ran = false;
  VoidGuardWithMessage(false, ran);
  EXPECT_FALSE(ran);
}

TEST(CheckOrReturn, StreamingVoidBodyExecutesWhenTrue) {
  bool ran = false;
  VoidGuardWithMessage(true, ran);
  EXPECT_TRUE(ran);
}
