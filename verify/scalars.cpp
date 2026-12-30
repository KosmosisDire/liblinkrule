// Size, alignment as a member, and signedness of every built-in type, alone and behind pointers and arrays.
#include "verify/check.hpp"

using namespace linkrule;

namespace verify {

Program check_scalars(const Request& request) {
    const Abi& abi = request.abi;
    Program program;
    Context context;
    std::string body;

    const auto check = [&](QualType type) {
        Result<SizeAlign> layout = layout_of(abi, type);
        if (!layout) {
            ++program.unsupported;
            return;
        }
        ++program.cases;
        const std::string text = spell(type);
        body += "    lr_equal(\"sizeof " + text + "\", " + std::to_string(layout->size) + ", sizeof(" + text + "));\n";
        body += "    lr_equal(\"alignof " + text + "\", " + std::to_string(layout->align) + ", offsetof(Member<" + text +
                ">, value));\n";
    };

    for (int k = static_cast<int>(TypeKind::Bool); k <= static_cast<int>(TypeKind::LastScalar); ++k) {
        const TypeKind kind = static_cast<TypeKind>(k);
        if (kind == TypeKind::Char8 && abi.target.cxx_std < 20) continue;
        if ((kind == TypeKind::Int128 || kind == TypeKind::UInt128) && !has_int128(abi.target)) continue;
        // Extensions that not every compiler accepts in C++ on every target; checked with the records that use them.
        if (kind == TypeKind::Float16 || kind == TypeKind::Float128) continue;
        const Type* scalar = context.scalar(kind);
        check(scalar);
        check(context.pointer(scalar));
        check(context.array(scalar, 3));
    }
    check(context.pointer(context.scalar(TypeKind::Void)));
    FunctionType callback;
    callback.result = context.scalar(TypeKind::Int);
    callback.params.push_back(context.pointer(QualType(context.scalar(TypeKind::Char), QualConst)));
    check(context.pointer(context.function(callback)));

    const auto sign = [&](const char* text, bool is_signed) {
        ++program.cases;
        body += std::string("    lr_equal(\"signed ") + text + "\", " + (is_signed ? "1" : "0") + ", (" + text +
                ")-1 < (" + text + ")1);\n";
    };
    sign("char", abi.facts.char_signed);
    sign("wchar_t", abi.facts.wchar_signed);

    // Not a question to the compiler: the library declines Apple's Clang for the systems of others.
    for (const char* name : {"x86_64-linux-gnu", "aarch64-windows-msvc", "x86_64-windows-gnu", "x86_64-android", "aarch64-macos"}) {
        Target target = *parse_target(name);
        target.compiler = Compiler::AppleClang;
        target.compiler_major = 21;
        const Result<AbiFacts> facts = facts_for(target);
        const bool declined = !facts && facts.error().code == Errc::Unsupported;
        if (declined != (target.os != OS::MacOS)) program.wrong = std::string("Apple's Clang for ") + name;
    }
    program.source = prelude() + "\nint main() {\n" + body + "    return lr_failures != 0;\n}\n";
    return program;
}

} // namespace verify
