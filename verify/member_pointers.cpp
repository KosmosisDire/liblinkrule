// Pointers to members. One check compares the bytes of constants with the compiler's assembly; the other is a program in which
// C++ makes, converts, compares and uses the pointers that the library describes, and the other way round.
#include <algorithm>
#include <set>

#include "src/member_pointers.hpp"
#include "src/overriders.hpp" // Subobjects
#include "verify/check.hpp"
#include "verify/generate.hpp"
#include "verify/objects_runtime.hpp"

using namespace linkrule;

namespace verify {

namespace {
typedef MemberPointerField Field_;

// Everything here is about a pointer as bytes; only the functions in LrMember know its type.
const char* const kRunner = R"(
struct LrField { int kind, offset, size; long long null; }; // MemberPointerField
struct LrForm { int first, fields, virtual_field, way, last_step, skip_unless, shift; bool function; }; // MemberPointerLayout and MemberPointerUse
struct LrCase { long long from, add, vbptr, vbtable; };
struct LrConversion { int first, cases; }; // in lr_cases; first is -1 if the library refuses
struct LrMember {
    const char* what;
    int object; // in lr_objects
    int form, base_form; // of a pointer to a member of the object's class, and of the base that has the member
    int size, base_size;
    long long numbers[4], base_numbers[4]; // what the library puts into each; the address of a function is left out
    int thunk; // Microsoft, virtual: which of lr_thunks. Else -1
    LrConversion up, down;
    int comparisons; // in lr_check()
    int cpp_size, cpp_base_size;
    LrShape shape;
    void* (*said)(void*, void*);
    LrFinal last;      // of a function that returns a pointer; else -1
    void (*cpp_make)(void*);
    void (*cpp_up)(void*, const void*); // null if the compiler cannot compile it
    void (*cpp_down)(void*, const void*); // null if the member is the class's own
    void* (*cpp_direct)(void*); // the address of the field, or a call without any pointer to member
    void* (*cpp_use)(void*, const void*);
    void* (*cpp_use_in_base)(void*, const void*); // of the object, too, but with a pointer of the base
    void* (*cpp_base)(void*);
    bool (*cpp_same)(const void*, const void*);
    bool (*cpp_null)(const void*);
    void (*cpp_make_null)(void*);
    void (*cpp_make_base_null)(void*);
};
struct LrObject { const char* name; void (*make)(void*); };
extern const LrField lr_fields[];
extern const LrForm lr_forms[];
extern const LrCase lr_cases[];
extern const LrMember lr_members[];
extern const LrObject lr_objects[];

#ifdef _MSC_VER // our own function behind a pointer to a virtual one: it jumps to what the vtable has at a place
extern "C" __declspec(dllimport) int __stdcall VirtualProtect(void*, size_t, unsigned long, unsigned long*);
#ifdef _M_ARM64 // ldr x16, [x0]; ldr x16, [x16, #slot]; br x16
#define LR_THUNK(slot) {0xF9400010u, 0xF9400210u | ((slot) / 8) << 10, 0xD61F0200u, 0}
#else // mov rax, [rcx]; jmp [rax + slot]
#define LR_THUNK(slot) {0xFF018B48u, 0xA0u | static_cast<unsigned>(slot) << 8, static_cast<unsigned>(slot) >> 24 | 0xCCCCCC00u, 0xCCCCCCCCu}
#endif
extern unsigned lr_thunks[][4];
extern const int lr_lost_thunks; // Request::mistake: which one is taken instead where cl's own slot is lost
// Which slot such a function jumps to: it gets an object whose vtable has functions that say their number.
enum { LrPlaces = LR_PLACES };
template <int N> LR_NOINLINE long long lr_place_said(void*) { return N; }
template <int N> struct LrPlacesSaid {
    static void put(long long (**table)(void*)) { table[N - 1] = lr_place_said<N - 1>, LrPlacesSaid<N - 1>::put(table); }
};
template <> struct LrPlacesSaid<0> {
    static void put(long long (**)(void*)) {}
};
LR_NOINLINE static long long lr_place_of(const void* thunk) {
    static long long (*table[LrPlaces])(void*);
    if (!table[0]) LrPlacesSaid<LrPlaces>::put(table);
    void* object = table;
    long long (*function)(void*);
    memcpy(&function, &thunk, sizeof function);
    return function(&object);
}
#endif

static const char* const kLost = "the compiler converts this pointer so that it does not lead to the member";
static const char* lr_what_now = "";
static const char* lr_step_now = "";
static void lr_crashed(int) {
    printf("CRASH in %s, %s\n", lr_what_now, lr_step_now);
    _Exit(1);
}
enum { LrTold = 40 }; // so many mistakes are written down
// One comparison. The rest of its line says more, if it is false.
static bool lr_test(bool good, const char* how) {
    if (!lr_look(good) && lr_failures <= LrTold) printf("MISMATCH %s: %s\n", lr_what_now, how);
    return good;
}
enum { LrRoom = 32 }; // more than the largest pointer to member has
static void lr_garbage(unsigned char* p) {
    for (int i = 0; i < LrRoom; ++i) p[i] = static_cast<unsigned char>(0xA5 + i);
}
static long long lr_get(const LrForm& form, int field, const unsigned char* p) {
    const LrField& f = lr_fields[form.first + field];
    long long wide = 0;
    int narrow = 0;
    if (f.size == 8) memcpy(&wide, p + f.offset, 8);
    else memcpy(&narrow, p + f.offset, 4), wide = narrow;
    return wide;
}
static void lr_put(const LrForm& form, int field, unsigned char* p, long long n) {
    const LrField& f = lr_fields[form.first + field];
    const int narrow = static_cast<int>(n);
    if (f.size == 8) memcpy(p + f.offset, &n, 8);
    else memcpy(p + f.offset, &narrow, 4);
}
// All as the library says it.
static bool lr_fields_equal(const LrForm& form, const unsigned char* a, const unsigned char* b) {
    for (int i = 0; i < form.fields; ++i)
        if (lr_get(form, i, a) != lr_get(form, i, b)) return false;
    return true;
}
// Whether what the compiler made is what the library says (LR_SHIFT, see prelude()), but for the fields that are `unread`.
template <class Unread> static bool lr_agree(const LrForm& form, const unsigned char* cpp, const unsigned char* ours, const Unread& unread) {
    int read = 0;
    for (int i = 0; i < form.fields; ++i) read += !unread(i);
    const int wrong = lr_pick(LR_ALONE == LR_pointer_field, read);
    for (int i = 0, n = 0; i < form.fields; ++i)
        if (!unread(i) && lr_get(form, i, cpp) + (LR_SHIFT || n++ == wrong) != lr_get(form, i, ours)) return false;
    lr_unseen(wrong);
    return true;
}
static bool lr_as_said(const LrForm& form, const unsigned char* cpp, const unsigned char* ours) {
    return lr_agree(form, cpp, ours, [](int) { return false; });
}
// The same but for a number that nothing reads: where the vbtable pointer is, if no entry of the vbtable is needed.
static bool lr_alike(const LrForm& form, const unsigned char* a, const unsigned char* cpp) {
    return lr_agree(form, cpp, a, [&](int i) { return lr_fields[form.first + i].kind == 2 && lr_get(form, form.skip_unless, a) == 0; });
}
static bool lr_is_null(const LrForm& form, const unsigned char* p) {
    if (form.function) return lr_get(form, 0, p) == 0 && (form.virtual_field < 1 || !(lr_get(form, form.virtual_field, p) & 1));
    for (int i = 0; i < form.fields; ++i)
        if (lr_get(form, i, p) != lr_fields[form.first + i].null) return false;
    return true;
}
static bool lr_equal_pointers(const LrForm& form, const unsigned char* a, const unsigned char* b) {
    return (form.function && lr_is_null(form, a) && lr_is_null(form, b)) || lr_fields_equal(form, a, b);
}
static void lr_put_null(const LrForm& form, unsigned char* p) {
    lr_garbage(p);
    for (int i = 0; i < form.fields; ++i) lr_put(form, i, p, lr_fields[form.first + i].null);
}
// False if no case is for this pointer.
static bool lr_convert(const LrConversion& c, const LrForm& from, const LrForm& to, const unsigned char* p, unsigned char* out) {
    if (lr_is_null(from, p)) return lr_put_null(to, out), true;
    long long offset = 0, vbtable = 0, function = 0;
    for (int i = 0; i < from.fields; ++i) {
        const int kind = lr_fields[from.first + i].kind;
        if (kind == 0) function = lr_get(from, i, p);
        if (kind == 1) offset = lr_get(from, i, p);
        if (kind == 3) vbtable = lr_get(from, i, p);
    }
    for (const LrCase* one = lr_cases + c.first; one < lr_cases + c.first + c.cases; ++one) {
        if (one->from != vbtable) continue;
        lr_garbage(out);
        const long long numbers[] = {function, offset + one->add, one->vbptr, one->vbtable};
        for (int i = 0; i < to.fields; ++i) lr_put(to, i, out, numbers[lr_fields[to.first + i].kind]);
        return true;
    }
    return false;
}
static void* lr_reach(const LrForm& form, void* object, const unsigned char* p) {
    long long numbers[4] = {0, 0, 0, 0};
    for (int i = 0; i < form.fields; ++i) numbers[i] = lr_get(form, i, p) >> form.shift;
    const bool skips = form.skip_unless >= 0 && lr_get(form, form.skip_unless, p) == 0;
    return lr_walk(object, skips ? form.last_step : form.way, numbers);
}
LR_NOINLINE static void* lr_use(const LrMember& m, const LrForm& form, void* object, const unsigned char* p) {
    void* const at = lr_reach(form, object, p);
    if (!form.function) return at;
    void* function;
    long long place = lr_get(form, 0, p);
    memcpy(&function, p, sizeof function);
    if (form.virtual_field >= 0 && (lr_get(form, form.virtual_field, p) & 1)) {
        const char* table;
        memcpy(&table, at, sizeof table);
        memcpy(&function, table + place - (form.virtual_field == 0), sizeof function);
    }
    return lr_call(m.shape, function, at, m.said);
}

alignas(64) static unsigned char lr_place[LR_SIZE];
static void lr_print(const LrForm& form, const char* who, const unsigned char* p) {
    if (lr_failures > LrTold) return;
    printf("  %s:", who);
    for (int i = 0; i < form.fields; ++i) printf(" %lld", lr_get(form, i, p));
    printf("\n");
}
// Whether C++'s own pointer, which is not as the library says, is wrong: the library's way to use it does not lead to the member.
// Only believed of the compilers for Windows, whose conversions between classes with virtual bases forget something
// (docs/verification.md). That the library's leads there is looked at in the same run.
static bool lr_is_lost(const LrForm& form, void* object, const unsigned char* cpp, const unsigned char* ours) {
#ifdef _MSC_VER
    void* const wanted = lr_reach(form, object, ours);
    // cl can read the entry of the vbtable where no vbtable is, and following that ends anywhere, or in a crash.
    __try {
        return lr_reach(form, object, cpp) != wanted;
    } __except (1) {
        return true;
    }
#else
    (void)form, (void)object, (void)cpp, (void)ours;
    return false;
#endif
}
// The same as cl itself says: whether its own use of its own pointer does something else than its call without one.
static bool lr_disagrees(const LrMember& m, void* (*use)(void*, const void*), const unsigned char* cpp, const LrLog& wanted, void* result) {
#if defined(_MSC_VER) && !defined(__clang__)
    bool other = true;
    lr_log.count = 0;
    __try {
        void* const got = use(lr_place, cpp);
        other = !lr_same(wanted, lr_log) || (result && result != got);
    } __except (1) {
    }
    lr_objects[m.object].make(lr_place); // what ran may have been a destructor
    return other;
#else
    (void)m, (void)use, (void)cpp, (void)wanted, (void)result;
    return false;
#endif
}
// A function without a result leaves anything in its register.
static void lr_expect(const char* how, const LrLog& wanted, void* result, void* got) {
    if (!lr_test(lr_same(wanted, lr_log) && (!result || (result == got && LR_ALONE != LR_call_result)), how) && lr_failures <= LrTold) printf("  %d calls, not %d; the result or address %p, not %p\n", lr_log.count, wanted.count, got, result);
}

)" R"(// Calls the function without any pointer to member. True if that is the wrong slot of cl, and crashed there, or ran another
// function, which can be a destructor, or the right one with another `this`.
static bool lr_call_strays(const LrMember& m, void*& result) {
#if defined(_MSC_VER) && !defined(__clang__)
    if (m.last.asked >= 0) {
        __try {
            result = m.cpp_direct(lr_place);
        } __except (GetExceptionCode() == 0xC0000005 || GetExceptionCode() == 0xC000001D) { // memory, instruction
            return true;
        }
        return lr_misses(m.last, lr_log, lr_place);
    }
#endif
    result = m.cpp_direct(lr_place);
    return false;
}
static void lr_check(const LrMember& m) {
    const LrForm &form = lr_forms[m.form], &base_form = lr_forms[m.base_form];
    unsigned char base[LrRoom], cpp[LrRoom], ours[LrRoom], other[LrRoom], back[LrRoom];
    static LrLog wanted;
    lr_what_now = m.what;
    lr_step_now = "as C++ does it";
    lr_objects[m.object].make(lr_place);
    lr_log.count = 0;
    void* result = nullptr;
    const bool strayed = lr_call_strays(m, result);
    wanted = lr_log;
    if (strayed) lr_objects[m.object].make(lr_place); // what ran may have been a destructor
    void* const in_base = m.cpp_base(lr_place);

    // Made.
    lr_garbage(base);
    m.cpp_make(base);
    lr_garbage(other);
    for (int i = 0; i < base_form.fields; ++i) lr_put(base_form, i, other, m.base_numbers[i]);
    long long function = 0; // its address, or that of C++'s thunk
    if (base_form.function && base_form.virtual_field != 0 && !(base_form.virtual_field > 0 && (m.base_numbers[1] & 1))) function = lr_get(base_form, 0, base);
    if (base_form.virtual_field == 0 && !(m.base_numbers[0] & 1)) function = lr_get(base_form, 0, base);
    if (function) lr_put(base_form, 0, other, function);
    lr_garbage(ours);
    for (int i = 0; i < form.fields; ++i) lr_put(form, i, ours, m.numbers[i]);
    if (function) lr_put(form, 0, ours, function);

    bool slips = false;   // whether cl does that
    long long rights = 0; // the function for the right slot
#if defined(_MSC_VER) && !defined(__clang__)
    // cl can call the slot of another result, with a pointer to member and without (docs/verification.md, "The wrong slot of cl").
    // Only believed where the library's pointer gives what C++ makes of the result of the function that ran, and cl's own call does not.
    // That excuses what needs cl's call, and nothing else.
    void* right = wanted.count == 1 ? lr_right(m.last.asked, wanted.events[0].who) : nullptr;
    slips = strayed || (right && result != right);
    if (slips) {
        lr_step_now = "when the library's way uses its own pointer";
        if (m.thunk >= 0) { // cl's own calls that slot
            const void* const thunk = lr_thunks[m.thunk + (strayed ? lr_lost_thunks : 0)];
            memcpy(&function, &thunk, sizeof function);
            lr_put(form, 0, ours, function);
        }
        lr_log.count = 0;
        void* const got = lr_use(m, form, lr_place, ours);
        if (strayed) { // then this is the first call of the right one
            wanted = lr_log;
            right = lr_is_final(m.last, wanted, lr_place) ? lr_right(m.last.asked, m.last.who) : nullptr;
        }
        // Not one of the planned comparisons, but what makes the excuse good.
        if (!right || got != right || !lr_same(wanted, lr_log)) lr_test(false, "cl calls another slot, and the library's way does not run the right function");
        result = right;
        if (m.thunk >= 0) rights = function, function = lr_get(base_form, 0, base), lr_put(form, 0, ours, function);
    }
#endif
    lr_test(m.cpp_size + LR_SHIFT == m.size + (LR_ALONE == LR_size_beside_slip && slips) && m.cpp_base_size + LR_OFF(base_size) == m.base_size, "another size");
#ifdef _MSC_VER // the slot is not in the pointer, but in the function that it points to
    if (m.thunk >= 0) {
        const void* theirs;
        memcpy(&theirs, base, sizeof theirs);
        const long long place = lr_place_of(theirs), said = lr_place_of(lr_thunks[m.thunk]);
        if (slips && place != said) lr_leave("miscompiled", "cl calls the slot of another result", 1); // the library's is right, see above
        else if (!lr_test(place + LR_SHIFT == said, "another place in the virtual table") && lr_failures <= LrTold) printf("  C++: %lld\n  library: %lld\n", place, said);
    }
#endif
    if (!lr_test(lr_as_said(base_form, base, other), "another pointer to a member of its class")) lr_print(base_form, "C++", base), lr_print(base_form, "library", other);

    // Converted from the base, and used.
    if (m.cpp_up) {
        lr_step_now = "in C++'s conversion";
        lr_garbage(cpp);
        m.cpp_up(cpp, base);
        const bool lost = !lr_fields_equal(form, cpp, ours) && (lr_is_lost(form, lr_place, cpp, ours) || (!slips && lr_disagrees(m, m.cpp_use, cpp, wanted, result)));
        if (lost) lr_leave("miscompiled", kLost, 2);
        else {
            if (!lr_test(lr_as_said(form, cpp, ours), "another pointer to a member of the derived class")) lr_print(form, "C++", cpp), lr_print(form, "library", ours);
            lr_step_now = "when the library's way uses C++'s pointer";
            lr_log.count = 0;
            if (rights) lr_put(form, 0, cpp, rights); // cl's leads to the wrong slot
            void* const got = lr_use(m, form, lr_place, cpp);
            lr_expect("the library's way to use C++'s pointer", wanted, result, got);
        }
    }
    if (!lr_test(lr_convert(m.up, base_form, form, base, back) && lr_as_said(form, back, ours), "the library's conversion from the base"))
        lr_print(form, "converted", back), lr_print(form, "made", ours);
#ifdef _MSC_VER
    if (m.thunk >= 0) {
        const void* const thunk = lr_thunks[m.thunk];
        memcpy(&function, &thunk, sizeof function);
    }
#endif
    memcpy(other, ours, sizeof other);
    if (function) lr_put(form, 0, other, function);
    lr_step_now = "when C++ uses the library's pointer";
    lr_log.count = 0;
    void* const got = m.cpp_use(lr_place, other);
    lr_expect("C++ with the library's pointer", wanted, result, got);

    // Converted to the base again.
    if (m.down.first >= 0) {
        if (!lr_test(lr_convert(m.down, form, base_form, ours, back) && lr_alike(base_form, back, base), "the library's conversion to the base"))
            lr_print(base_form, "converted", back), lr_print(base_form, "made", base);
    }
    if (m.cpp_down) {
        lr_step_now = "in C++'s conversion to the base";
        lr_garbage(cpp);
        m.cpp_down(cpp, ours);
        if (!lr_fields_equal(base_form, cpp, back) && (lr_is_lost(base_form, in_base, cpp, back) || (!slips && lr_disagrees(m, m.cpp_use_in_base, cpp, wanted, result)))) lr_leave("miscompiled", kLost, 1);
        else if (!lr_test(lr_as_said(base_form, cpp, back), "C++ converts the library's pointer to the base in another way"))
            lr_print(base_form, "C++", cpp), lr_print(base_form, "library", back);
    }

    // Null, which stays null.
    lr_garbage(cpp);
    m.cpp_make_null(cpp);
    lr_put_null(form, other);
    if (!form.function && !lr_test(lr_as_said(form, cpp, other), "another null pointer")) lr_print(form, "C++", cpp), lr_print(form, "library", other);
    if (m.cpp_up) {
        lr_put_null(base_form, back);
        lr_garbage(cpp);
        m.cpp_up(cpp, back);
        if (!lr_test(lr_is_null(form, cpp) && m.cpp_null(cpp) + LR_SHIFT == 1, "a null pointer is none after C++'s conversion")) lr_print(form, "C++", cpp);
    }
    if (m.cpp_make_base_null) {
        lr_garbage(back);
        m.cpp_make_base_null(back);
        lr_test(lr_convert(m.up, base_form, form, back, other) && m.cpp_null(other) + LR_SHIFT == 1, "a null pointer is none after the library's conversion");
    }
    if (m.cpp_down) {
        lr_put_null(form, other);
        lr_garbage(back);
        m.cpp_down(back, other);
        lr_test(lr_is_null(base_form, back) + LR_SHIFT == 1, "a null pointer is none after C++'s conversion to the base");
    }

    // Compared: these two, and each with one number changed, in rooms with different padding. That is one comparison for all, and
    // one for all pairs: `odd` and `one` with `two` are where C++ and the library differ, the last ones.
    unsigned char all[2 + 4 * 4 * 2][LrRoom];
    int count = 0;
    for (int which = 0; which < 2; ++which) {
        unsigned char* const first = all[count++];
        if (which) lr_put_null(form, first);
        else memcpy(first, ours, LrRoom);
        for (int i = 0; i < form.fields; ++i)
            for (int change = 1; change < 9; change *= 2) {
                unsigned char* const next = all[count++];
                memset(next, count, LrRoom);
                for (int k = 0; k < form.fields; ++k) lr_put(form, k, next, lr_get(form, k, first) + (k == i ? change : 0));
            }
    }
    int nulls = 0, pairs = 0, odd = 0, one = 0, two = 0;
    for (int i = 0; i < count; ++i) {
        if (m.cpp_null(all[i]) + LR_SHIFT == lr_is_null(form, all[i])) ++nulls;
        else odd = i;
        for (int k = 0; k < count; ++k)
            if (m.cpp_same(all[i], all[k]) + LR_SHIFT == lr_equal_pointers(form, all[i], all[k])) ++pairs;
            else one = i, two = k;
    }
    const int wanted_count = 2 + 8 * form.fields;
    if (!lr_test(nulls == wanted_count, "whether a pointer is null")) lr_print(form, "this one", all[odd]);
    if (!lr_test(pairs == wanted_count * wanted_count, "whether two pointers are equal")) lr_print(form, "this one", all[one]), lr_print(form, "and this", all[two]);
}

// What C++ does with the pointers. P is `T Class::*`, Q the same of the base.
template <class P> P lr_load(const void* from) {
    P p;
    memcpy(&p, from, sizeof p);
    return p;
}
template <class P, class Q> LR_NOINLINE void lr_cast(void* to, const void* from) {
    Q q = lr_load<Q>(from); // two variables, neither with a first value to convert: cl has an internal error otherwise
    P p;
    p = (P)q;
    memcpy(to, &p, sizeof p);
}
template <class P> LR_NOINLINE void lr_make_null(void* to) {
    const P p = nullptr;
    memcpy(to, &p, sizeof p);
}
template <class P> LR_NOINLINE bool lr_cpp_same(const void* a, const void* b) { return lr_load<P>(a) == lr_load<P>(b); }
template <class P> LR_NOINLINE bool lr_cpp_null(const void* a) { return lr_load<P>(a) == nullptr; }
template <class R, class B> LR_NOINLINE void* lr_to_base(void* p) { return (B*)(R*)p; }
template <class T> void* lr_address(T& field) { return const_cast<char*>(&reinterpret_cast<const volatile char&>(field)); }
template <class P, class R, class B = R> LR_NOINLINE void* lr_use_data(void* object, const void* p) {
    const P pointer = lr_load<P>(p);
    return lr_address(((B*)(R*)object)->*pointer);
}
template <class R> LR_NOINLINE void lr_make(void* p) {
    memset(p, 0xCD, sizeof(R));
    new (LrPlace{p}) R;
}
)";

bool is_plain_object(const Abi& abi, const Record& r) {
    const Result<RecordTraits> t = record_traits(abi, r);
    return t && !t->abstract && t->default_ctor.state == RecordTraits::Member::Usable && t->dtor.state == RecordTraits::Member::Usable;
}

bool goes_through_virtual(const Record& r, const Record& base) {
    for (const Base& b : r.bases) {
        if (!Subobjects(*b.record).copies().count(&base)) continue;
        if (b.is_virtual || goes_through_virtual(*b.record, base)) return true;
    }
    return false;
}

// One member of a base of a class, or of the class itself, and what the library says of a pointer to it.
struct Member {
    const Record *of, *in;
    const Field* field;       // or null
    const Function* function; // or null
    const Type *type, *base_type; // the pointers' types
    MemberPointerLayout form, base_form;
    MemberPointerUse use, base_use;
    MemberPointerValue value, base_value;
    MemberPointerConversion up, down;
    bool has_down;
};

bool is_largest(const MemberPointerLayout& form) {
    return std::any_of(form.fields.begin(), form.fields.end(), [](const Field_& f) { return f.kind == Field_::VbptrOffset; });
}

// The classes and their members, with every answer; what is common to the two checks.
class Members {
public:
    Members(const Request& request, Program& program) : request_(request), program_(program), generator_(context_, request.real, request.seed) {
        generator_.every_inheritance();
        generator_.every_own_pointer(false);
        generator_.every_table_choice();
        generator_.every_small_table();
        generator_.every_small_hierarchy();
        Features features;
        features.bases = features.overriding = true;
        generator_.random_records(request.count * 2, features);
        generator_.every_moved_base();
        generator_.tell(request, program);
        const bool microsoft = request.real.facts.cxx_abi == CxxAbi::Microsoft;
        unsigned made[2] = {}; // the classes of the seed do not change the turn of the others
        for (const Record* r : generator_.records()) {
            // Nothing was asked about it yet but whether it is C++, which does not change.
            if (microsoft && r->complete && r->member_pointers_needed == MemberPointersNeeded::AfterClass) {
                Record& mine = *const_cast<Record*>(r);
                depends_ = size_where(mine, MemberPointersNeeded::InsideClass) != size_where(mine, MemberPointersNeeded::AfterClass);
                const unsigned turn = made[generator_.of_seed(*r)]++ % 5;
                if (turn == 2) mine.member_pointers_needed = MemberPointersNeeded::BeforeClass;
                if (turn == 4 || (turn == 0 && depends_)) mine.member_pointers_needed = MemberPointersNeeded::InsideClass;
            }
            Function* plain = context_.new_function();
            FunctionType type;
            type.result = context_.scalar(TypeKind::Void);
            plain->type = context_.function(type)->function;
            plain->scope = context_.scope_of(r);
            plain->kind = FunctionKind::Method;
            plain->is_inline = true;
            plain->name = "lr_plain";
            plain_[r] = plain;
        }
    }

    const Generator& generator() const { return generator_; }
    const Function& plain(const Record& r) const { return *plain_.at(&r); }

    // The definition of a class with one more function, which is not virtual.
    std::string define(const Record& r, const std::string& body, const BodyOf& others) const {
        std::string text = verify::define(r, others);
        const std::string start = "struct LrProbe;\n";
        if (r.complete) text.insert(text.find(start) + start.size(), "    void lr_plain() " + body + "\n");
        return text;
    }

    // Every member that a pointer to a member of `r` can point to.
    std::vector<Member> of(const Record& r) {
        std::vector<Member> out;
        const std::map<const Record*, unsigned> times = Subobjects(r).copies();
        std::vector<const Record*> bases;
        for (const Subobjects::Node& n : Subobjects(r).nodes) // in this order, or a seed would not give the same program
            if (std::find(bases.begin(), bases.end(), n.record) == bases.end()) bases.push_back(n.record);
        for (const Record* in : bases) {
            const Result<RecordLayout> layout = record_layout(request_.real, *in);
            if (!layout) {
                Asking(program_, "the members of " + in->name).declined(layout.error());
                continue;
            }
            if (times.at(in) > 1) {
                Asking(program_, "the members of " + in->name).skipped(kTwice);
                refused(member_pointer_to(request_.session, pointer(r, *in, plain(*in)), plain(*in)), r, *in, "a base that is there twice");
                continue;
            }
            for (size_t i = 0; i < in->fields.size(); ++i) {
                const Field& f = in->fields[i];
                const TypeKind kind = f.type.type->kind;
                if (f.is_bitfield || f.name.empty() || kind == TypeKind::LValueRef || kind == TypeKind::RValueRef || (kind == TypeKind::Array && f.type.type->unsized)) {
                    Asking(program_, "a field of " + in->name).skipped("C++ has no pointer to a bit-field, a reference or a field without a size or name");
                    continue;
                }
                add(out, r, *in, &f, nullptr, layout->field_bit_offsets[i] / 8);
            }
            add(out, r, *in, nullptr, &plain(*in), 0);
            ask_wrong(r, *in, *layout);
            for (const Function* f : in->methods)
                if (f->kind == FunctionKind::Method && f->is_virtual) {
                    if (request_.drops_group()) continue; // a mistake
                    if (f->is_deleted) Asking(program_, f->name).skipped("nothing can point to a deleted function");
                    else add(out, r, *in, nullptr, f, 0);
                }
        }
        return out;
    }

private:
    const Request& request_;
    Program& program_;
    Context context_;
    Generator generator_;
    std::map<const Record*, const Function*> plain_;
    bool depends_ = false; // whether it matters for the last class where the size is needed first

    uint64_t size_where(Record& r, MemberPointersNeeded where) {
        FunctionType type;
        type.result = context_.scalar(TypeKind::Void);
        r.member_pointers_needed = where;
        const Result<SizeAlign> size = layout_of(request_.abi, context_.member_pointer(&r, context_.function(type)));
        return size ? size->size : 0;
    }

    const Type* pointer(const Record& of, const Record&, const Function& f) { return context_.member_pointer(&of, context_.function(*f.type)); }

    template <class T> void refused(const Result<T>& answer, const Record& r, const Record& in, const std::string& what) {
        if (!answer && (answer.error().code == Errc::InvalidInput || answer.error().code == Errc::Unsupported)) return;
        program_.is_wrong("a pointer to a member of " + r.name + " from " + in.name + ", " + what + ": " + (answer ? "answered" : answer.error().message));
    }
    template <class T> bool keep(const Result<T>& answer, T& to, const Member& m) {
        if (answer) return to = *answer, true;
        Asking(program_, "a pointer to a member of " + m.of->name + " in " + m.in->name).declined(answer.error());
        return false;
    }

    void add(std::vector<Member>& out, const Record& r, const Record& in, const Field* field, const Function* f, uint64_t offset) {
        Member m;
        m.of = &r, m.in = &in, m.field = field, m.function = f;
        const bool through_virtual = &r != &in && goes_through_virtual(r, in);
        const QualType to = field ? field->type : QualType(context_.function(*f->type));
        m.type = context_.member_pointer(&r, to);
        m.base_type = context_.member_pointer(&in, to);
        const Session& session = request_.session;
        const Result<MemberPointerValue> value = f ? member_pointer_to(session, m.type, *f) : member_pointer_to(session, m.type, in, offset);
        if (through_virtual) { // no C++, though cl allows the one from the base
            Asking(program_, "a member of " + in.name).skipped("C++ has no pointer to a member of a virtual base");
            refused(value, r, in, "a virtual base");
            refused(member_pointer_conversion(session, m.base_type, m.type), r, in, "a virtual base");
            return refused(member_pointer_conversion(session, m.type, m.base_type), r, in, "back to a virtual base");
        }
        if (!keep(value, m.value, m) || !keep(f ? member_pointer_to(session, m.base_type, *f) : member_pointer_to(session, m.base_type, in, offset), m.base_value, m) ||
            !keep(member_pointer_layout(session, m.type), m.form, m) || !keep(member_pointer_layout(session, m.base_type), m.base_form, m) ||
            !keep(member_pointer_use(session, m.type), m.use, m) || !keep(member_pointer_use(session, m.base_type), m.base_use, m))
            return;
        m.has_down = &r != &in;
        if (&r != &in) {
            if (!keep(member_pointer_conversion(session, m.base_type, m.type), m.up, m)) return;
            if (!keep(member_pointer_conversion(session, m.type, m.base_type), m.down, m)) return;
        }
        spoil(m);
        out.push_back(m);
    }

    // What no pointer to member of C++ is.
    void ask_wrong(const Record& r, const Record& in, const RecordLayout& layout) {
        const Session& session = request_.session;
        const Type* number = context_.member_pointer(&in, context_.scalar(TypeKind::Int));
        std::vector<const Record*> virtuals;
        for (size_t i = 0; i < in.bases.size(); ++i)
            if (in.bases[i].is_virtual && !in.bases[i].record->fields.empty())
                refused(member_pointer_to(session, number, in, layout.base_offsets[i] + record_layout(request_.real, *in.bases[i].record)->field_bit_offsets[0] / 8), r, in, "the place of a virtual base");
        if (&r != &in) refused(member_pointer_to(session, pointer(in, r, plain(r)), plain(r)), in, r, "a derived class");
        FunctionType other;
        other.result = context_.scalar(TypeKind::Int);
        refused(member_pointer_to(session, context_.member_pointer(&in, context_.function(other)), plain(in)), in, in, "a function of another type");
    }

    // Request::mistake: an answer that no fact leads to is wrong.
    void spoil(Member& m) const {
        const std::string& mistake = request_.mistake;
        const auto change = [](const MemberPointerLayout& form, MemberPointerValue& v, Field_::Kind kind, int64_t by) {
            for (size_t i = 0; i < form.fields.size(); ++i)
                if (form.fields[i].kind == kind && (kind == Field_::Offset || v.numbers[i])) v.numbers[i] += by;
        };
        if (mistake == "member_offset") change(m.form, m.value, Field_::Offset, 8);
        if (mistake == "member_slot") change(m.form, m.value, Field_::Function, 8), m.value.thunk.offset += 8;
        if (mistake == "member_vbtable") change(m.form, m.value, Field_::VbtableOffset, 4);
        if (mistake == "member_conversion")
            for (MemberPointerConversion* c : {&m.up, &m.down})
                for (MemberPointerConversion::Case& one : c->cases) one.add += 8;
        if (mistake == "member_null" && m.field)
            for (Field_& f : m.form.fields) f.null = f.null ? 0 : -1;
    }
};

std::string text(const std::vector<int64_t>& numbers) {
    std::string s;
    for (int64_t n : numbers) s += (s.empty() ? "" : ", ") + std::to_string(n);
    return "{" + s + "}";
}

// Writes the program's data.
class Rows {
public:
    Rows(const Request& request, Program& program)
        : cl_(request.real.target.compiler == Compiler::Msvc), loses_(request.mistake == "lost_slot"), compare_classes_(request.real.facts.overriders_compare_classes), program_(program) {
        ways_.add(PointerWay());
    }

    int id(const Function& f) {
        const auto known = ids_.insert(std::make_pair(&f, static_cast<int>(ids_.size())));
        if (known.second) results_.add(known.first->second, f);
        return known.first->second;
    }

    void add(const Record& r, const std::vector<Member>& members) {
        if (members.empty()) return;
        for (const Member& m : members) add(m);
        objects_ += "    {\"" + r.name + "\", lr_make<" + r.name + ">},\n";
        ++objects_count_;
    }
    unsigned count() const { return count_; }
    // lr_place_of() only has so many functions for the slots of a table.
    bool is_slot_too_far() const {
        return std::any_of(slots_.begin(), slots_.end(), [](int64_t slot) { return slot < 0 || slot / 8 >= kPlaces; });
    }

    std::string finish(const Request& request, const std::string& classes) const {
        const auto table = [](const std::string& type, const std::string& name, const std::string& rows, const std::string& last) {
            return "const " + type + " " + name + "[] = {\n" + rows + "    " + last + "};\n";
        };
        std::string thunks;
        for (int64_t slot : slots_) thunks += "    LR_THUNK(" + std::to_string(slot) + "),\n";
        for (int64_t slot : slots_) thunks += loses_ ? "    LR_THUNK(" + std::to_string(slot ? slot - 8 : 0) + "),\n" : "";
        return prelude() + "#define LR_SIZE 65536\n#define LR_PLACES " + std::to_string(kPlaces) + "\n" + kObjects + kRunner + classes + code_ + ways_.table() + results_.table() + table("LrField", "lr_fields", fields_, "{}") +
               table("LrForm", "lr_forms", forms_text_, "{}") + table("LrCase", "lr_cases", cases_, "{}") + table("LrObject", "lr_objects", objects_, "{}") +
               table("LrMember", "lr_members", members_, "{}") +
               "#ifdef _MSC_VER\nunsigned lr_thunks[][4] = {\n" + thunks + "    LR_THUNK(0)};\nconst int lr_lost_thunks = " + std::to_string(loses_ ? slots_.size() : 0) + ";\n#endif\n" +
               run_all(request, runs_, "    lr_catch_crashes(lr_crashed);\n#ifdef _MSC_VER\n    unsigned long before;\n    if (!VirtualProtect(lr_thunks, sizeof lr_thunks, 0x40, &before)) return 2; // to be read, written and run\n#endif\n");
    }

private:
    static const int kPlaces = 256;
    const bool cl_, loses_, compare_classes_;
    Program& program_;
    std::vector<std::string> runs_; // one for each member
    Ways ways_;
    Results results_;
    std::map<const Function*, int> ids_;
    std::map<std::string, int> forms_;
    std::vector<int64_t> slots_;
    unsigned count_ = 0;
    int objects_count_ = 0, fields_count_ = 0, cases_count_ = 0;
    std::string code_, fields_, forms_text_, cases_, objects_, members_;

    int form(const MemberPointerLayout& f, const MemberPointerUse& use, bool function) {
        std::string rows;
        for (const Field_& one : f.fields)
            rows += "    {" + std::to_string(static_cast<int>(one.kind)) + ", " + std::to_string(one.offset) + ", " + std::to_string(one.size) + ", " + std::to_string(one.null) + "},\n";
        const int way = ways_.add(use.way), last = ways_.add(use.way.empty() ? use.way : PointerWay(1, use.way.back()));
        const std::string rest = std::to_string(use.virtual_field) + ", " + std::to_string(way) + ", " + std::to_string(last) + ", " + std::to_string(use.skip_unless) + ", " + std::to_string(use.shift) + (function ? ", true" : ", false");
        const auto known = forms_.insert(std::make_pair(rows + rest, static_cast<int>(forms_.size())));
        if (known.second) {
            forms_text_ += "    {" + std::to_string(fields_count_) + ", " + std::to_string(f.fields.size()) + ", " + rest + "},\n";
            fields_ += rows;
            fields_count_ += static_cast<int>(f.fields.size());
        }
        return known.first->second;
    }
    std::string conversion(const MemberPointerConversion& c) {
        for (const MemberPointerConversion::Case& one : c.cases)
            cases_ += "    {" + std::to_string(one.from_vbtable_offset) + ", " + std::to_string(one.add) + ", " + std::to_string(one.vbptr_offset) + ", " + std::to_string(one.vbtable_offset) + "},\n";
        const int first = cases_count_, count = static_cast<int>(c.cases.size());
        cases_count_ += count;
        return "{" + std::to_string(count ? first : -1) + ", " + std::to_string(count) + "}";
    }

    void add(const Member& m) {
        const std::string number = std::to_string(count_), probe = "LrProbe<" + number + ">", r = m.of->name, b = m.in->name;
        const std::string name = m.field ? m.field->name : m.function->name, self = "((" + r + "*)o)", in = "((" + b + "*)" + self + ")";
        const std::string p = "LrP" + number, q = "LrQ" + number;
        std::string direct, use, use_in_base, shape = "LrPlain", said = "nullptr", last = "{-1, -1, nullptr}";
        if (m.field) {
            direct = "return lr_address(" + in + "->" + b + "::" + name + ");";
            use = "lr_use_data<" + p + ", " + r + ">";
            use_in_base = "lr_use_data<" + q + ", " + r + ", " + b + ">";
        } else {
            const FunctionType& type = *m.function->type;
            const bool returns = type.result.type->kind == TypeKind::Pointer;
            const std::string value = type.result.type->kind == TypeKind::Record ? spell(type.result) : "";
            if (returns && m.function->is_virtual) {
                const Subobjects all(*m.of);
                size_t at = 0;
                while (all.nodes[at].record != m.in) ++at; // it is there once
                last = final_of(all, at, *m.function, compare_classes_, [this](const Function& f) { return id(f); },
                                [&](const Record& to) { return "lr_to_base<" + r + ", " + to.name + ">"; });
            }
            const std::string args = !value.empty() ? "(lr_value<" + value + ">())" : type.params.empty() ? "()" : "((" + spell(type.params[0]) + ")7)";
            const auto call = [&](const std::string& what) {
                return !value.empty() ? "return lr_sum(" + what + args + ");" : returns ? "return (void*)" + what + args + ";" : what + args + "; return nullptr;";
            };
            direct = call(in + "->" + name);
            use = probe + "::use";
            use_in_base = probe + "::use_in_base";
            if (!value.empty()) shape = "LrValue", said = "lr_said<" + value + ">";
            else if (!type.params.empty()) shape = "LrNumber";
            code_ += "typedef " + spell(m.type) + " " + p + ";\ntypedef " + spell(m.base_type) + " " + q + ";\n";
            code_ += "namespace { template <> struct " + probe + " {\n    LR_NOINLINE static void* use(void* o, const void* from) { const " + p + " p = lr_load<" + p + ">(from); " + call("(" + self + "->*p)") + " }\n"
                     "    LR_NOINLINE static void* use_in_base(void* o, const void* from) { const " + q + " p = lr_load<" + q + ">(from); " + call("(" + in + "->*p)") + " }\n";
        }
        if (m.field)
            code_ += "typedef " + spell(m.type) + " " + p + ";\ntypedef " + spell(m.base_type) + " " + q + ";\nnamespace { template <> struct " + probe + " {\n";
        code_ += "    LR_NOINLINE static void make(void* to) { const " + q + " p = (" + q + ")&" + b + "::" + name + "; memcpy(to, &p, sizeof p); }\n"
                 "    LR_NOINLINE static void* direct(void* o) { " + direct + " }\n}; }\n";
        int thunk = -1;
        if (m.value.thunk.function) {
            const auto at = std::find(slots_.begin(), slots_.end(), m.value.thunk.offset);
            thunk = static_cast<int>(at - slots_.begin());
            if (at == slots_.end()) slots_.push_back(m.value.thunk.offset);
        }
        const SizeAlign size = size_of_member_pointer(m.form.fields), base_size = size_of_member_pointer(m.base_form.fields);
        code_ += "static_assert(sizeof(" + p + ") == " + std::to_string(size.size) + " && sizeof(" + q + ") == " + std::to_string(base_size.size) + ", \"MISMATCH the size of a pointer to member\");\n";
        const bool itself = m.of == m.in;
        MemberPointerConversion same;
        std::set<int64_t> entries = {0}; // of the vbtable that a pointer of this class can have
        for (const MemberPointerConversion::Case& c : m.up.cases) entries.insert(c.vbtable_offset);
        if (itself) {
            for (size_t i = 0; i < m.form.fields.size(); ++i)
                if (m.form.fields[i].kind == Field_::VbtableOffset) entries.insert(m.value.numbers[i]);
            int64_t vbptr = 0;
            for (size_t i = 0; i < m.form.fields.size(); ++i)
                if (m.form.fields[i].kind == Field_::VbptrOffset) vbptr = m.value.numbers[i];
            for (int64_t e : entries) same.cases.push_back(MemberPointerConversion::Case{e, 0, e ? vbptr : 0, e});
        }
        // cl has an internal error at conversions from the largest form of a class without virtual bases to one that has some: at all
        // if that one has its own form, else at some.
        const bool broken = cl_ && is_largest(m.base_form) && has_virtual_bases(*m.of) && !has_virtual_bases(*m.in) && !(m.function && is_largest(m.form));
        // As many as lr_check() makes: the size, the pointer, the library's conversion from the base, the use, and the two of all
        // changed ones; then those that only some have.
        Asking asking(program_, "a pointer to " + name);
        const unsigned comparisons = 6 + (thunk >= 0) + (m.field != nullptr) + (broken ? 1 : 4) + (m.has_down ? 2 : 0) + (m.down.cases.empty() ? 0 : 1);
        asking.compare("", comparisons);
        if (broken) asking.miscompiled("cl stops with an internal error at this conversion", 3); // both of the pointer it makes, and its null
        runs_.push_back("    lr_check(lr_members[" + number + "]);\n");
        const std::string cast = broken ? "nullptr" : "lr_cast<" + p + ", " + q + ">", back = m.has_down ? "lr_cast<" + q + ", " + p + ">" : "nullptr";
        members_ += "    {\"" + r + ", " + name + " of " + b + "\", " + std::to_string(objects_count_) + ", " + std::to_string(form(m.form, m.use, !m.field)) + ", " + std::to_string(form(m.base_form, m.base_use, !m.field)) + ", " +
                    std::to_string(size.size) + ", " + std::to_string(base_size.size) + ", " + text(m.value.numbers) + ", " + text(m.base_value.numbers) + ", " + std::to_string(thunk) + ", " +
                    conversion(itself ? same : m.up) + ", " + conversion(m.down) + ", " + std::to_string(comparisons) + ", static_cast<int>(sizeof(" + p + ")), static_cast<int>(sizeof(" + q + ")), " + shape + ", " + said + ", " + last + ", " + probe + "::make, " + cast + ", " + back + ", " + probe + "::direct, " + use + ", " + use_in_base + ", lr_to_base<" + r + ", " + b + ">, lr_cpp_same<" + p +
                    ">, lr_cpp_null<" + p + ">, lr_make_null<" + p + ">, lr_make_null<" + q + ">},\n";
        ++count_;
    }
};
} // namespace

Program check_member_pointers(const Request& request) {
    Program program;
    Members members(request, program);
    Rows rows(request, program);
    std::string classes;
    for (const Enum* e : members.generator().enums()) classes += define(*e);
    size_t question = 0;
    for (const Record* r : members.generator().records()) {
        classes += members.define(*r, "{ lr_note(" + std::to_string(rows.id(members.plain(*r))) + ", this); }",
                                  [&](const Function& f) { return f.scope ? noting_body(rows.id(f), f) : std::string(); });
        if (!r->complete) continue;
        program.of_seed = members.generator().of_seed(*r);
        const char* const why = has_broken_tables(request.real, *r) ? kBrokenTables : !is_plain_object(request.real, *r) ? "no object can be made of this class" : nullptr;
        if (why && request.part == 0) Asking(program, r->name).skipped(why); // once for all parts
        if (why || !request.asks(question++)) continue;
        rows.add(*r, members.of(*r));
    }
    program.cases = rows.count();
    if (rows.is_slot_too_far()) program.is_wrong("a virtual function, or its class has more of them than this check has places for");
    program.source = rows.finish(request, classes);
    return program;
}

namespace {
// Whether the pointer goes through the vbtable and then adds something.
bool in_virtual_base(const Member& m) {
    int64_t entry = 0, offset = 0;
    for (size_t i = 0; i < m.base_form.fields.size(); ++i) {
        if (m.base_form.fields[i].kind == Field_::VbtableOffset) entry = m.base_value.numbers[i];
        if (m.base_form.fields[i].kind == Field_::Offset) offset = m.base_value.numbers[i];
    }
    return entry && offset;
}
} // namespace

// The constants that a compiler works out itself: also where no program runs. Not for cl, which makes most of them when the
// program starts, and stops with an internal error at others.
Program check_member_constants(const Request& request) {
    Program program;
    Members members(request, program);
    program.source = declaration_prelude() + "namespace { template <int> struct LrProbe; }\n";
    for (const Enum* e : members.generator().enums()) program.source += define(*e);
    const bool microsoft = request.real.facts.cxx_abi == CxxAbi::Microsoft;
    const auto called = [](const Result<std::string>& n) { return n ? *n : "<" + n.error().message + ">"; };
    const Target& target = request.real.target;
    const bool starts = target.compiler == Compiler::Gcc && target.compiler_major < 8 && target.compiler_major >= (target.arch == Arch::AArch64 ? 7 : 6);
    const char* const kUnknown = "unknown:Clang for Windows converts a pointer to a function in a virtual base wrongly";
    unsigned count = 0;
    std::string uses;
    const auto constant = [&](const Type* type, const std::string& value, const MemberPointerLayout& form, const std::vector<std::string>& numbers) {
        const std::string name = "lr_mp" + std::to_string(count++), symbol = (request.real.facts.underscore_prefix ? "_" : "") + name;
        const uint64_t size = size_of_member_pointer(form.fields).size;
        uses += "typedef " + spell(type) + " T" + name + ";\nstatic_assert(sizeof(T" + name + ") == " + std::to_string(size) + ", \"MISMATCH\");\nextern \"C\" { extern const T" + name + " " + name + "; const T" + name + " " + name + " = " + value + "; }\n";
        // Its size as a constant of its own, too: a comparison that is counted.
        uses += "extern \"C\" { extern const unsigned long long " + name + "_size; const unsigned long long " + name + "_size = sizeof(T" + name + "); }\n";
        program.tables.push_back(symbol + "_size 0 " + std::to_string(size));
        for (size_t i = 0; i < form.fields.size(); ++i) {
            std::string number = numbers[i];
            std::replace(number.begin(), number.end(), ' ', '_'); // of a reason
            program.tables.push_back(symbol + " " + std::to_string(form.fields[i].offset) + " " + number);
        }
        Asking(program, name).compare("", static_cast<unsigned>(form.fields.size()) + 1);
        program.cases += static_cast<unsigned>(form.fields.size());
    };
    size_t question = 0;
    for (const Record* r : members.generator().records()) {
        program.source += members.define(*r, "{}", BodyOf());
        if (!r->complete) continue;
        program.of_seed = members.generator().of_seed(*r);
        const Result<RecordLayout> layout = record_layout(request.real, *r);
        const bool broken = has_broken_tables(request.real, *r);
        if (request.part == 0 && !layout) Asking(program, r->name).declined(layout.error());
        else if (request.part == 0 && broken) Asking(program, r->name).skipped(kBrokenTables);
        if (!layout || broken || !request.asks(question++)) continue;
        for (const Member& m : members.of(*r)) {
            if (m.field && m.field->access != Access::Public) {
                Asking(program, m.field->name).skipped("only a friend can point to a field that is not public");
                continue;
            }
            const auto words = [&](const MemberPointerLayout& form, const MemberPointerValue& v) {
                std::vector<std::string> out;
                for (size_t i = 0; i < form.fields.size(); ++i) out.push_back(i == 0 && v.function ? called(symbol_name(request.session, v)) : std::to_string(v.numbers[i]));
                return out;
            };
            const std::string made = "(" + spell(m.type) + ")&" + m.in->name + "::" + (m.field ? m.field->name : m.function->name);
            // Only the program looks at the pointers that Clang for Windows converts wrongly: to a function in a virtual base, but
            // not at its start.
            std::vector<std::string> up = words(m.form, m.value), down = words(m.base_form, m.base_value);
            if (microsoft && m.in != m.of && m.function && in_virtual_base(m)) up.assign(up.size(), kUnknown), down.assign(down.size(), kUnknown);
            constant(m.type, made, m.form, up);
            if (starts && m.has_down && m.function) program.may_leave["GCC before 8 stores some converted pointers when the program starts"] += static_cast<unsigned>(m.base_form.fields.size());
            if (m.has_down) constant(m.base_type, "(" + spell(m.base_type) + ")" + made, m.base_form, down);
            if (m.in != m.of) continue;
            std::vector<std::string> null;
            for (const Field_& f : m.form.fields) null.push_back(m.field || f.kind == Field_::Function ? std::to_string(f.null) : microsoft ? "unknown:the other numbers of a null pointer to a function mean nothing" : "0"); // of a function only Function counts
            constant(m.type, "nullptr", m.form, null);
        }
    }
    program.source += uses;
    return program;
}

} // namespace verify
