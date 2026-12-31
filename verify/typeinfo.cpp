// Type info. One check compares every byte of every object with the compiler's assembly; the other is a program in which C++
// casts, compares and catches objects whose virtual tables and type info it has made from the library's answer.
#include <algorithm>
#include <deque>
#include <map>
#include <set>

#include "src/vtables.hpp" // PlacedSubobjects
#include "verify/check.hpp"
#include "verify/generate.hpp"

using namespace linkrule;

namespace verify {

namespace {
std::string text_of(const Result<std::string>& name) { return name ? *name : "<" + name.error().message + ">"; }

// Type info and all that it refers to, each object once.
class Gathered {
public:
    struct One {
        std::string symbol;
        TypeInfoObject object;
        std::set<const Record*> of; // the classes whose type info has it: two can have the same base descriptor
        bool also_internal; // one of them is internal, and this is not
        bool of_seed;       // only a class that the seed adds needs it
    };
    std::deque<One> all;
    bool of_seed = false; // whether add() is called for such a class
    std::string wrong; // set when the library says no to something that there is

    Gathered(const Session& session, const std::string& mistake) : session_(session), abi_(session.abi()), nothing_public_(mistake == "bases_not_public") {}

    // Fails if the library declines it, or something that it refers to.
    Result<bool> add(QualType type) {
        Result<TypeInfo> info = type_info_of(session_, type);
        if (!info) return info.error();
        if (nothing_public_)
            for (TypeInfoObject& o : info->objects)
                for (TypeInfoField& f : o.fields) {
                    if (f.kind == TypeInfoField::BaseOffset) f.value &= ~2;
                    if (f.kind == TypeInfoField::Attributes) f.value |= 13; // not to be seen, not public, nor in the whole object
                }
        const std::string first = text_of(symbol_name(session_, info->objects[0].symbol));
        const auto known = types_.insert(std::make_pair(first, Result<bool>(true)));
        if (!known.second) return known.first->second;
        owned_.push_back(info->owned);
        Result<bool> good = true;
        const auto needs = [&](QualType t) {
            const Result<bool> part = add(t);
            if (!part && good) good = part;
        };
        for (const TypeInfoObject& o : info->objects) {
            const std::string symbol = text_of(symbol_name(session_, o.symbol));
            const auto at = index_.insert(std::make_pair(symbol, all.size()));
            if (at.second) all.push_back(One{symbol, o, {}, false, of_seed});
            else if (!same(all[at.first->second].object, o)) wrong = symbol + ", which is another object in the type info of " + spell(type);
            One& one = all[at.first->second];
            one.of.insert(type.type->record);
            one.also_internal |= info->objects[0].linking == Linking::Internal && o.linking == Linking::Shared;
        }
        if (info->objects[0].linking == Linking::Runtime) return true;
        for (const TypeInfoObject& o : info->objects)
            for (const TypeInfoField& f : o.fields) {
                if (f.symbol.kind == SpecialKind::TypeInfo && f.symbol.type.type) needs(f.symbol.type);
                if (f.symbol.kind == SpecialKind::ClassHierarchy && f.symbol.record) needs(context_.record(f.symbol.record));
            }
        return types_.at(first) = good;
    }
    // Its place in `all`, or -1.
    int find(const std::string& symbol) const {
        const auto at = index_.find(symbol);
        return at == index_.end() ? -1 : static_cast<int>(at->second);
    }
    int find(QualType type) const {
        SpecialSymbol s;
        s.kind = SpecialKind::TypeInfo;
        s.type = type;
        return find(text_of(symbol_name(session_, s)));
    }

private:
    const Session& session_;
    const Abi& abi_;
    const bool nothing_public_; // a mistake: every base is private
    Context context_;
    std::map<std::string, Result<bool>> types_;
    std::map<std::string, size_t> index_;
    std::vector<std::shared_ptr<const void>> owned_;

    bool same(const TypeInfoObject& a, const TypeInfoObject& b) const {
        const auto alike = [&](const TypeInfoField& x, const TypeInfoField& y) {
            return x.kind == y.kind && x.form == y.form && x.offset == y.offset && x.size == y.size && x.value == y.value &&
                   (x.form == TypeInfoField::Number || text_of(symbol_name(session_, x.symbol)) == text_of(symbol_name(session_, y.symbol)));
        };
        return a.linking == b.linking && a.text == b.text && a.fields.size() == b.fields.size() && std::equal(a.fields.begin(), a.fields.end(), b.fields.begin(), alike);
    }
};

// ---- What is in it ----

// Types that are no classes with bases, in every way that a type can be known outside of its file, or not.
class Types : private Declarations {
public:
    explicit Types(const Session& session) : session_(session), abi_(session.abi()) {}
    std::vector<QualType> all, made; // there is an object of those `made`, so they have everything
    std::string source;
    std::string wrong;
    std::vector<std::string> skipped; // for which reasons
    bool drops_group = false;         // a mistake: no arrays

    void make() {
        const QualType i = scalar(TypeKind::Int), nothing = scalar(TypeKind::Void);
        for (int kind = 0; kind <= static_cast<int>(TypeKind::LastScalar); ++kind) {
            const TypeKind k = static_cast<TypeKind>(kind);
            if (!has_scalar(abi_.target, k)) continue;
            if (k == TypeKind::Float16 && abi_.facts.cxx_abi == CxxAbi::Microsoft) {
                skipped.push_back("the name of _Float16 is declined in the Microsoft ABI");
                continue;
            }
            around(scalar(k), nullptr, k == TypeKind::Void);
        }
        const Scope* hidden = add_scope(nullptr, "");
        for (const Scope* scope : {static_cast<const Scope*>(nullptr), hidden}) {
            if (scope && abi_.facts.cxx_abi == CxxAbi::Microsoft) {
                skipped.push_back("names in an anonymous namespace have a hash of the file in the Microsoft ABI");
                continue;
            }
            const std::string n = scope ? "Hidden" : "Seen";
            Record *whole = new_record(scope, Tag::Struct, n + "Whole", {}), *part = new_record(scope, Tag::Struct, n + "Part", {}),
                   *either = new_record(scope, Tag::Union, n + "Either", {});
            part->complete = false;
            source += in_namespaces(scope, "struct " + whole->name + " { int value; }; struct " + part->name + "; union " + either->name + " { int value; };");
            for (const Record* r : {whole, part, either}) around(c_.record(r), r, r == part);
            Enum* e = c_.new_enum();
            e->name = n + "Kind";
            e->scope = scope;
            e->underlying = i;
            source += in_namespaces(scope, define(*e));
            around(c_.enumeration(e), nullptr, false);
            for (const Record* argument : {whole, part}) {
                Record *box = new_record(nullptr, Tag::Struct, "Box", {}), *shell = new_record(nullptr, Tag::Struct, "Shell", {}),
                       *unused = new_record(nullptr, Tag::Struct, "Unused", {}); // defined, but never instantiated: GCC does that for a pointer to a member
                for (Record* r : {box, shell, unused}) {
                    r->is_template = true;
                    r->template_args = {type_arg(c_.record(argument))};
                }
                shell->complete = unused->complete = false;
                around(c_.record(box), box, false);
                around(c_.record(shell), shell, true);
                FunctionType gives;
                gives.result = c_.record(unused);
                for (const Type* t : {c_.pointer(c_.record(unused)), c_.pointer(c_.pointer(c_.record(unused))), c_.function(gives)}) all.push_back(t);
            }
        }
        source = "template <class T> struct Box { T* value; };\ntemplate <class T> struct Shell;\ntemplate <class T> struct Unused { T* value; };\n" + source;
        for (QualType one : {i, QualType(c_.pointer(i))}) {
            all.push_back(c_.unsized_array(one));
            all.push_back(c_.pointer(c_.unsized_array(one)));
        }
        if (abi_.facts.cxx_abi == CxxAbi::Itanium) {
            all.push_back(c_.complex(scalar(TypeKind::Double)));
            all.push_back(c_.vector(i, 4));
            all.push_back(c_.pointer(c_.vector(i, 4)));
        }
        if (abi_.facts.max_padded_atomic)
            for (const QualType& t : {i, QualType(c_.pointer(i))}) {
                all.push_back(c_.atomic(t));
                all.push_back(c_.pointer(c_.atomic(t)));
                all.push_back(c_.pointer(QualType(c_.atomic(t), QualConst)));
            }
        FunctionType f;
        f.result = nothing;
        f.variadic = true;
        f.params = {i};
        all.push_back(c_.function(f));
        source += world_ + "void lr_types() {\n";
        for (QualType t : all) source += "    lr_touch(&typeid(" + spell(t) + "));\n";
        source += "}\n";
        in_function(true);
        in_function(false);
        long_names();
        // A template can be explicitly specialized, and then only one file has what is in it: the model does not say.
        FunctionType type;
        type.result = nothing;
        Function* unclear = new_function(nullptr, FunctionKind::Free, "lr_template", type);
        unclear->is_template = true;
        unclear->template_args = {type_arg(i)};
        if (type_info_of(session_, c_.record(new_record(inside(*unclear), Tag::Struct, "Local", {})))) wrong = "the type info of a class in a function template";
    }

private:
    const Session& session_;
    const Abi& abi_;

    void around(QualType t, const Record* r, bool incomplete) {
        const bool nothing = t.type->kind == TypeKind::Void;
        if (!incomplete || nothing) all.push_back(t);
        for (unsigned quals : {0u, unsigned(QualConst), unsigned(QualVolatile), unsigned(QualConst | QualVolatile)}) all.push_back(c_.pointer(QualType(t.type, quals)));
        const QualType pointer = c_.pointer(t);
        for (unsigned quals : {0u, unsigned(QualConst), unsigned(QualRestrict)}) all.push_back(c_.pointer(QualType(pointer.type, quals)));
        if (!drops_group) all.push_back(c_.array(QualType(pointer.type, QualConst), 2));
        if (!nothing && !incomplete && !drops_group) {
            all.push_back(c_.array(t, 3));
            all.push_back(c_.pointer(c_.array(c_.array(QualType(t.type, QualConst), 3), 2)));
        }
        Record* holder = new_record(nullptr, Tag::Struct, "SeenWhole", {});
        FunctionType f;
        f.result = t;
        if (!nothing) f.params = {t};
        all.push_back(c_.function(f));
        for (bool is_noexcept : {false, true}) {
            f.is_noexcept = is_noexcept;
            all.push_back(c_.pointer(c_.function(f)));
            FunctionType g = f;
            for (int more = 0; more < 3; ++more) {
                g.this_quals = more ? QualConst : QualNone;
                g.ref_qual = more == 2 ? RefQual::LValue : RefQual::None;
                all.push_back(c_.member_pointer(holder, c_.function(g)));
                // Before C++17, noexcept is only allowed right behind one pointer.
                if (!is_noexcept || abi_.target.cxx_std >= 17) all.push_back(c_.pointer(c_.member_pointer(holder, c_.function(g))));
            }
        }
        if (!nothing)
            for (unsigned quals : {0u, unsigned(QualConst)}) all.push_back(c_.member_pointer(holder, QualType(t.type, quals)));
        if (!r) return;
        // cl and Clang choose a member pointer to an incomplete class by what they know so far; its type info is as usual.
        f = FunctionType();
        f.result = scalar(TypeKind::Void);
        if (r->tag != Tag::Union) {
            all.push_back(c_.member_pointer(r, scalar(TypeKind::Int)));
            all.push_back(c_.member_pointer(r, c_.function(f)));
            all.push_back(c_.pointer(c_.member_pointer(r, scalar(TypeKind::Int))));
            all.push_back(c_.pointer(c_.member_pointer(r, c_.function(f))));
        }
    }
    // Around the length from which Microsoft's compiler writes a hash instead: of the text in the type info, 4095.
    void long_names() {
        const Scope* scope = nullptr;
        for (const char* start : {"a", "b", "c", "d"}) scope = add_scope(scope, start + std::string(1000, 'x'));
        std::string uses;
        for (size_t length : {4080, 4094, 4095, 4096, 5000}) {
            Record* r = new_record(scope, Tag::Struct, "S" + std::string(length - 4 * 1002 - 7, 'y'), {}); // ".?AU", an @ behind each name and one more
            source += in_namespaces(scope, "struct " + r->name + " { int value; };");
            all.push_back(c_.record(r));
            uses += "    lr_touch(&typeid(" + spell(all.back()) + "));\n";
        }
        source += "void lr_long_names() {\n" + uses + "}\n";
    }
    // With a virtual function; `source` gets it where that is not in a function.
    const Record* dynamic(const std::string& name, const Scope* scope, const std::vector<const Record*>& bases) {
        Record* r = new_record(scope, Tag::Struct, name, {});
        std::string text;
        for (const Record* b : bases) {
            Base base;
            base.record = b;
            r->bases.push_back(base);
            text += (text.empty() ? " : " : ", ") + b->name;
        }
        FunctionType type;
        type.result = scalar(TypeKind::Void);
        Function* f = new_function(c_.scope_of(r), FunctionKind::Method, "f", type);
        f->is_virtual = f->is_inline = true;
        r->methods.push_back(f);
        source += "struct " + name + text + " { virtual void f() {} };\n";
        return r;
    }
    // Classes in a function that many files may have, or one: without bases, and over one that every file may have. What
    // describes that one is still shared.
    void in_function(bool is_inline) {
        const Record* seen = dynamic(is_inline ? "InlineBase" : "OrdinaryBase", nullptr, {}); // each its own, or only one is compared
        FunctionType type;
        type.result = scalar(TypeKind::Void);
        Function* f = new_function(nullptr, FunctionKind::Free, is_inline ? "lr_inline" : "lr_ordinary", type);
        f->is_inline = is_inline;
        Record* r = new_record(inside(*f), Tag::Struct, "Local", {});
        const QualType t = c_.record(r);
        source += (is_inline ? "inline void " : "void ") + f->name + "() { struct Local { int value; }; ";
        for (QualType one : {t, QualType(c_.pointer(t)), QualType(c_.pointer(c_.pointer(t)))}) {
            all.push_back(one);
            source += "lr_touch(&typeid(" + spell(one) + ")); ";
        }
        const Record* below = dynamic("Below", inside(*f), {seen});
        for (const Record* one : {below, dynamic("Lowest", inside(*f), {below})}) {
            made.push_back(c_.record(one));
            source += one->name + " object" + one->name + "; lr_touch(&object" + one->name + ");\n";
        }
        source += "}\n";
        if (is_inline) source += "void lr_use_inline() { lr_inline(); }\n";
    }
};

class Objects {
public:
    Objects(const Session& session, Program& program, const std::string& mistake) : session_(session), abi_(session.abi()), program_(program), gathered_(session, mistake) {}

    // An object of a class that is `made` needs its virtual tables, and they need all of this.
    void add(QualType type, bool made) {
        Asking asking(program_, "the type info of " + spell(type));
        gathered_.of_seed = program_.of_seed;
        const Result<bool> good = gathered_.add(type);
        if (!good) {
            asking.declined(good.error());
            declined(type);
        } else if (gathered_.find(type) >= 0) asking.shared();
        const Type& t = *type.type;
        if (made && t.kind == TypeKind::Record) use(*t.record);
    }
    void finish() {
        if (!gathered_.wrong.empty()) program_.wrong = gathered_.wrong;
        for (const Gathered::One& one : gathered_.all) {
            program_.of_seed = one.of_seed;
            object(one);
        }
        program_.of_seed = false;
    }

private:
    const Session& session_;
    const Abi& abi_;
    Program& program_;
    Context context_;
    Gathered gathered_;
    std::set<const Record*> used_, locators_;

    // What the compiler has all the same.
    void declined(QualType type) {
        for (SpecialKind kind : {SpecialKind::TypeInfo, SpecialKind::TypeInfoName}) {
            if (kind == SpecialKind::TypeInfoName && abi_.facts.cxx_abi == CxxAbi::Microsoft) continue; // has none
            SpecialSymbol s;
            s.kind = kind;
            s.type = type;
            const Result<std::string> name = symbol_name(session_, s);
            Asking asking(program_, "the name of the type info of " + spell(type));
            if (name) program_.allowed["type info that the library declines"].push_back(*name), asking.shared();
            else asking.declined(name.error());
        }
        if (type.type->element.type) declined(type.type->element);
        if (type.type->member_of) declined(context_.record(type.type->member_of));
        if (!type.type->function) return;
        FunctionType plain = *type.type->function; // GCC leaves more out than others where a pointer refers to it
        if (!plain.is_noexcept && !plain.this_quals && plain.ref_qual == RefQual::None) return;
        if (plain.is_noexcept) {
            plain.is_noexcept = false;
            return declined(context_.function(plain));
        }
        plain.this_quals = QualNone;
        plain.ref_qual = RefQual::None;
        declined(context_.function(plain));
    }

    // cl and Clang only write the hierarchy of a class that has a virtual table, or is a base of one.
    void use(const Record& r) {
        locators_.insert(&r);
        use_bases(r);
    }
    void use_bases(const Record& r) {
        used_.insert(&r);
        for (const Base& b : r.bases) use_bases(*b.record);
    }

    void row(const std::string& symbol, const std::string& at, const std::string& value) {
        program_.tables.push_back(symbol + " " + at + " " + value);
        ++program_.cases;
        program_.plan(1);
    }
    void object(const Gathered::One& one) {
        const TypeInfoObject& o = one.object;
        if (o.linking == Linking::Runtime) return; // the compiler must not have it either
        const bool with_table = o.symbol.kind != SpecialKind::TypeInfo && o.symbol.kind != SpecialKind::TypeInfoName;
        const std::set<const Record*>& have = o.symbol.kind == SpecialKind::ObjectLocator ? locators_ : used_;
        if (with_table && std::none_of(one.of.begin(), one.of.end(), [&](const Record* r) { return have.count(r) != 0; })) program_.unused_tables.push_back(one.symbol);
        // Clang gives the descriptor of a base the linking of the class for which it needs it first in a file.
        const bool by_order = one.also_internal && o.symbol.kind == SpecialKind::BaseDescriptor && abi_.target.compiler == Compiler::Clang;
        row(one.symbol, "linking", by_order ? "unknown:Clang_links_the_descriptor_of_a_base_as_the_class_that_needs_it_first" : o.linking == Linking::Shared ? "shared" : "internal");
        unsigned end = 0;
        for (const TypeInfoField& f : o.fields) {
            std::string value = std::to_string(f.value);
            if (f.form != TypeInfoField::Number) value = text_of(symbol_name(session_, f.symbol)) + (f.value > 0 ? "+" : "") + (f.value ? value : "");
            // cl does not always set this bit where it is true, and nothing reads it: run.py counts where they differ.
            if (f.kind == TypeInfoField::HierarchyFlags && abi_.target.compiler == Compiler::Msvc && f.value & 4) value += "~4";
            row(one.symbol, std::to_string(f.offset), value);
            end = f.offset + f.size;
        }
        if (!o.text.empty()) row(one.symbol, std::to_string(end), "=" + o.text);
    }
};
} // namespace

Program check_typeinfo(const Request& request) {
    Context context;
    Generator generator(context, request.real, request.seed);
    generator.every_small_inheritance();
    generator.every_small_hierarchy();
    generator.random_families(request.count * 4);
    Features features;
    features.bases = true;
    generator.random_records(request.count, features);
    generator.every_moved_base();
    Program program;
    generator.tell(request, program);
    program.source = prelude() + declare_type_info(request.abi) + "void lr_touch(const volatile void*) noexcept;\n";
    for (const Enum* e : generator.enums()) program.source += define(*e);
    Objects objects(request.session, program, request.mistake);
    std::string uses;
    for (const Record* r : generator.records()) {
        program.source += define(*r);
        program.of_seed = generator.of_seed(*r);
        const bool built = can_be_built(request.real, *r), abstract = built && record_traits(request.real, *r)->abstract;
        const bool copied = !built && can_be_copied(request.real, *r), made = copied || (built && (!abstract || can_be_base(request.real, *r)));
        if (built && !made) Asking(program, r->name).skipped(kNoBase);
        if (!built && gcc_refuses_copy(request.real, *r)) Asking(program, r->name).skipped(kNoCopy);
        objects.add(context.record(r), made && has_virtual_functions(*r));
        uses += "    lr_touch(&typeid(" + r->name + "));\n";
        if (made) program.source += making(*r, abstract, copied);
    }
    program.of_seed = false;
    Types types(request.session);
    types.drops_group = request.drops_group();
    types.make();
    if (!types.wrong.empty()) program.wrong = types.wrong;
    for (const std::string& why : types.skipped) Asking(program, "types").skipped(why);
    for (QualType t : types.all) objects.add(t, false);
    for (QualType t : types.made) objects.add(t, true);
    program.source += types.source + "void lr_classes() {\n" + uses + "}\n";
    objects.finish();
    return program;
}

// ---- What C++ makes of it ----

namespace {
// First C++ answers with its own tables and type info, then with those made here. Where the C++ library tells types apart by
// the address of their type info (macOS on x64), no copy can be equal to what the compiler wrote, so both sides are then ours.
const char* const kRunner = R"(
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#ifdef _MSC_VER
#include <vcruntime_typeinfo.h> // the part of <typeinfo> that Clang takes as C++11
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
#else
#include <typeinfo>
#include <cxxabi.h>
#ifdef _LIBCPP_VERSION // whose cxxabi.h, unlike that of libstdc++, leaves these out
namespace __cxxabiv1 {
class __class_type_info;
extern "C" void* __dynamic_cast(const void*, const __class_type_info*, const __class_type_info*, ptrdiff_t);
}
#endif
#endif
#if defined(_MSC_VER) && !defined(__clang__)
#define LR_NOINLINE __declspec(noinline)
#else
#define LR_NOINLINE __attribute__((noinline))
#endif
#if defined(__APPLE__) && defined(__x86_64__)
#define LR_BY_ADDRESS 1
#else
#define LR_BY_ADDRESS 0
#endif
struct LrField { int form, size, at; long long value; int to; }; // 0 a number, 1 an address, 2 the same from the start of the image, 3 in lr_runtime
struct LrText { int at; const char* text; };
struct LrPut { int vptr, table; };
struct LrClass {
    const char* name;
    int size, info, pointer; // where the type info of it and of a pointer to it is
    void (*make)(void*);
    const std::type_info* (*type)(bool pointer);
    void (*raise)(), (*raise_pointer)(); // the first is null where C++ cannot copy it
    int put, puts, cast, casts, handler, handlers;
};
struct LrCast { const char* what; void* (*cast)(void*); const std::type_info* (*type)(void*); int offset, from, to; const std::type_info *(*from_type)(bool pointer), *(*to_type)(bool pointer); };
struct LrHandler { const char* name; long long (*reference)(), (*value)(), (*pointer)(); const std::type_info* (*type)(bool pointer); int info, to_pointer; };
extern const LrField lr_fields[];
extern const LrText lr_texts[];
extern const LrPut lr_puts[];
extern const LrClass lr_classes[];
extern const LrCast lr_casts[];
extern const LrHandler lr_handlers[];
extern const void* const lr_runtime[];

alignas(64) static unsigned char lr_ours[LR_OURS]; // the library's tables and type info, in the image
alignas(64) static unsigned char lr_object[LR_SIZE];
static const LrClass* lr_now;
static const char* lr_part_now = "";
static bool lr_swaps; // whether what is thrown now has our type info
static unsigned char* lr_thrown;
static int lr_swapped;

LR_NOINLINE static void lr_build(bool without_repeats) {
    memset(lr_ours, 0, sizeof lr_ours);
    for (const LrField* f = lr_fields; f->form >= 0; ++f) {
        long long value = f->value;
        if (f->form == 1) value = static_cast<long long>(reinterpret_cast<unsigned long long>(lr_ours + f->to) + static_cast<unsigned long long>(value));
        if (f->form == 3) value += reinterpret_cast<long long>(lr_runtime[f->to]);
#ifdef _MSC_VER
        if (f->form == 2) value += lr_ours + f->to - reinterpret_cast<unsigned char*>(&__ImageBase);
        if (f->form == 4 && without_repeats) value &= ~4LL; // the flags of a hierarchy, once without the bit that cl often forgets
#else
        (void)without_repeats;
#endif
        const int small = static_cast<int>(value);
        if (f->size == 8) memcpy(lr_ours + f->at, &value, 8);
        else memcpy(lr_ours + f->at, &small, 4);
    }
    for (const LrText* t = lr_texts; t->text; ++t) memcpy(lr_ours + t->at, t->text, strlen(t->text) + 1);
}
static void lr_put(const LrClass& c, unsigned char* object) {
    for (int i = c.put; i < c.put + c.puts; ++i) {
        const void* const table = lr_ours + lr_puts[i].table;
        memcpy(object + lr_puts[i].vptr, &table, sizeof table);
    }
}
LR_NOINLINE static void lr_make(const LrClass& c, unsigned char* at, bool ours) {
    memset(at, 0, static_cast<size_t>(c.size));
    c.make(at);
    if (ours) lr_put(c, at);
}
static const std::type_info& lr_info(int at) { return *reinterpret_cast<const std::type_info*>(lr_ours + at); }
#ifndef _MSC_VER
// libstdc++ crashes in some casts between classes with several ways to a virtual base, in any C++ program: what crashes with
// the compiler's own type info is not asked with ours.
#ifdef _WIN32 // MinGW, where signals have no mask to put back. (Clang's __builtin_longjmp crashes there itself.)
typedef jmp_buf sigjmp_buf;
#define sigsetjmp(back, mask) setjmp(back)
#define siglongjmp longjmp
#endif
static sigjmp_buf lr_back;
static volatile bool lr_is_native;
#endif
static void lr_crashed(int number) {
#ifndef _MSC_VER
    if (lr_is_native) {
        signal(number, lr_crashed); // Windows forgets it at the first one
        siglongjmp(lr_back, 1);
    }
#endif
    (void)number;
    printf("CRASH in %s%s\n", lr_now ? lr_now->name : "at the start", lr_part_now);
    _Exit(1);
}
static void lr_wrong(const char* what, const char* name, long long found, long long wanted) {
    if (lr_failures < 40) printf("MISMATCH %s, %s %s%s: %lld, the compiler's own gives %lld\n", lr_now->name, what, name, lr_part_now, found, wanted);
}
static void lr_same(const char* what, const char* name, long long found, long long wanted) {
    if (!lr_look(found + LR_SHIFT == wanted)) lr_wrong(what, name, found, wanted);
}
static long long lr_place(const void* found, const void* object) { // or that there is nothing
    return found ? static_cast<const char*>(found) - static_cast<const char*>(object) : -1;
}

template <class From, class To> LR_NOINLINE void* lr_cast(void* p) { return const_cast<void*>(static_cast<const volatile void*>(dynamic_cast<To*>(static_cast<From*>(p)))); }
template <class From> LR_NOINLINE const std::type_info* lr_type(void* p) { return &typeid(*static_cast<From*>(p)); }
template <class T> const std::type_info* lr_static(bool pointer) { return pointer ? &typeid(T*) : &typeid(T); }

// What it caught: how far into what was thrown, -1 for nothing.
template <class T> LR_NOINLINE long long lr_catch_reference() {
    try { lr_now->raise(); }
    catch (T& x) { return lr_place(&reinterpret_cast<char&>(x), lr_thrown); }
    catch (...) { return -1; }
    return -2;
}
template <class T> LR_NOINLINE long long lr_catch_value() {
    try { lr_now->raise(); }
    catch (T) { return 1; }
    catch (...) { return -1; }
    return -2;
}
template <class T> LR_NOINLINE long long lr_catch_pointer() {
    try { lr_now->raise_pointer(); }
    catch (const T* x) { return lr_place(x, lr_object); }
    catch (...) { return -1; }
    return -2;
}
#ifdef _MSC_VER
// C++ throws; before anything looks for a handler, our type descriptors take the place of the compiler's.
struct LrThrow { unsigned attributes; int unwind, forward, types; };
struct LrCatchable { unsigned properties; int type, member, vbptr, vbtable, size, copy; };
alignas(16) static unsigned char lr_copies[65536];
static LONG CALLBACK lr_swap(EXCEPTION_POINTERS* e) {
    EXCEPTION_RECORD& r = *e->ExceptionRecord;
    if (r.ExceptionCode != 0xE06D7363 || r.NumberParameters < 4) return EXCEPTION_CONTINUE_SEARCH;
    unsigned char* const image = reinterpret_cast<unsigned char*>(r.ExceptionInformation[3]);
    const LrThrow* const native = reinterpret_cast<const LrThrow*>(r.ExceptionInformation[2]);
    if (!native || image != reinterpret_cast<unsigned char*>(&__ImageBase)) return EXCEPTION_CONTINUE_SEARCH;
    lr_thrown = reinterpret_cast<unsigned char*>(r.ExceptionInformation[1]);
    if (!lr_swaps) return EXCEPTION_CONTINUE_SEARCH;
    if (*reinterpret_cast<const unsigned char* const*>(lr_thrown) != lr_object) lr_put(*lr_now, lr_thrown);
    LrThrow* const made = reinterpret_cast<LrThrow*>(lr_copies);
    *made = *native;
    int* const types = reinterpret_cast<int*>(made + 1);
    const int* const old = reinterpret_cast<const int*>(image + native->types);
    LrCatchable* next = reinterpret_cast<LrCatchable*>(types + 1 + *old);
    *types = *old;
    made->types = static_cast<int>(reinterpret_cast<unsigned char*>(types) - image);
    for (int i = 1; i <= *old; ++i, ++next) {
        memcpy(next, image + old[i], sizeof *next);
        const char* const name = reinterpret_cast<const char*>(image + next->type + 16);
        bool found = !strcmp(name, ".PEAX"); // void* is no type of ours
        for (const LrText* t = lr_texts; t->text && !found; ++t)
            if ((found = !strcmp(t->text, name))) next->type = static_cast<int>(lr_ours + t->at - 16 - image), ++lr_swapped;
        if (!found) lr_look(false), printf("MISMATCH %s: no type info for %s\n", lr_now->name, name);
        types[i] = static_cast<int>(reinterpret_cast<unsigned char*>(next) - image);
    }
    r.ExceptionInformation[2] = reinterpret_cast<ULONG_PTR>(made);
    return EXCEPTION_CONTINUE_SEARCH;
}
template <class T> LR_NOINLINE void lr_raise() { throw T(); }
template <class T> LR_NOINLINE void lr_raise_pointer() { throw static_cast<T*>(static_cast<void*>(lr_object)); }
#else
// As C++ does it for `throw`, with our type info.
template <class T> LR_NOINLINE void lr_raise() {
    lr_thrown = static_cast<unsigned char*>(abi::__cxa_allocate_exception(sizeof(T)));
    lr_make(*lr_now, lr_thrown, lr_swaps);
    lr_swapped += lr_swaps;
    abi::__cxa_throw(lr_thrown, const_cast<std::type_info*>(lr_swaps ? &lr_info(lr_now->info) : &typeid(T)), nullptr);
}
template <class T> LR_NOINLINE void lr_raise_pointer() {
    void** const e = static_cast<void**>(abi::__cxa_allocate_exception(sizeof(void*)));
    *e = lr_object;
    lr_swapped += lr_swaps;
    abi::__cxa_throw(e, const_cast<std::type_info*>(lr_swaps ? &lr_info(lr_now->pointer) : &typeid(T*)), nullptr);
}
// What a dynamic_cast calls, but without what the compiler knows about the two classes (-1): the answer may be another one.
LR_NOINLINE static long long lr_ask_cast(const void* p, const std::type_info& from, const std::type_info& to) {
    typedef const abi::__class_type_info* Info;
    return lr_place(abi::__dynamic_cast(p, reinterpret_cast<Info>(&from), reinterpret_cast<Info>(&to), -1), lr_object);
}
// What the search for a handler asks of the type in the handler: the fifth virtual function of every type info, in libstdc++
// and libc++abi.
LR_NOINLINE static long long lr_ask(const std::type_info& handler, const std::type_info& thrown, bool pointer) {
    typedef bool (*Ask)(const std::type_info*, const std::type_info*, void**, unsigned);
    const char* table;
    Ask ask;
    memcpy(&table, &handler, sizeof table);
    memcpy(&ask, table + 4 * sizeof(void*), sizeof ask);
    void* at = lr_object;
    void* const one = lr_object;
#ifdef _LIBCPP_VERSION
    if (pointer) at = const_cast<void**>(&one);
#else
    (void)pointer, (void)one;
#endif
    return ask(&handler, &thrown, &at, 1) ? lr_place(at, lr_object) : -1;
}
#endif

static void lr_check(const LrClass& c) {
    lr_now = &c;
    const std::type_info& info = lr_info(c.info);
    lr_same("the name of", c.name, strcmp(info.name(), c.type(false)->name()), 0);
    if (!LR_BY_ADDRESS) lr_same("typeid ==", c.name, info == *c.type(false) && *c.type(false) == info && info.hash_code() == c.type(false)->hash_code(), true);
#if defined(__APPLE__) && defined(__aarch64__)
    // The same without the mark says that there is no other copy, so it equals none that has the mark, of the same name too.
    alignas(8) unsigned char unmarked[16];
    memcpy(unmarked, &info, sizeof unmarked);
    unmarked[15] &= 0x7f;
    const std::type_info& only = *reinterpret_cast<const std::type_info*>(unmarked);
    lr_same("the name without the mark of", c.name, strcmp(only.name(), info.name()), 0);
    lr_same("typeid == without the mark", c.name, only == info || info == only || only == *c.type(false) || *c.type(false) == only, false);
#endif
    for (int i = c.cast; i < c.cast + c.casts; ++i) {
        const LrCast& cast = lr_casts[i];
        unsigned char* const from = lr_object + cast.offset;
        lr_make(c, lr_object, false);
        long long asked = 0;
#ifndef _MSC_VER
        if (sigsetjmp(lr_back, 1)) {
            lr_is_native = false;
            lr_leave("miscompiled", "libstdc++ crashes in this cast in any program", (!LR_BY_ADDRESS || cast.to < 0) + (cast.to >= 0));
            lr_make(c, lr_object, true);
            lr_same("typeid of", cast.what, cast.type(from) == &info, true);
            continue;
        }
        lr_is_native = true;
#endif
        const long long wanted = lr_place(cast.cast(from), lr_object);
#ifndef _MSC_VER
        if (cast.to >= 0) asked = lr_ask_cast(from, *cast.from_type(false), *cast.to_type(false));
#endif
#ifndef _MSC_VER
        lr_is_native = false;
#endif
        (void)asked;
        lr_make(c, lr_object, true);
        lr_same("typeid of", cast.what, cast.type(from) == &info, true);
        if (!LR_BY_ADDRESS || cast.to < 0) lr_same("dynamic_cast", cast.what, lr_place(cast.cast(from), lr_object), wanted);
#ifndef _MSC_VER
        if (cast.to < 0) continue;
        lr_same("__dynamic_cast", cast.what, lr_ask_cast(from, lr_info(cast.from), lr_info(cast.to)), asked);
#endif
    }
    for (int i = c.handler; i < c.handler + c.handlers; ++i) {
        const LrHandler& h = lr_handlers[i];
        long long (*const catches[])() = {h.reference, h.value, h.pointer};
        const char* const what[] = {"catch by reference", "catch by value", "catch by pointer"};
        for (int k = 0; k < 3; ++k) {
            if (!catches[k]) continue;
            lr_make(c, lr_object, false);
            const long long wanted = catches[k]();
            lr_make(c, lr_object, true);
            lr_swaps = true;
            lr_swapped = 0;
            if (!LR_BY_ADDRESS) lr_same(what[k], h.name, catches[k](), wanted), lr_same("our type info in a", what[k], lr_swapped > 0, true);
            lr_swaps = false;
#ifndef _MSC_VER
            if (k == 1) continue;
            const bool pointer = k == 2;
            const std::type_info &ours = lr_info(pointer ? h.to_pointer : h.info), &thrown = lr_info(pointer ? c.pointer : c.info);
            lr_same("our handler with our", h.name, lr_ask(ours, thrown, pointer), wanted);
            if (!LR_BY_ADDRESS) lr_same("our handler with C++'s", h.name, lr_ask(ours, *c.type(pointer), pointer), wanted);
            if (!LR_BY_ADDRESS) lr_same("C++'s handler with our", h.name, lr_ask(*h.type(pointer), thrown, pointer), wanted);
#endif
        }
    }
}
)";

// Everything from the library lies in one row of bytes: type info, virtual tables and tables of virtual bases.
class Casts {
public:
    bool drops_group = false; // a mistake: no class that has nothing to do with the object

    Casts(const Session& session, const Abi& real, Program& program, const std::string& mistake)
        : session_(session), abi_(session.abi()), real_(real), program_(program), gathered_(session, mistake) {}

    // `other`: the class made before this one, or null. The caller knows it, as in a part of the check it is not the last one added here.
    void add(const Record& r, const Record* other) {
        const Result<VirtualTables> tables = virtual_tables(session_, r);
        const Result<RecordLayout> layout = record_layout(real_, r);
        Asking asking(program_, "casts of " + r.name);
        if (!tables || !layout) return asking.declined(tables ? layout.error() : tables.error());
        if (layout->size > kSize) return program_.is_wrong(r.name + ", or the program is too small for it: raise kSize");
        for (QualType type : {context_.record(&r), context_.pointer(context_.record(&r))}) {
            const Result<bool> good = gathered_.add(type);
            if (!good) return asking.declined(good.error());
        }
        std::string puts;
        int put_count = 0;
        const auto put = [&](uint64_t vptr, int at) {
            puts += "    {" + std::to_string(vptr) + ", " + std::to_string(at) + "},\n";
            ++put_count;
        };
        for (const Vtable& t : tables->vtables) {
            const int64_t first = t.entries.front().offset;
            const int start = room(static_cast<int>(t.entries.size()) * 8);
            for (const VtableEntry& e : t.entries) {
                const int at = start + static_cast<int>(e.offset - first);
                if (e.kind == VtableEntry::TypeInfo) waiting_.push_back(Waiting{at, text_of(symbol_name(session_, e))});
                else if (e.kind < VtableEntry::TypeInfo) field(0, 8, at, e.value, 0);
            }
            put(t.vptr_offset, start - static_cast<int>(first));
        }
        for (const VbTable& t : tables->vbtables) {
            const int start = room(static_cast<int>(t.entries.size()) * 4);
            for (size_t i = 0; i < t.entries.size(); ++i) field(0, 4, start + static_cast<int>(i) * 4, t.entries[i], 0);
            put(t.vbptr_offset, start);
        }
        // From every place that C++ can cast from, to every class but those for which it does not look at the object.
        const Session session(real_);
        TableContext context(session.records());
        const PlacedSubobjects all(context, r, 0, r);
        std::set<const Record*> classes;
        std::vector<const Record*> in_order;
        for (const Subobjects::Node& n : all.nodes)
            if (classes.insert(n.record).second) in_order.push_back(n.record);
        for (const Record* one : in_order) gathered_.add(context_.pointer(context_.record(one)));
        std::vector<const Record*> targets = in_order;
        // A class that has nothing to do with it, or is derived from the same.
        if (other && !classes.count(other) && !drops_group && gathered_.add(context_.pointer(context_.record(other)))) targets.push_back(other);
        std::string casts;
        int cast_count = 0;
        // What the program compares: everything a second time in the Microsoft ABI, and less where type info is told apart by its address.
        const Target& target = real_.target;
        const bool itanium = real_.facts.cxx_abi == CxxAbi::Itanium, by_name = !(target.os == OS::MacOS && target.arch == Arch::X86_64);
        unsigned comparisons = 1 + by_name + (is_apple(target) && target.arch == Arch::AArch64 ? 2 : 0);
        for (size_t node = 0; node < all.nodes.size(); ++node) {
            const Record& from = all.record(node);
            if (!has_virtual_functions(from)) {
                asking.skipped("dynamic_cast needs a class with virtual functions");
                continue;
            }
            const Subobjects inside(from);
            const auto cast = [&](const Record* to) {
                const std::string type = to ? to->name : "const volatile void";
                casts += "    {\"" + from.name + "* at " + std::to_string(all.offsets[node]) + " to " + (to ? type : "void") + "*\", lr_cast<" + from.name + ", " + type + ">, lr_type<" + from.name + ">, " +
                         std::to_string(all.offsets[node]) + ", " + place(context_.record(&from)) + ", " + (to ? place(context_.record(to)) : "-1") + ", lr_static<" + from.name + ">, " + (to ? "lr_static<" + type + ">" : "nullptr") + "},\n";
                ++cast_count;
                comparisons += 1 + (by_name || !to) + (itanium && to);
            };
            cast(nullptr);
            for (const Record* to : targets) {
                bool upwards = false;
                for (const Subobjects::Node& n : inside.nodes) upwards |= n.record == to;
                if (!upwards) cast(to);
                else asking.skipped("a cast to a base does not look at the object");
            }
        }
        std::string handlers;
        int handler_count = 0;
        const bool thrown = is_plainly_copied(r);
        for (const Record* to : targets) {
            const Result<RecordTraits> traits = record_traits(real_, *to);
            const bool by_value = thrown && traits && !traits->abstract && can_be_made(*traits) && is_plainly_copied(*to);
            handlers += "    {\"" + to->name + "\", " + (thrown ? "lr_catch_reference<" + to->name + ">" : "nullptr") + ", " + (by_value ? "lr_catch_value<" + to->name + ">" : "nullptr") + ", lr_catch_pointer<" + to->name +
                        ">, lr_static<" + to->name + ">, " + place(context_.record(to)) + ", " + place(context_.pointer(context_.record(to))) + "},\n";
            ++handler_count;
            if (!by_value) asking.skipped("a class that C++ cannot copy cannot be thrown or caught by value");
            comparisons += (thrown + by_value + 1) * 2 * by_name + (itanium ? (thrown + 1) * (1 + 2 * by_name) : 0);
        }
        const std::string& n = r.name;
        code_ += "static void lr_make_" + n + "(void* p) { new (LrPlace{p}) " + n + "; }\n";
        classes_ += "    {\"" + n + "\", " + std::to_string(layout->size) + ", " + place(context_.record(&r)) + ", " + place(context_.pointer(context_.record(&r))) +
                    ", lr_make_" + n + ", lr_static<" + n + ">, " + (thrown ? "lr_raise<" + n + ">" : "nullptr") + ", lr_raise_pointer<" + n + ">, " + std::to_string(puts_) + ", " + std::to_string(put_count) + ", " + std::to_string(casts_) + ", " +
                    std::to_string(cast_count) + ", " + std::to_string(handlers_) + ", " + std::to_string(handler_count) + "},\n";
        puts_text_ += puts;
        casts_text_ += casts;
        handlers_text_ += handlers;
        puts_ += put_count;
        casts_ += cast_count;
        handlers_ += handler_count;
        program_.cases += static_cast<unsigned>(1 + 2 * cast_count + (thrown ? 3 : 1) * handler_count);
        asking.compare("", comparisons * passes());
        names_.push_back(n);
    }

    std::string finish(const Request& request, const std::string& classes) {
        std::vector<std::string> runs;
        for (unsigned pass = 0; pass < passes(); ++pass)
            for (size_t i = 0; i < names_.size(); ++i)
                runs.push_back((i ? "" : pass ? "    lr_part_now = \" without the flag for repeated classes\";\n    lr_build(true);\n" : "    lr_build(false);\n") +
                               std::string("    lr_check(lr_classes[") + std::to_string(i) + "]);\n");
        if (!gathered_.wrong.empty()) program_.wrong = gathered_.wrong;
        std::vector<int> places;
        for (const Gathered::One& one : gathered_.all) {
            unsigned size = 0;
            for (const TypeInfoField& f : one.object.fields) size = f.offset + f.size;
            places.push_back(room(static_cast<int>(size + one.object.text.size() + 1)));
        }
        std::string texts;
        for (size_t i = 0; i < gathered_.all.size(); ++i) {
            const TypeInfoObject& o = gathered_.all[i].object;
            unsigned end = 0;
            for (const TypeInfoField& f : o.fields) {
                const int at = places[i] + static_cast<int>(f.offset);
                end = f.offset + f.size;
                if (f.kind == TypeInfoField::Vtable) {
                    field(3, 8, at, f.value, runtime(text_of(symbol_name(session_, f.symbol))));
                } else if (f.form == TypeInfoField::Number) {
                    field(f.kind == TypeInfoField::HierarchyFlags ? 4 : 0, static_cast<int>(f.size), at, f.value, 0);
                } else {
                    const std::string symbol = text_of(symbol_name(session_, f.symbol));
                    const int to = gathered_.find(symbol);
                    if (to < 0) program_.wrong = "nothing says what " + symbol + " is";
                    field(f.form == TypeInfoField::Address ? 1 : 2, static_cast<int>(f.size), at, f.value, to < 0 ? 0 : places[static_cast<size_t>(to)]);
                }
            }
            if (!o.text.empty()) texts += "    {" + std::to_string(places[i] + static_cast<int>(end)) + ", \"" + o.text + "\"},\n";
        }
        for (const Waiting& w : waiting_) {
            const int to = gathered_.find(w.symbol);
            if (to < 0) program_.wrong = "a virtual table refers to " + w.symbol + ", which is in no type info";
            else field(1, 8, w.at, 0, places[static_cast<size_t>(to)]);
        }
        const auto table = [](const std::string& type, const std::string& name, const std::string& rows, const std::string& last) {
            return "const " + type + " " + name + "[] = {\n" + rows + "    " + last + "};\n";
        };
        return prelude() + "#define LR_OURS " + std::to_string(end_ + 64) + "\n#define LR_SIZE " + std::to_string(kSize) + "\n" + kRunner + classes + code_ + runtime_code_ +
               table("void* const", "lr_runtime", runtime_text_, "nullptr") + table("LrField", "lr_fields", fields_, "{-1, 0, 0, 0, 0}") + table("LrText", "lr_texts", texts, "{0, nullptr}") +
               table("LrPut", "lr_puts", puts_text_, "{0, 0}") + table("LrCast", "lr_casts", placed(casts_text_, places), "{}") + table("LrHandler", "lr_handlers", placed(handlers_text_, places), "{}") +
               table("LrClass", "lr_classes", placed(classes_, places), "{}") +
               run_all(request, runs, "    lr_catch_crashes(lr_crashed);\n#ifdef _MSC_VER\n    AddVectoredExceptionHandler(1, lr_swap);\n#endif\n");
    }

private:
    static const int kSize = 4096;
    struct Waiting {
        int at;
        std::string symbol;
    };
    const Session& session_;
    const Abi &abi_, &real_;
    Program& program_;
    Gathered gathered_;
    Context context_;
    std::vector<Waiting> waiting_; // entries of virtual tables, for the place of an object
    std::map<std::string, int> runtimes_;
    std::vector<std::string> names_; // of the classes, in the order of their rows
    unsigned passes() const { return real_.facts.cxx_abi == CxxAbi::Microsoft ? 2 : 1; }
    int end_ = 0, puts_ = 0, casts_ = 0, handlers_ = 0;
    std::string code_, runtime_code_, runtime_text_, fields_, puts_text_, casts_text_, handlers_text_, classes_;

    int room(int size) {
        const int at = end_;
        end_ += (size + 15) / 16 * 16;
        return at;
    }
    void field(int form, int size, int at, int64_t value, int to) {
        const std::string number = value == INT64_MIN ? "(-9223372036854775807LL - 1)" : std::to_string(value);
        fields_ += "    {" + std::to_string(form) + ", " + std::to_string(size) + ", " + std::to_string(at) + ", " + number + ", " + std::to_string(to) + "},\n";
    }
    // A virtual table of the C++ runtime. Microsoft's has a name that C++ cannot write; every type info begins with it.
    int runtime(const std::string& symbol) {
        const auto known = runtimes_.insert(std::make_pair(symbol, static_cast<int>(runtimes_.size())));
        if (!known.second) return known.first->second;
        const std::string n = "lr_runtime" + std::to_string(known.first->second);
        if (abi_.facts.cxx_abi == CxxAbi::Itanium) runtime_code_ += "extern \"C\" const char " + n + "[] __asm__(\"" + symbol + "\");\n";
        else runtime_code_ += "static const void* const " + n + " = *reinterpret_cast<const void* const*>(&typeid(int));\n";
        runtime_text_ += "    " + n + ",\n";
        return known.first->second;
    }
    // Rows name an object as @3@ until its place is known.
    std::string place(QualType type) const { return "@" + std::to_string(gathered_.find(type)) + "@"; }
    static std::string placed(const std::string& rows, const std::vector<int>& places) {
        std::string s;
        for (size_t i = 0; i < rows.size();) {
            if (rows[i] != '@') {
                s += rows[i++];
                continue;
            }
            const size_t end = rows.find('@', i + 1);
            s += std::to_string(places[static_cast<size_t>(std::stoi(rows.substr(i + 1, end - i - 1)))]);
            i = end + 1;
        }
        return s;
    }

    static bool can_be_made(const RecordTraits& t) {
        return t.copy_ctor.state == RecordTraits::Member::Usable && t.dtor.state == RecordTraits::Member::Usable;
    }
    // Copies that are written are only declared in these programs. cl does not compile its own copy of a class with a direct
    // or virtual base that is in it a second time (C2594).
    bool is_plainly_copied(const Record& r) const {
        if (real_.target.compiler == Compiler::Msvc) {
            const Subobjects all(r);
            std::map<const Record*, int> times;
            for (const Subobjects::Node& n : all.nodes) ++times[n.record];
            for (const Base& b : r.bases)
                if (times[b.record] > 1) return false;
            for (const auto& v : all.virtuals)
                if (times[v.first] > 1) return false;
        }
        for (const Base& b : r.bases)
            if (!is_plainly_copied(*b.record)) return false;
        for (const Field& f : r.fields)
            if (f.type.type->kind == TypeKind::Record && !is_plainly_copied(*f.type.type->record)) return false;
        return r.copy_ctor == Special::Implicit && r.move_ctor == Special::Implicit && r.dtor != Special::Deleted;
    }
};
} // namespace

Program check_casts(const Request& request) {
    Context context;
    Generator generator(context, request.real, request.seed);
    generator.every_small_inheritance();
    generator.random_families(request.count * 3);
    generator.every_moved_base();
    Program program;
    generator.tell(request, program);
    std::string classes;
    Casts casts(request.session, request.real, program, request.mistake);
    casts.drops_group = request.drops_group();
    size_t question = 0;
    const Record* before[2] = {}; // the classes of the seed do not change which one another class is cast to
    for (const Enum* e : generator.enums()) classes += define(*e);
    for (const Record* r : generator.records()) {
        classes += define(*r);
        if (!has_virtual_functions(*r)) continue; // nothing looks at what its objects are
        program.of_seed = generator.of_seed(*r);
        if (const char* why = why_no_object(request.real, *r)) {
            if (request.part == 0) Asking(program, r->name).skipped(why);
            continue;
        }
        const Record* const other = before[program.of_seed];
        before[program.of_seed] = r;
        if (!request.asks(question++)) continue;
        casts.add(*r, other);
    }
    program.source = casts.finish(request, classes);
    return program;
}

} // namespace verify
