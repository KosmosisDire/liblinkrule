// Size, alignment as a member, and signedness of every built-in type, alone and behind pointers and arrays.
#include "verify/check.hpp"

using namespace linkrule;

namespace verify {

Program check_scalars(const Request& request) {
    const Abi& abi = request.abi;
    Program program;
    Context context;
    std::vector<std::string> runs;

    const auto check = [&](QualType type) {
        const std::string text = spell(type);
        Asking asking(program, text);
        const Result<SizeAlign> layout = layout_of(request.session, type);
        if (!layout) return asking.declined(layout.error());
        ++program.cases;
        runs.push_back(asking.equal("sizeof " + text, layout->size, "sizeof(" + text + ")"));
        runs.push_back(asking.equal("alignof " + text, layout->align, "offsetof(Member<" + text + ">, value)"));
    };

    for (int k = static_cast<int>(TypeKind::Bool); k <= static_cast<int>(TypeKind::LastScalar); ++k) {
        const TypeKind kind = static_cast<TypeKind>(k);
        if (!has_scalar(abi.target, kind)) continue;
        if (request.drops_group() && kind == TypeKind::LongDouble) continue;
        const Type* scalar = context.scalar(kind);
        check(scalar);
        check(context.pointer(scalar));
        check(context.array(scalar, 3));
        if (abi.facts.max_padded_atomic) check(context.atomic(scalar));
    }
    check(context.pointer(context.scalar(TypeKind::Void)));
    FunctionType callback;
    callback.result = context.scalar(TypeKind::Int);
    callback.params.push_back(context.pointer(QualType(context.scalar(TypeKind::Char), QualConst)));
    check(context.pointer(context.function(callback)));

    const auto sign = [&](const std::string& text, bool is_signed) {
        ++program.cases;
        runs.push_back(Asking(program, text).equal("signed " + text, is_signed, "(" + text + ")-1 < (" + text + ")1"));
    };
    sign("char", abi.facts.char_signed);
    sign("wchar_t", abi.facts.wchar_signed);

    // Not a question to the compiler: the library declines Apple's Clang for the systems of others.
    for (const char* name : {"x86_64-linux-gnu", "aarch64-windows-msvc", "x86_64-windows-gnu", "x86_64-android", "aarch64-macos", "aarch64-ios"}) {
        Target target = *parse_target(name);
        target.compiler = Compiler::AppleClang;
        target.compiler_major = 21;
        const Result<AbiFacts> facts = facts_for(target);
        const bool declined = !facts && facts.error().code == Errc::Unsupported;
        if (declined != !is_apple(target)) program.wrong = std::string("Apple's Clang for ") + name;
    }
    // What Clang does not let be _Atomic, and _Atomic itself where the compiler has it only in C.
    const QualType integer = context.scalar(TypeKind::Int), atomic = context.atomic(integer);
    for (const QualType& no : {QualType(integer.type, QualConst), QualType(context.lvalue_ref(integer)), QualType(context.array(integer, 2)), atomic})
        if (layout_of(request.session, context.atomic(no))) program.is_wrong("_Atomic(" + spell(no) + ")");
    if (static_cast<bool>(layout_of(request.session, atomic)) != (abi.target.compiler == Compiler::Clang || abi.target.compiler == Compiler::AppleClang)) program.is_wrong("_Atomic(int)");
    program.source = prelude() + "\n" + run_all(request, runs);
    return program;
}

} // namespace verify
