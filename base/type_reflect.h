#ifndef BASE_TYPE_REFLECT_H_
#define BASE_TYPE_REFLECT_H_

#include <type_traits>
#include <utility>

namespace base {

// ============================================================
// 1. 通用 IsDetected
// ============================================================

template <typename, template <typename> class, typename = void>
struct IsDetected : std::false_type {};

template <typename T, template <typename> class Op>
struct IsDetected<T, Op, std::void_t<Op<T>>> : std::true_type {};

template <typename T, template <typename> class Op>
constexpr bool IsDetectedV = IsDetected<T, Op>::value;

// ============================================================
// 2. 检测成员函数是否存在（任意表达式）
// ============================================================

#define DEFINE_HAS_METHOD(Method)                                  \
  template <typename T>                                            \
  using Has##Method##Expr_ = decltype(std::declval<T>().Method()); \
                                                                   \
  template <typename T>                                            \
  using Has##Method = base::IsDetected<T, Has##Method##Expr_>;

// ============================================================
// 3. 检测成员函数是否匹配指定签名
// ============================================================

template <typename, typename T>
struct HasMethodWithSignature : std::false_type {};

template <typename C, typename Ret, typename... Args>
struct HasMethodWithSignature<C, Ret(Args...)> {
 private:
  template <typename T>
  static auto Check(T*) -> typename std::is_same<
      decltype(std::declval<T>().operator()(std::declval<Args>()...)),
      Ret>::type;

  template <typename>
  static std::false_type Check(...);

 public:
  static constexpr bool value = decltype(Check<C>(nullptr))::value;
};

// ============================================================
// 4. 检测指定成员函数签名（更常用版本）
// ============================================================

#define DEFINE_HAS_METHOD_SIGNATURE(Method)                           \
  template <typename T, typename Signature>                           \
  struct Has##Method##WithSignature;                                  \
                                                                      \
  template <typename T, typename Ret, typename... Args>               \
  struct Has##Method##WithSignature<T, Ret(Args...)> {                \
   private:                                                           \
    template <typename U>                                             \
    static auto Check(U*) -> typename std::is_same<                   \
        decltype(std::declval<U>().Method(std::declval<Args>()...)),  \
        Ret>::type;                                                   \
                                                                      \
    template <typename>                                               \
    static std::false_type Check(...);                                \
                                                                      \
   public:                                                            \
    static constexpr bool value = decltype(Check<T>(nullptr))::value; \
  };

// ============================================================
// 5. 检测成员变量
// ============================================================

#define DEFINE_HAS_MEMBER(Member)                                \
  template <typename T>                                          \
  using Has##Member##Expr_ = decltype(std::declval<T>().Member); \
                                                                 \
  template <typename T>                                          \
  using Has##Member = base::IsDetected<T, Has##Member##Expr_>;

// ============================================================
// 6. 检测嵌套类型
// ============================================================

#define DEFINE_HAS_NESTED_TYPE(TypeName)                       \
  template <typename T>                                        \
  using HasNestedType##TypeName##Expr_ = typename T::TypeName; \
                                                               \
  template <typename T>                                        \
  using HasNestedType##TypeName =                              \
      base::IsDetected<T, HasNestedType##TypeName##Expr_>;

// ============================================================
// 7. RemoveCvRef（C++17 补齐）
// ============================================================

template <typename T>
struct RemoveCvRef {
  using type =
      typename std::remove_cv<typename std::remove_reference<T>::type>::type;
};

template <typename T>
using RemoveCvRefT = typename RemoveCvRef<T>::type;

}  // namespace base

#endif  // BASE_TYPE_REFLECT_H_