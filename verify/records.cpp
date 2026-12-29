// Size, alignment, the place of every field, and the traits of generated classes.
#include "verify/check.hpp"
#include "verify/generate.hpp"

using namespace linkrule;

namespace verify {

namespace {
// One bit per trait, in the order lr_traits() lists them.
uint64_t trait_bits(const RecordTraits& t) {
    typedef RecordTraits::Member Member;
    const auto usable = [](const Member& m) { return m.state == Member::Usable; };
    // What std::is_*_constructible asks: a constructor and a destructor that can both be used.
    const bool destroy = usable(t.dtor);
    const bool objects = destroy && !t.abstract;
    const Member& moved = t.move_ctor.state == Member::Absent ? t.copy_ctor : t.move_ctor;
    const Member& move_assigned = t.move_assign.state == Member::Absent ? t.copy_assign : t.move_assign;
    const bool quiet = objects && t.dtor.trivial;
    const bool bits[] = {
        t.empty, t.polymorphic, t.abstract, t.standard_layout, t.trivially_copyable, destroy, destroy && t.dtor.trivial,
        objects && usable(t.default_ctor), quiet && usable(t.default_ctor) && t.default_ctor.trivial,
        objects && usable(t.copy_ctor), quiet && usable(t.copy_ctor) && t.copy_ctor.trivial,
        objects && usable(moved), quiet && usable(moved) && moved.trivial,
        usable(t.copy_assign), usable(t.copy_assign) && t.copy_assign.trivial,
        usable(move_assigned), usable(move_assigned) && move_assigned.trivial,
    };
    uint64_t mask = 0;
    for (size_t i = 0; i < sizeof bits; ++i) mask |= static_cast<uint64_t>(bits[i]) << i;
    return mask;
}

const char* const kHelpers = R"(
static const char* const lr_trait_names[] = {
    "empty", "polymorphic", "abstract", "standard_layout", "trivially_copyable", "destructible", "trivially_destructible",
    "default_constructible", "trivially_default_constructible", "copy_constructible", "trivially_copy_constructible",
    "move_constructible", "trivially_move_constructible", "copy_assignable", "trivially_copy_assignable",
    "move_assignable", "trivially_move_assignable"};
// The built-ins behind <type_traits>: thousands of classes through the templates themselves would take most of a minute.
// Older compilers do not have them all.
#if defined(__clang__) ? __clang_major__ < 16 : defined(__GNUC__)
#include <type_traits>
#define LR_DESTRUCTIBLE(T) std::is_destructible<T>::value
#define LR_TRIVIALLY_DESTRUCTIBLE(T) std::is_trivially_destructible<T>::value
#else
#define LR_DESTRUCTIBLE(T) __is_destructible(T)
#define LR_TRIVIALLY_DESTRUCTIBLE(T) __is_trivially_destructible(T)
#endif
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
#define __is_constructible(...) std::is_constructible<__VA_ARGS__>::value
#define __is_assignable(...) std::is_assignable<__VA_ARGS__>::value
#endif
template <class T> constexpr unsigned lr_traits() {
    return __is_empty(T) << 0 | __is_polymorphic(T) << 1 | __is_abstract(T) << 2 | __is_standard_layout(T) << 3 |
           __is_trivially_copyable(T) << 4 | LR_DESTRUCTIBLE(T) << 5 | LR_TRIVIALLY_DESTRUCTIBLE(T) << 6 |
           __is_constructible(T) << 7 | __is_trivially_constructible(T) << 8 | __is_constructible(T, const T&) << 9 |
           __is_trivially_constructible(T, const T&) << 10 | __is_constructible(T, T&&) << 11 |
           __is_trivially_constructible(T, T&&) << 12 | __is_assignable(T&, const T&) << 13 |
           __is_trivially_assignable(T&, const T&) << 14 | __is_assignable(T&, T&&) << 15 |
           __is_trivially_assignable(T&, T&&) << 16;
}
static void lr_same_traits(const char* what, unsigned library, unsigned compiler) {
    for (unsigned i = 0; i < 17; ++i)
        if ((library ^ compiler) >> i & 1) {
            ++lr_failures;
            printf("MISMATCH %s of %s: the library says %u\n", lr_trait_names[i], what, library >> i & 1);
        }
}
)";

// Pairs of parameter types that are written differently: the same function or not? Asked twice, of the function types and
// of a pure virtual function that the other one overrides or leaves abstract.
void check_same_parameters(const Abi& abi, Context& context, Program& program, std::string& definitions, std::string& calls) {
    const auto pointer_to = [&](std::vector<QualType> params, bool variadic = false) {
        FunctionType f;
        f.result = context.scalar(TypeKind::Void);
        f.params = params;
        f.variadic = variadic;
        return QualType(context.pointer(context.function(f)));
    };
    const auto with = [](QualType t, unsigned quals) { return QualType(t.type, t.quals | quals); };
    const QualType integer = context.scalar(TypeKind::Int), constant = with(integer, QualConst);
    const QualType address = context.pointer(integer), by_value = pointer_to({integer});
    const std::vector<QualType> types = {
        integer, constant, with(integer, QualVolatile), address, with(address, QualConst), with(address, QualRestrict),
        context.pointer(constant), by_value, with(by_value, QualConst), pointer_to({constant}),
        pointer_to({integer}, true), pointer_to({integer, integer}), pointer_to({address}),
        pointer_to({with(address, QualConst | QualVolatile)}), pointer_to({context.pointer(constant)}),
        pointer_to({by_value}), pointer_to({with(pointer_to({constant}), QualConst)}),
        context.pointer(context.array(integer, 2)), context.pointer(context.array(constant, 2)),
        context.pointer(with(context.array(integer, 2), QualConst)), context.pointer(context.array(integer, 3)),
        context.lvalue_ref(by_value), context.lvalue_ref(pointer_to({constant})), context.rvalue_ref(by_value)};
    definitions += "template <class A, class B> struct LrSame { static const int value = 0; };\n"
                   "template <class A> struct LrSame<A, A> { static const int value = 1; };\n"
                   "template <class A> struct LrPure { virtual void f(A) = 0; };\n"
                   "template <class A, class B> struct LrOverride : LrPure<A> { virtual void f(B) {} };\n";
    for (QualType a : types)
        for (QualType b : types) {
            FunctionType f, g;
            f.params.push_back(a);
            g.params.push_back(b);
            const std::string same = std::to_string(same_parameters(f, g)), pair = spell(a) + ", " + spell(b);
            // GCC before 10 forgets to drop __restrict from a parameter whose type is a template argument, as it is here.
            // Written out, the function overrides in every version.
            if (abi.target.compiler != Compiler::Gcc || abi.target.compiler_major >= 10 || !((a.quals ^ b.quals) & QualRestrict)) {
                calls += "    lr_equal(\"overrides: " + pair + "\", " + same + ", !__is_abstract(LrOverride<" + pair + ">));\n";
                ++program.cases;
            }
            // For MSVC a function type with __restrict on a parameter is another template argument, although the
            // function overrides the one without it.
            if (abi.target.compiler == Compiler::Msvc && (a.quals ^ b.quals) & QualRestrict) continue;
            calls += "    lr_equal(\"same parameter: " + pair + "\", " + same + ", LrSame<void(" + spell(a) + "), void(" +
                     spell(b) + ")>::value);\n";
            ++program.cases;
        }
}
} // namespace

Program check_records(const Request& request) {
    const Abi& abi = request.abi;
    Context context;
    Generator generator(context, abi, request.seed);
    generator.every_small_record();
    generator.every_special_member();
    generator.random_records(request.count * 5, Features());

    Program program;
    std::string definitions, calls;
    for (const Enum* e : generator.enums()) definitions += define(*e);
    unsigned index = 0;
    for (const Record* r : generator.records()) {
        const Result<RecordLayout> layout = record_layout(abi, *r);
        const Result<RecordTraits> traits = record_traits(abi, *r);
        definitions += define(*r);
        if (!layout || !traits) {
            ++program.unsupported;
            continue;
        }
        const std::string& n = r->name;
        const std::string probe = "LrProbe<" + std::to_string(index++) + ">";
        std::string body;
        const auto equal = [&](const std::string& what, uint64_t library, const std::string& compiler) {
            ++program.cases;
            body += "    lr_equal(\"" + what + "\", " + std::to_string(library) + ", " + compiler + ");\n";
        };
        equal("sizeof " + n, layout->size, "sizeof(" + n + ")");
        equal("alignof " + n, layout->align, "alignof(" + n + ")");
        for (size_t i = 0; i < r->fields.size(); ++i) {
            const Field& f = r->fields[i];
            equal("offset of " + n + "::" + f.name, layout->field_bit_offsets[i] / 8,
                  "__builtin_offsetof(" + n + ", " + f.name + ")");
        }
        ++program.cases;
        body += "    lr_same_traits(\"" + n + "\", " + std::to_string(trait_bits(*traits)) + ", lr_traits<" + n + ">());\n";
        definitions += "template <> struct " + probe + " { static void run() {\n" + body + "} };\n";
        calls += "    " + probe + "::run();\n";
    }
    // The other types whose layout has rules of its own.
    const auto type = [&](QualType t) {
        const Result<SizeAlign> layout = layout_of(abi, t);
        if (!layout) {
            ++program.unsupported;
            return;
        }
        program.cases += 2;
        const std::string text = spell(t);
        calls += "    lr_equal(\"sizeof " + text + "\", " + std::to_string(layout->size) + ", sizeof(" + text + "));\n" +
                 "    lr_equal(\"alignof " + text + "\", " + std::to_string(layout->align) + ", __builtin_offsetof(Member<" + text +
                 ">, value));\n";
    };
    FunctionType method;
    method.result = context.scalar(TypeKind::Void);
    Record* unknown = context.new_record();
    unknown->name = "Unknown";
    definitions += "struct Unknown;\n";
    std::vector<const Record*> classes(1, unknown);
    for (size_t i = 0; i < generator.records().size(); i += 1 + generator.records().size() / 200)
        classes.push_back(generator.records()[i]);
    for (const Record* r : classes) {
        type(context.member_pointer(r, context.scalar(TypeKind::Int)));
        type(context.member_pointer(r, context.function(method)));
    }
    for (TypeKind k : {TypeKind::Float, TypeKind::Double, TypeKind::LongDouble}) type(context.complex(context.scalar(k)));
    for (TypeKind k : {TypeKind::Char, TypeKind::Short, TypeKind::Int, TypeKind::LongLong, TypeKind::Float, TypeKind::Double})
        for (unsigned count = 1; count <= 64; count *= 2) {
            const uint64_t size = layout_of(abi, context.scalar(k))->size * count;
            if (size >= 8 && size <= 64) type(context.vector(context.scalar(k), count));
        }

    check_same_parameters(abi, context, program, definitions, calls);
    program.source = prelude() + kHelpers + definitions + "\nint main() {\n" + calls + "    return lr_failures != 0;\n}\n";
    return program;
}

} // namespace verify
