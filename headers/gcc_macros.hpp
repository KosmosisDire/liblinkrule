// The macros that GCC defines and Clang defines otherwise, as far as headers choose their code by them. libstdc++ 13 has another std::variant with
// __cpp_concepts 202002 (GCC) than with 201907 (Clang 18), so a header read with Clang's has other classes than those in the library.
#pragma once
#include <algorithm>
#include <string>

namespace linkrule {

// __cplusplus and __cpp_<name>, without further flags: the last row whose version and standard are not above those asked for counts; 0: not defined. Written by
// gcc_macros.py from GCC's own source. check.py asks GCC itself.
// Whoever lets one of these flags in takes its macros out: -fno-exceptions, -fno-rtti, -fno-char8_t, -fno-threadsafe-statics, -fno-aligned-new, -fno-sized-deallocation.
struct GccFeature {
    const char* name;
    int gcc, cxx;
    long value;
};
const GccFeature kGccFeatures[] = {
    {"__cplusplus", 5, 11, 201103}, {"__cplusplus", 5, 14, 201402}, {"__cplusplus", 5, 17, 201500}, {"__cplusplus", 5, 20, 0},
    {"__cplusplus", 7, 17, 201703}, {"__cplusplus", 7, 20, 0}, {"__cplusplus", 8, 20, 201709}, {"__cplusplus", 8, 23, 0},
    {"__cplusplus", 11, 20, 202002}, {"__cplusplus", 11, 23, 202100}, {"__cplusplus", 11, 26, 0}, {"__cplusplus", 14, 23, 202302}, {"__cplusplus", 14, 26, 202400},
    {"aggregate_bases", 7, 17, 201603}, {"aggregate_nsdmi", 5, 14, 201304}, {"aggregate_paren_init", 10, 20, 201902},
    {"alias_templates", 5, 11, 200704}, {"aligned_new", 7, 17, 201606}, {"attributes", 5, 11, 200809}, {"auto_cast", 12, 23, 202110},
    {"binary_literals", 5, 11, 201304}, {"capture_star_this", 7, 17, 201603}, {"char8_t", 9, 20, 201811}, {"char8_t", 13, 20, 202207},
    {"concepts", 10, 20, 201907}, {"concepts", 12, 20, 202002}, {"conditional_explicit", 9, 20, 201806}, {"consteval", 11, 20, 201811},
    {"consteval", 14, 20, 202211}, {"constexpr", 5, 11, 200704}, {"constexpr", 5, 14, 201304}, {"constexpr", 7, 17, 201603},
    {"constexpr", 10, 20, 201907}, {"constexpr", 12, 20, 202002}, {"constexpr", 12, 23, 202110}, {"constexpr", 13, 23, 202211},
    {"constexpr", 14, 26, 202306}, {"constexpr", 15, 26, 202406}, {"constexpr_dynamic_alloc", 10, 20, 201907},
    {"constexpr_exceptions", 16, 26, 202411}, {"constexpr_in_decltype", 10, 20, 201711}, {"constexpr_virtual_inheritance", 16, 26, 202506},
    {"constinit", 10, 20, 201907}, {"contracts", 16, 26, 202502}, {"decltype", 5, 11, 200707}, {"decltype_auto", 5, 14, 201304},
    {"deduction_guides", 7, 17, 201606}, {"deduction_guides", 8, 17, 201611}, {"deduction_guides", 9, 17, 201703},
    {"deduction_guides", 10, 20, 201907}, {"deduction_guides", 14, 23, 202207}, {"delegating_constructors", 5, 11, 200604},
    {"deleted_function", 15, 26, 202403}, {"designated_initializers", 10, 20, 201707}, {"digit_separators", 5, 14, 201309},
    {"enumerator_attributes", 6, 17, 201411}, {"exceptions", 5, 11, 199711}, {"expansion_statements", 16, 26, 202506},
    {"explicit_this_parameter", 14, 23, 202110}, {"fold_expressions", 6, 17, 201603}, {"generic_lambdas", 5, 14, 201304},
    {"generic_lambdas", 10, 20, 201707}, {"guaranteed_copy_elision", 8, 17, 201606}, {"hex_float", 6, 11, 201603},
    {"if_consteval", 12, 23, 202106}, {"if_constexpr", 7, 17, 201606}, {"impl_coroutine", 11, 20, 201902},
    {"impl_destroying_delete", 9, 20, 201806}, {"impl_three_way_comparison", 10, 20, 201907}, {"implicit_move", 13, 23, 202207},
    {"inheriting_constructors", 5, 11, 200802}, {"inheriting_constructors", 7, 11, 201511}, {"init_captures", 5, 14, 201304},
    {"init_captures", 10, 20, 201803}, {"initializer_lists", 5, 11, 200806}, {"inline_variables", 7, 17, 201606}, {"lambdas", 5, 11, 200907},
    {"multidimensional_subscript", 12, 23, 202110}, {"multidimensional_subscript", 13, 23, 202211}, {"named_character_escapes", 13, 23, 202207},
    {"namespace_attributes", 6, 17, 201411}, {"nested_namespace_definitions", 6, 17, 201411}, {"noexcept_function_type", 7, 17, 201510},
    {"nontype_template_args", 6, 17, 201411}, {"nontype_template_args", 11, 20, 201911}, {"nontype_template_parameter_auto", 8, 17, 201606},
    {"nontype_template_parameter_class", 9, 20, 201806}, {"nsdmi", 5, 11, 200809}, {"pack_indexing", 15, 26, 202311},
    {"placeholder_variables", 14, 26, 202306}, {"pp_embed", 15, 26, 202502}, {"range_based_for", 5, 11, 200907},
    {"range_based_for", 6, 17, 201603}, {"range_based_for", 15, 23, 202211}, {"raw_strings", 5, 11, 200710}, {"ref_qualifiers", 5, 11, 200710},
    {"return_type_deduction", 5, 14, 201304}, {"rtti", 5, 11, 199711}, {"runtime_arrays", 5, 11, 198712}, {"rvalue_reference", 5, 11, 200610},
    {"rvalue_references", 5, 11, 200610}, {"size_t_suffix", 11, 23, 202011}, {"sized_deallocation", 5, 14, 201309},
    {"static_assert", 5, 11, 200410}, {"static_assert", 6, 17, 201411}, {"static_assert", 14, 26, 202306},
    {"static_call_operator", 13, 23, 202207}, {"structured_bindings", 7, 17, 201606}, {"structured_bindings", 15, 26, 202403},
    {"structured_bindings", 16, 26, 202411}, {"template_auto", 7, 17, 201606}, {"template_template_args", 7, 17, 201611},
    {"threadsafe_static_init", 5, 11, 200806}, {"unicode_characters", 5, 11, 200704}, {"unicode_characters", 6, 17, 201411},
    {"unicode_literals", 5, 11, 200710}, {"user_defined_literals", 5, 11, 200809}, {"using_enum", 11, 20, 201907},
    {"variable_templates", 5, 14, 201304}, {"variadic_friend", 15, 26, 202403}, {"variadic_templates", 5, 11, 200704},
    {"variadic_using", 7, 17, 201611},
};

// The rows of one macro stand together. Moves `row` behind them.
inline long gcc_value(size_t& row, int gcc, int cxx) {
    const std::string name = kGccFeatures[row].name;
    long value = 0;
    for (; row < sizeof(kGccFeatures) / sizeof(*kGccFeatures) && kGccFeatures[row].name == name; ++row)
        if (kGccFeatures[row].gcc <= gcc && kGccFeatures[row].cxx <= cxx) value = kGccFeatures[row].value;
    return value;
}

// What a header is told by a macro Clang has to do as well: without it libstdc++'s new_allocator.h is an error.
inline bool gcc_has_sized_deallocation(int gcc, int cxx) {
    for (size_t i = 0; i < sizeof(kGccFeatures) / sizeof(*kGccFeatures);) {
        const bool found = kGccFeatures[i].name == std::string("sized_deallocation");
        const long value = gcc_value(i, gcc, cxx);
        if (found) return value != 0;
    }
    return false;
}

// Builtins of GCC that Clang has under a general name alone: OpenCV's fast_math.hpp takes them where there is no __clang__. They convert what
// they get. Nothing here is a macro: #ifdef, # and ## would show it. __builtin_isinf itself: see parse.cpp.
struct GccBuiltin {
    const char *name, *takes, *by;
};
const GccBuiltin kGccBuiltins[] = {
    {"__builtin_isinff", "float", "__builtin_isinf_sign"},
    {"__builtin_isinfl", "long double", "__builtin_isinf_sign"},
    {"__builtin_isnanf", "float", "__builtin_isnan"},
    {"__builtin_isnanl", "long double", "__builtin_isnan"},
};

// From version 13 on types of their own in C++, and words of C from version 7 on, where `_Complex _Float32` has to work, so no typedef does.
struct GccFloat {
    const char* name;
    enum { Float, Double, LongDouble, Quad } in_c;
};
const GccFloat kGccFloats[] = {{"_Float32", GccFloat::Float}, {"_Float64", GccFloat::Double}, {"_Float32x", GccFloat::Double}, {"_Float64x", GccFloat::LongDouble}, {"_Float128", GccFloat::Quad}};

// The vector types that GCC for arm64 has without a header (aarch64-simd-builtin-types.def); glibc's math-vector.h takes two of them, which every <math.h>
// includes. To Clang they are the same types, with the same names in symbols, but nobody has declared them. Those of SVE Clang has built in itself.
struct GccVector {
    const char *name, *element; // long: where that has 64 bits, otherwise long long
    int count, gcc; // from this version on
    bool poly;
};
const GccVector kGccArm64Vectors[] = {
    {"__Int8x8_t", "signed char", 8, 5, false}, {"__Int8x16_t", "signed char", 16, 5, false}, {"__Int16x4_t", "short", 4, 5, false}, {"__Int16x8_t", "short", 8, 5, false},
    {"__Int32x2_t", "int", 2, 5, false}, {"__Int32x4_t", "int", 4, 5, false}, {"__Int64x1_t", "long", 1, 5, false}, {"__Int64x2_t", "long", 2, 5, false},
    {"__Uint8x8_t", "unsigned char", 8, 5, false}, {"__Uint8x16_t", "unsigned char", 16, 5, false}, {"__Uint16x4_t", "unsigned short", 4, 5, false},
    {"__Uint16x8_t", "unsigned short", 8, 5, false}, {"__Uint32x2_t", "unsigned int", 2, 5, false}, {"__Uint32x4_t", "unsigned int", 4, 5, false},
    {"__Uint64x1_t", "unsigned long", 1, 5, false}, {"__Uint64x2_t", "unsigned long", 2, 5, false}, {"__Poly8x8_t", "unsigned char", 8, 5, true},
    {"__Poly8x16_t", "unsigned char", 16, 5, true}, {"__Poly16x4_t", "unsigned short", 4, 5, true}, {"__Poly16x8_t", "unsigned short", 8, 5, true},
    {"__Poly64x1_t", "unsigned long", 1, 5, true}, {"__Poly64x2_t", "unsigned long", 2, 5, true}, {"__Float16x4_t", "__fp16", 4, 5, false},
    {"__Float16x8_t", "__fp16", 8, 5, false}, {"__Float32x2_t", "float", 2, 5, false}, {"__Float32x4_t", "float", 4, 5, false}, {"__Float64x1_t", "double", 1, 5, false},
    {"__Float64x2_t", "double", 2, 5, false}, {"__Bfloat16x4_t", "__bf16", 4, 10, false}, {"__Bfloat16x8_t", "__bf16", 8, 10, false},
};

// The predefined macros of a GCC in place of those of Clang. `clangs`: what Clang has defined, one #define in each line, and behind
// them what the request defines.
inline std::string as_gcc(const std::string& clangs, bool c, int gcc, int cxx) {
    const size_t asked = clangs.find("# 1 \"<command line>\""); // what is in front counts as a system header, without warnings
    std::string out, own;
    for (size_t at = 0; at < clangs.size();) {
        const size_t end = std::min(clangs.find('\n', at), clangs.size() - 1) + 1;
        const std::string line = clangs.substr(at, end - at);
        bool drop = false;
        for (const char* start : {"#define __cpp_", "#define __clang_", "#define __llvm__", "#define __GXX_ABI_VERSION"}) drop |= line.compare(0, std::string(start).size(), start) == 0;
        if (!drop || at >= asked) (at >= asked ? own : out) += line;
        at = end;
    }
    if (!c) {
        for (size_t i = 0; i < sizeof(kGccFeatures) / sizeof(*kGccFeatures);) {
            const std::string name = kGccFeatures[i].name;
            const long value = gcc_value(i, gcc, cxx);
            // A standard that this GCC does not know yet keeps Clang's __cplusplus.
            const std::string line = (name[0] == '_' ? "#define " + name : "#define __cpp_" + name) + " ";
            const size_t clangs_own = out.find(line);
            if (value && clangs_own != std::string::npos) out.erase(clangs_own, out.find('\n', clangs_own) + 1 - clangs_own);
            if (value) out += line + std::to_string(value) + "L\n";
        }
        // GCC says yes to the attributes of the standard here, too, and has none of those that only Clang has: `trivial_abi` changes calls.
        // no_unique_address came with version 9.
        out += std::string("#define __has_attribute(x) (") + (gcc < 9 ? "" : "__has_cpp_attribute(x) ? __has_cpp_attribute(x) : ") + "__has_cpp_attribute(gnu::x))\n";
    }
    // -fabi-version, the newest that each has.
    const int abi = gcc <= 7 ? gcc + 4 : gcc <= 9 ? 13 : gcc + 5;
    return out + "#define __GXX_ABI_VERSION " + std::to_string(1000 + abi) + "\n" + own;
}

} // namespace linkrule
