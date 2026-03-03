#include "type_reflect.h"

#include <gtest/gtest.h>

#include <iostream>
#include <string>
#include <type_traits>
#include <vector>

// ============================================================
// Test types
// ============================================================

struct WithSize {
  std::size_t size() const { return 0; }
};

struct WithBegin {
  int* begin() { return nullptr; }
};

struct WithToString {
  std::string toString() const { return "x"; }
};

struct WithValue {
  int value = 0;
};

struct WithId {
  int id = 0;
};

struct WithValueAndId {
  int value = 0;
  int id = 0;
};

struct WithValueType {
  using value_type = int;
};

struct WithIterator {
  using iterator = int*;
};

struct WithBothNestedTypes {
  using value_type = int;
  using iterator = int*;
};

struct BinaryFn {
  bool operator()(int x, double y) { return x > y; }
};

struct NullaryFn {
  void operator()() {}
};

struct ComputeImpl {
  double compute(int x) { return x * 2.0; }
};

struct WrongComputeImpl {
  int compute(int x) { return x; }  // wrong return type
};

struct NoCompute {};

struct Empty {};

// ============================================================
// Macro definitions — all in the same scope after the alias-
// collision fix (internal helper now includes the name via ##).
// ============================================================

DEFINE_HAS_METHOD(size)
DEFINE_HAS_METHOD(begin)
DEFINE_HAS_METHOD(toString)

DEFINE_HAS_METHOD_SIGNATURE(compute)

DEFINE_HAS_MEMBER(value)
DEFINE_HAS_MEMBER(id)

DEFINE_HAS_NESTED_TYPE(value_type)
DEFINE_HAS_NESTED_TYPE(iterator)

// ============================================================
// Custom expression templates for IsDetected tests
// ============================================================

template <typename T>
using SizeExpr = decltype(std::declval<T>().size());

template <typename T>
using PlusExpr = decltype(std::declval<T>() + std::declval<T>());

// ============================================================
// Helper: prints the detection result for a given label.
//   v == true  => "[detected]     label"
//   v == false => "[not detected] label (reason)"
// ============================================================

namespace {
void Detected(const char* label, bool v, const char* reason = nullptr) {
  if (v) {
    std::cout << "  [detected]     " << label << "\n";
  } else {
    std::cout << "  [not detected] " << label;
    if (reason)
      std::cout << " (" << reason << ")";
    std::cout << "\n";
  }
}
}  // namespace

// ============================================================
// 1. IsDetected / IsDetectedV
// ============================================================

TEST(IsDetected, TrueWhenExpressionIsWellFormed) {
  static_assert(base::IsDetectedV<WithSize, SizeExpr>);
  EXPECT_TRUE((base::IsDetectedV<WithSize, SizeExpr>));
  Detected("WithSize has .size() expression", base::IsDetectedV<WithSize, SizeExpr>);
}

TEST(IsDetected, FalseWhenExpressionIsIllFormed) {
  static_assert(!base::IsDetectedV<Empty, SizeExpr>);
  EXPECT_FALSE((base::IsDetectedV<Empty, SizeExpr>));
  Detected("Empty has .size() expression", base::IsDetectedV<Empty, SizeExpr>,
           "Empty declares no size() method");
}

TEST(IsDetected, WorksForArithmeticOperator) {
  static_assert(base::IsDetectedV<int, PlusExpr>);
  static_assert(!base::IsDetectedV<Empty, PlusExpr>);
  EXPECT_TRUE((base::IsDetectedV<int, PlusExpr>));
  EXPECT_FALSE((base::IsDetectedV<Empty, PlusExpr>));
  Detected("int supports operator+", base::IsDetectedV<int, PlusExpr>);
  Detected("Empty supports operator+", base::IsDetectedV<Empty, PlusExpr>,
           "Empty has no operator+");
}

TEST(IsDetected, StdContainersHaveSize) {
  static_assert(base::IsDetectedV<std::string, SizeExpr>);
  static_assert(base::IsDetectedV<std::vector<int>, SizeExpr>);
  EXPECT_TRUE((base::IsDetectedV<std::string, SizeExpr>));
  EXPECT_TRUE((base::IsDetectedV<std::vector<int>, SizeExpr>));
  Detected("std::string has .size()", base::IsDetectedV<std::string, SizeExpr>);
  Detected("std::vector<int> has .size()", base::IsDetectedV<std::vector<int>, SizeExpr>);
}

TEST(IsDetected, StructFormMatchesVAlias) {
  constexpr bool via_struct = base::IsDetected<WithSize, SizeExpr>::value;
  constexpr bool via_alias  = base::IsDetectedV<WithSize, SizeExpr>;
  static_assert(via_struct == via_alias);
  EXPECT_EQ(via_struct, via_alias);
  Detected("IsDetected<>::value matches IsDetectedV<>", via_struct == via_alias);
}

// ============================================================
// 2. DEFINE_HAS_METHOD
// ============================================================

TEST(DefineHasMethod, DetectsExistingNoArgMethod) {
  static_assert(Hassize<WithSize>::value);
  static_assert(Hasbegin<WithBegin>::value);
  static_assert(HastoString<WithToString>::value);
  EXPECT_TRUE(Hassize<WithSize>::value);
  EXPECT_TRUE(Hasbegin<WithBegin>::value);
  EXPECT_TRUE(HastoString<WithToString>::value);
  Detected("WithSize has size()",         Hassize<WithSize>::value);
  Detected("WithBegin has begin()",       Hasbegin<WithBegin>::value);
  Detected("WithToString has toString()", HastoString<WithToString>::value);
}

TEST(DefineHasMethod, ReturnsFalseForMissingMethod) {
  static_assert(!Hassize<Empty>::value);
  static_assert(!Hasbegin<Empty>::value);
  static_assert(!HastoString<Empty>::value);
  EXPECT_FALSE(Hassize<Empty>::value);
  EXPECT_FALSE(Hasbegin<Empty>::value);
  EXPECT_FALSE(HastoString<Empty>::value);
  Detected("Empty has size()",    Hassize<Empty>::value,    "Empty declares no size() method");
  Detected("Empty has begin()",   Hasbegin<Empty>::value,   "Empty declares no begin() method");
  Detected("Empty has toString()", HastoString<Empty>::value, "Empty declares no toString() method");
}

TEST(DefineHasMethod, StdTypesRecognised) {
  static_assert(Hassize<std::string>::value);
  static_assert(Hasbegin<std::vector<int>>::value);
  EXPECT_TRUE(Hassize<std::string>::value);
  EXPECT_TRUE(Hasbegin<std::vector<int>>::value);
  Detected("std::string has size()",       Hassize<std::string>::value);
  Detected("std::vector<int> has begin()", Hasbegin<std::vector<int>>::value);
}

TEST(DefineHasMethod, MultipleDefinitionsCoexistInSameScope) {
  // All three DEFINE_HAS_METHOD calls above are in the same namespace;
  // if the alias-collision fix is working they all compile cleanly.
  EXPECT_TRUE(Hassize<WithSize>::value);
  EXPECT_TRUE(Hasbegin<WithBegin>::value);
  EXPECT_TRUE(HastoString<WithToString>::value);
  Detected("multiple DEFINE_HAS_METHOD in same scope — size",     Hassize<WithSize>::value);
  Detected("multiple DEFINE_HAS_METHOD in same scope — begin",    Hasbegin<WithBegin>::value);
  Detected("multiple DEFINE_HAS_METHOD in same scope — toString", HastoString<WithToString>::value);
}

// ============================================================
// 3. HasMethodWithSignature  (checks operator())
// ============================================================

TEST(HasMethodWithSignature, MatchesExactSignature) {
  constexpr bool ok =
      base::HasMethodWithSignature<BinaryFn, bool(int, double)>::value;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("BinaryFn matches signature bool(int, double)", ok);
}

TEST(HasMethodWithSignature, ReturnsFalseForWrongSignature) {
  constexpr bool wrong_params =
      base::HasMethodWithSignature<BinaryFn, bool()>::value;
  constexpr bool wrong_ret =
      base::HasMethodWithSignature<BinaryFn, void(int, double)>::value;
  static_assert(!wrong_params);
  static_assert(!wrong_ret);
  EXPECT_FALSE(wrong_params);
  EXPECT_FALSE(wrong_ret);
  Detected("BinaryFn matches signature bool()",
           wrong_params, "BinaryFn takes (int, double), not ()");
  Detected("BinaryFn matches signature void(int, double)",
           wrong_ret,    "BinaryFn returns bool, not void");
}

TEST(HasMethodWithSignature, MatchesNullarySignature) {
  constexpr bool ok = base::HasMethodWithSignature<NullaryFn, void()>::value;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("NullaryFn matches signature void()", ok);
}

TEST(HasMethodWithSignature, ReturnsFalseForNonMatchingType) {
  constexpr bool bad =
      base::HasMethodWithSignature<NullaryFn, bool(int, double)>::value;
  static_assert(!bad);
  EXPECT_FALSE(bad);
  Detected("NullaryFn matches signature bool(int, double)",
           bad, "NullaryFn has void(), not bool(int, double)");
}

// ============================================================
// 4. DEFINE_HAS_METHOD_SIGNATURE
// ============================================================

TEST(DefineHasMethodSignature, MatchesExactSignature) {
  constexpr bool ok = HascomputeWithSignature<ComputeImpl, double(int)>::value;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("ComputeImpl has compute(int) -> double", ok);
}

TEST(DefineHasMethodSignature, ReturnsFalseForMissingMethod) {
  constexpr bool bad = HascomputeWithSignature<NoCompute, double(int)>::value;
  static_assert(!bad);
  EXPECT_FALSE(bad);
  Detected("NoCompute has compute(int) -> double",
           bad, "NoCompute declares no compute() method");
}

TEST(DefineHasMethodSignature, ReturnsFalseForWrongReturnType) {
  constexpr bool bad =
      HascomputeWithSignature<WrongComputeImpl, double(int)>::value;
  static_assert(!bad);
  EXPECT_FALSE(bad);
  Detected("WrongComputeImpl has compute(int) -> double",
           bad, "WrongComputeImpl::compute returns int, not double");
}

TEST(DefineHasMethodSignature, ReturnsFalseForWrongParameters) {
  constexpr bool bad = HascomputeWithSignature<ComputeImpl, double()>::value;
  static_assert(!bad);
  EXPECT_FALSE(bad);
  Detected("ComputeImpl has compute() -> double",
           bad, "ComputeImpl::compute takes int, not ()");
}

// ============================================================
// 5. DEFINE_HAS_MEMBER
// ============================================================

TEST(DefineHasMember, DetectsExistingDataMember) {
  static_assert(Hasvalue<WithValue>::value);
  static_assert(Hasid<WithId>::value);
  static_assert(Hasvalue<WithValueAndId>::value);
  static_assert(Hasid<WithValueAndId>::value);
  EXPECT_TRUE(Hasvalue<WithValue>::value);
  EXPECT_TRUE(Hasid<WithId>::value);
  EXPECT_TRUE(Hasvalue<WithValueAndId>::value);
  EXPECT_TRUE(Hasid<WithValueAndId>::value);
  Detected("WithValue has member .value",         Hasvalue<WithValue>::value);
  Detected("WithId has member .id",               Hasid<WithId>::value);
  Detected("WithValueAndId has member .value",    Hasvalue<WithValueAndId>::value);
  Detected("WithValueAndId has member .id",       Hasid<WithValueAndId>::value);
}

TEST(DefineHasMember, ReturnsFalseForMissingMember) {
  static_assert(!Hasvalue<Empty>::value);
  static_assert(!Hasid<Empty>::value);
  static_assert(!Hasvalue<WithId>::value);
  static_assert(!Hasid<WithValue>::value);
  EXPECT_FALSE(Hasvalue<Empty>::value);
  EXPECT_FALSE(Hasid<Empty>::value);
  EXPECT_FALSE(Hasvalue<WithId>::value);
  EXPECT_FALSE(Hasid<WithValue>::value);
  Detected("Empty has member .value",   Hasvalue<Empty>::value,  "Empty declares no value member");
  Detected("Empty has member .id",      Hasid<Empty>::value,     "Empty declares no id member");
  Detected("WithId has member .value",  Hasvalue<WithId>::value, "WithId declares no value member");
  Detected("WithValue has member .id",  Hasid<WithValue>::value, "WithValue declares no id member");
}

TEST(DefineHasMember, MultipleDefinitionsCoexistInSameScope) {
  EXPECT_TRUE(Hasvalue<WithValue>::value);
  EXPECT_TRUE(Hasid<WithId>::value);
  Detected("multiple DEFINE_HAS_MEMBER in same scope — value", Hasvalue<WithValue>::value);
  Detected("multiple DEFINE_HAS_MEMBER in same scope — id",    Hasid<WithId>::value);
}

// ============================================================
// 6. DEFINE_HAS_NESTED_TYPE
// ============================================================

TEST(DefineHasNestedType, DetectsExistingTypeAlias) {
  static_assert(HasNestedTypevalue_type<WithValueType>::value);
  static_assert(HasNestedTypeiterator<WithIterator>::value);
  static_assert(HasNestedTypevalue_type<WithBothNestedTypes>::value);
  static_assert(HasNestedTypeiterator<WithBothNestedTypes>::value);
  EXPECT_TRUE(HasNestedTypevalue_type<WithValueType>::value);
  EXPECT_TRUE(HasNestedTypeiterator<WithIterator>::value);
  EXPECT_TRUE(HasNestedTypevalue_type<WithBothNestedTypes>::value);
  EXPECT_TRUE(HasNestedTypeiterator<WithBothNestedTypes>::value);
  Detected("WithValueType has nested ::value_type",       HasNestedTypevalue_type<WithValueType>::value);
  Detected("WithIterator has nested ::iterator",          HasNestedTypeiterator<WithIterator>::value);
  Detected("WithBothNestedTypes has nested ::value_type", HasNestedTypevalue_type<WithBothNestedTypes>::value);
  Detected("WithBothNestedTypes has nested ::iterator",   HasNestedTypeiterator<WithBothNestedTypes>::value);
}

TEST(DefineHasNestedType, ReturnsFalseForMissingType) {
  static_assert(!HasNestedTypevalue_type<Empty>::value);
  static_assert(!HasNestedTypeiterator<Empty>::value);
  static_assert(!HasNestedTypevalue_type<WithIterator>::value);
  static_assert(!HasNestedTypeiterator<WithValueType>::value);
  EXPECT_FALSE(HasNestedTypevalue_type<Empty>::value);
  EXPECT_FALSE(HasNestedTypeiterator<Empty>::value);
  EXPECT_FALSE(HasNestedTypevalue_type<WithIterator>::value);
  EXPECT_FALSE(HasNestedTypeiterator<WithValueType>::value);
  Detected("Empty has nested ::value_type",
           HasNestedTypevalue_type<Empty>::value,       "Empty declares no ::value_type");
  Detected("Empty has nested ::iterator",
           HasNestedTypeiterator<Empty>::value,         "Empty declares no ::iterator");
  Detected("WithIterator has nested ::value_type",
           HasNestedTypevalue_type<WithIterator>::value, "WithIterator declares no ::value_type");
  Detected("WithValueType has nested ::iterator",
           HasNestedTypeiterator<WithValueType>::value,  "WithValueType declares no ::iterator");
}

TEST(DefineHasNestedType, StdContainersHaveValueType) {
  static_assert(HasNestedTypevalue_type<std::vector<int>>::value);
  static_assert(HasNestedTypeiterator<std::vector<int>>::value);
  EXPECT_TRUE(HasNestedTypevalue_type<std::vector<int>>::value);
  EXPECT_TRUE(HasNestedTypeiterator<std::vector<int>>::value);
  Detected("std::vector<int> has nested ::value_type", HasNestedTypevalue_type<std::vector<int>>::value);
  Detected("std::vector<int> has nested ::iterator",   HasNestedTypeiterator<std::vector<int>>::value);
}

TEST(DefineHasNestedType, MultipleDefinitionsCoexistInSameScope) {
  EXPECT_TRUE(HasNestedTypevalue_type<WithValueType>::value);
  EXPECT_TRUE(HasNestedTypeiterator<WithIterator>::value);
  Detected("multiple DEFINE_HAS_NESTED_TYPE in same scope — value_type",
           HasNestedTypevalue_type<WithValueType>::value);
  Detected("multiple DEFINE_HAS_NESTED_TYPE in same scope — iterator",
           HasNestedTypeiterator<WithIterator>::value);
}

// ============================================================
// 7. RemoveCvRef / RemoveCvRefT
// ============================================================

TEST(RemoveCvRef, StripsConst) {
  constexpr bool ok = std::is_same_v<base::RemoveCvRefT<const int>, int>;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("RemoveCvRefT<const int> == int", ok);
}

TEST(RemoveCvRef, StripsLValueReference) {
  constexpr bool ok = std::is_same_v<base::RemoveCvRefT<int&>, int>;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("RemoveCvRefT<int&> == int", ok);
}

TEST(RemoveCvRef, StripsConstLValueReference) {
  constexpr bool ok = std::is_same_v<base::RemoveCvRefT<const int&>, int>;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("RemoveCvRefT<const int&> == int", ok);
}

TEST(RemoveCvRef, StripsRValueReference) {
  constexpr bool ok = std::is_same_v<base::RemoveCvRefT<int&&>, int>;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("RemoveCvRefT<int&&> == int", ok);
}

TEST(RemoveCvRef, StripsVolatile) {
  constexpr bool ok = std::is_same_v<base::RemoveCvRefT<volatile int>, int>;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("RemoveCvRefT<volatile int> == int", ok);
}

TEST(RemoveCvRef, StripsConstVolatileReference) {
  constexpr bool ok =
      std::is_same_v<base::RemoveCvRefT<const volatile int&>, int>;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("RemoveCvRefT<const volatile int&> == int", ok);
}

TEST(RemoveCvRef, PreservesUnqualifiedType) {
  constexpr bool ok = std::is_same_v<base::RemoveCvRefT<int>, int>;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("RemoveCvRefT<int> == int (unqualified type unchanged)", ok);
}

TEST(RemoveCvRef, WorksForNonTrivialType) {
  constexpr bool ok =
      std::is_same_v<base::RemoveCvRefT<const std::string&>, std::string>;
  static_assert(ok);
  EXPECT_TRUE(ok);
  Detected("RemoveCvRefT<const std::string&> == std::string", ok);
}

TEST(RemoveCvRef, StructFormMatchesAliasForm) {
  constexpr bool via_struct =
      std::is_same_v<base::RemoveCvRef<const int&>::type, int>;
  constexpr bool via_alias =
      std::is_same_v<base::RemoveCvRefT<const int&>, int>;
  static_assert(via_struct == via_alias);
  EXPECT_EQ(via_struct, via_alias);
  Detected("RemoveCvRef<>::type matches RemoveCvRefT<>", via_struct == via_alias);
}
