#include <cstdio>
#include <cstdlib>

#include "src/spelling.hpp"
#include "verify/check.hpp"

#include <algorithm>
#include <map>

using namespace linkrule;

namespace verify {

namespace {
const SpellingPlace kHere{"", "LR_", true, true, SpellingPlace::Named}; // every program declares what it uses
Speller speller(const Function* pattern_of = nullptr) { return Speller(kHere, pattern_of); }

// A check that asks for what has no spelling is wrong itself.
std::string said(const Speller& speller, const std::string& text) {
    const Result<std::string> all = speller.finish(text);
    if (all) return *all;
    std::fprintf(stderr, "nothing to write in C++: %s\n", all.error().message.c_str());
    std::exit(1);
}

std::string record_text(const Record& r) {
    Speller s = speller();
    return said(s, s.record(r));
}
} // namespace

bool has_scalar(const Target& target, TypeKind kind) {
    const bool x86 = target.arch == Arch::X86_64;
    switch (kind) {
    case TypeKind::Char8: return target.cxx_std >= 20;
    case TypeKind::Int128:
    case TypeKind::UInt128: return target.compiler != Compiler::Msvc;
    case TypeKind::Float128: return x86 && !is_apple(target) && target.env != Env::Msvc;
    case TypeKind::Float16:
        if (target.compiler == Compiler::Msvc) return false;
        if (target.compiler == Compiler::Gcc) return target.compiler_major >= (x86 ? 12 : 13);
        return !x86 || target.compiler_major >= 15;
    default: return true;
    }
}

std::string spell(QualType type) {
    Speller s = speller();
    return said(s, s.type(type));
}

std::string called(const Function& f) {
    Speller s = speller();
    return said(s, s.function_name(f, f.type->result));
}

std::string spell_head(const FunctionType& f, const std::string& name) {
    Speller s = speller();
    return said(s, s.result_and_convention(f) + name + s.params(f, [](QualType) { return true; }));
}

std::string template_header(const std::vector<TemplateArg>& args) {
    std::string s;
    for (size_t i = 0; i < args.size(); ++i) {
        const bool pack = args[i].kind == TemplateArg::Pack;
        const TemplateArg& a = pack && !args[i].pack.empty() ? args[i].pack[0] : args[i];
        s += i ? ", " : "";
        const bool empty = a.kind == TemplateArg::Pack;
        if (a.kind == TemplateArg::Template) s += a.unlike_param ? "template <class...> class" : "template <class> class";
        else if (empty && a.unlike_param && !a.deduced_type) s += a.type.type ? "T0" : "template <class> class"; // `class T0, T0... T1`
        else if (a.kind == TemplateArg::TypeArg) s += a.unlike_param ? "lr_any" : "class";
        else if (a.deduced_type) {
            const TypeKind kind = a.type.type ? a.type.type->kind : TypeKind::Int;
            s += !a.unlike_param ? "auto" : kind == TypeKind::LValueRef ? "auto&" : kind == TypeKind::Pointer ? "auto*" : "decltype(auto)";
        } else if (!a.type.type) s += "class";
        else if (a.unlike_param) // `class T0, T0 T1`, or as enable_if does it
            s += same_type(a.type, args[0].type) ? "T0" : "typename lr_if<sizeof(T0*) != 0, " + spell(a.type) + ">::type";
        else s += spell(a.type);
        s += (pack ? "... T" : " T") + std::to_string(i);
    }
    return "template <" + s + "> ";
}

std::string in_namespaces(const Scope* scope, const std::string& text) {
    if (!scope) return text + "\n";
    if (scope->kind != ScopeKind::Namespace && scope->kind != ScopeKind::InlineNamespace)
        return in_namespaces(scope->parent, text);
    const char* keyword = scope->kind == ScopeKind::InlineNamespace ? "inline namespace " : "namespace ";
    return in_namespaces(scope->parent, keyword + scope->name + " { " + text + " }");
}

std::string attributes(const std::vector<std::string>& abi_tags) {
    std::string s;
    for (const std::string& tag : abi_tags) s += (s.empty() ? "" : ", ") + ("\"" + tag + "\"");
    return s.empty() ? s : "LR_ABI_TAG(" + s + ") ";
}

namespace {
bool is_class(QualType type) { return type.type->kind == TypeKind::Record; }
} // namespace

std::string declare(const Function& f, Spelling how) {
    FunctionType type = f.is_template && how != Spelling::Instantiation ? *f.pattern : *f.type;
    if (f.deduced_result) type.result = f.pattern->result;
    Speller speller = verify::speller(how != Spelling::Instantiation || f.deduced_result ? &f : nullptr);
    std::string name = speller.function_name(f, type.result);
    const bool deduced = f.kind == FunctionKind::Constructor || f.kind == FunctionKind::Conversion;
    std::string s;
    if (how == Spelling::Instantiation) {
        s = "template ";
        if (!deduced) name = speller.with_args(name, f.template_args);
    } else {
        if (f.is_template) s = template_header(f.template_args);
        if (f.is_inline && how == Spelling::Definition) s += "inline ";
        s += attributes(f.abi_tags);
        if (f.extern_c) s = "extern \"C\" " + s;
    }
    if (how == Spelling::InClass) {
        if (f.kind == FunctionKind::StaticMethod) s += "static ";
        if (f.is_virtual) s += "virtual ";
    } else {
        for (const Scope* at = f.scope; at && at->kind == ScopeKind::Record; at = at->parent) {
            const Record& r = *at->record;
            name = (r.is_template ? speller.with_args(r.name, r.template_args) : r.name) + "::" + name;
        }
    }
    s += !deduced && f.kind != FunctionKind::Destructor ? speller.result_and_convention(type) : speller.convention(type.conv);
    // In a class, one by value gets a name for the body.
    s += name + speller.params(type, how == Spelling::InClass ? is_class : nullptr);
    return said(speller, s + Speller::qualifiers(type));
}

const char* access_text(Access a) {
    return a == Access::Public ? "public" : a == Access::Protected ? "protected" : "private";
}

std::string text_of(const Result<std::string>& name) { return name ? *name : "<" + name.error().message + ">"; }

namespace {
std::string special_text(Special s, const std::string& declaration, const std::string& body) {
    switch (s) {
    case Special::Implicit: return "";
    case Special::Defaulted: return "    " + declaration + " = default;\n";
    case Special::UserProvided: return "    " + declaration + body + "\n";
    case Special::Deleted: return "    " + declaration + " = delete;\n";
    }
    return "";
}

std::string body_text(const Function& f, const BodyOf& body, const char* usual) {
    const std::string text = body ? body(f) : "";
    return text.empty() ? usual : text;
}

std::map<std::string, Beside>& all_beside() {
    static std::map<std::string, Beside> all;
    return all;
}

// What Generator::every_earlier_name() calls by its name: the first letter says what stands there.
std::string earlier_text(const Record& r, const EarlierName& e) {
    const std::string& n = e.function->name;
    if (e.function->kind == FunctionKind::Conversion) return "    template <class T = int> operator " + spell(e.function->type->result) + "();\n";
    if (e.what == EarlierName::Mentioned) return "    struct " + n + "* " + r.fields[0].name + ";\n";
    if (e.function->op != Operator::None) return "    template <class T> void " + called(*e.function) + "(T);\n";
    switch (e.what == EarlierName::Used ? 'u' : n[0]) {
    case 'u': return "    using " + r.bases[0].record->name + "::" + n + ";\n";
    case 'n': case 'y': return "    struct " + n + " {};\n";
    case 'i': return "    struct " + n + ";\n";
    case 'e': return "    enum " + n + " { one_" + n + " };\n";
    case 'c': return "    enum class " + n + " { one };\n";
    case 's': return "    template <class T> static void " + n + "(T*);\n";
    default: return "    template <class T> void " + n + "(T*);\n";
    }
}

std::string method_text(const Function& f, const BodyOf& body) {
    if (f.is_implicit) return "";
    if (f.op == Operator::Spaceship) return "    " + declare(f, Spelling::InClass) + " = default;\n";
    const std::string s = "    " + declare(f, Spelling::InClass) + (f.is_final ? " final" : "");
    if (f.is_pure || f.is_deleted) return s + (f.is_pure ? " = 0;\n" : " = delete;\n");
    const std::string text = body_text(f, body, f.is_inline ? "{ for (;;) {} }" : "");
    return s + (text.empty() ? ";" : " " + text) + "\n";
}

// `function` is all that comes before the parameter.
std::string copy_text(const CopyFunction& f, const std::string& function, const std::string& type, bool constrained) {
    return special_text(f.written, (f.is_template ? constrained ? "template <class T = int, class = T> requires true " : "template <class T = int, class = T> " : "") +
                        std::string(f.is_explicit ? "explicit " : "") + function + "(" + spell_taken(f.takes, type) + ")", ";");
}

std::string field_text(const Field& f) {
    std::string s = "    ";
    if (f.no_unique_address) s += "LR_NO_UNIQUE_ADDRESS ";
    if (f.align) s += "alignas(" + std::to_string(f.align) + ") ";
    // An array is written out: as a template argument its element loses its alignment attribute with Clang up to 19.
    QualType element = f.type;
    std::string counts;
    for (; element.type->kind == TypeKind::Array; element = QualType(element.type->element.type, element.type->element.quals | element.quals))
        counts += "[" + (element.type->unsized ? "" : std::to_string(element.type->count)) + "]";
    if (f.name.empty() && element.type->kind == TypeKind::Record) { // an anonymous member: written here, without its name
        const Record& r = *element.type->record;
        s += r.tag == Tag::Union ? "union {\n" : "struct {\n";
        for (const Field& inner : r.fields) s += "    " + field_text(inner);
        return s + "    };\n";
    }
    s += spell(element) + " " + f.name + counts;
    if (f.is_bitfield) s += " : " + std::to_string(f.bit_width);
    if (f.has_initializer) s += "{}";
    return s + ";\n";
}
} // namespace

Beside& beside(const Record& record) { return all_beside()[record.name]; }

std::string spell_taken(CopyFunction::Takes takes, const std::string& type) {
    static const char* const before[] = {"const ", "", "volatile ", "const volatile ", "", "", "const "};
    static const char* const after[] = {"&", "&", "&", "&", "", "&&", "&&"};
    return before[takes] + type + after[takes];
}

std::string define(const Enum& e) {
    return std::string(e.scoped ? "enum class " : "enum ") + attributes(e.abi_tags) + e.name + " : " + spell(e.underlying) + " {};\n";
}

std::string define(const Record& r, const BodyOf& body) {
    if (!r.complete) return "struct " + r.name + ";\n";
    std::string s;
    const std::string keyword = r.tag == Tag::Struct ? "struct " : r.tag == Tag::Class ? "class " : "union ";
    if (r.member_pointers_needed == MemberPointersNeeded::BeforeClass) s += keyword + r.name + ";\ntypedef char lr_early_" + r.name + "[sizeof(int " + r.name + "::*)];\n";
    for (const Field& f : r.fields) // the class can come later
        if (f.type.type->kind == TypeKind::MemberPointer && f.type.type->member_of != &r && !r.scope && !f.type.type->member_of->scope) s += "struct " + f.type.type->member_of->name + ";\n";
    if (r.pack) s += "#pragma pack(push, " + std::to_string(r.pack) + ")\n";
    if (r.vtordisps != Vtordisps::Default) s += "#pragma vtordisp(push, " + std::to_string(static_cast<int>(r.vtordisps) - 1) + ")\n";
    s += keyword;
    if (r.empty_bases) s += "__declspec(empty_bases) ";
    if (r.trivial_abi) s += "[[clang::trivial_abi]] ";
    if (r.align) s += "alignas(" + std::to_string(r.align) + ") ";
    if (r.packed) s += "LR_PACKED ";
    const Record* const around = r.scope && r.scope->kind == ScopeKind::Record ? r.scope->record : nullptr;
    const bool outside = around && std::count(beside(*around).inside.begin(), beside(*around).inside.end(), &r); // of the class that it is in
    s += (outside ? record_text(r).substr(2) : r.name) + (r.is_final ? " final" : "");
    for (size_t i = 0; i < r.bases.size(); ++i)
        s += std::string(i ? ", " : " : ") + (r.bases[i].is_virtual ? "virtual " : "") + access_text(r.bases[i].access) +
             " " + record_text(*r.bases[i].record);
    s += " {\npublic:\n    template <int> friend struct LrProbe;\n";
    // cl does not mind where in the class it is, Clang refuses it in front of the first virtual function.
    const bool in_class = r.member_pointers_needed == MemberPointersNeeded::InsideClass;
    const std::string sized = "    enum { lr_sized = sizeof(void (" + r.name + "::*)()) };\n";
    if (in_class) s += "#if defined(_MSC_VER) && !defined(__clang__)\n" + sized + "#endif\n";

    const std::string& n = r.name;
    for (const Record* inner : beside(r).inside) s += std::string(inner->tag == Tag::Union ? "    union " : "    struct ") + inner->name + ";\n";
    const bool beats = !beside(r).beaten.empty();
    for (const CopyFunction& f : beside(r).beaten) s += copy_text(f, r.more_assigns.empty() ? n : n + "& operator=", n, false);
    const auto with_access = [](Access access, const std::string& text) {
        return access == Access::Public || text.empty() ? text : std::string(access_text(access)) + ":\n" + text + "public:\n";
    };
    for (const Record* f : r.friends) s += std::string("    friend ") + (f->tag == Tag::Union ? "union " : f->tag == Tag::Class ? "class " : "struct ") + f->name + ";\n";
    // Where there is no other constructor, the default one is it. Whether a copy is explicit is said on its own.
    s += with_access(r.default_ctor_access, special_text(r.default_ctor, (r.has_explicit_ctor && !r.has_other_ctors ? "explicit " : "") + n + "()", " {}"));
    for (const CopyFunction& f : r.more_copy_ctors)
        if (f.before_usual) s += with_access(f.access, copy_text(f, n, n, beats));
    s += with_access(r.copy_ctor_access, special_text(r.copy_ctor, (r.copy_ctor_explicit ? "explicit " : "") + n + "(const " + n + "&)", ";"));
    s += with_access(r.move_ctor_access, special_text(r.move_ctor, (r.move_ctor_explicit ? "explicit " : "") + n + "(" + n + "&&)", ";"));
    s += with_access(r.copy_assign_access, special_text(r.copy_assign, n + "& operator=(const " + n + "&)", ";"));
    s += with_access(r.move_assign_access, special_text(r.move_assign, n + "& operator=(" + n + "&&)", ";"));
    for (const CopyFunction& f : r.more_copy_ctors)
        if (!f.before_usual) s += with_access(f.access, copy_text(f, n, n, beats));
    for (const CopyFunction& f : r.more_assigns) s += with_access(f.access, copy_text(f, n + "& operator=", n, beats));
    const std::string other = (r.has_explicit_ctor ? "explicit " : "") + n;
    if (r.has_other_ctors && r.other_ctors == OtherCtors::DeletedTemplates) s += "    template <class T> " + other + "(T*) = delete;\n";
    else if (r.has_other_ctors) s += "    " + other + "(struct LrOther*)" + (r.other_ctors == OtherCtors::Deleted ? " = delete;\n" : ";\n");
    bool dtor_listed = false;
    size_t earlier = 0;
    bool first_is_there = false; // the field that mentions a name
    const auto names_before = [&](size_t method) {
        for (; earlier < r.earlier_names.size() && r.earlier_names[earlier].before <= method; ++earlier) {
            s += earlier_text(r, r.earlier_names[earlier]);
            first_is_there |= r.earlier_names[earlier].what == EarlierName::Mentioned;
        }
    };
    for (size_t i = 0; i < r.methods.size(); ++i) {
        names_before(i);
        const Function* m = r.methods[i];
        if (m->kind == FunctionKind::Destructor) {
            dtor_listed = true;
            s += special_text(r.dtor, std::string(m->is_virtual ? "virtual ~" : "~") + n + "()" + (m->is_pure ? " = 0" : ""),
                              m->is_pure ? ";" : " " + body_text(*m, body, "{}"));
        } else {
            s += method_text(*m, body);
        }
    }
    names_before(r.methods.size());
    if (!dtor_listed) {
        Function dtor;
        dtor.kind = FunctionKind::Destructor;
        s += with_access(r.dtor_access, special_text(r.dtor, "~" + n + "()", " " + body_text(dtor, body, "{}")));
    }
    for (const Field& f : r.fields) // behind the virtual functions, or Clang refuses some
        if (const Record* inner = f.type.type->kind == TypeKind::Record ? f.type.type->record : nullptr)
            if (inner->scope && inner->scope->kind == ScopeKind::Record && inner->scope->record == &r) s += define(*inner, body);
    Access access = Access::Public;
    for (const Field& f : r.fields) {
        if (first_is_there && &f == &r.fields[0]) continue;
        if (f.access != access) s += std::string(access_text(f.access)) + ":\n";
        access = f.access;
        s += field_text(f);
    }
    if (in_class) s += "#ifdef __clang__\n" + sized + "#endif\n";
    s += "};\n";
    for (const Function* m : r.methods) // a derived class still calls a pure destructor
        if (m->kind == FunctionKind::Destructor && m->is_pure)
            s += "inline " + n + "::~" + n + "() " + body_text(*m, body, "{}") + "\n";
    if (outside) s += "typedef " + record_text(r) + " " + n + ";\n"; // the questions call it by its name alone
    if (r.vtordisps != Vtordisps::Default) s += "#pragma vtordisp(pop)\n";
    if (r.pack) s += "#pragma pack(pop)\n";
    return s;
}

const std::vector<std::string>& answer_parts() {
    static const std::vector<std::string> parts = {
        "note_count", "note_kind", "note_class", "note_place", "note_first", "note_second", "object_byte",
        "value_byte", "extension", "destroyed", "aligned", "stack_aligned", "vectors_in_al", "bytes_popped",
        "calls_made", "arguments_seen", "widened_argument", "area_size", "got_size", "got_aligned", "widened_result", "call_result", "entered_slot",
        "pointer_field", "base_size", "bit_count", "size_beside_slip", "tables_beside_slip"};
    return parts;
}

std::string prelude() {
    std::string parts;
    for (const std::string& p : answer_parts()) parts += ", LR_" + p;
    return R"(// Generated by linkrule-gen. Do not edit.
#include <stddef.h>
#ifndef LR_STATIC
#include <signal.h>
#include <stdio.h>
#include <string.h>
#endif
)" + declaration_prelude() +
           R"(template <class T> struct Member { char before; T value; };
struct LrPlace { void* at; }; // new (LrPlace{p}) T; without <new>, which not every standard library has for C++11
inline void* operator new(size_t, LrPlace p) noexcept { return p.at; }
inline void operator delete(void*, LrPlace) noexcept {}
namespace { template <int> struct LrProbe; } // a friend of every generated class
template <class T> struct Show; // an incomplete type: naming Show<X> in an error prints X

// With 1 everything that the compiler answers is off by one. Then every comparison has to fail: one that does not is none.
#ifndef LR_SHIFT
#define LR_SHIFT 0
#endif
// Or one part of each answer is wrong alone: a comparison that does not look at that part finds nothing.
enum { LR_nothing, LR_whole)" + parts + R"( };
#ifndef LR_ALONE
#define LR_ALONE LR_nothing
#endif
#define LR_OFF(part) (LR_SHIFT || LR_ALONE == LR_##part)
#ifdef LR_STATIC
// For a target whose programs cannot run here: Clang's optimizer works out every comparison, and each writes a comment with
// its line and its answer into the assembly, which is all that is made. An answer is the number 0 or 1, for a pointer 0 or the
// name of what it points to, or the register that would hold it if the optimizer cannot work it out. See judge_comparisons() in run.py.
#define lr_answers(line, answer) __asm__ volatile("# LR_ANSWER %0 %1 ." : : "ri"(line), "ri"(answer))
static int lr_finish() { return 0; }
#define printf(...) (void)0
// It writes at the end of the block: for all the optimizer knows an assembly statement changes memory, and then it could not
// work out what the next comparison finds there.
template <class T> struct LrAnswer {
    const int line;
    const T answer;
    __attribute__((always_inline)) LrAnswer(int at, T is) : line(at), answer(is) {}
    __attribute__((always_inline)) ~LrAnswer() { lr_answers(line, answer); }
};
#define LR_JOIN(a, b) a##b
#define LR_JOINED(a, b) LR_JOIN(a, b)
#define lr_equal(what, library, ...) /* the compiler's answer may have commas */ \
    const LrAnswer<int> LR_JOINED(lr_answer_, __LINE__)(__LINE__, static_cast<unsigned long long>(__VA_ARGS__) + LR_SHIFT == (library))
#else
static int lr_failures = 0;
static unsigned long long lr_compared = 0;
// Which of the `n` bytes, notes or fields of an answer is wrong, if they are the part that is: another one each time, so that a loop that
// leaves out any of them is found. That one has to be the end of the loop, or it was `lr_unseen`.
static int lr_pick(bool alone, int n) {
    static unsigned turn = 0;
    return alone && n > 0 ? static_cast<int>(turn++ % static_cast<unsigned>(n)) : -1;
}
static void lr_unseen(int picked) {
    if (picked >= 0) printf("UNSEEN number %d of an answer is wrong, and the comparison does not notice\n", picked);
}
// Every comparison goes through here: what is not counted was not looked at.
static bool lr_look(bool same) {
    ++lr_compared;
    lr_failures += !same;
    return same;
}
static void lr_equal(const char* what, unsigned long long library, unsigned long long compiler) {
    if (!lr_look(library == compiler + LR_SHIFT)) printf("MISMATCH %s: the library says %llu, the compiler says %llu\n", what, library, compiler);
}
// Comparisons that were planned and cannot be made: "uncompared", or "miscompiled" where the compiler's own code is wrong.
static struct LrLeft { const char *field, *reason; unsigned long long count; } lr_left[8];
static void lr_leave(const char* field, const char* reason, unsigned long long count) {
    if (!count) return;
    for (LrLeft& left : lr_left) {
        if (left.count && (strcmp(left.reason, reason) || strcmp(left.field, field))) continue;
        left.field = field, left.reason = reason, left.count += count;
        return;
    }
    ++lr_failures;
    printf("LOST: no room to count another reason, %s\n", reason);
}
// The last line of every program.
static int lr_finish() {
    printf("{\"compared\":%llu,\"failed\":%llu", lr_compared, static_cast<unsigned long long>(lr_failures));
    static const char* const fields[] = {"uncompared", "miscompiled"};
    for (int f = 0; f < 2; ++f) {
        const char* between = "";
        printf(",\"%s\":{", fields[f]);
        for (const LrLeft& left : lr_left)
            if (left.count && left.field[0] == fields[f][0]) printf("%s\"%s\":%llu", between, left.reason, left.count), between = ",";
        printf("}");
    }
    printf("}\n");
    return lr_failures != 0;
}
// For a wrong answer that sends the program anywhere. What it found before is written at once, for it can also end without a word.
// `crashed` writes a line that starts with CRASH and ends the program: run.py takes only MISMATCH for a difference that was found.
static void lr_catch_crashes(void (*crashed)(int)) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    signal(SIGSEGV, crashed);
    signal(SIGILL, crashed);
#ifdef SIGBUS // what macOS says of a jump into data
    signal(SIGBUS, crashed);
#endif
#ifdef SIGTRAP
    signal(SIGTRAP, crashed);
#endif
}
#endif
)";
}

std::string all_runs(const Request& request, const std::vector<std::string>& runs) {
    const size_t step = request.mistake == "half_dropped" ? 2 : 1;
    std::string text;
    for (size_t i = 0; i < runs.size() && request.mistake != "nothing_compared"; i += step) text += runs[i];
    return text;
}

std::string run_all(const Request& request, const std::vector<std::string>& runs, const std::string& first) {
    return "static void lr_run() {\n" + all_runs(request, runs) + "}\nint main() {\n" + first + "    lr_run();\n    return lr_finish();\n}\n";
}

std::string declaration_prelude() {
    return "\ntemplate <class C> struct LrHold { int (C::*f0)(); }; // see Generator::every_own_pointer\n" + spelling_helpers(kHere) + vector_helpers(kHere) + R"(
#ifdef _MSC_VER
#define LR_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#define LR_USED
#define LR_ABI_TAG(...)
#else
#define LR_NO_UNIQUE_ADDRESS [[no_unique_address]]
#define LR_USED __attribute__((used))
#define LR_ABI_TAG(...) __attribute__((abi_tag(__VA_ARGS__)))
#endif
#if defined(_MSC_VER) && !defined(__clang__)
#define LR_PACKED
#define LR_NOINLINE __declspec(noinline)
#else
#define LR_PACKED [[gnu::packed]]
#define LR_NOINLINE __attribute__((noinline))
#endif
#ifdef __GNUC__ // alignof stops at the largest scalar
#define LR_ALIGNOF(T) __alignof__(T)
#else
#define LR_ALIGNOF(T) alignof(T)
#endif
)";
}

std::string declare_type_info(const Abi& abi) {
    // Taken from the compiler's own headers, which not every target has here.
    if (abi.facts.cxx_abi == CxxAbi::Itanium) return "namespace std { class type_info { public: virtual ~type_info(); const char* name_; }; }\n";
    return "class type_info { public: virtual ~type_info(); const char* name_; }; namespace std { using ::type_info; }\n";
}

} // namespace verify
