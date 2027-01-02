// The wrappers of write_wrappers(). The program declares functions of every kind over many types, has the text of two units in it, one with
// the usual results and one with places drawn by the seed, and calls each wrapper by its C signature. The functions and the classes
// they take say what they got and throw at every place where they can. Where programs cannot run, the text only has to compile, which
// holds the types and sizes, and its signatures are compared.
#include <algorithm>
#include <map>

#include "linkrule/wrappers.hpp"
#include "src/records.hpp"
#include "src/spelling.hpp"
#include "verify/check.hpp"
#include "verify/generate.hpp"

using namespace linkrule;

namespace verify {

namespace {
// In place of the headers, where there are none.
const char* const kHeaders = R"LR(#ifndef LR_STATIC
INCLUDES#else
extern "C" { [[noreturn]] void abort(); void* malloc(size_t); void free(void*); void* memcpy(void*, const void*, size_t); size_t strlen(const char*); }
inline void* operator new(size_t, void* p) noexcept { return p; }
namespace std {
struct exception { virtual ~exception(); virtual const char* what() const noexcept; };
using ::size_t; using ::abort; using ::free; using ::malloc; using ::memcpy; using ::strlen;
template <class T> T* addressof(T& t) { return __builtin_addressof(t); }
template <class A, class B> struct is_same { static constexpr bool value = false; };
template <class A> struct is_same<A, A> { static constexpr bool value = true; };
}
#endif
)LR";

const char* const kWorld = R"LR(
static int lr_countdown = -1, lr_kind; // the place that throws, and what: 1 a std::exception, 2 something else
static int lr_thrown, lr_ran, lr_live;
static const void* lr_this;
static unsigned long long lr_got;
static char lr_message[32];
#if defined LR_STATIC || !(defined __cpp_exceptions || defined __EXCEPTIONS || defined _CPPUNWIND)
inline void lr_point() {}
#else
struct LrError : std::exception {
    char text[32];
    LrError() { memcpy(text, lr_message, sizeof text); }
    LrError(const LrError& o) : std::exception(o) { memcpy(text, o.text, sizeof text); }
    ~LrError() noexcept { memset(text, '#', sizeof text - 1); } // whoever still looks at it then sees it
    const char* what() const noexcept { return text; }
};
inline void lr_point() { // a place that can throw
    if (lr_countdown < 0 || lr_countdown-- > 0) return;
    lr_thrown = lr_kind;
    if (lr_kind == 2) throw 7;
    throw LrError();
}
#endif
static void* lr_allocated; // the last text: nothing else may be read, whatever a result says
inline void* lr_malloc(size_t n) { return lr_allocated = ::malloc(n); }
struct LrSeed { int n; };
static void lr_mix(unsigned long long& sum, unsigned long long value) { sum = (sum ^ value) * 1099511628211ull + 11; }

// How to make a value of a type from a number, and a number from the value.
alignas(64) static unsigned char lr_bytes[1024];
static int lr_function0(int n) { return n + 100; }
static int lr_function1(int n) { return n + 200; }
template <class T, class = void> struct LrValue {
    static T make(int n) { return static_cast<T>(n); }
    static unsigned long long see(const T& v) { return static_cast<unsigned long long>(static_cast<long long>(v)); }
};
template <> struct LrValue<bool> {
    static bool make(int n) { return n & 1; }
    static unsigned long long see(const bool& v) { unsigned char c; memcpy(&c, &v, 1); return c; }
};
template <class T> struct LrValue<T*> {
    static T* make(int n) { return reinterpret_cast<T*>(lr_bytes + n % 16 * 64); }
    static unsigned long long see(T* const& v) { return static_cast<unsigned long long>(reinterpret_cast<const volatile unsigned char*>(v) - lr_bytes); }
};
template <> struct LrValue<int (*)(int)> {
    static Id<int(int)>* make(int n) { return n & 1 ? lr_function1 : lr_function0; }
    static unsigned long long see(Id<int(int)>* const& v) { return static_cast<unsigned long long>(v(1)); }
};
template <> struct LrValue<decltype(nullptr)> {
    static decltype(nullptr) make(int) { return nullptr; }
    static unsigned long long see(const decltype(nullptr)&) { return 5; }
};
struct LrFields { int a, b, c; int f(int n) { return n + a; } int g(int n) { return n + b; } };
template <> struct LrValue<int LrFields::*> {
    static int LrFields::* make(int n) { return n & 1 ? &LrFields::b : &LrFields::c; }
    static unsigned long long see(int LrFields::* const& v) { LrFields f = {1, 2, 3}; return static_cast<unsigned long long>(f.*v); }
};
template <> struct LrValue<int (LrFields::*)(int)> {
    static int (LrFields::* make(int n))(int) { return n & 1 ? &LrFields::f : &LrFields::g; }
    static unsigned long long see(int (LrFields::* const& v)(int)) { LrFields f = {1, 2, 3}; return static_cast<unsigned long long>((f.*v)(10)); }
};
template <> struct LrValue<Vec<float, 4>> {
    static Vec<float, 4> make(int n) { float f[4] = {1, 2, 3, static_cast<float>(n)}; Vec<float, 4> v; memcpy(&v, f, 16); return v; }
    static unsigned long long see(const Vec<float, 4>& v) { float f[4]; memcpy(f, &v, 16); return static_cast<unsigned long long>(f[0] + 2 * f[1] + 3 * f[2] + 7 * f[3]); }
};
// Something of the type that lives as long as the program, or as the call.
template <class T> struct LrHeld {
    T value;
    explicit LrHeld(int n) : value(LrValue<T>::make(n)) {}
    unsigned long long see() const { return LrValue<T>::see(value); }
};
template <class T, int N> struct LrHeld<T[N]> {
    T value[N];
    explicit LrHeld(int n) { for (T& v : value) v = LrValue<T>::make(n++); }
    unsigned long long see() const { unsigned long long sum = 0; for (const T& v : value) lr_mix(sum, LrValue<T>::see(v)); return sum; }
};
template <class T> struct LrBare { typedef T type; };
template <class T> struct LrBare<const T> { typedef T type; };
template <class T> struct LrBare<T&> : LrBare<T> {};
template <class T> struct LrBare<T&&> : LrBare<T> {};
template <class T, int N> struct LrBare<const T[N]> { typedef T type[N]; };

template <class T> static unsigned long long lr_see_value(const T& v) { return LrValue<T>::see(v); }
template <class T, int N> static unsigned long long lr_see_value(const T (&v)[N]) { unsigned long long sum = 0; for (const T& one : v) lr_mix(sum, LrValue<T>::see(one)); return sum; }
template <class T> static unsigned long long lr_where(T& v) { return static_cast<unsigned long long>(reinterpret_cast<size_t>(&reinterpret_cast<const volatile char&>(v))); }
// What a function sees of a parameter of type P: the value, and of a reference where it is.
template <class P> struct LrSee { static void in(unsigned long long& sum, const P& p) { lr_mix(sum, lr_see_value(p)); } };
template <class P> struct LrSee<P&> { static void in(unsigned long long& sum, P& p) { lr_mix(sum, lr_see_value(p)); lr_mix(sum, lr_where(p)); } };
template <class P> struct LrSee<P&&> { static void in(unsigned long long& sum, P& p) { lr_mix(sum, lr_see_value(p)); lr_mix(sum, lr_where(p)); } };
static void lr_enter(int function, const void* self) { lr_ran = function; lr_this = self; lr_got = 0; }
// What a function returns.
template <class R> struct LrGive { static R give(int n) { return LrValue<R>::make(n); } };
template <class R> struct LrGive<const R> : LrGive<R> {};
template <class T> static LrHeld<T>& lr_kept() { static LrHeld<T> held(3); return held; } // T: an LrBare
template <class R> struct LrGive<R&> { static R& give(int) { return lr_kept<typename LrBare<R>::type>().value; } };
template <class R> struct LrGive<R&&> { static R&& give(int) { return static_cast<R&&>(lr_kept<typename LrBare<R>::type>().value); } };

template <class A, class B> struct LrSame { enum { value = 0 }; };
template <class A> struct LrSame<A, A> { enum { value = 1 }; };
template <class... P> struct LrList {};
template <class... P> LrList<P...>* lr_params(void (*)(P...));
)LR";

const char* const kDriver = R"LR(
#ifndef LR_STATIC
struct LrResult { size_t size, state, state_size, value, text, length; long long returned, exception, other; };
alignas(64) static unsigned char lr_room[1024], lr_memory[1024];
static const char* lr_what;
static void lr_same(const char* part, unsigned long long expected, unsigned long long got) {
    if (!lr_look(expected == got + LR_SHIFT)) printf("MISMATCH %s, %s: expected %llu, got %llu\n", lr_what, part, expected, got);
}
static void lr_left_wrapper() {
    printf("MISMATCH %s: an exception left the wrapper\n", lr_what);
    fflush(stdout);
    _Exit(3);
}
static void lr_crashed(int signal_number) {
    printf("CRASH %s: signal %d\n", lr_what, signal_number);
    _Exit(3);
}
static const int kTries = 9; // nothing thrown, and at each of four places both kinds
static void lr_arm(int attempt) {
    memset(lr_room, 0xcc, sizeof lr_room);
    lr_thrown = lr_ran = 0, lr_this = nullptr, lr_got = 0, lr_allocated = nullptr;
    lr_kind = attempt % 2 ? 1 : 2;
    snprintf(lr_message, sizeof lr_message, "thrown %d", attempt);
    lr_countdown = attempt ? (attempt - 1) / 2 : -1;
}
static unsigned long long lr_number(size_t at, size_t size) { // little endian, as every target here
    unsigned long long n = 0;
    memcpy(&n, lr_room + 128 + at, size);
    return n;
}
// Seven comparisons. `value` says what is at the value, and ends it.
static void lr_judge(const LrResult& r, int function, const void* self, unsigned long long sum, int live, size_t value_size, unsigned long long value, unsigned long long (*see_and_end)(void*)) {
    lr_countdown = -1;
    const long long state = lr_thrown == 1 ? r.exception : lr_thrown ? r.other : r.returned;
    const unsigned long long mask = r.state_size == 8 ? ~0ull : (1ull << 8 * r.state_size) - 1, got = lr_number(r.state, r.state_size);
    lr_same("state", static_cast<unsigned long long>(state) & mask, got);
    lr_same("function", lr_thrown && !lr_ran ? 0u : static_cast<unsigned>(function), static_cast<unsigned>(lr_ran));
    lr_same("this", lr_ran ? reinterpret_cast<size_t>(self) : 0, reinterpret_cast<size_t>(lr_this));
    lr_same("arguments", lr_ran ? sum : 0, lr_got);
    unsigned char kept[sizeof lr_room];
    memcpy(kept, lr_room, sizeof kept);
    if (got != (static_cast<unsigned long long>(state) & mask)) {
        lr_same("value or text", 0, 1), value_size = 0;
    } else if (!lr_thrown) {
        lr_same("value or text", value, see_and_end(lr_room + 128 + r.value));
    } else {
        char* const text = reinterpret_cast<char*>(static_cast<size_t>(lr_number(r.text, sizeof(char*))));
        const size_t length = static_cast<size_t>(lr_number(r.length, sizeof(size_t)));
        const bool right = lr_thrown == 2 ? !text && !length : length == strlen(lr_message) && text && text == lr_allocated && !memcmp(text, lr_message, length + 1);
        lr_same("value or text", 1, right);
        if (right) one_free(text);
    }
    lr_same("objects alive", static_cast<unsigned>(live), static_cast<unsigned>(lr_live));
    // Everything beside the parts is as it was.
    size_t touched = 0;
    for (size_t i = 0; i < sizeof kept; ++i) {
        const size_t at = i - 128;
        const bool value_part = at - r.value < value_size, // also of one that was not finished
             text_part = lr_thrown && (at - r.text < sizeof(char*) || at - r.length < sizeof(size_t));
        touched += !(at < r.size && (value_part || text_part || at - r.state < r.state_size)) && kept[i] != 0xcc;
    }
    lr_same("bytes beside the result", 0, touched);
    lr_live = live; // or everything after it differs, too
}
#endif
)LR";
const int kComparisons = 7 * 9;

// A class that is passed and returned, with the ways it can be made from another one.
struct ValueClass {
    const char* name;
    Special copy, move, dtor;
    unsigned align;
    unsigned pad; // chars
    bool is_virtual;
};
const ValueClass kClasses[] = {
    {"Plain", Special::Implicit, Special::Implicit, Special::Implicit, 0, 0, false},
    {"Large", Special::Implicit, Special::Implicit, Special::Implicit, 0, 100, false},
    {"Aligned", Special::Implicit, Special::Implicit, Special::Implicit, 32, 1, false},
    {"Owner", Special::UserProvided, Special::UserProvided, Special::UserProvided, 0, 0, false},
    {"Copied", Special::UserProvided, Special::Implicit, Special::UserProvided, 0, 3, false},
    {"MoveOnly", Special::Deleted, Special::UserProvided, Special::UserProvided, 0, 0, false},
    {"NeverMoved", Special::UserProvided, Special::Deleted, Special::UserProvided, 0, 0, false},
    {"Virtual", Special::UserProvided, Special::UserProvided, Special::UserProvided, 0, 9, true},
    {"Pinned", Special::Deleted, Special::Deleted, Special::UserProvided, 0, 0, false},
};
enum { kPlain, kLarge, kAligned, kOwner, kCopied, kMoveOnly, kNeverMoved, kVirtual, kPinned };

class Wrapping {
public:
    explicit Wrapping(const Request& request) : request_(request), random_(request.seed) {}

    Program run() {
        declare_types();
        every_type();
        every_kind();
        whole_objects();
        constructors();
        abstract_class();
        part_of_an_object();
        constructor_template();
        friends();
        unfinished();
        of_each_file();
        hidden_types();
        variables();
        standard_library();
        // What the seed draws: anything as anything.
        program_.of_seed = true;
        for (unsigned i = 0; i < request_.count; ++i) {
            std::vector<QualType> params;
            for (unsigned n = random_.below(6); n; --n) params.push_back(random_.pick(types_));
            const Shape shape = static_cast<Shape>(random_.below(kShapes));
            add(shape, random_.chance(20) ? QualType(c_.scalar(TypeKind::Void)) : random_.pick(types_), params);
        }
        program_.of_seed = false;
        refusals();
        write();
        return program_;
    }

private:
    enum Shape { Free, InNamespace, Template, Static, Method, ConstMethod, LValueMethod, RValueMethod, VolatileMethod, VirtualMethod, MemberTemplate, NoThrow, kShapes };

    struct Item {
        const Function* function = nullptr; // or
        const Variable* variable = nullptr;
        const Function* neighbour = nullptr; // an overload that takes the same arguments
        int id = 0;
        QualType value; // none for void; for a variable a reference to it
        std::string by_hand; // a call with its own expectations, in place of the usual one: a statement that uses `r` and SYMBOL
        bool judged = true;
        WrapperItem::Way way = WrapperItem::Calls;
        bool of_seed = false; // the seed drew it
    };

    // ---- The world

    void declare_types() {
        const Target& target = request_.real.target;
        for (int k = 0; k <= static_cast<int>(TypeKind::LastScalar); ++k) {
            const TypeKind kind = static_cast<TypeKind>(k);
            if (kind != TypeKind::Void && has_scalar(target, kind) && kind != TypeKind::Float128) types_.push_back(c_.scalar(kind));
        }
        if (has_scalar(target, TypeKind::Float16)) // converting one needs a function that Clang's library for Windows does not have
            world_ += "template <> struct LrValue<_Float16> {\n    static _Float16 make(int n) { const short bits = static_cast<short>(n); _Float16 v; memcpy(&v, &bits, 2); return v; }\n"
                      "    static unsigned long long see(const _Float16& v) { unsigned short bits; memcpy(&bits, &v, 2); return bits; }\n};\n";
        Enum* small = c_.new_enum();
        small->name = "Small";
        small->scoped = true;
        small->underlying = c_.scalar(TypeKind::SChar);
        Enum* wide = c_.new_enum();
        wide->name = "Wide";
        wide->underlying = c_.scalar(TypeKind::ULongLong);
        world_ += define(*small) + define(*wide);
        types_.push_back(c_.enumeration(small));
        types_.push_back(c_.enumeration(wide));
        const QualType integer = c_.scalar(TypeKind::Int);
        FunctionType f;
        f.result = integer;
        f.params.push_back(integer);
        Record* fields = c_.new_record(); // LrFields
        fields->name = "LrFields";
        fields->complete = true;
        for (const char* name : {"a", "b", "c"}) {
            add_field(*fields, name, integer);
        }
        types_.push_back(c_.pointer(integer));
        types_.push_back(c_.pointer(QualType(c_.scalar(TypeKind::Void), QualConst)));
        types_.push_back(c_.pointer(c_.function(f)));
        types_.push_back(c_.member_pointer(fields, integer));
        types_.push_back(c_.member_pointer(fields, c_.function(f)));
        types_.push_back(c_.vector(c_.scalar(TypeKind::Float), 4));
        types_.push_back(c_.lvalue_ref(integer));
        types_.push_back(c_.lvalue_ref(c_.array(integer, 3)));
        types_.push_back(c_.lvalue_ref(QualType(c_.array(integer, 3), QualConst)));
        for (const ValueClass& v : kClasses) {
            classes_.push_back(value_class(v));
            const QualType type = c_.record(classes_.back());
            types_.push_back(type);
            types_.push_back(c_.lvalue_ref(type));
            types_.push_back(c_.lvalue_ref(QualType(type.type, QualConst)));
            types_.push_back(c_.rvalue_ref(type));
            types_.push_back(c_.pointer(type));
        }
    }

    const Record* value_class(const ValueClass& v) {
        Record& r = *c_.new_record();
        const std::string n = v.name;
        r.name = n;
        r.complete = true;
        r.has_other_ctors = true;
        r.align = v.align;
        r.copy_ctor = v.copy, r.move_ctor = v.move, r.dtor = v.dtor;
        const auto field = [&](const char* name, QualType type) {
            add_field(r, name, type);
        };
        const bool counted = v.dtor == Special::UserProvided;
        field("id", c_.scalar(TypeKind::Int));
        if (counted) field("self", c_.pointer(QualType(c_.scalar(TypeKind::Void), QualConst)));
        if (v.pad) field("pad", c_.array(c_.scalar(TypeKind::Char), v.pad));
        std::string s = "struct " + (v.align ? "alignas(" + std::to_string(v.align) + ") " : std::string()) + n + " {\n    int id;\n";
        if (counted) s += "    const void* self;\n";
        if (v.pad) s += "    char pad[" + std::to_string(v.pad) + "];\n";
        const std::string start = counted ? ", self(this) { lr_point(); ++lr_live; }\n" : " {}\n";
        s += "    explicit " + n + "(LrSeed s) : id(s.n)" + start;
        const auto structor = [&](Special how, const std::string& param, const std::string& after) {
            if (how == Special::UserProvided) s += "    " + n + "(" + param + " o) : id(o.id)" + ", self(this) { lr_point(); ++lr_live;" + after + " }\n";
            if (how == Special::Deleted) s += "    " + n + "(" + param + ") = delete;\n";
        };
        structor(v.copy, "const " + n + "&", "");
        structor(v.move, n + "&&", " o.id = -1;");
        if (counted) s += "    ~" + n + "() { --lr_live; }\n";
        if (v.is_virtual) {
            Function& f = *c_.new_function();
            f.name = "more";
            f.scope = c_.scope_of(&r);
            f.kind = FunctionKind::Method;
            f.is_virtual = f.is_inline = true;
            FunctionType type;
            type.result = c_.scalar(TypeKind::Int);
            f.type = c_.function(type)->function;
            r.methods.push_back(&f);
            s += "    virtual int more() { return id; }\n";
        }
        s += "    unsigned long long see() const { return " + std::string(counted ? "self != this ? 999999 : " : "") + "static_cast<unsigned long long>(id); }\n";
        s += "private:\n    typedef int Self; // as Qt's lists have: no name that a wrapper uses for itself may be found here\n};\n";
        s += "template <> struct LrValue<" + n + "> { static unsigned long long see(const " + n + "& v) { return v.see(); } };\n";
        if (v.move != Special::Deleted || request_.real.target.cxx_std >= 17) s += "template <> struct LrGive<" + n + "> { static " + n + " give(int n) { return " + n + "(LrSeed{n}); } };\n";
        s += "template <> struct LrHeld<" + n + "> { " + n + " value; explicit LrHeld(int n) : value(LrSeed{n}) {} unsigned long long see() const { return value.see(); } };\n";
        world_ += s;
        return &r;
    }

    bool is_class(QualType t, int which) const { return t.type->kind == TypeKind::Record && t.type->record == classes_[static_cast<size_t>(which)]; }
    // Whether C++ lets a function have this parameter or result; the library has to say the same.
    bool can_take(QualType t) const { return !is_class(t, kPinned); }
    bool can_give(QualType t) const { return request_.real.target.cxx_std >= 17 || !(is_class(t, kPinned) || is_class(t, kNeverMoved)); }

    void every_type() {
        const QualType none = c_.scalar(TypeKind::Void);
        for (const QualType& t : types_) {
            add(Free, none, {t});
            add(Free, t, {});
        }
        for (int k : {kPlain, kOwner, kMoveOnly}) add(Free, QualType(c_.record(classes_[static_cast<size_t>(k)]), QualConst), {});
    }

    void every_kind() {
        const QualType owner = c_.record(classes_[kOwner]), integer = c_.scalar(TypeKind::Int), real = c_.scalar(TypeKind::Double);
        for (int shape = 0; shape < kShapes; ++shape) {
            add(static_cast<Shape>(shape), owner, {real, owner, c_.lvalue_ref(owner)});
            add(static_cast<Shape>(shape), c_.lvalue_ref(owner), {owner, owner, integer});
            add(static_cast<Shape>(shape), c_.scalar(TypeKind::Void), {});
        }
        const QualType place = c_.rvalue_ref(owner);
        // What GCC 13 takes for a reference to the argument, and warns about.
        add(Free, c_.lvalue_ref(QualType(owner.type, QualConst)), {owner});
        add(Free, place, {owner});
        for (Operator op : {Operator::Plus, Operator::Less, Operator::Greater, Operator::Comma, Operator::Call, Operator::Subscript, Operator::PlusEqual, Operator::GreaterGreater}) {
            Function& f = function("", c_.scope_of(host_), FunctionKind::Method, owner, {place});
            f.op = op;
            host_functions_.push_back(&f);
            item(f);
        }
        Function& convert = function("", c_.scope_of(host_), FunctionKind::Conversion, owner, {}, QualConst);
        host_functions_.push_back(&convert);
        item(convert);
        Function& literal = function("_lr", nullptr, FunctionKind::Literal, owner, {c_.scalar(TypeKind::ULongLong)});
        free_functions_.push_back(&literal);
        item(literal);
        Function& c_function = function("lr_plain_c", nullptr, FunctionKind::Free, integer, {integer});
        c_function.extern_c = true;
        free_functions_.push_back(&c_function);
        item(c_function);
    }

    Function& function(const std::string& name, const Scope* scope, FunctionKind kind, QualType result, const std::vector<QualType>& params, unsigned quals = 0, RefQual ref = RefQual::None) {
        Function& f = *c_.new_function();
        f.name = name;
        f.scope = scope;
        f.kind = kind;
        FunctionType type;
        type.result = result;
        type.params = params;
        type.this_quals = quals;
        type.ref_qual = ref;
        f.type = c_.function(type)->function;
        f.is_inline = true;
        ids_[&f] = static_cast<int>(ids_.size()) + 1;
        return f;
    }

    Item& item(const Function& f, const Function* neighbour = nullptr) {
        items_.emplace_back();
        Item& i = items_.back();
        i.of_seed = program_.of_seed;
        i.function = &f;
        i.neighbour = neighbour;
        i.id = ids_[&f];
        if (f.type->result.type->kind != TypeKind::Void) i.value = f.type->result;
        return i;
    }

    // A function and its neighbour, which differ only in the first parameter: int or long long.
    void add(Shape shape, QualType result, std::vector<QualType> params) {
        Asking asking(program_, "a function to wrap");
        if (result.type->kind != TypeKind::Void && !can_give(result)) return asking.skipped("C++ before 17 has no function that returns such a class");
        const bool taken = std::all_of(params.begin(), params.end(), [&](QualType t) { return can_take(t); });
        asking.shared(); // counted in write()
        const std::string name = "f" + std::to_string(names_++);
        const Function* both[2];
        for (int i = 0; i < 2; ++i) {
            std::vector<QualType> all(1, c_.scalar(i ? TypeKind::LongLong : TypeKind::Int));
            all.insert(all.end(), params.begin(), params.end());
            const bool member = shape >= Static && shape != NoThrow;
            const unsigned quals = shape == ConstMethod ? QualConst : shape == VolatileMethod ? QualVolatile : QualNone;
            const RefQual ref = shape == LValueMethod ? RefQual::LValue : shape == RValueMethod ? RefQual::RValue : RefQual::None;
            Function& f = function(name, member ? c_.scope_of(host_) : shape == InNamespace ? space_ : nullptr,
                                   !member ? FunctionKind::Free : shape == Static ? FunctionKind::StaticMethod : FunctionKind::Method, result, all, quals, ref);
            if (shape == Template || shape == MemberTemplate) {
                f.is_template = true;
                TemplateArg arg;
                arg.type = c_.scalar(TypeKind::Int);
                f.template_args.push_back(arg);
                f.pattern = f.type; // nothing in it depends on the parameter
            }
            if (shape == VirtualMethod) f.is_virtual = true;
            if (shape == NoThrow) {
                FunctionType type = *f.type;
                type.is_noexcept = true;
                f.type = c_.function(type)->function;
            }
            (member ? host_functions_ : free_functions_).push_back(&f);
            both[i] = &f;
        }
        if (taken) item(*both[0], both[1]);
        else unmovable_.push_back(both[0]);
    }

    // ---- Constructors, destructors, variables and the standard library

    void whole_objects() {
        for (size_t k = 0; k < classes_.size(); ++k) {
            const Record& r = *classes_[k];
            const QualType self = c_.record(&r);
            const std::string n = r.name, spelled = spell(self);
            const auto structor = [&](FunctionKind kind, const std::vector<QualType>& params, const std::string& test) {
                Function& f = function("", c_.scope_of(&r), kind, c_.scalar(TypeKind::Void), params);
                Item& i = item(f);
                i.by_hand = test;
            };
            structor(FunctionKind::Destructor, {}, "::new (static_cast<void*>(lr_memory)) " + n + "(LrSeed{4});\n        lr_arm(attempt);\n        SYMBOL(room, reinterpret_cast<" + n + "*>(lr_memory));\n"
                "        lr_judge(r, 0, nullptr, 0, live, 0, 0, [](void*) { return 0ull; });\n");
            const auto from = [&](const std::string& argument) {
                return "LrHeld<" + n + "> from(attempt + 5);\n        const int before = lr_live;\n        lr_arm(attempt);\n        SYMBOL(room, reinterpret_cast<" + n + "*>(lr_memory), " + argument + ");\n"
                    "        unsigned long long made = 0;\n"
                    "        if (!lr_thrown) made = reinterpret_cast<" + n + "*>(lr_memory)->see(), reinterpret_cast<" + n + "*>(lr_memory)->~" + n + "();\n"
                    "        lr_same(\"the object that was made\", lr_thrown ? 0 : attempt + 5, made);\n"
                    "        lr_judge(r, 0, nullptr, 0, before, 0, 0, [](void*) { return 0ull; });\n";
            };
            if (kClasses[k].copy != Special::Deleted) structor(FunctionKind::Constructor, {c_.lvalue_ref(QualType(self.type, QualConst))}, from("&from.value"));
            if (kClasses[k].move != Special::Deleted && kClasses[k].name != std::string("Copied")) structor(FunctionKind::Constructor, {c_.rvalue_ref(self)}, from("&from.value"));
        }
    }

    // Classes with constructors. For each type one with a constructor that takes it and its neighbour, every second of them explicit; and one
    // with many that take nearly the same, of which each has to be found.
    void constructors() {
        const QualType integer = c_.scalar(TypeKind::Int), wide = c_.scalar(TypeKind::LongLong), owner = c_.record(classes_[kOwner]);
        const std::vector<QualType> types = types_;
        for (size_t k = 0; k < types.size(); ++k)
            if (can_take(types[k])) made_class(k % 2 == 1, {{integer, types[k]}, {wide, types[k]}}, true);
        made_class(false, {{c_.lvalue_ref(owner)}, {c_.lvalue_ref(QualType(owner.type, QualConst))}, {c_.rvalue_ref(owner)}, {integer}, {wide}, {c_.scalar(TypeKind::Bool)},
                           {c_.scalar(TypeKind::Char)}, {c_.scalar(TypeKind::Double)}, {types_[pointer_to_function()]}, {c_.pointer(owner)},
                           {c_.pointer(QualType(c_.scalar(TypeKind::Void), QualConst))}, {owner, integer}, {integer, owner}}, false);
    }
    // A class that no object can be of, only a part of one: SFML and FLAC++ have functions in such classes that no library has.
    void abstract_class() {
        const QualType integer = c_.scalar(TypeKind::Int);
        Record& r = *c_.new_record();
        r.name = "Unmade";
        r.complete = true;
        Function& pure = function("later", c_.scope_of(&r), FunctionKind::Method, integer, {});
        pure.is_virtual = pure.is_pure = true;
        r.methods.push_back(&pure);
        made_ += "struct Unmade { virtual int later() = 0; int now(int n) { return later() + n; } };\n"
                 "struct LrDone : Unmade { int later() override { return 40; } };\n";
        by_hand(function("now", c_.scope_of(&r), FunctionKind::Method, integer, {integer}), "LrDone done;", "&done, attempt", "lr_number(r.value, 4) == 40ull + attempt");
    }
    // What a class of the language's own needs of its base: an abstract one with something in it, whose constructor and destructor only
    // derived classes reach. The function that is not overridden has to be in its table.
    void part_of_an_object() {
        const QualType integer = c_.scalar(TypeKind::Int), none = c_.scalar(TypeKind::Void);
        Record& r = *c_.new_record();
        r.name = "Based";
        r.complete = r.has_other_ctors = true;
        r.dtor = Special::UserProvided;
        r.dtor_access = Access::Protected;
        add_field(r, "kept", integer);
        for (const char* name : {"later", "inherited"}) {
            Function& f = function(name, c_.scope_of(&r), FunctionKind::Method, integer, {});
            f.is_virtual = true;
            f.is_pure = name[0] == 'l';
            r.methods.push_back(&f);
        }
        made_ += "static int lr_ended;\nstruct Based {\n    int kept;\n    virtual int later() = 0;\n    virtual int inherited() { return kept; }\n"
                 "protected:\n    explicit Based(int n) : kept(n) { lr_point(); }\n    ~Based() { lr_ended += kept; }\n    typedef int Self;\n};\n"
                 "struct LrWhole : Based { LrWhole() : Based(5) {} int later() override { return 1; } };\n";
        const auto part = [&](FunctionKind kind, const std::vector<QualType>& params, const std::string& start, const std::string& call, const std::string& right) {
            Function& f = function("", c_.scope_of(&r), kind, none, params);
            f.access = Access::Protected;
            by_hand(f, start, call, right).way = WrapperItem::CallsForPart;
        };
        part(FunctionKind::Constructor, {integer}, "Based* const made = reinterpret_cast<Based*>(lr_memory);", "made, attempt + 3", "made->inherited() == attempt + 3");
        part(FunctionKind::Destructor, {}, "LrWhole* const made = ::new (static_cast<void*>(lr_memory)) LrWhole;\n        const int before = lr_ended;",
             "made", "lr_ended == before + 5");
    }
    void constructor_template() {
        const QualType integer = c_.scalar(TypeKind::Int);
        Record& r = *c_.new_record();
        r.name = "Templated";
        r.complete = r.has_other_ctors = true;
        add_field(r, "got", integer);
        made_ += "struct Templated {\n    int got;\n    template <class T> explicit Templated(T n) : got(static_cast<int>(sizeof(T)) * 100 + static_cast<int>(n)) {}\n};\n";
        Function& f = function("", c_.scope_of(&r), FunctionKind::Constructor, c_.scalar(TypeKind::Void), {integer});
        f.is_template = true;
        TemplateArg argument;
        argument.type = integer;
        f.template_args.push_back(argument);
        f.pattern = f.type; // nothing here asks for its name
        by_hand(f, "", "reinterpret_cast<Templated*>(lr_memory), attempt", "reinterpret_cast<Templated*>(lr_memory)->got == 400 + attempt");
    }
    // A class with one field, n, or none.
    Record* made(const char* name, const Scope* scope, QualType field_type, const std::vector<TemplateArg>& args) {
        Record& r = *c_.new_record();
        r.name = name;
        r.scope = scope;
        r.complete = true;
        r.is_template = !args.empty();
        r.template_args = args;
        if (field_type.type) add_field(r, "n", field_type);
        return &r;
    }
    Item& by_hand(const Function& f, const std::string& start, const std::string& call, const std::string& right) {
        Item& i = item(f);
        i.by_hand = (start.empty() ? "" : start + "\n        ") + "lr_arm(0);\n        SYMBOL(room, " + call + ");\n        lr_same(\"answer\", 1, lr_number(r.state, r.state_size) == lr_number_of(r.returned, r.state_size) && " + right + ");\n";
        i.judged = false;
        return i;
    }
    // Friends that only a class declares, which C++ finds by their arguments: as in bullet's btAlignedAllocator, and as in fmt (spdlog)
    // basic_string_view, uint128_fallback and bigint. Beside some of them is another that fits as well or nearly.
    void friends() {
        const QualType integer = c_.scalar(TypeKind::Int), truth = c_.scalar(TypeKind::Bool), letter = c_.scalar(TypeKind::Char), number = c_.scalar(TypeKind::UInt);
        made_ += "template <class T, unsigned N> struct Allocates {\n    int n;\n    friend bool operator==(const Allocates& a, const Allocates& b) { return a.n == b.n; }\n};\n"
                 "namespace text { inline namespace v1 {\ntemplate <class C> struct View {\n    int n;\n    friend bool operator<(View a, View b) { return a.n < b.n; }\n};\n"
                 "template <class T> char operator<(const T&, const T&) { return 'x'; }\n"
                 "struct Long {\n    unsigned n;\n    friend Long operator*(const Long& a, unsigned b) { return Long{a.n * b}; }\n    friend int compare(const Long& a, const Long& b) { return a.n < b.n ? -1 : a.n > b.n; }\n"
                 "    friend void reset(Long* a) { a->n = 9; }\n};\n"
                 "inline Long operator*(const Long& a, double) { return a; }\ntemplate <class T> char compare(const T&, const T&) { return 'x'; }\n} }\n"
                 "template <class D> struct Facade {\n    friend D operator+(int n, const D& d) { D r = d; r.n += n; return r; }\n};\nstruct Index : Facade<Index> {\n    int n;\n};\n"
                 "struct Holder {\n    struct Part { int n; };\n    friend int more_of(const Part& p, int more) { return p.n + more; }\n    int n;\n};\n"
                 "struct Dial {\n    enum Turn : int { Left, Right };\n    enum class Step : unsigned char { One };\n    friend int degrees(Turn t) { return static_cast<int>(t) + 7; }\n    friend int degrees(Step s) { return static_cast<int>(s) + 70; }\n    int n;\n};\n";
        Scope* const text = c_.new_scope();
        text->name = "text";
        Scope* const inside = c_.new_scope();
        inside->kind = ScopeKind::InlineNamespace;
        inside->name = "v1";
        inside->parent = text;
        TemplateArg type, size;
        type.type = letter;
        size.kind = TemplateArg::Integral;
        size.type = number;
        size.value = 16;
        const auto wrap = [&](const Record* r, const char* name, Operator op, QualType result, const std::vector<QualType>& params, const std::string& start, const std::string& call, const std::string& right) {
            Function& f = function(name, r->scope, FunctionKind::Free, result, params);
            f.op = op;
            f.friend_of = r;
            by_hand(f, start, call, right);
        };
        const auto constant = [&](const Record* r) { return QualType(c_.lvalue_ref(QualType(c_.record(r), QualConst))); };
        const Record* const aligned = made("Allocates", nullptr, integer, {type, size});
        const Record* const view = made("View", inside, integer, {type});
        const Record* const wide = made("Long", inside, number, {});
        wrap(aligned, "", Operator::EqualEqual, truth, {constant(aligned), constant(aligned)}, "Allocates<char, 16> a = {attempt}, b = {4};", "&a, &b", "lr_number(r.value, 1) == (attempt == 4)");
        wrap(view, "", Operator::Less, truth, {c_.record(view), c_.record(view)}, "text::View<char> a = {attempt}, b = {4};", "&a, &b", "lr_number(r.value, 1) == (attempt < 4)");
        const std::string numbers = "text::Long a = {static_cast<unsigned>(attempt)}, b = {4};";
        wrap(wide, "", Operator::Star, c_.record(wide), {constant(wide), number}, numbers, "&a, b.n", "lr_number(r.value, 4) == 4u * static_cast<unsigned>(attempt)");
        wrap(wide, "compare", Operator::None, integer, {constant(wide), constant(wide)}, numbers, "&a, &b", "static_cast<int>(lr_number(r.value, 4)) == (attempt < 4 ? -1 : attempt > 4)");
        wrap(wide, "reset", Operator::None, c_.scalar(TypeKind::Void), {c_.pointer(c_.record(wide))}, numbers, "&a", "a.n == 9 && b.n == 4");
        // Found through a class derived from the one that declares it (LLVM's iterator_facade_base), or inside it.
        Record* const index = made("Index", nullptr, integer, {});
        type.type = c_.record(index);
        Base facade;
        facade.record = made("Facade", nullptr, QualType(), {type});
        index->bases.push_back(facade);
        const Record* const holder = made("Holder", nullptr, integer, {});
        const Record* const piece = made("Part", c_.scope_of(holder), integer, {});
        wrap(facade.record, "", Operator::Plus, c_.record(index), {integer, constant(index)}, "Index a; a.n = attempt;", "3, &a", "lr_number(r.value, 4) == static_cast<unsigned>(attempt) + 3");
        wrap(holder, "more_of", Operator::None, integer, {constant(piece), integer}, "Holder::Part a = {attempt};", "&a, 3", "lr_number(r.value, 4) == static_cast<unsigned>(attempt) + 3");
        // By an enumeration inside it, as Qt's Q_ENUM declares them.
        const Record* const dial = made("Dial", nullptr, integer, {});
        for (const bool scoped : {false, true}) {
            Enum& e = *c_.new_enum();
            e.name = scoped ? "Step" : "Turn";
            e.scope = c_.scope_of(dial);
            e.scoped = scoped;
            e.underlying = scoped ? c_.scalar(TypeKind::UChar) : integer;
            wrap(dial, "degrees", Operator::None, integer, {c_.enumeration(&e)}, "", scoped ? "static_cast<unsigned char>(attempt)" : "attempt", std::string("lr_number(r.value, 4) == static_cast<unsigned>(attempt) + ") + (scoped ? "70" : "7"));
        }
    }
    // What each file that includes a header has for itself: OpenCV's operators, and templates and functions in unnamed namespaces.
    void of_each_file() {
        const QualType integer = c_.scalar(TypeKind::Int), truth = c_.scalar(TypeKind::Bool);
        made_ += "struct Spot { int n; };\nstatic inline bool operator==(const Spot& a, const Spot& b) { return a.n == b.n; }\n"
                 "template <class T> static T twice_of(T n) { return n * 2; }\n"
                 "namespace space { namespace { namespace deep { inline int more_than(int n) { return n + 3; } } } }\n";
        const QualType spot = c_.lvalue_ref(QualType(c_.record(made("Spot", nullptr, integer, {})), QualConst));
        Scope* const deep = c_.new_scope();
        deep->name = "deep";
        deep->parent = unnamed_;
        Function& same = function("", nullptr, FunctionKind::Free, truth, {spot, spot});
        same.op = Operator::EqualEqual;
        Function& twice = function("twice_of", nullptr, FunctionKind::Free, integer, {integer});
        twice.is_template = true;
        TemplateArg argument;
        argument.type = integer;
        twice.template_args.push_back(argument);
        twice.pattern = twice.type; // nothing here asks for its name
        Function& more = function("more_than", deep, FunctionKind::Free, integer, {integer});
        for (Function* f : {&same, &twice, &more}) f->symbol = Symbol::InEachFile;
        by_hand(same, "Spot a = {attempt}, b = {4};", "&a, &b", "lr_number(r.value, 1) == (attempt == 4)");
        by_hand(twice, "", "attempt", "lr_number(r.value, 4) == 2u * static_cast<unsigned>(attempt)");
        by_hand(more, "", "attempt", "lr_number(r.value, 4) == static_cast<unsigned>(attempt) + 3");
    }
    // Classes that nothing has needed yet. By value one of a template, which the call fills in (LLVM's reverse_iterator, fmt's named_arg);
    // by reference and pointer one that is only declared.
    void unfinished() {
        const QualType integer = c_.scalar(TypeKind::Int);
        made_ += "template <class T> struct Later { T n; };\nLater<int> later_of(int n);\nint of_later(Later<int> l);\nstruct Never;\n"
                 "inline int of_never(const Never& n, int more) { return static_cast<int>(reinterpret_cast<const unsigned char&>(n)) + more; }\n"
                 "inline Never& never_of(Never* p) { return *p; }\n";
        TemplateArg number;
        number.type = integer;
        const Record* const later = made("Later", nullptr, integer, {number});
        Record& never = *c_.new_record();
        never.name = "Never";
        const QualType whole = c_.record(later), part = c_.record(&never);
        const auto wrap = [&](const char* name, QualType result, const std::vector<QualType>& params, const std::string& start, const std::string& call, const std::string& right) {
            by_hand(function(name, nullptr, FunctionKind::Free, result, params), start, call, right);
        };
        // Defined behind the wrappers, so that these are the first to need the class.
        behind_ = "#ifndef LR_STATIC\nLater<int> later_of(int n) { return {n}; }\nint of_later(Later<int> l) { return l.n; }\n#endif\n";
        wrap("later_of", whole, {integer}, "", "attempt", "lr_number(r.value, 4) == static_cast<unsigned>(attempt)");
        wrap("of_later", integer, {whole}, "Later<int> l = {attempt};", "&l", "lr_number(r.value, 4) == static_cast<unsigned>(attempt)");
        const std::string byte = "unsigned char byte = static_cast<unsigned char>(attempt); Never* const never = reinterpret_cast<Never*>(&byte);";
        wrap("never_of", c_.lvalue_ref(part), {c_.pointer(part)}, byte, "never", "lr_number(r.value, sizeof(void*)) == reinterpret_cast<size_t>(never)");
        wrap("of_never", integer, {c_.lvalue_ref(QualType(part.type, QualConst)), integer}, byte, "never, 3", "lr_number(r.value, 4) == static_cast<unsigned>(attempt) + 3");
    }
    bool names_private_types() const {
        const Target& t = request_.real.target;
        return t.cxx_std >= 14 && (t.compiler != Compiler::Clang || t.compiler_major >= 8) && (t.compiler != Compiler::AppleClang || t.compiler_major >= 11);
    }
    // Types that only a class itself may name, in public functions: LLVM's iterators and yaml-cpp's proxy.
    void hidden_types() {
        if (!names_private_types()) return; // see refusals()
        const QualType integer = c_.scalar(TypeKind::Int), truth = c_.scalar(TypeKind::Bool);
        made_ += "template <class T> struct Keeper {\n    T n;\n    T get() const { return n; }\n};\n"
                 "template <bool (*F)(int)> struct Asks {\n    int n;\n    bool ask() const { return F(n); }\n};\n"
                 "class Locked {\n    struct Key { int n; };\n    template <class T> struct Item { T n; };\n    static bool odd(int n) { return n % 2 != 0; }\nprotected:\n    enum class Turn : int { Left, Right };\npublic:\n    int n;\n"
                 "    Key make(int more) const { return Key{n + more}; }\n    Item<Key> wrap(const Key& k) const { return Item<Key>{k}; }\n"
                 "    int open(const Key& k, Turn t) { return t == Turn::Right ? k.n + n : 0; }\n"
                 "    static Key key(int n) { return Key{n}; }\n    static Keeper<Key> keeper(int n) { return Keeper<Key>{Key{n}}; }\n    static Asks<&Locked::odd> asks(int n) { return Asks<&Locked::odd>{n}; }\n};\n";
        Record* const locked = made("Locked", nullptr, integer, {});
        locked->tag = Tag::Class;
        const Scope* const inside = c_.scope_of(locked);
        Record* const key = made("Key", inside, integer, {});
        key->access = Access::Private;
        TemplateArg argument;
        argument.type = c_.record(key);
        Record* const whole = made("Item", inside, c_.record(key), {argument});
        whole->access = Access::Private;
        const Record* const keeper = made("Keeper", nullptr, c_.record(key), {argument});
        Function& odd = function("odd", inside, FunctionKind::StaticMethod, truth, {integer});
        odd.access = Access::Private;
        TemplateArg address;
        address.kind = TemplateArg::FunctionAddress;
        address.function = &odd;
        address.type = c_.pointer(QualType(c_.function(*odd.type)));
        const Record* const asks = made("Asks", nullptr, integer, {address});
        Enum* const turn = c_.new_enum();
        turn->name = "Turn";
        turn->scope = inside;
        turn->access = Access::Protected;
        turn->scoped = true;
        turn->underlying = integer;
        const QualType constant = c_.lvalue_ref(QualType(c_.record(key), QualConst));
        const std::string start = "Locked l; l.n = attempt; const auto k = Locked::key(3); static_cast<void>(k);", sum = "lr_number(r.value, 4) == static_cast<unsigned>(attempt) + 3";
        by_hand(function("make", inside, FunctionKind::Method, c_.record(key), {integer}, QualConst), start, "&l, 3", sum);
        by_hand(function("wrap", inside, FunctionKind::Method, c_.record(whole), {constant}, QualConst), start, "&l, &k", "lr_number(r.value, 4) == 3");
        by_hand(function("open", inside, FunctionKind::Method, integer, {constant, c_.enumeration(turn)}), start, "&l, &k, 1", sum);
        by_hand(function("get", c_.scope_of(keeper), FunctionKind::Method, c_.record(key), {}, QualConst), "const auto k = Locked::keeper(attempt);", "&k", "lr_number(r.value, 4) == static_cast<unsigned>(attempt)");
        by_hand(function("ask", c_.scope_of(asks), FunctionKind::Method, truth, {}, QualConst), "const auto a = Locked::asks(attempt);", "&a", "lr_number(r.value, 1) == (attempt % 2 != 0)");
    }
    void made_class(bool is_explicit, const std::vector<std::vector<QualType>>& all, bool neighbours) {
        Record& r = *c_.new_record();
        r.name = "Made" + std::to_string(made_count_++);
        r.complete = r.has_other_ctors = true;
        r.dtor = Special::UserProvided;
        add_field(r, "id", c_.scalar(TypeKind::Int));
        std::vector<const Function*> made;
        made_ += "struct " + r.name + " {\n    int id;\n";
        for (const std::vector<QualType>& params : all) {
            Function& f = function("", c_.scope_of(&r), FunctionKind::Constructor, c_.scalar(TypeKind::Void), params);
            made.push_back(&f);
            std::string head, body;
            for (size_t i = 0; i < params.size(); ++i) {
                const std::string name = "p" + std::to_string(i);
                head += (i ? ", " : "") + spell(params[i]) + " " + name;
                body += " LrSee<" + spell(params[i]) + ">::in(lr_got, " + name + ");";
            }
            made_ += "    " + std::string(is_explicit ? "explicit " : "") + r.name + "(" + head + ") : id(1) { lr_enter(" + std::to_string(ids_[&f]) + ", this);" + body + " lr_point(); ++lr_live; }\n";
        }
        made_ += "    ~" + r.name + "() { --lr_live; }\n};\n";
        if (neighbours) item(*made[0], made[1]);
        for (const Function* f : neighbours ? std::vector<const Function*>() : made) item(*f);
    }

    void variables() {
        const QualType integer = c_.scalar(TypeKind::Int);
        const struct { const char* name; const Scope* scope; QualType type; bool is_thread_local; const char* text; Symbol symbol; } kVariables[] = {
            {"v_int", nullptr, integer, false, "int v_int = 1;\n", Symbol::InLibrary},
            {"v_const", space_, QualType(integer.type, QualConst), false, "namespace space { extern const int v_const; const int v_const = 2; }\n", Symbol::InLibrary},
            {"v_array", nullptr, c_.array(integer, 4), false, "int v_array[4];\n", Symbol::InLibrary},
            {"v_reference", nullptr, c_.lvalue_ref(integer), false, "int& v_reference = v_int;\n", Symbol::InLibrary},
            {"v_function", nullptr, types_[pointer_to_function()], false, "int (*v_function)(int) = lr_function0;\n", Symbol::InLibrary},
            {"v_owner", nullptr, c_.record(classes_[kOwner]), false, "Owner v_owner(LrSeed{3});\n", Symbol::InLibrary},
            {"v_thread", nullptr, integer, true, "thread_local int v_thread = 4;\n", Symbol::InLibrary},
            {"v_own", space_, QualType(c_.record(classes_[kOwner]), QualConst), false, "namespace space { const Owner v_own(LrSeed{5}); }\n", Symbol::InEachFile},
            {"v_unnamed", unnamed_, integer, false, "namespace space { namespace { int v_unnamed = 6; } }\n", Symbol::InEachFile},
        };
        for (const auto& v : kVariables) {
            Variable& made = *c_.new_variable();
            made.name = v.name;
            made.scope = v.scope;
            made.type = v.type;
            made.is_thread_local = v.is_thread_local;
            made.symbol = v.symbol;
            variables_ += v.text;
            items_.emplace_back();
            Item& i = items_.back();
            i.variable = &made;
            i.value = v.type.type->kind == TypeKind::LValueRef ? v.type : QualType(c_.lvalue_ref(v.type));
            const std::string name = std::string(v.scope ? "::space::" : "::") + v.name;
            i.by_hand = "lr_arm(0);\n        SYMBOL(room);\n        lr_judge(r, 0, nullptr, 0, live, sizeof(void*), lr_where(" + name +
                        "), [](void* at) { size_t n; memcpy(&n, at, sizeof n); return static_cast<unsigned long long>(n); });\n";
        }
    }
    size_t pointer_to_function() const {
        for (size_t i = 0; i < types_.size(); ++i)
            if (types_[i].type->kind == TypeKind::Pointer && types_[i].type->element.type->kind == TypeKind::FunctionProto) return i;
        return 0;
    }

    // Members of real classes, which the model only knows by their names: so no size of theirs is known.
    void standard_library() {
        Scope* std_scope = c_.new_scope();
        std_scope->name = "std";
        const QualType integer = c_.scalar(TypeKind::Int), letter = c_.scalar(TypeKind::Char);
        const auto arg = [](QualType t) { TemplateArg a; a.type = t; return a; };
        const auto record = [&](const char* name, const std::vector<TemplateArg>& args) {
            Record* r = c_.new_record();
            r->name = name;
            r->scope = std_scope;
            r->is_template = true;
            r->template_args = args;
            return r;
        };
        const auto of = [&](const char* name, QualType t) { return arg(c_.record(record(name, {arg(t)}))); };
        const Record* const string = record("basic_string", {arg(letter), of("char_traits", letter), of("allocator", letter)});
        const Record* const vector = record("vector", {arg(integer), of("allocator", integer)});
        const QualType size = c_.scalar(request_.real.facts.long_size == request_.real.facts.pointer_size ? TypeKind::ULong : TypeKind::ULongLong);
        const auto wrap = [&](const Record* r, const char* name, QualType result, const std::vector<QualType>& params, unsigned quals, const std::string& test) {
            Function& f = function(name, c_.scope_of(r), FunctionKind::Method, result, params, quals);
            Item& i = item(f);
            i.by_hand = test;
            i.judged = false;
        };
        const std::string is_value = "lr_number(r.state, r.state_size) == lr_number_of(r.returned, r.state_size)";
        const std::string number = "lr_number(r.value, sizeof(size_t))";
        const std::string failed = "lr_number(r.state, r.state_size) == lr_number_of(r.exception, r.state_size) && lr_number(r.text, sizeof(char*)) == reinterpret_cast<size_t>(lr_allocated) && lr_allocated && lr_number(r.length, sizeof(size_t)) == strlen(static_cast<const char*>(lr_allocated))";
        const std::string free_text = "        if (!lr_failures) one_free(reinterpret_cast<void*>(static_cast<size_t>(lr_number(r.text, sizeof(char*)))));\n";
        const auto test = [&](const std::string& start, const std::string& call, const std::string& right) {
            return start + "\n        lr_arm(0);\n        SYMBOL(room, " + call + ");\n        lr_same(\"answer\", 1, " + right + ");\n";
        };
        const std::string text = "std::string s(\"text\");", list = "std::vector<int> v(2, 7); int more = 9;";
        wrap(string, "size", size, {}, QualConst, test(text, "&s", is_value + " && " + number + " == 4"));
        wrap(string, "at", c_.lvalue_ref(letter), {size}, 0, test(text, "&s, static_cast<size_t>(attempt ? 40 : 1)", "attempt ? " + failed + " : " + is_value + " && " + number + " == lr_where(s[1])") + "        if (attempt)\n    " + free_text);
        wrap(string, "at", c_.lvalue_ref(QualType(letter.type, QualConst)), {size}, QualConst, test(text, "&s, static_cast<size_t>(2)", is_value + " && " + number + " == lr_where(s[2])"));
        wrap(vector, "push_back", c_.scalar(TypeKind::Void), {c_.lvalue_ref(QualType(integer.type, QualConst))}, 0, test(list, "&v, &more", is_value + " && v.size() == 3 && v[2] == 9"));
        wrap(vector, "push_back", c_.scalar(TypeKind::Void), {c_.rvalue_ref(integer)}, 0, test(list, "&v, &more", is_value + " && v.size() == 3 && v[2] == 9"));
        wrap(vector, "at", c_.lvalue_ref(integer), {size}, 0, test(list, "&v, static_cast<size_t>(1)", is_value + " && " + number + " == lr_where(v[1])"));
    }

    // ---- What has to be refused

    void refusals() {
        std::vector<std::pair<std::string, WrapperItem>> wrong;
        const QualType integer = c_.scalar(TypeKind::Int), none = c_.scalar(TypeKind::Void);
        const auto free_function = [&](const char* name) -> Function& { return function(name, nullptr, FunctionKind::Free, integer, {}); };
        const auto ask = [&](const char* what, const Function& f) { wrong.emplace_back(what, WrapperItem(&f)); };
        for (const Function* f : unmovable_) ask("a parameter that cannot be moved or copied", *f);
        Function& hidden = free_function("x");
        hidden.access = Access::Protected;
        ask("a protected function", hidden);
        Function& deleted = free_function("x");
        deleted.is_deleted = true;
        ask("a deleted function", deleted);
        Function& open = free_function("x");
        FunctionType type = *open.type;
        type.variadic = true;
        open.type = c_.function(type)->function;
        ask("a function with ...", open);
        ask("a function without a name", free_function(""));
        Record* const unnamed = c_.new_record();
        unnamed->name = "Unnamed";
        unnamed->complete = true;
        unnamed->scope = c_.new_scope();
        ask("a class in an unnamed namespace", function("x", nullptr, FunctionKind::Free, none, {c_.pointer(c_.record(unnamed))}));
        ask("a function of a class in an unnamed namespace", function("x", c_.scope_of(unnamed), FunctionKind::StaticMethod, none, {}));
        Function& mine = free_function("x");
        mine.symbol = Symbol::InEachFile;
        wrong.emplace_back("implementing a function that each file has", WrapperItem(&mine, nullptr, WrapperItem::Defines));
        Record* const local = c_.new_record();
        local->name = "Local";
        local->complete = true;
        Scope* const inside = c_.new_scope();
        inside->kind = ScopeKind::Function;
        inside->function = &hidden;
        local->scope = inside;
        ask("a class of a function", function("x", nullptr, FunctionKind::Free, none, {c_.pointer(c_.record(local))}));
        Record* const abstract = c_.new_record();
        abstract->name = "Abstract";
        abstract->complete = true;
        Function& pure = function("p", c_.scope_of(abstract), FunctionKind::Method, none, {});
        pure.is_virtual = pure.is_pure = true;
        abstract->methods.push_back(&pure);
        ask("a constructor of an abstract class", function("", c_.scope_of(abstract), FunctionKind::Constructor, none, {}));
        Record* const stuck = c_.new_record();
        stuck->name = "Stuck";
        stuck->complete = true;
        stuck->dtor = Special::Deleted;
        Record* const unknown = c_.new_record();
        unknown->name = "Unknown";
        ask("a class by value that is only declared", function("x", nullptr, FunctionKind::Free, none, {c_.record(unknown)}));
        ask("a result of a class that is only declared", function("x", nullptr, FunctionKind::Free, c_.record(unknown), {}));
        if (!names_private_types()) {
            Record* const secret = made("Secret", c_.scope_of(stuck), integer, {});
            secret->access = Access::Private;
            ask("a private type before C++14 or Clang 8", function("x", nullptr, FunctionKind::Free, none, {c_.pointer(c_.record(secret))}));
        }
        ask("a deleted destructor", function("", c_.scope_of(stuck), FunctionKind::Destructor, none, {}));
        const auto friendly = [&](const QualType& param) -> Function& {
            Function& f = function("x", nullptr, FunctionKind::Free, integer, {param});
            f.friend_of = stuck;
            return f;
        };
        ask("a friend that its arguments do not find", friendly(integer));
        Function& many = friendly(c_.lvalue_ref(c_.record(stuck)));
        many.is_template = true;
        ask("a template that is a friend", many);
        wrong.emplace_back("a friend to implement", WrapperItem(&friendly(c_.lvalue_ref(c_.record(stuck))), nullptr, WrapperItem::Defines));
        wrong.emplace_back("nothing", WrapperItem(static_cast<const Function*>(nullptr)));
        // The caller's own places, each of them wrong alone. An int as value.
        const Function& f = free_function("x");
        ResultLayout good = usual(4, 4);
        std::vector<ResultLayout> layouts(10, good);
        layouts[0].state_size = 3;
        layouts[1].exception_state = layouts[1].value_state;
        layouts[2].other_state = int64_t(1) << 32;
        layouts[3].value_offset = 6;
        layouts[4].value_offset = good.size;
        layouts[5].text_offset = good.state_offset;
        layouts[6].length_offset = good.text_offset + 4;
        layouts[7].align = 0;
        layouts[8].align = 2;
        layouts[9].size = good.length_offset;
        for (const ResultLayout& l : layouts) wrong.emplace_back("a result with a wrong place", WrapperItem(&f, &l));
        std::vector<WrapperItem> items(1, WrapperItem(&f, &good));
        for (const auto& one : wrong) items.push_back(one.second);
        items.push_back(WrapperItem(&f));
        const Result<Wrappers> all = write_wrappers(request_.abi, c_, "refused", {}, items);
        if (!all) return program_.is_wrong("wrappers: " + all.error().message);
        if (!all->items[0]) program_.is_wrong("a right result: " + all->items[0].error().message);
        for (size_t i = 0; i < wrong.size(); ++i)
            if (all->items[i + 1]) program_.is_wrong(wrong[i].first + ", which it wraps");
        if (all->items.back()) program_.is_wrong("the same function twice, which it wraps");
        if (write_wrappers(request_.abi, c_, "9", {}, {})) program_.is_wrong("a unit that is no identifier");
    }

    ResultLayout usual(uint64_t value_size, uint64_t value_align) const {
        ResultLayout l;
        l.align = std::max<uint64_t>(value_align, 8);
        l.value_offset = l.text_offset = l.align;
        l.length_offset = l.text_offset + 8;
        l.size = l.align + (std::max<uint64_t>(value_size, 16) + l.align - 1) / l.align * l.align;
        return l;
    }

    // ---- The program

    // Any places for a value of this size.
    ResultLayout drawn(uint64_t size, uint64_t align) {
        ResultLayout l;
        l.state_size = 1u << random_.below(4);
        l.value_state = random_.below(100);
        l.exception_state = l.value_state + 1 + random_.below(20);
        l.other_state = random_.chance(30) ? l.exception_state : -1 - static_cast<int64_t>(random_.below(100));
        l.align = std::max<uint64_t>(align, 8) << random_.below(2);
        const auto place = [&](uint64_t& next, uint64_t n, uint64_t to) {
            const uint64_t at = (next + to - 1) / to * to + to * random_.below(3);
            next = at + n;
            return at;
        };
        uint64_t room = 0, text = 0;
        const bool state_first = random_.chance(50);
        if (state_first) l.state_offset = place(room, l.state_size, l.state_size);
        text = room;
        l.value_offset = place(room, size, align);
        l.length_offset = place(text, 8, 1);
        l.text_offset = place(text, 8, 1);
        room = std::max(room, text);
        if (!state_first) l.state_offset = place(room, l.state_size, l.state_size);
        l.size = (room + l.align - 1) / l.align * l.align;
        return l;
    }

    static std::string layout_text(const ResultLayout& l) {
        std::string s = "{";
        for (uint64_t n : {l.size, l.state_offset, uint64_t(l.state_size), l.value_offset, l.text_offset, l.length_offset}) s += std::to_string(n) + ", ";
        return s + std::to_string(l.value_state) + ", " + std::to_string(l.exception_state) + ", " + std::to_string(l.other_state) + "}";
    }

    // A wrong answer on purpose: one part of a layout, alone.
    void mistake(ResultLayout& l) const {
        const std::string& m = request_.mistake;
        if (m == "result_state") ++l.state_offset;
        if (m == "result_value") ++l.value_offset;
        if (m == "result_text") ++l.text_offset;
        if (m == "result_length") ++l.length_offset;
        if (m == "result_size") l.size = l.state_offset;
        if (m == "states_swapped") std::swap(l.value_state, l.exception_state);
        if (m == "other_state") ++l.other_state;
    }

    void replace(std::string& text, const char* mistake, const std::string& from, const std::string& to) const {
        if (request_.mistake != mistake) return;
        for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
    }

    std::string body(const Function& f) const {
        const bool member = f.kind == FunctionKind::Method || f.kind == FunctionKind::Conversion;
        const FunctionType& t = *f.type;
        std::string s = "{ lr_enter(" + std::to_string(ids_.at(&f)) + ", " + (member ? "const_cast<const Host*>(this)" : "nullptr") + ");";
        for (size_t i = 0; i < t.params.size(); ++i) s += " LrSee<" + spell(t.params[i]) + ">::in(lr_got, p" + std::to_string(i) + ");";
        s += t.is_noexcept ? " lr_countdown = -1;" : " lr_point();"; // also for what the result does
        if (t.result.type->kind != TypeKind::Void) s += " return LrGive<" + spell(t.result) + ">::give(" + std::to_string(ids_.at(&f) % 90) + ");";
        return s + " }";
    }

    // declare() gives names only to classes, so the heads are written here.
    std::string head(const Function& f, bool in_class) const {
        const FunctionType& t = *f.type;
        std::string name = f.kind == FunctionKind::Literal ? "operator\"\"" + f.name : f.name;
        std::string s = f.is_template ? "template <class T0> " : "";
        if (f.extern_c) s += "extern \"C\" ";
        if (!in_class) s += "inline ";
        if (f.kind == FunctionKind::StaticMethod) s += "static ";
        if (f.is_virtual) s += "virtual ";
        if (f.kind == FunctionKind::Conversion) s += "operator " + spell(t.result) + "()";
        else {
            if (f.op != Operator::None) name = "operator" + std::string(operator_word(f.op));
            s += spell_head(t, name);
        }
        if (t.this_quals & QualConst) s += " const";
        if (t.this_quals & QualVolatile) s += " volatile";
        if (t.ref_qual != RefQual::None) s += t.ref_qual == RefQual::LValue ? " &" : " &&";
        if (t.is_noexcept) s += " noexcept";
        return s + " ";
    }
    static const char* operator_word(Operator op) {
        switch (op) {
        case Operator::Plus: return "+";
        case Operator::Less: return "<";
        case Operator::Greater: return ">";
        case Operator::Comma: return ",";
        case Operator::Call: return "()";
        case Operator::Subscript: return "[]";
        case Operator::PlusEqual: return "+=";
        default: return ">>";
        }
    }

    // One call for each attempt, by the C signature.
    std::string test(const Item& i, const Wrapper& w, const ResultLayout& layout) {
        const std::string& symbol = w.function->name;
        std::string s = "static void run_" + symbol + "() {\n    lr_what = \"" + symbol + "\";\n    static const LrResult r = " + layout_text(layout) +
                        ";\n    void* const room = lr_room + 128;\n    for (int attempt = 0; attempt < kTries; ++attempt) {\n        const int live = lr_live;\n        ";
        if (!i.by_hand.empty()) {
            std::string by_hand = i.by_hand;
            by_hand.replace(by_hand.find("SYMBOL"), 6, symbol);
            return s + "(void)live;\n        " + by_hand + "    }\n}\n";
        }
        const Function& f = *i.function;
        std::string held, args = "room", sum = "unsigned long long sum = 0;";
        const bool constructor = f.kind == FunctionKind::Constructor;
        const bool member = constructor || f.kind == FunctionKind::Method || f.kind == FunctionKind::Conversion;
        const std::string made = constructor ? "reinterpret_cast<" + f.scope->record->name + "*>(lr_memory)" : "&lr_host";
        if (member) args += ", " + made;
        for (size_t p = 0; p < f.type->params.size(); ++p) {
            const QualType type = f.type->params[p];
            const std::string n = std::to_string(p), spelled = spell(type);
            const QualType c_type = w.function->type->params[p + (member ? 2 : 1)];
            held += "LrHeld<LrBare<" + spelled + ">::type> a" + n + "(attempt + " + std::to_string(p * 3 + 1) + "); ";
            // An address, or the value, which for an enumeration is an integer.
            const bool address = is_reference(type) ||
                                 (c_type.type->kind == TypeKind::Pointer && type.type->kind != TypeKind::Pointer);
            args += address ? ", &a" + n + ".value" : ", static_cast<" + spell(c_type) + ">(a" + n + ".value)";
            sum += " LrSee<" + spelled + ">::in(sum, a" + n + ".value);";
        }
        const bool reference = i.value.type && is_reference(i.value);
        if (reference) s += "lr_kept<LrBare<" + spell(QualType(i.value.type)) + ">::type>(); "; // made now and not in the call
        else if (i.value.type) s += "const unsigned long long value = LrHeld<" + spell(QualType(i.value.type)) + ">(" + std::to_string(i.id % 90) + ").see(); ";
        s += held + "\n        const int before = lr_live; (void)live;\n        " + sum + "\n        lr_arm(attempt);\n        " + symbol + "(" + args + ");\n";
        if (constructor) s += "        if (!lr_thrown) " + made + "->~" + f.scope->record->name + "();\n";
        s += "        lr_judge(r, " + std::to_string(i.id) + ", " + (member ? made : "nullptr") + ", sum, before, ";
        if (!i.value.type) return s + "0, 0, [](void*) { return 0ull; });\n    }\n}\n";
        const std::string value = spell(QualType(i.value.type)); // without qualifiers of its own
        if (reference) {
            s += "sizeof(void*), lr_where(lr_kept<LrBare<" + value + ">::type>().value), [](void* at) { size_t n; memcpy(&n, at, sizeof n); return static_cast<unsigned long long>(n); });\n";
        } else {
            const std::string end = request_.mistake == "value_never_ended" ? "" : " typedef LrEnd<" + value + "> End; End::end(at);";
            s += "sizeof(" + value + "), value, [](void* at) { const unsigned long long n = lr_see_value(*static_cast<" + value + "*>(at));" + end + " return n; });\n";
        }
        return s + "    }\n}\n";
    }

    void write() {
        std::string host = "struct Host {\n    int number;\n";
        for (const Function* f : host_functions_) host += "    " + head(*f, true) + body(*f) + "\n";
        host += "};\nstatic Host lr_host;\n";
        std::string functions;
        for (const Function* f : free_functions_) functions += in_namespaces(f->scope, head(*f, false) + body(*f));

        std::vector<WrapperItem> asked[2];
        std::vector<ResultLayout> layouts(items_.size());
        for (size_t n = 0; n < items_.size(); ++n) {
            const Item& i = items_[n];
            const auto make = [&](const ResultLayout* l) {
                if (i.variable) return WrapperItem(i.variable, l);
                return WrapperItem(request_.mistake == "neighbour_wrapped" && i.neighbour ? i.neighbour : i.function, l, i.way);
            };
            asked[0].push_back(make(nullptr));
            SizeAlign size = {0, 1};
            if (i.value.type) {
                const Result<SizeAlign> known = layout_of(request_.session, is_reference(i.value) ? QualType(c_.pointer(c_.scalar(TypeKind::Void))) : i.value);
                if (known) size = *known; // else write_wrappers() says so as well
            }
            layouts[n] = drawn(size.size, size.align);
            asked[1].push_back(make(&layouts[n]));
        }

        std::string text, tests;
        std::vector<std::string> runs, signatures;
        const char* const units[] = {"one", "two"};
        for (int u = 0; u < 2; ++u) {
            const Result<Wrappers> all = write_wrappers(request_.session, c_, units[u], {"<cstddef>", "vector", "\"string\""}, asked[u]);
            if (!all) return program_.is_wrong("wrappers: " + all.error().message);
            text += with_headers(all->source);
            for (size_t n = 0; n < items_.size(); ++n) {
                program_.of_seed = items_[n].of_seed;
                Asking asking(program_, "a wrapper");
                if (request_.drops_group() && n % 4 == 1) {
                    asking.shared();
                    continue;
                }
                const Result<Wrapper>& w = all->items[n];
                if (!w) {
                    asking.declined(w.error());
                    continue;
                }
                ++program_.cases;
                const std::string& symbol = w->function->name;
                std::string params;
                Speller speller(SpellingPlace{"linkrule_text::", "LINKRULE_", false, request_.real.target.cxx_std >= 17, SpellingPlace::ByAlias}); // as the text has private types
                for (const QualType& p : w->function->type->params) params += (params.empty() ? "" : ", ") + speller.type(p);
                if (!speller.finish(params)) program_.is_wrong(symbol + ": a wrapper whose parameters have no spelling");
                signatures.push_back(asking.compare("    lr_equal(\"signature of " + symbol + "\", 1, LrSame<decltype(lr_params(&" + symbol + ")), LrList<" + params + ">*>::value);\n"));
                program_.plan_compiled(1);
                ResultLayout layout = w->result;
                mistake(layout);
                tests += test(items_[n], *w, layout);
                const Item& i = items_[n];
                const bool constructor = !i.by_hand.empty() && i.function && i.function->kind == FunctionKind::Constructor;
                runs.push_back(asking.compare("    run_" + symbol + "();\n", !i.judged ? 9 : constructor ? kComparisons + 9 : kComparisons));
            }
        }
        program_.of_seed = false;
        const std::string world = headers() + kWorld + world_ + made_ + functions + host + variables_;
        strict(world, text);
        wrong_models();

        replace(text, "no_catch_all", "catch (...) {", "catch (LrSeed) {");
        replace(text, "text_not_copied", "char* const text = what ? static_cast<char*>(::std::malloc(length + 1)) : nullptr;\n    if (text) ::std::memcpy(text, what, length + 1);", "char* const text = const_cast<char*>(what);\n    if (text) {}");
        for (size_t at; (at = text.find("::std::malloc")) != std::string::npos;) text.replace(at, 13, "::lr_malloc");
        program_.source = prelude() + world + text + "#ifndef LR_STATIC\n"
            "template <class T> struct LrEnd { static void end(void* at) { static_cast<T*>(at)->~T(); } };\n"
            "static unsigned long long lr_number_of(long long n, size_t size) { return static_cast<unsigned long long>(n) & (size == 8 ? ~0ull : (1ull << 8 * size) - 1); }\n#endif\n" + kDriver +
            behind_ + "#ifndef LR_STATIC\n" + tests + "#endif\n";
        std::vector<std::string> all = signatures;
        std::string first = "    std::set_terminate(lr_left_wrapper);\n    lr_catch_crashes(lr_crashed);\n";
        // In one function, but what only a program can do is left out where none runs.
        for (const std::string& run : runs) all.push_back("#ifndef LR_STATIC\n" + run + "#endif\n");
        program_.source += run_all(request_, all, "#ifndef LR_STATIC\n" + first + "#endif\n");
    }

    // Its own headers, where there are any.
    static std::string with_headers(const std::string& source) {
        const size_t end = source.find("#ifndef LINKRULE_EXPORT");
        return "#ifndef LR_STATIC\n" + source.substr(0, end) + "#endif\n" + source.substr(end);
    }

    // The text as a user compiles it, with all warnings. Those about the world are not meant: it is a header of the system.
    void strict(const std::string& world, const std::string& text) {
        program_.strict = std::string("#if defined(_MSC_VER) && !defined(__clang__)\n#pragma warning(push, 0)\n#else\n# 1 \"world.hpp\" 3\n#endif\n") + prelude() + world +
                          "#if defined(_MSC_VER) && !defined(__clang__)\n#pragma warning(pop)\n#else\n# 1 \"wrappers.cpp\"\n#endif\n" + text;
    }

    // Texts for a wrong idea of the library, which the compiler has to refuse, each beside the right one.
    void wrong_models() {
        const std::string world = "struct Pair { int a, b; explicit Pair(int n) : a(n), b(n) {} Pair(long n, int m) : a(m), b(static_cast<int>(n)) {} int f(int) const { return a; } friend int g(const Pair& p, int n) { return p.a + n; } };\ninline int f(int n) { return n; }\nextern int v;\n";
        const QualType integer = c_.scalar(TypeKind::Int);
        QualType friend_takes = integer, friend_gives = integer;
        const auto wrap = [&](unsigned fields, QualType param, QualType result, unsigned quals, QualType variable, const std::vector<QualType>& made) {
            Record& pair = *c_.new_record();
            pair.name = "Pair";
            pair.complete = true;
            for (unsigned i = 0; i < fields; ++i) {
                add_field(pair, std::string(1, static_cast<char>('a' + i)), integer);
            }
            Variable& v = *c_.new_variable();
            v.name = "v";
            v.type = variable;
            const Function& method = function("f", c_.scope_of(&pair), FunctionKind::Method, integer, {integer}, quals);
            const Function& free_function = function("f", nullptr, FunctionKind::Free, result, {param});
            const Function& constructor = function("", c_.scope_of(&pair), FunctionKind::Constructor, c_.scalar(TypeKind::Void), made);
            Function& only_friend = function("g", nullptr, FunctionKind::Free, friend_gives, {c_.lvalue_ref(QualType(c_.record(&pair), QualConst)), friend_takes});
            only_friend.friend_of = &pair;
            const Result<Wrappers> all = write_wrappers(request_.abi, c_, "model", {}, {&method, &free_function, &v, &constructor, &only_friend});
            if (!all || !std::all_of(all->items.begin(), all->items.end(), [](const Result<Wrapper>& w) { return static_cast<bool>(w); })) {
                program_.is_wrong("simple functions, which it does not wrap");
                return std::string();
            }
            return prelude() + headers() + world + with_headers(all->source);
        };
        const QualType wide = c_.scalar(TypeKind::LongLong), is_const(integer.type, QualConst);
        const std::vector<QualType> made(1, integer);
        const std::string right = wrap(2, integer, integer, QualConst, integer, made);
        for (const std::string& wrong : {wrap(3, integer, integer, QualConst, integer, made), wrap(2, wide, integer, QualConst, integer, made), wrap(2, integer, wide, QualConst, integer, made),
                                         wrap(2, integer, integer, 0, integer, made), wrap(2, integer, integer, QualConst, is_const, made), wrap(2, integer, integer, QualConst, wide, made),
                                         wrap(2, integer, integer, QualConst, integer, {wide}), wrap(2, integer, integer, QualConst, integer, {QualType(c_.scalar(TypeKind::Double))}),
                                         wrap(2, integer, integer, QualConst, integer, {integer, integer})})
            program_.refused.emplace_back(wrong, right);
        friend_takes = wide;
        program_.refused.emplace_back(wrap(2, integer, integer, QualConst, integer, made), right);
        friend_takes = integer, friend_gives = wide;
        program_.refused.emplace_back(wrap(2, integer, integer, QualConst, integer, made), right);
    }

    static std::string headers() {
        std::string text = kHeaders;
        return text.replace(text.find("INCLUDES"), 8, "#define _ALLOW_COMPILER_AND_STL_VERSION_MISMATCH // Microsoft's headers want the newest Clang\n#include <cstdlib>\n#include <cstring>\n#include <exception>\n#include <memory>\n#include <new>\n#include <string>\n#include <type_traits>\n#include <vector>\n") +
               "#ifdef LR_STATIC\nnamespace std {\ntemplate <class> struct char_traits;\ntemplate <class> struct allocator;\n"
               "template <class, class, class> struct basic_string { size_t size() const; char& at(size_t); const char& at(size_t) const; };\n"
               "template <class T, class> struct vector { void push_back(const T&); void push_back(T&&); T& at(size_t); };\n}\n#endif\n";
    }

    const Request& request_;
    Random random_;
    Context c_;
    Program program_;
    std::vector<QualType> types_;
    std::vector<const Record*> classes_;
    Record* const host_ = host();
    const Scope* const space_ = space();
    const Scope* const unnamed_ = unnamed();
    std::string world_, made_, behind_, variables_;
    std::vector<const Function*> free_functions_, host_functions_, unmovable_;
    std::map<const Function*, int> ids_;
    std::vector<Item> items_;
    unsigned names_ = 0, made_count_ = 0;

    Record* host() {
        Record* r = c_.new_record();
        r->name = "Host"; // not complete: what it has is only known at the end, and nobody asks for its size
        return r;
    }
    const Scope* space() {
        Scope* s = c_.new_scope();
        s->name = "space";
        return s;
    }
    const Scope* unnamed() {
        Scope* s = c_.new_scope();
        s->parent = space_;
        return s;
    }
};
} // namespace

Program check_wrappers(const Request& request) { return Wrapping(request).run(); }

} // namespace verify
