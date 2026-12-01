#pragma once

#include <utility>

//! @addtogroup util_compiler
//! @{

//! @def CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
//! Begin a region where warnings about zero-sized arrays are disabled.
//! @def CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
//! End a region started with CLINGO_IGNORE_ZERO_SIZED_ARRAY_B.
//! @def CLINGO_IGNORE_PAR_EQ_B
//! Begin a region where warnings about equality comparisons in extra parentheses are disabled.
//! @def CLINGO_IGNORE_PAR_EQ_E
//! End a region started with CLINGO_IGNORE_PAR_EQ_B.
//! @def CLINGO_IGNORE_NON_TEMPLATE_FRIEND_B
//! Begin a region where warnings about friend declarations of non-template functions in templates are disabled.
//! @def CLINGO_IGNORE_NON_TEMPLATE_FRIEND_E
//! End a region started with CLINGO_IGNORE_NON_TEMPLATE_FRIEND_B.
//! @def CLINGO_IGNORE_UNION_B
//! Begin a region where warnings about anonymous structs in unions are disabled.
//! @def CLINGO_IGNORE_UNION_E
//! End a region started with CLINGO_IGNORE_UNION_B.

#ifdef __clang__
#define CLINGO_IGNORE_ZERO_SIZED_ARRAY_B                                                                               \
    _Pragma("clang diagnostic push") _Pragma("clang diagnostic ignored \"-Wzero-length-array\"")
#define CLINGO_IGNORE_ZERO_SIZED_ARRAY_E _Pragma("clang diagnostic pop")
#define CLINGO_IGNORE_PAR_EQ_B                                                                                         \
    _Pragma("clang diagnostic push") _Pragma("clang diagnostic ignored \"-Wparentheses-equality\"")
#define CLINGO_IGNORE_PAR_EQ_E _Pragma("clang diagnostic pop")
#define CLINGO_IGNORE_NON_TEMPLATE_FRIEND_B
#define CLINGO_IGNORE_NON_TEMPLATE_FRIEND_E
#define CLINGO_IGNORE_UNION_B                                                                                          \
    _Pragma("clang diagnostic push") _Pragma("clang diagnostic ignored \"-Wgnu-anonymous-struct\"")                    \
        _Pragma("clang diagnostic ignored \"-Wnested-anon-types\"")
#define CLINGO_IGNORE_UNION_E _Pragma("clang diagnostic pop")
#elif defined(__GNUC__)
#define CLINGO_IGNORE_ZERO_SIZED_ARRAY_B _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wpedantic\"")
#define CLINGO_IGNORE_ZERO_SIZED_ARRAY_E _Pragma("GCC diagnostic pop")
#define CLINGO_IGNORE_PAR_EQ_B
#define CLINGO_IGNORE_PAR_EQ_E
#define CLINGO_IGNORE_NON_TEMPLATE_FRIEND_B                                                                            \
    _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wnon-template-friend\"")
#define CLINGO_IGNORE_NON_TEMPLATE_FRIEND_E _Pragma("GCC diagnostic pop")
#define CLINGO_IGNORE_UNION_B _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wpedantic\"")
#define CLINGO_IGNORE_UNION_E _Pragma("GCC diagnostic pop")
#else
#define CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
#define CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
#define CLINGO_IGNORE_PAR_EQ_B
#define CLINGO_IGNORE_PAR_EQ_E
#define CLINGO_IGNORE_NON_TEMPLATE_FRIEND_B
#define CLINGO_IGNORE_NON_TEMPLATE_FRIEND_E
#define CLINGO_IGNORE_UNION_B
#define CLINGO_IGNORE_UNION_E
#endif

namespace CppClingo::Util {

#if __cpp_lib_unreachable
using std::unreachable;
#else
//! C++23's std::unreachable.
[[noreturn]] inline void unreachable() {
#if defined(_MSC_VER) && !defined(__clang__) // MSVC
    __assume(false);
#else                                        // GCC, Clang
    __builtin_unreachable();
#endif
}
#endif

} // namespace CppClingo::Util

//! @}
