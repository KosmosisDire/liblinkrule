// Size, alignment, the place of every field and base, and the traits of generated classes.
#include <algorithm>
#include <functional>
#include <set>

#include "src/records.hpp" // record_of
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

// Of a class whose special members are not all public: what is left of them for a check, which stands outside. Such classes are made
// without the functions that only CopyFunction can say.
RecordTraits seen_from_outside(const Record& r, RecordTraits t) {
    typedef RecordTraits::Member Member;
    const auto hide = [](Member& m, Access access) {
        if (access != Access::Public && m.state == Member::Usable) m.state = Member::Deleted;
    };
    if (t.move_ctor.state == Member::Absent) t.move_ctor = t.copy_ctor, hide(t.move_ctor, r.copy_ctor_access);
    else hide(t.move_ctor, r.move_ctor_access);
    if (t.move_assign.state == Member::Absent) t.move_assign = t.copy_assign, hide(t.move_assign, r.copy_assign_access);
    else hide(t.move_assign, r.move_assign_access);
    hide(t.default_ctor, r.default_ctor_access);
    hide(t.copy_ctor, r.copy_ctor_access);
    hide(t.copy_assign, r.copy_assign_access);
    hide(t.dtor, r.dtor_access);
    return t;
}

// How many base subobjects of one type a class has: a cast to a type that is there twice is ambiguous.
unsigned count_bases(const Record& r, const Record* wanted, std::set<const Record*>& virtuals) {
    unsigned n = 0;
    for (const Base& b : r.bases) {
        if (b.is_virtual && !virtuals.insert(b.record).second) continue;
        n += (b.record == wanted) + count_bases(*b.record, wanted, virtuals);
    }
    return n;
}

bool is_unique(const Record& r, const Record* base) {
    std::set<const Record*> virtuals;
    return count_bases(r, base, virtuals) == 1;
}

// What the class itself says about its virtual bases and pointers. The library's answers only lead to questions for the
// compiler where there is one, so a missing pointer or base would otherwise go unnoticed.
void add_virtual_bases(const Record& r, std::set<const Record*>& out) {
    for (const Base& b : r.bases) {
        if (b.is_virtual) out.insert(b.record);
        add_virtual_bases(*b.record, out);
    }
}

bool has_function(const Record& r, const Function& wanted) {
    for (const Function* f : r.methods)
        if (f->is_virtual && f->kind == wanted.kind && (f->kind == FunctionKind::Destructor || f->name == wanted.name)) return true;
    for (const Base& b : r.bases)
        if (has_function(*b.record, wanted)) return true;
    return false;
}

// Microsoft: a vtable pointer comes with a base that is not virtual, or with a function that no virtual base has. Itanium:
// every class with virtual functions or virtual bases has one.
bool has_vtable_pointer(const Record& r, bool microsoft) {
    std::set<const Record*> shared;
    add_virtual_bases(r, shared);
    if (!microsoft && !shared.empty()) return true;
    for (const Base& b : r.bases)
        if (!b.is_virtual && has_vtable_pointer(*b.record, microsoft)) return true;
    for (const Function* f : r.methods) {
        bool there = false;
        for (const Record* base : shared) there |= has_function(*base, *f);
        if (f->is_virtual && !there) return true;
    }
    return false;
}

// What in the library's answer contradicts the class, or nothing.
std::string contradiction(const Record& r, const RecordLayout& layout, const RecordTraits& traits, bool microsoft) {
    std::set<const Record*> shared, listed;
    add_virtual_bases(r, shared);
    for (const RecordLayout::VirtualBase& v : layout.virtual_bases) listed.insert(v.record);
    if (listed != shared || layout.virtual_bases.size() != shared.size()) return "virtual bases";
    if ((layout.vptr_offset >= 0) != has_vtable_pointer(r, microsoft)) return "vtable pointer";
    if ((layout.vbptr_offset >= 0) != (microsoft && !shared.empty())) return "vbtable pointer";
    if (traits.dynamic != (traits.polymorphic || !shared.empty())) return "dynamic";
    for (size_t i = 0; i < r.bases.size(); ++i)
        for (const RecordLayout::VirtualBase& v : layout.virtual_bases)
            if (r.bases[i].is_virtual && r.bases[i].record == v.record && layout.base_offsets[i] != v.offset) return "base offsets";
    return "";
}

// The class that has to be defined before a field of this type. For the layout a class in an _Atomic is none: see record_of().
const Record* needed_for(QualType type) {
    const QualType element = element_of(type);
    return record_of(element.type->kind == TypeKind::Atomic ? element.type->element : element);
}

// The definition of a class after those of everything it uses. One in another class is written there, or right behind that (Beside::inside).
void define_all(const Record& r, std::set<const Record*>& done, std::string& out) {
    const Record* const around = r.scope && r.scope->kind == ScopeKind::Record ? r.scope->record : nullptr;
    if (around) define_all(*around, done, out); // which declares the ones that are defined behind it
    if (!done.insert(&r).second) return;
    for (const Base& b : r.bases) define_all(*b.record, done, out);
    for (const Field& f : r.fields)
        if (const Record* record = needed_for(f.type)) define_all(*record, done, out);
    if (r.is_template) return; // LrHold is in the prelude
    if (!around || std::count(beside(*around).inside.begin(), beside(*around).inside.end(), &r)) out += define(r);
}

// An assignment that is itself const or volatile has no place in Record, so the library declines where one could be chosen.
std::string refusals(const Abi& abi) {
    Context context;
    Record part, holder;
    part.name = "Assigned", holder.name = "Holder";
    part.complete = holder.complete = part.has_qualified_assign = true;
    Field f;
    f.name = "f";
    std::string wrong;
    for (unsigned quals : {unsigned(QualNone), unsigned(QualConst), unsigned(QualVolatile)}) {
        f.type = QualType(context.record(&part), quals);
        holder.fields.assign(1, f);
        const Result<RecordTraits> t = record_traits(abi, holder);
        if (quals ? !t && t.error().code == Errc::Unsupported : bool(t)) continue;
        wrong += std::string("a field with a qualified assignment") + (t ? " is answered\n" : ": " + t.error().message + "\n");
    }
    return wrong;
}

// What an abstract class's own default constructor is only shows in a class below that builds the virtual base itself, with
// an argument, where that has no default constructor. Empty if `r` is no such class.
std::string built_below(const Abi& abi, const Record& r, const RecordTraits& traits) {
    if (!traits.abstract || r.is_final || r.bases.empty() || !r.bases[0].is_virtual) return "";
    const Record& shared = *r.bases[0].record;
    if (!shared.has_other_ctors || shared.other_ctors != OtherCtors::Written || shared.default_ctor != Special::Deleted || !shared.bases.empty()) return "";
    for (const Base& b : r.bases)
        if (b.access != Access::Public || (&b != &r.bases[0] && (b.is_virtual || !b.record->bases.empty()))) return "";
    for (const Record* part : {&r, &shared}) {
        const Result<RecordTraits> t = record_traits(abi, *part);
        if (!t || t->dtor.state != RecordTraits::Member::Usable) return "";
    }
    const std::string name = "LrBelow" + r.name;
    return "struct " + name + " : " + r.name + " { " + name + "() : " + shared.name +
           "(static_cast<LrOther*>(0)) {} };\n";
}

const char* const kHelpers = R"(
static const char* const lr_trait_names[] = {
    "empty", "polymorphic", "abstract", "standard_layout", "trivially_copyable", "destructible", "trivially_destructible",
    "default_constructible", "trivially_default_constructible", "copy_constructible", "trivially_copy_constructible",
    "move_constructible", "trivially_move_constructible", "copy_assignable", "trivially_copy_assignable",
    "move_assignable", "trivially_move_assignable"};
// The built-ins behind <type_traits>: thousands of classes through the templates themselves would take most of a minute.
// Older compilers do not have them all, and Clang for a system that is not here has no headers.
#if defined(__clang__) && __clang_major__ < 16
template <class T> T& lr_object();
template <class T, class = decltype(lr_object<T>().~T())> constexpr bool lr_destructible(int) { return true; }
template <class T> constexpr bool lr_destructible(...) { return false; }
#define LR_DESTRUCTIBLE(T) lr_destructible<T>(0)
#define LR_TRIVIALLY_DESTRUCTIBLE(T) (lr_destructible<T>(0) && __has_trivial_destructor(T))
#elif defined(__GNUC__) && !defined(__clang__)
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
// Room to build one object in, or to look at one that was never built.
alignas(4096) static unsigned char lr_room[1 << 16];
#ifdef _MSC_VER
#define LR_NOINLINE __declspec(noinline)
#else
#define LR_NOINLINE __attribute__((noinline))
#endif
#ifdef LR_STATIC
#define LR_INLINE __attribute__((always_inline)) inline
#define LR_PROBE __attribute__((noinline))
#else
#define LR_INLINE inline
#define LR_PROBE
#endif
#ifndef LR_STATIC
// Whether a class travels by address is seen by calling a function that takes it as if it took a pointer: then its
// parameter is the very object. Nothing is copied, so this also works for classes that cannot be.
static void* volatile lr_sent;
template <class T> LR_NOINLINE static int lr_received(T value) { return &reinterpret_cast<char&>(value) == lr_sent; }
template <class T> static int lr_by_address() {
    static_assert(sizeof(T) <= sizeof lr_room, "make lr_room larger");
    lr_sent = lr_room;
    int (*volatile f)(T) = &lr_received<T>;
    return ((int (*)(void*))f)(lr_room);
}
#endif
template <class T> LR_INLINE T* lr_clean() {
    static_assert(sizeof(T) <= sizeof lr_room, "make lr_room larger");
#ifdef LR_STATIC
    __builtin_memset(lr_room, 0, sizeof(T));
#else
    for (size_t i = 0; i < sizeof(T); ++i) lr_room[i] = 0;
#endif
    return reinterpret_cast<T*>(lr_room);
}
template <class T> struct LrNext { LR_NO_UNIQUE_ADDRESS T first; char next; };
// Where a virtual base is can only be seen in an object, and not every class can have one.
#ifdef LR_STATIC
#define LR_NOT_BUILT(what, library, comparisons) lr_answers(__LINE__, 2 + library)
#else
static void lr_not_built(const char* what, int library, int comparisons) {
    lr_leave("uncompared", "no object can be made of this class", comparisons);
    if (library) ++lr_failures, printf("MISMATCH %s: the library says that an object can be made, and none was\n", what);
}
#define LR_NOT_BUILT(what, library, comparisons) lr_not_built(what, library, comparisons)
#endif
template <class T, bool = __is_constructible(T)> struct LrBuild {
    static T* object() { return new (LrPlace{lr_clean<T>()}) T; }
};
template <class T> struct LrBuild<T, false> {
    static T* object() { return nullptr; }
};
// A C cast also reaches private bases.
template <class To, class From> LR_INLINE unsigned long long lr_distance(From* object) {
    return reinterpret_cast<char*>((To*)object) - reinterpret_cast<char*>(object);
}
#ifdef LR_STATIC
// Whether exactly these bits are set in `size` bytes. One by one, as the optimizer cannot always tell what is in a word of
// which only a part was written, and without a loop, as it may leave that one be.
template <size_t from, size_t size> struct LrBits {
    static LR_INLINE bool are(const unsigned char* room, unsigned long long first, unsigned long long count) {
        return LrBits<from, size / 2>::are(room, first, count) & LrBits<from + size / 2, size - size / 2>::are(room, first, count);
    }
};
template <size_t at> struct LrBits<at, 1> {
    static LR_INLINE bool are(const unsigned char* room, unsigned long long first, unsigned long long count) {
        const unsigned long long end = first + count, low = at * 8;
        const unsigned below_end = end <= low ? 0 : end >= low + 8 ? 255 : (1u << (end - low)) - 1;
        const unsigned below_first = first <= low ? 0 : first >= low + 8 ? 255 : (1u << (first - low)) - 1;
        return room[at] == (below_end & ~below_first);
    }
};
#define LR_BITS(what, T, field, ones, first, count)                                          \
    do {                                                                                     \
        alignas(4096) unsigned char room[sizeof(T)];                                         \
        __builtin_memset(room, 0, sizeof room);                                              \
        reinterpret_cast<T*>(room)->field = ones;                                            \
        lr_equal(what, 1, LrBits<0, sizeof(T)>::are(room, first, count));                    \
    } while (0)
#define lr_pointer_at(what, offset) /* the name must be that of a table; to Clang before 12 it may be null */ \
    const LrAnswer<void*> LR_JOINED(lr_answer_, __LINE__)(__LINE__, LR_SHIFT ? nullptr : *reinterpret_cast<void**>(lr_room + offset))
#define lr_same_traits(what, library, compiler) lr_equal(what, library, compiler)
// A function writes the register that holds the address of its parameter. By address that is where the first argument came in,
// for a value it had to be worked out, and goes to another one.
template <class T, int line, int library> __attribute__((noinline, used)) void lr_received(T value) {
    __asm__ volatile("# LR_BY_ADDRESS %0 %1 %2 ." : : "i"(line), "i"(library), "r"(&reinterpret_cast<char&>(value)));
}
#define LR_BY_ADDRESS(what, library, T) (void)&lr_received<T, __LINE__, library + LR_SHIFT>
#else
// The first bit that is set and how many are.
static void lr_bits(const char* what, size_t size, unsigned long long first, unsigned long long count) {
    unsigned long long found = ~0ull, set = 0;
    for (size_t i = 0; i < size * 8; ++i)
        if (lr_room[i / 8] >> i % 8 & 1) {
            if (!set++) found = i;
        }
    if (!lr_look(first == found + LR_SHIFT && count == set + (LR_ALONE == LR_bit_count)))
        printf("MISMATCH %s: the library says %llu from %llu, the compiler says %llu from %llu\n", what, count, first, set, found);
}
#define LR_BITS(what, T, field, ones, first, count) \
    (lr_clean<T>()->field = ones, lr_bits(what, sizeof(T), first, count))
#define LR_BY_ADDRESS(what, library, T) lr_equal(what, library, lr_by_address<T>())
static void lr_pointer_at(const char* what, long long offset) {
    void* p = *reinterpret_cast<void**>(lr_room + offset);
    lr_equal(what, 1, p != nullptr);
}
static void lr_same_traits(const char* what, unsigned library, unsigned compiler) {
    if (lr_look(library == compiler + LR_SHIFT)) return;
    for (unsigned i = 0; i < 17; ++i)
        if ((library ^ compiler) >> i & 1) printf("MISMATCH %s of %s: the library says %u\n", lr_trait_names[i], what, library >> i & 1);
}
#endif
)";
// Clang before 19 with Microsoft's bit-fields on MinGW: where the unit of a bit-field reaches over a virtual base with
// data, the code that writes it stores nothing (`store i0`). Newer versions write where the library says.
bool writes_nothing(const Request& request, const RecordLayout& layout, uint64_t first_bit, uint64_t unit) {
    const Target& target = request.real.target;
    if (target.compiler != Compiler::Clang || target.compiler_major >= 19 ||
        request.real.facts.bitfields != BitFields::MicrosoftByClang || request.real.facts.cxx_abi != CxxAbi::Itanium)
        return false;
    const uint64_t start = first_bit / 8;
    for (const RecordLayout::VirtualBase& v : layout.virtual_bases) {
        const Result<RecordTraits> traits = record_traits(request.real, *v.record);
        if (v.offset > start && v.offset < start + unit && !(traits && traits->empty)) return true;
    }
    return false;
}

// GCC 5 and 6 make some special members only to find that they cannot exist, and call that an error instead of answering:
// where something is packed, const or cannot be destroyed, or not by everybody. GCC 15 does the same for some classes with a private copy
// or move and answers for others that are just like them, also from two classes further out: struct A { S s; }; struct B { A a; }; with B. So
// none that has a special member that is not public, or holds such a class at any depth, is asked about there.
bool asking_is_an_error(const Request& request, const Record& r) {
    const Target& target = request.real.target;
    if (target.compiler != Compiler::Gcc || (target.compiler_major >= 7 && target.compiler_major != 15)) return false;
    const bool old = target.compiler_major < 7;
    if (old && (r.packed || r.dtor == Special::Deleted || r.dtor_access != Access::Public)) return true;
    if (!old) {
        for (Access a : {r.default_ctor_access, r.copy_ctor_access, r.move_ctor_access, r.copy_assign_access, r.move_assign_access, r.dtor_access})
            if (a != Access::Public) return true;
        for (const std::vector<CopyFunction>* more : {&r.more_copy_ctors, &r.more_assigns})
            for (const CopyFunction& f : *more)
                if (f.access != Access::Public) return true;
    }
    for (const Base& b : r.bases)
        if (asking_is_an_error(request, *b.record)) return true;
    for (const Field& f : r.fields) {
        const Record* record = record_of(f.type);
        if (record && ((old && f.type.quals & QualConst) || asking_is_an_error(request, *record))) return true;
    }
    return false;
}

// Pairs of parameter types that are written differently: the same function or not? Asked twice, of the function types and
// of a pure virtual function that the other one overrides or leaves abstract.
void check_same_parameters(const Abi& abi, Context& context, Program& program, std::string& definitions, std::vector<std::string>& runs) {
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
            const bool same = same_parameters(f, g);
            const std::string pair = spell(a) + ", " + spell(b);
            Asking overrides(program, "whether these override: " + pair), alike(program, "whether these are the same: " + pair);
            // GCC before 10 forgets to drop __restrict from a parameter whose type is a template argument, as it is here.
            // Written out, the function overrides in every version.
            if (abi.target.compiler != Compiler::Gcc || abi.target.compiler_major >= 10 || !((a.quals ^ b.quals) & QualRestrict)) {
                runs.push_back(overrides.equal("overrides: " + pair, same, "!__is_abstract(LrOverride<" + pair + ">)"));
                ++program.cases;
            } else overrides.skipped("GCC before 10 keeps __restrict on a parameter whose type is a template argument");
            // For MSVC a function type with __restrict on a parameter is another template argument, although the
            // function overrides the one without it.
            if (abi.target.compiler == Compiler::Msvc && (a.quals ^ b.quals) & QualRestrict) {
                alike.skipped("cl takes function types that differ in __restrict for two template arguments");
                continue;
            }
            runs.push_back(alike.equal("same parameter: " + pair, same, "LrSame<void(" + spell(a) + "), void(" + spell(b) + ")>::value"));
            ++program.cases;
        }
}
} // namespace

static bool holds_vector(const Record& r) {
    for (const Base& b : r.bases)
        if (holds_vector(*b.record)) return true;
    for (const Field& f : r.fields) {
        if (f.type.type->kind == TypeKind::Vector) return true;
        if (record_of(f.type) && holds_vector(*record_of(f.type))) return true;
    }
    return false;
}

// The checks of the tables leave out what Clang for Windows can crash at because the library declines it, this one by the shape.
// Both have to mean the same classes. One that only holds such a class says nothing: that one is asked about itself.
static std::string compare_moved_tables(const Request& request, const Record& r) {
    if (request.real.target.compiler != Compiler::Clang || request.real.facts.cxx_abi != CxxAbi::Microsoft || !has_virtual_functions(r)) return "";
    for (const Base& b : r.bases)
        if (has_new_function_in_moved_table(request.real, *b.record)) return "";
    for (const Field& f : r.fields)
        if (record_of(f.type) && has_new_function_in_moved_table(request.real, *record_of(f.type))) return "";
    const Result<VirtualTables> tables = virtual_tables(request.real, r);
    const bool declined = !tables && tables.error().message.find("a new function in the table of a base that an empty one has moved") != std::string::npos;
    return "    lr_equal(\"" + r.name + " is declined for a new function in a moved table\", " + (declined && request.mistake != "moved_table_answered" ? "1, " : "0, ") +
           (has_new_function_in_moved_table(request.real, r) ? "1" : "0") + ");\n";
}

Program check_records(const Request& request) {
    const Abi& abi = request.abi;
    Context context;
    Generator generator(context, request.real, request.seed);
    generator.every_small_record();
    generator.every_special_member();
    generator.every_copy_function(true);
    generator.every_volatile_field();
    generator.every_anonymous();
    generator.every_unreachable();
    generator.every_class_inside();
    generator.every_beaten_template();
    generator.every_assigned_value();
    generator.every_small_bitfield();
    generator.every_small_packing();
    generator.every_moved_part();
    generator.every_small_hierarchy();
    generator.every_vtordisp_pragma();
    generator.every_small_overlap();
    generator.every_overlapping_type(false);
    generator.every_atomic(false);
    generator.every_unaligned_field();
    generator.every_vector();
    generator.every_own_pointer(true);
    generator.every_pair_of_empties();
    generator.every_base_in_field();
    generator.every_declared_empty_base();
    generator.every_empty_base_at_end();
    generator.every_overlap_above_a_base();
    generator.every_overlap_above_two_bases();
    generator.every_virtual_base_in_field();
    generator.every_aligned_field_after_empty();
    generator.every_large_alignment();
    generator.every_empty_array();
    const size_t always_made = generator.records().size();
    Features features;
    generator.random_records(request.count, features);
    features.bitfields = true;
    generator.random_records(request.count, features);
    features.alignment = true;
    generator.random_records(request.count, features);
    features.bases = true;
    generator.random_records(request.count * 2, features);
    features.no_unique_address = true;
    generator.random_records(request.count * 2, features);
    features.atomics = true;
    if (request.real.facts.max_padded_atomic) generator.random_records(request.count, features);

    Program program;
    generator.tell(request, program);
    size_t question = 0;
    for (const Record* r : generator.forbidden()) {
        if (request.part != 0) break;
        std::string parts = prelude();
        for (const Enum* e : generator.enums()) parts += define(*e);
        std::set<const Record*> done{r};
        for (const Base& b : r->bases) define_all(*b.record, done, parts);
        for (const Field& f : r->fields)
            if (const Record* record = needed_for(f.type)) define_all(*record, done, parts);
        program.refused.push_back(std::make_pair(parts + define(*r) + "int main() {}\n", parts + "int main() {}\n"));
    }
    std::string below; // of the abstract classes that can be built
    for (const Record* r : generator.records()) {
        const Result<RecordTraits> traits = record_traits(request.real, *r);
        const std::string text = request.part == 0 && traits ? built_below(request.real, *r, *traits) : "";
        if (!text.empty()) ++program.cases;
        if (!text.empty() && traits->default_ctor.state != RecordTraits::Member::Usable) {
            std::string parts = prelude();
            for (const Enum* e : generator.enums()) parts += define(*e);
            std::set<const Record*> done;
            define_all(*r, done, parts);
            program.refused.push_back(std::make_pair(parts + text + "int main() {}\n", parts + "int main() {}\n"));
        } else {
            below += text;
        }
    }
    const std::string refused = refusals(abi);
    if (!refused.empty()) program.is_wrong(refused);
    std::set<const Record*> declined; // on purpose
    for (const auto& e : generator.expected()) { // from the real facts, also while one is wrong on purpose
        if (static_cast<bool>(record_layout(request.real, *e.first)) != e.second)
            program.wrong = e.first->name + (e.second ? ", which it declines" : ", which it answers");
        if (!e.second) declined.insert(e.first);
    }
    // Clang 7 for Windows: every class with a vector in it, however deep, and no other.
    if (request.real.target.compiler == Compiler::Clang && request.real.target.env == Env::Msvc && request.real.target.compiler_major < 8)
        for (const Record* r : generator.records())
            if (holds_vector(*r)) {
                if (record_layout(request.real, *r)) program.wrong = r->name + ", which it answers";
                declined.insert(r);
            }
    // For GCC and Clang nothing always-made is declined except what is expected above.
    if (request.real.target.compiler == Compiler::Gcc || request.real.target.compiler == Compiler::Clang)
        for (size_t i = 0; i < always_made; ++i) {
            const Record* r = generator.records()[i];
            if (!declined.count(r) && !record_layout(request.real, *r)) program.wrong = r->name + ", which it declines";
        }
    std::string definitions;
    std::vector<std::string> runs;
    for (const Enum* e : generator.enums()) definitions += define(*e);
    unsigned index = 0;
    FunctionType method;
    method.result = context.scalar(TypeKind::Void);
    for (const Record* r : generator.records()) {
        if (request.mistake == "part_copies_unsaid") { // its parts are defined by now, so only the answer about this one changes
            std::set<const Record*> parts;
            for (const Base& b : r->bases) parts.insert(b.record);
            for (const Field& f : r->fields) parts.insert(record_of(f.type));
            parts.erase(nullptr);
            for (const Record* part : parts) {
                const_cast<Record*>(part)->more_copy_ctors.clear();
                const_cast<Record*>(part)->more_assigns.clear();
            }
        }
        // Changed in place for the question: a copy would be another class, of which nobody is a friend.
        Record& asked = const_cast<Record&>(*r);
        const Record as_written = *r;
        if (request.mistake == "volatile_unsaid")
            for (Field& f : asked.fields) f.type.quals &= ~unsigned(QualVolatile);
        if (request.mistake == "scope_unsaid") asked.scope = nullptr;
        if (request.mistake == "explicit_copies_unsaid") asked.copy_ctor_explicit = asked.move_ctor_explicit = false;
        if (request.mistake == "beaten_template_said")
            for (const CopyFunction& f : beside(*r).beaten) (r->more_assigns.empty() ? asked.more_copy_ctors : asked.more_assigns).push_back(f);
        if (request.mistake == "vtordisp_pragma_unsaid") asked.vtordisps = Vtordisps::Default;
        const bool changed = !request.mistake.empty(); // then no Session may know it
        const Result<RecordLayout> layout = changed ? record_layout(abi, *r) : record_layout(request.session, *r);
        const Result<RecordTraits> traits = changed ? record_traits(abi, *r) : record_traits(request.session, *r);
        asked = as_written;
        definitions += define(*r);
        if (!request.asks(question++)) continue;
        program.of_seed = generator.of_seed(*r);
        const std::string& n = r->name;
        Asking asking(program, n);
        if (!layout || !traits) {
            asking.declined(layout ? traits.error() : layout.error());
            continue;
        }
        const RecordTraits seen = seen_from_outside(*r, *traits);
        const std::string wrong_about = contradiction(*r, *layout, *traits, request.real.facts.cxx_abi == CxxAbi::Microsoft);
        if (!wrong_about.empty()) runs.push_back(asking.equal(wrong_about + " of " + n + " as the class says", 1, "0"));
        const std::string probe = "LrProbe<" + std::to_string(index++) + ">";
        std::string body;
        const auto equal = [&](const std::string& what, uint64_t library, const std::string& compiler) {
            ++program.cases;
            body += asking.equal(what, library, compiler);
        };
        equal("sizeof " + n, layout->size, "sizeof(" + n + ")");
        equal("alignof " + n, layout->align, "LR_ALIGNOF(" + n + ")");
        // What is in an anonymous member is reached like a field of the class around it.
        std::function<void(const Record&, uint64_t)> inside = [&](const Record& part, uint64_t at) {
            const Result<RecordLayout> own = record_layout(request.session, part);
            for (size_t i = 0; own && i < part.fields.size(); ++i) {
                const Field& f = part.fields[i];
                const uint64_t offset = at + own->field_bit_offsets[i] / 8;
                if (f.name.empty() && !f.is_bitfield) inside(*record_of(f.type), offset);
                else if (!f.is_bitfield) equal("offset of " + n + "::" + f.name, offset, "__builtin_offsetof(" + n + ", " + f.name + ")");
            }
        };
        for (size_t i = 0; i < r->fields.size(); ++i) {
            const Field& f = r->fields[i];
            if (f.name.empty() && !f.is_bitfield) {
                inside(*record_of(f.type), layout->field_bit_offsets[i] / 8);
                continue;
            }
            if (f.name.empty()) {
                asking.skipped("an unnamed bit-field cannot be looked at: what follows it shows its size");
                continue;
            }
            if (f.is_bitfield) {
                const uint64_t unit = layout_of(request.real, f.type)->size;
                const uint64_t bits = f.type.type->kind == TypeKind::Bool ? 1 : unit * 8;
                if (writes_nothing(request, *layout, layout->field_bit_offsets[i], unit)) {
                    asking.miscompiled("Clang before 19 stores nothing in a bit-field that reaches over a virtual base");
                    continue;
                }
                program.cases += 2;
                body += asking.compare("    LR_BITS(\"bits of " + n + "::" + f.name + "\", " + n + ", " + f.name + ", (" + spell(f.type) + ")-1, " +
                        std::to_string(layout->field_bit_offsets[i]) + ", " +
                        std::to_string(std::min<uint64_t>(f.bit_width, bits)) + ");\n");
                continue;
            }
            if (is_reference(f.type) && request.real.target.compiler == Compiler::Msvc) {
                asking.skipped("cl's offsetof says 0 for every reference");
                continue;
            }
            equal("offset of " + n + "::" + f.name, layout->field_bit_offsets[i] / 8,
                  "__builtin_offsetof(" + n + ", " + f.name + ")");
        }
        // C++ lets no field follow a class that ends in `T x[]`, which GCC 15 insists on; cl allows none after `T x[0]` either.
        if (traits->abstract) asking.skipped("an abstract class can be no field, which would show its data size");
        else if (holds_empty_array(*r, abi.target.compiler != Compiler::Msvc))
            asking.skipped("no field can follow a class with an array without elements, which would show its data size");
        else equal("data size of " + n, layout->data_size, "__builtin_offsetof(LrNext<" + n + ">, next)");
        if (!r->bases.empty()) { // Microsoft's depends on the bases
            const Result<SizeAlign> pointer = layout_of(request.session, context.member_pointer(r, context.function(method)));
            if (pointer) equal("size of a member function pointer of " + n, pointer->size, "sizeof(void (" + n + "::*)())");
            else asking.declined(pointer.error());
        }
        for (size_t i = request.drops_group(); i < r->bases.size(); ++i) {
            const std::string base = spell(context.record(r->bases[i].record));
            if (!is_unique(*r, r->bases[i].record)) asking.skipped(kTwice);
            else if (!r->bases[i].is_virtual)
                equal("offset of " + n + "'s base " + base, layout->base_offsets[i],
                      "lr_distance<" + base + ">(lr_clean<" + n + ">())");
        }
        const std::string moved = compare_moved_tables(request, *r);
        if (!moved.empty()) runs.push_back(asking.compare(moved)), ++program.cases;
        const bool has_pointers = layout->vptr_offset >= 0 || layout->vbptr_offset >= 0;
        if (has_pointers && has_new_function_in_moved_table(request.real, *r)) {
            unsigned comparisons = (layout->vptr_offset >= 0) + (layout->vbptr_offset >= 0);
            for (const RecordLayout::VirtualBase& v : layout->virtual_bases) {
                if (is_unique(*r, v.record)) ++comparisons;
                else asking.skipped(kTwice);
            }
            asking.miscompiled("Clang for Windows can crash when it makes an object with a new function in a table that an empty base moved", comparisons);
        } else if (has_pointers) {
            body += "    if (" + n + "* p = LrBuild<" + n + ">::object()) {\n    (void)p;\n";
            const uint64_t before = program.planned;
            if (layout->vptr_offset >= 0) {
                ++program.cases;
                body += asking.compare("    lr_pointer_at(\"vtable pointer of " + n + "\", " + std::to_string(layout->vptr_offset) + ");\n");
            }
            if (layout->vbptr_offset >= 0) {
                ++program.cases;
                body += asking.compare("    lr_pointer_at(\"vbtable pointer of " + n + "\", " + std::to_string(layout->vbptr_offset) + ");\n");
            }
            for (const RecordLayout::VirtualBase& v : layout->virtual_bases) {
                const std::string base = spell(context.record(v.record));
                if (!is_unique(*r, v.record)) asking.skipped(kTwice);
                else
                    equal("offset of " + n + "'s virtual base " + base, v.offset, "lr_distance<" + base + ">(p)");
            }
            const bool can = !traits->abstract && seen.default_ctor.state == RecordTraits::Member::Usable && seen.dtor.state == RecordTraits::Member::Usable;
            body += "    } else LR_NOT_BUILT(\"" + n + "\", " + std::to_string(can) + ", " + std::to_string(program.planned - before) + ");\n";
            if (!can) program.may_leave["no object can be made of this class"] += static_cast<unsigned>(program.planned - before);
        }
        const bool broken = asking_is_an_error(request, *r);
        if (broken) asking.miscompiled(request.real.target.compiler_major < 7 ? "GCC before 7 fails to compile the question for some special members"
                                                                   : "GCC 15 fails to compile the question for some classes with a special member that is not public");
        else {
            ++program.cases;
            body += asking.compare("    lr_same_traits(\"" + n + "\", " + std::to_string(trait_bits(seen)) + ", lr_traits<" + n + ">());\n");
        }
        // On Windows x64 a class of another size than a register's is passed by address for that reason alone. Microsoft's
        // callee also destroys the object, which needs a vtable in a dynamic class.
        const Result<RecordLayout> real = record_layout(request.real, *r);
        const Result<RecordTraits> real_traits = record_traits(request.real, *r);
        const bool microsoft = request.real.facts.cxx_abi == CxxAbi::Microsoft;
        const uint64_t size = real ? real->size : 0;
        const bool telling = request.real.target.os == OS::Windows ? size == 1 || size == 2 || size == 4 || size == 8
                                                                   : request.real.target.arch != Arch::AArch64 || size <= 16;
        if (!real || !real_traits) asking.skipped("the size of this class is not known");
        else if (real_traits->abstract) asking.skipped("an abstract class is no parameter");
        else if (real_traits->dtor.state != RecordTraits::Member::Usable) asking.skipped("a class that cannot be destroyed is no parameter");
        else if (r->dtor_access != Access::Public) asking.skipped("a class that only some may destroy is no parameter");
        else if (microsoft && real_traits->dynamic) asking.skipped("Microsoft's callee destroys its parameter, which needs an object with its tables");
        else if (holds_empty_array(*r, true)) asking.skipped("Clang passes a class with an array without elements by address or in memory, however trivial it is");
        else if (!telling) asking.skipped("a class of this size goes by address for its size alone, if it is not of a few floats");
        else {
            ++program.cases;
            body += asking.compare("    LR_BY_ADDRESS(\"" + n + " by address\", " + std::to_string(!traits->trivial_for_calls) + ", " +
                                   n + ");\n");
        }
        definitions += "template <> struct " + probe + " { static LR_PROBE void run() {\n" + body + "} };\n";
        runs.push_back("    " + probe + "::run();\n");
    }
    program.of_seed = false;
    // The other types whose layout has rules of its own.
    const auto type = [&](QualType t) {
        if (!request.asks(question++)) return;
        const std::string text = spell(t);
        Asking asking(program, text);
        const Result<SizeAlign> layout = layout_of(request.session, t);
        if (!layout) return asking.declined(layout.error());
        program.cases += 2;
        runs.push_back(asking.equal("sizeof " + text, layout->size, "sizeof(" + text + ")"));
        runs.push_back(asking.equal("alignof " + text, layout->align, "__builtin_offsetof(Member<" + text + ">, value)"));
    };
    Record* unknown = context.new_record();
    unknown->name = "Unknown";
    definitions += "struct Unknown;\n";
    std::vector<const Record*> classes(1, unknown);
    for (const bool of_seed : {false, true}) { // some of each, so that those of the seed do not change which others are asked
        const size_t from = of_seed ? always_made : 0, to = of_seed ? generator.records().size() : always_made;
        for (size_t i = from; i < to; i += 1 + (to - from) / 200) classes.push_back(generator.records()[i]);
    }
    for (const Record* r : classes) {
        program.of_seed = generator.of_seed(*r);
        type(context.member_pointer(r, context.scalar(TypeKind::Int)));
        type(context.member_pointer(r, context.function(method)));
    }
    program.of_seed = false;
    for (TypeKind k : {TypeKind::Float, TypeKind::Double, TypeKind::LongDouble}) type(context.complex(context.scalar(k)));
    for (TypeKind k : {TypeKind::Char, TypeKind::Short, TypeKind::Int, TypeKind::LongLong, TypeKind::Float, TypeKind::Double})
        for (unsigned count = 1; count <= 64; count *= 2) {
            const uint64_t size = layout_of(request.session, context.scalar(k))->size * count;
            if (size >= 8 && size <= 64) type(context.vector(context.scalar(k), count));
        }

    definitions += below;
    if (request.part == 0) check_same_parameters(request.real, context, program, definitions, runs);
    // In an unnamed namespace, or MinGW takes minutes to link the tens of thousands of functions that could be shared.
    std::string helpers = kHelpers;
    const std::string made = "bool = __is_constructible(T)";
    if (request.mistake == "objects_never_made") helpers.replace(helpers.find(made), made.size(), "bool = false");
    program.source = prelude() + helpers + "namespace {\n" + definitions + "} // namespace\n" + run_all(request, runs);
    return program;
}

} // namespace verify
