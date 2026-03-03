#include <iostream>
#include <string>
#include <type_traits>
#include <vector>

#include "type_reflect.h"

// ================================================================
// Test types shared across all demos
// ================================================================

// Full-featured "container-like" type.
struct Container {
  std::size_t size() const { return 0; }
  const int* begin() const { return nullptr; }
  const int* end()   const { return nullptr; }
  using value_type = int;
  using iterator   = const int*;
  int id    = 1;
  int value = 42;
};

// Has toString() and a .value data member, no arithmetic ops.
struct Stringifiable {
  std::string toString() const { return "Stringifiable"; }
  int value = 7;
};

// Callable: bool(int, double)
struct BinaryFn {
  bool operator()(int x, double y) { return x > y; }
};

// Callable: void()  — wrong signature for bool(int, double)
struct NullaryFn {
  void operator()() {}
};

// Has a named method compute(int) -> double
struct ComputeImpl {
  double compute(int x) { return x * 2.0; }
};

// Has no compute() at all
struct NoCompute {};

// Completely empty
struct Empty {};

// ================================================================
// DEFINE_HAS_METHOD
// All three calls live in the same scope — no namespace workaround
// needed after the macro fix (internal alias is now Has##Method##Expr_).
// ================================================================
DEFINE_HAS_METHOD(size)
DEFINE_HAS_METHOD(begin)
DEFINE_HAS_METHOD(toString)

// ================================================================
// DEFINE_HAS_METHOD_SIGNATURE
// ================================================================
DEFINE_HAS_METHOD_SIGNATURE(compute)

// ================================================================
// DEFINE_HAS_MEMBER
// ================================================================
DEFINE_HAS_MEMBER(value)
DEFINE_HAS_MEMBER(id)

// ================================================================
// DEFINE_HAS_NESTED_TYPE
// ================================================================
DEFINE_HAS_NESTED_TYPE(value_type)
DEFINE_HAS_NESTED_TYPE(iterator)

// ================================================================
// Custom expression templates used with IsDetected (Demo 1)
// ================================================================
template <typename T>
using SizeExpr = decltype(std::declval<T>().size());

template <typename T>
using PlusExpr = decltype(std::declval<T>() + std::declval<T>());

// ================================================================
// Helpers
// ================================================================
namespace {
void Print(const char* label, bool v) {
  std::cout << "  " << (v ? "[yes] " : "[no]  ") << label << "\n";
}
}  // namespace

int main() {
  // --------------------------------------------------------------
  // Demo 1: IsDetected / IsDetectedV
  //
  // The building block for all detection: given an arbitrary
  // expression template `Op<T>`, tells you whether it is well-formed.
  // --------------------------------------------------------------
  std::cout << "=== Demo 1: IsDetected / IsDetectedV ===\n";

  static_assert( base::IsDetectedV<Container,      SizeExpr>);
  static_assert(!base::IsDetectedV<Empty,           SizeExpr>);
  static_assert( base::IsDetectedV<int,             PlusExpr>);
  static_assert(!base::IsDetectedV<Stringifiable,   PlusExpr>);
  static_assert( base::IsDetected<std::string, SizeExpr>::value);  // struct form

  Print("Container      has .size()",    base::IsDetectedV<Container,       SizeExpr>);
  Print("Empty          has .size()",    base::IsDetectedV<Empty,           SizeExpr>);
  Print("std::string    has .size()",    base::IsDetectedV<std::string,     SizeExpr>);
  Print("std::vector    has .size()",    base::IsDetectedV<std::vector<int>, SizeExpr>);
  Print("int            supports op+",   base::IsDetectedV<int,             PlusExpr>);
  Print("Stringifiable  supports op+",   base::IsDetectedV<Stringifiable,   PlusExpr>);
  Print("std::string    supports op+",   base::IsDetectedV<std::string,     PlusExpr>);

  // --------------------------------------------------------------
  // Demo 2: DEFINE_HAS_METHOD
  //
  // Generates Has<Method><T> — checks that T has a no-arg method
  // named Method callable without arguments.
  // --------------------------------------------------------------
  std::cout << "\n=== Demo 2: DEFINE_HAS_METHOD ===\n";

  static_assert( Hassize<Container>::value);
  static_assert(!Hassize<Empty>::value);
  static_assert( Hasbegin<Container>::value);
  static_assert(!Hasbegin<int>::value);
  static_assert( HastoString<Stringifiable>::value);
  static_assert(!HastoString<Container>::value);

  Print("Container      has size()",     Hassize<Container>::value);
  Print("Empty          has size()",     Hassize<Empty>::value);
  Print("std::string    has size()",     Hassize<std::string>::value);
  Print("Container      has begin()",    Hasbegin<Container>::value);
  Print("int            has begin()",    Hasbegin<int>::value);
  Print("std::vector    has begin()",    Hasbegin<std::vector<int>>::value);
  Print("Stringifiable  has toString()", HastoString<Stringifiable>::value);
  Print("Container      has toString()", HastoString<Container>::value);

  // --------------------------------------------------------------
  // Demo 3: HasMethodWithSignature
  //
  // Checks that type C has operator() with the exact signature Sig.
  // Useful for validating callable objects / lambdas.
  // --------------------------------------------------------------
  std::cout << "\n=== Demo 3: HasMethodWithSignature (operator()) ===\n";

  constexpr bool bf_bool_int_dbl =
      base::HasMethodWithSignature<BinaryFn,  bool(int, double)>::value;
  constexpr bool nf_bool_int_dbl =
      base::HasMethodWithSignature<NullaryFn, bool(int, double)>::value;
  constexpr bool nf_void_void =
      base::HasMethodWithSignature<NullaryFn, void()>::value;
  constexpr bool bf_void_void =
      base::HasMethodWithSignature<BinaryFn,  void()>::value;

  static_assert( bf_bool_int_dbl);
  static_assert(!nf_bool_int_dbl);
  static_assert( nf_void_void);
  static_assert(!bf_void_void);

  Print("BinaryFn   matches bool(int, double)", bf_bool_int_dbl);
  Print("NullaryFn  matches bool(int, double)", nf_bool_int_dbl);
  Print("NullaryFn  matches void()",            nf_void_void);
  Print("BinaryFn   matches void()",            bf_void_void);

  // --------------------------------------------------------------
  // Demo 4: DEFINE_HAS_METHOD_SIGNATURE
  //
  // Generates Has<Method>WithSignature<T, Ret(Args...)> — checks
  // that T has a named method (not operator()) with an exact signature.
  // --------------------------------------------------------------
  std::cout << "\n=== Demo 4: DEFINE_HAS_METHOD_SIGNATURE ===\n";

  constexpr bool ci_dbl_int  = HascomputeWithSignature<ComputeImpl, double(int)>::value;
  constexpr bool nc_dbl_int  = HascomputeWithSignature<NoCompute,   double(int)>::value;
  constexpr bool ci_int_int  = HascomputeWithSignature<ComputeImpl, int(int)>::value;
  constexpr bool ci_dbl_void = HascomputeWithSignature<ComputeImpl, double()>::value;

  static_assert( ci_dbl_int);
  static_assert(!nc_dbl_int);
  static_assert(!ci_int_int);   // return type mismatch
  static_assert(!ci_dbl_void);  // parameter mismatch

  Print("ComputeImpl  compute(int)  -> double", ci_dbl_int);
  Print("NoCompute    compute(int)  -> double", nc_dbl_int);
  Print("ComputeImpl  compute(int)  -> int   ", ci_int_int);
  Print("ComputeImpl  compute()     -> double", ci_dbl_void);

  // --------------------------------------------------------------
  // Demo 5: DEFINE_HAS_MEMBER
  //
  // Generates Has<Member><T> — checks that T has a data member
  // (or any accessible field-like expression) with the given name.
  // --------------------------------------------------------------
  std::cout << "\n=== Demo 5: DEFINE_HAS_MEMBER ===\n";

  static_assert( Hasvalue<Container>::value);
  static_assert( Hasvalue<Stringifiable>::value);
  static_assert(!Hasvalue<Empty>::value);
  static_assert( Hasid<Container>::value);
  static_assert(!Hasid<Empty>::value);
  static_assert(!Hasid<Stringifiable>::value);

  Print("Container      has .value", Hasvalue<Container>::value);
  Print("Stringifiable  has .value", Hasvalue<Stringifiable>::value);
  Print("Empty          has .value", Hasvalue<Empty>::value);
  Print("Container      has .id",    Hasid<Container>::value);
  Print("Stringifiable  has .id",    Hasid<Stringifiable>::value);
  Print("Empty          has .id",    Hasid<Empty>::value);

  // --------------------------------------------------------------
  // Demo 6: DEFINE_HAS_NESTED_TYPE
  //
  // Generates HasNestedType<TypeName><T> — checks that T has a
  // nested type alias or typedef with the given name.
  // --------------------------------------------------------------
  std::cout << "\n=== Demo 6: DEFINE_HAS_NESTED_TYPE ===\n";

  static_assert( HasNestedTypevalue_type<Container>::value);
  static_assert( HasNestedTypevalue_type<std::vector<int>>::value);
  static_assert(!HasNestedTypevalue_type<Empty>::value);
  static_assert( HasNestedTypeiterator<Container>::value);
  static_assert(!HasNestedTypeiterator<Empty>::value);

  Print("Container        has ::value_type", HasNestedTypevalue_type<Container>::value);
  Print("std::vector<int> has ::value_type", HasNestedTypevalue_type<std::vector<int>>::value);
  Print("Empty            has ::value_type", HasNestedTypevalue_type<Empty>::value);
  Print("Container        has ::iterator",   HasNestedTypeiterator<Container>::value);
  Print("Empty            has ::iterator",   HasNestedTypeiterator<Empty>::value);

  // --------------------------------------------------------------
  // Demo 7: RemoveCvRef / RemoveCvRefT
  //
  // Strips const, volatile, and reference qualifiers from a type.
  // Equivalent to C++20 std::remove_cvref.
  // --------------------------------------------------------------
  std::cout << "\n=== Demo 7: RemoveCvRef / RemoveCvRefT ===\n";

  static_assert(std::is_same_v<base::RemoveCvRefT<int>,                  int>);
  static_assert(std::is_same_v<base::RemoveCvRefT<const int>,            int>);
  static_assert(std::is_same_v<base::RemoveCvRefT<int&>,                 int>);
  static_assert(std::is_same_v<base::RemoveCvRefT<const int&>,           int>);
  static_assert(std::is_same_v<base::RemoveCvRefT<int&&>,                int>);
  static_assert(std::is_same_v<base::RemoveCvRefT<volatile int>,         int>);
  static_assert(std::is_same_v<base::RemoveCvRefT<const volatile int&>,  int>);
  static_assert(std::is_same_v<base::RemoveCvRefT<const std::string&>,   std::string>);
  static_assert(std::is_same_v<base::RemoveCvRef<const int&>::type,      int>);  // struct form

  auto ShowStrip = [](const char* from, bool same_as_int) {
    std::cout << "  RemoveCvRefT<" << from << ">  ==  int : "
              << (same_as_int ? "true" : "false") << "\n";
  };

  ShowStrip("int",                  std::is_same_v<base::RemoveCvRefT<int>,                  int>);
  ShowStrip("const int",            std::is_same_v<base::RemoveCvRefT<const int>,            int>);
  ShowStrip("int&",                 std::is_same_v<base::RemoveCvRefT<int&>,                 int>);
  ShowStrip("const int&",           std::is_same_v<base::RemoveCvRefT<const int&>,           int>);
  ShowStrip("int&&",                std::is_same_v<base::RemoveCvRefT<int&&>,                int>);
  ShowStrip("volatile int",         std::is_same_v<base::RemoveCvRefT<volatile int>,         int>);
  ShowStrip("const volatile int&",  std::is_same_v<base::RemoveCvRefT<const volatile int&>,  int>);

  std::cout << "\nAll compile-time assertions passed.\n";
  return 0;
}
