// Constructors, destructors, new and delete. The program makes and destroys the same objects in two ways, as C++ does it and
// by calls that only follow the library's answers, in every combination, and all of them have to leave the same log and the
// same bytes. Some classes exist only as declarations: their constructors and destructors are the stubs of this program, which
// find their arguments by the plan, so C++ is the caller there. For targets that only compile see in_optimizer().
#include <algorithm>
#include <deque>
#include <map>
#include <set>

#include "src/overriders.hpp" // Subobjects
#include "verify/calls_runtime.hpp"
#include "verify/check.hpp"
#include "verify/generate.hpp"

using namespace linkrule;

namespace verify {

namespace {

// For both kinds of program.
const char* const kMemory = R"LR(
#ifdef __cpp_aligned_new
#ifdef LR_STATIC
namespace std { enum class align_val_t : size_t; }
#else
#define _ALLOW_COMPILER_AND_STL_VERSION_MISMATCH // Microsoft's headers want the newest Clang
#include <new>
#endif
#elif defined LR_ALIGNED_NEW // a library that uses them before C++17 is wrong, and has to be seen to be: C++ never calls these
namespace std { enum class align_val_t : size_t {}; }
#endif
alignas(64) static unsigned char lr_arena[1 << 14];
#ifdef LR_STATIC // the optimizer works out what these were called with
static size_t lr_size, lr_align;
static unsigned char* lr_got; // to Clang what operator new returns is never the address of a variable that it can see
static void* volatile lr_seen; // or it leaves out a new and its delete
#define LR_GET(what, id, size, align) { lr_size = size; lr_align = align; return lr_got = lr_arena; }
#define LR_PUT(what, id, p, size, align) { lr_size = size; lr_align = align; }
#else
struct LrNote { char what; int id; const void* at; long long a, b; };
struct LrLog { int count; LrNote notes[200]; };
static LrLog lr_log;
static size_t lr_used;
static void lr_note(char what, int id, const void* at, long long a, long long b) {
    if (lr_log.count < 200) lr_log.notes[lr_log.count] = LrNote{what, id, at, a, b};
    ++lr_log.count;
}
static void* lr_get(char what, int id, size_t size, size_t align) {
    const size_t to = align > 16 ? align : 16;
    lr_used = (lr_used + to - 1) / to * to;
    void* const p = lr_arena + lr_used;
    lr_used += size;
    if (lr_used > sizeof lr_arena) lr_used = 0;
    lr_note(what, id, p, static_cast<long long>(size), static_cast<long long>(align));
    return p;
}
static void lr_put(char what, int id, const void* p, long long size, size_t align) {
    lr_note(what, id, p, size, static_cast<long long>(align));
}
#define LR_GET(what, id, size, align) { return lr_get(what, id, size, align); }
#define LR_PUT(what, id, p, size, align) { lr_put(what, id, p, size, align); }
#endif
void* operator new(size_t n) LR_GET('n', 0, n, 0)
void* operator new[](size_t n) LR_GET('a', 0, n, 0)
void operator delete(void* p) noexcept LR_PUT('d', 0, p, -1, 0)
void operator delete[](void* p) noexcept LR_PUT('e', 0, p, -1, 0)
void operator delete(void* p, size_t n) noexcept LR_PUT('d', 0, p, n, 0)
void operator delete[](void* p, size_t n) noexcept LR_PUT('e', 0, p, n, 0)
#if defined __cpp_aligned_new || defined LR_ALIGNED_NEW
void* operator new(size_t n, std::align_val_t a) LR_GET('n', 0, n, static_cast<size_t>(a))
void* operator new[](size_t n, std::align_val_t a) LR_GET('a', 0, n, static_cast<size_t>(a))
void operator delete(void* p, std::align_val_t a) noexcept LR_PUT('d', 0, p, -1, static_cast<size_t>(a))
void operator delete[](void* p, std::align_val_t a) noexcept LR_PUT('e', 0, p, -1, static_cast<size_t>(a))
void operator delete(void* p, size_t n, std::align_val_t a) noexcept LR_PUT('d', 0, p, n, static_cast<size_t>(a))
void operator delete[](void* p, size_t n, std::align_val_t a) noexcept LR_PUT('e', 0, p, n, static_cast<size_t>(a))
#endif
struct LrSmall { int a, b; };
struct LrBig { // goes by address
    int v[6];
    explicit LrBig(int n) { for (int& i : v) i = n++; }
    LrBig(const LrBig& o) { for (int i = 0; i < 6; ++i) v[i] = o.v[i]; }
};
)LR";

const char* const kRunner = R"LR(
static LrWord lr_words[4]; // arguments of operators new and delete
static const LrByte lr_ones[64] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
                                   255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
extern const LrCase lr_cases[];

// What was looked at of each of lr_cases, over all of its calls: see lr_settle(). Where this program calls it, and where C++ does.
extern LrByte lr_called[][256], lr_captured[][256];

// A call by the plan. The bits above an int hold garbage. A result that the plan has must be `returned`.
static void lr_call(int of, void* function, void* self, const void* vtt, int most_derived, int flags, const void* returned) {
    const LrCase& c = lr_cases[of];
    lr_case = &c;
    lr_side = "C++ is called";
    lr_state = lr_called[of];
    lr_object = self;
    lr_hidden[LR_VTT - LR_VTT] = reinterpret_cast<LrWord>(vtt);
    lr_hidden[LR_MOST_DERIVED - LR_VTT] = 0x5a5a5a5a00000000ull | static_cast<unsigned>(most_derived);
    lr_hidden[LR_FLAGS - LR_VTT] = 0x5a5a5a5a00000000ull | static_cast<unsigned>(flags);
    lr_end_count = 0;
    LrRoom room;
    lr_send(function, room);
    for (unsigned i = 0; c.returns_this && i < c.part_count; ++i)
        if (c.parts[i].arg == LR_RESULT) {
            const LrWord got = lr_word(lr_place(&lr_back.frame, nullptr, c.parts[i]));
            lr_saw(LR_RESULT);
            if (LR_WRONG(whole, got != reinterpret_cast<LrWord>(returned))) lr_fail(LR_RESULT, "address", reinterpret_cast<LrWord>(returned), got);
        }
}
static char* lr_result_address() {
    for (unsigned i = 0; i < lr_case->part_count; ++i)
        if (lr_case->parts[i].arg == LR_RESULT) return reinterpret_cast<char*>(lr_word(lr_place(&lr_back.frame, nullptr, lr_case->parts[i])));
    return nullptr;
}
static void lr_put_address(void* at, const void* value) { memcpy(at, &value, sizeof value); }
static void lr_put_word(void* at, LrWord value) { memcpy(at, &value, sizeof value); }
static char* lr_address_at(const void* at) {
    char* p;
    memcpy(&p, at, sizeof p);
    return p;
}
template <class T> long long lr_number_at(const void* at) {
    T n;
    memcpy(&n, at, sizeof n);
    return n;
}
// What the constructors of C++ got, over all of their calls: 1, and 2 where it was wrong.
extern LrByte lr_arrived[];
static void lr_arrive(int which, int id, bool right) {
    if (LR_WRONG(whole, !right) && !(lr_arrived[which] & 2)) printf("MISMATCH %d: arguments did not arrive\n", id);
    lr_arrived[which] |= LR_WRONG(whole, !right) ? 3 : 1;
}
static void lr_check_count(int id, long long got, long long count) {
    if (!lr_look(got + LR_SHIFT == count)) printf("MISMATCH %d: an array of %lld has the number %lld in front of it\n", id, count, got);
}

// The functions that only this program has.
struct LrOurs {
    char what; // C, D, or X for a destructor that also frees
    int id, of; // in lr_cases
    long long shift; // from the object to `this`
    void* const* table; // for the vtable pointer at the start of the object, or null
    size_t size, cookie, count_offset;
    void (*free_own)(void*, size_t);    // with the count; what the class's delete expression calls
    void (*free_own_array)(void*, size_t);
    void (*free_global)(void*, size_t); // what `::delete` calls
    void (*free_global_array)(void*, size_t);
};
extern const LrOurs lr_ours[];
static void lr_ours_called(LrFrame* f) {
    const LrOurs& o = lr_ours[f->gpr[LR_WHICH] & 0xffffffff];
    const LrCase& c = lr_cases[o.of];
    const LrCase* const before = lr_case;
    LrByte* const state = lr_state;
    lr_case = &c;
    lr_state = lr_captured[o.of];
    lr_side = "C++ calls";
    LrByte* const stack = reinterpret_cast<LrByte*>(f->sp);
    lr_saw(LR_CALL);
    if (LR_WRONG(stack_aligned, f->sp % c.stack_align)) lr_fail(LR_CALL, "stack alignment", c.stack_align, f->sp);
    LrWord self = 0;
    LrWord hidden[3] = {0, 0, 0};
    for (unsigned i = 0; i < c.part_count; ++i) {
        const LrPart& p = c.parts[i];
        const LrByte* const place = lr_place(f, stack, p);
        if (p.arg == LR_THIS) self = lr_word(place);
        else if (p.arg >= LR_VTT && p.arg < LR_THIS) memcpy(&hidden[p.arg - LR_VTT], place, p.size);
        else if (p.arg >= LR_VTT) continue;
        else if (lr_value(p.arg).mode == LR_POINTER) lr_compare(p.arg, "value", reinterpret_cast<const LrByte*>(lr_word(place)), 0, lr_value(p.arg).size);
        else lr_check(place, p);
    }
    char* const object = reinterpret_cast<char*>(self) - o.shift;
    const char* returned = o.what == 'X' ? object : reinterpret_cast<char*>(self);
    if (o.what != 'X') lr_note(o.what, o.id, reinterpret_cast<void*>(self), static_cast<long long>(hidden[0]), static_cast<long long>(hidden[1]));
    if (o.what == 'C' && o.table) lr_put_address(object, o.table);
    if (o.what == 'X') {
#ifdef _MSC_VER
        const int flags = static_cast<int>(hidden[2]);
#else
        const int flags = 1;
#endif
        const bool array = (flags & 2) != 0;
        char* const memory = array ? object - o.cookie : object;
        const size_t count = array ? static_cast<size_t>(lr_word(reinterpret_cast<LrByte*>(memory + o.count_offset))) : 1;
        for (size_t i = count; i-- && count < 100;) lr_note('D', o.id, object + i * o.size + o.shift, 0, 0);
        if (flags & 1) (array ? flags & 4 ? o.free_global_array : o.free_own_array : flags & 4 ? o.free_global : o.free_own)(memory, count);
        returned = memory;
    }
    lr_garbage(f);
    for (unsigned i = 0; i < c.part_count; ++i)
        if (c.parts[i].arg == LR_RESULT) memcpy(lr_place(f, stack, c.parts[i]), &returned, sizeof returned);
    lr_case = before;
    lr_state = state;
}

struct LrScenario {
    const char* name;
    void* (*make[2])(); // as C++ does it, as the library says
    void (*end[2])(void*);
    bool pairs; // two classes that must behave alike, not two ways for one
    // One letter per byte of the object or the array, x if no field or pointer has it. Such padding has no value ([basic.types]),
    // and compilers write there: Ubuntu's GCC 15 stores the last int of a class with 8 bytes.
    const char* bytes;
};
static const char* lr_now = "";
static void lr_ended(int) {
    printf("CRASH in %s\n", lr_now);
    _Exit(1);
}
static void lr_tell(const char* name, int m, int e, const LrLog& wanted, const LrLog& got) {
    static int told;
    if (++told > 40) return;
    int i = 0;
    while (i < wanted.count && i < got.count && i < 199 && !memcmp(&wanted.notes[i].at, &got.notes[i].at, sizeof(void*) + 16) &&
           wanted.notes[i].what == got.notes[i].what && wanted.notes[i].id == got.notes[i].id) ++i;
    const LrNote none = {'-', 0, lr_arena, 0, 0}, a = i < wanted.count ? wanted.notes[i] : none, b = i < got.count ? got.notes[i] : none;
    printf("MISMATCH %s, made %s, ended %s: note %d of %d is %c %d at %lld (%lld, %lld), C++ has %c %d at %lld (%lld, %lld) of %d\n", name,
           m ? "as the library says" : "by C++", e ? "as the library says" : "by C++", i, got.count, b.what, b.id,
           static_cast<long long>(static_cast<const unsigned char*>(b.at) - lr_arena), b.a, b.b, a.what, a.id,
           static_cast<long long>(static_cast<const unsigned char*>(a.at) - lr_arena), a.a, a.b, wanted.count);
}
static bool lr_same(const LrLog& a, const LrLog& b) {
    if (a.count + LR_OFF(note_count) != b.count || a.count > 200) return false;
    const int wrong = lr_pick(LR_ALONE >= LR_note_kind && LR_ALONE <= LR_note_second, a.count);
    for (int i = 0; i < a.count; ++i) {
        const LrNote& x = a.notes[i];
        LrNote y = b.notes[i];
        if (i == wrong) {
            y.what = static_cast<char>(y.what ^ (LR_ALONE == LR_note_kind));
            y.id ^= LR_ALONE == LR_note_class;
            y.at = static_cast<const char*>(y.at) + (LR_ALONE == LR_note_place);
            y.a ^= LR_ALONE == LR_note_first;
            y.b ^= LR_ALONE == LR_note_second;
        }
        if (x.what != y.what || x.id != y.id || x.at != y.at || x.a != y.a || x.b != y.b) return false;
    }
    lr_unseen(wrong);
    return true;
}
static void lr_play(const LrScenario& s) {
    static LrLog wanted;
    static unsigned char bytes[sizeof lr_arena], now[sizeof lr_arena];
    lr_now = s.name;
    for (int way = 0; way < 4; ++way) {
        const int m = way & 1, e = way >> 1;
        if (s.pairs && m != e) continue;
        memset(lr_arena, 0xcd, sizeof lr_arena);
        lr_used = 0;
        lr_log.count = 0;
        void* const p = s.make[m]();
        memcpy(way ? now : bytes, lr_arena, sizeof lr_arena);
        // Before the end, which can crash if these are wrong: a crash alone does not say what was.
        bool same = true;
        const size_t start = static_cast<size_t>(static_cast<unsigned char*>(p) - lr_arena), size = strlen(s.bytes);
        int meant = 0; // of the object, those that are no padding
        for (size_t i = 0; i < size; ++i) meant += s.bytes[i] != 'x';
        // One of them can be the wrong one, or the first byte behind the object, or the last of all.
        const int wrong = lr_pick(LR_ALONE == LR_object_byte && way && !s.pairs, meant + 2);
        size_t wrong_at = wrong == meant ? start + size : sizeof lr_arena - 1;
        for (size_t i = 0, n = 0; wrong >= 0 && wrong < meant && i < size; ++i)
            if (s.bytes[i] != 'x' && n++ == static_cast<size_t>(wrong)) wrong_at = start + i;
        for (size_t i = 0; way && !s.pairs && i < sizeof lr_arena; ++i) {
            const size_t in = i - start; // huge in front of the object
            if (now[i] != static_cast<unsigned char>(bytes[i] + (LR_SHIFT || (wrong >= 0 && i == wrong_at)))) {
                if (in < size && s.bytes[in] == 'x') continue;
                same = false;
                if (lr_failures < 40) printf("MISMATCH %s, made %s: byte %d is %x, C++ has %x\n", s.name, m ? "as the library says" : "by C++", static_cast<int>(i), now[i], bytes[i]);
                break;
            }
        }
        if (same) lr_unseen(wrong);
        if (way && !s.pairs) lr_look(same);
        s.end[e](p);
        if (!way) {
            wanted = lr_log;
            continue;
        }
        if (!lr_look(lr_same(wanted, lr_log))) lr_tell(s.name, m, e, wanted, lr_log);
    }
}
)LR";

// A class of the program with what belongs to it.
struct Made {
    Record* record = nullptr;
    int id = 0;
    unsigned signature = 0; // of the second constructor; 0: there is none
    Function *plain = nullptr, *other = nullptr, *dtor = nullptr; // null: nobody wrote it
    bool ours = false;  // declared only: the program's stubs are its functions
    bool quiet = false; // writes nothing down but that it is called
    bool who = false;   // has the virtual function that says which class an object is at that time
    std::vector<const Function*> operators;
};

struct Op {
    Operator which;
    bool size, align;
};

// One list of arguments that constructors take. The values are the same in every call.
struct Row {
    std::vector<QualType> params, extra;
    std::vector<std::string> values; // as C++
    std::string arrived;             // whether p0, p1... are these
};

class Lifetime {
public:
    explicit Lifetime(const Request& request)
        : request_(request), session_(request.session), abi_(request.abi), real_(request.real), microsoft_(real_.facts.cxx_abi == CxxAbi::Microsoft), random_(request.seed) {
        make_rows();
    }

    Program finish() {
        plain_classes();
        hierarchies();
        operators();
        tables();
        refusals();
        Program& p = program_;
        for (const bool of_seed : {false, true}) {
            const uint64_t many = of_seed ? expected_of_seed_ : expectations_.size() - expected_of_seed_;
            p.plan(many, of_seed);
            p.plan_compiled(many, of_seed);
        }
        p.source = prelude() + (abi_.facts.aligned_new_above && !real_.facts.aligned_new_above ? "#define LR_ALIGNED_NEW\n" : "") + kMemory + classes_ + "static void lr_expect() {\n" + all_runs(request_, expectations_) + "}\n#ifdef LR_STATIC\nvoid lr_run() {\n    lr_expect();\n" +
                   all_runs(request_, arrays_) + "}\n#else\n";
        add_stubs(abi_, p, symbols_, ours_);
        p.source += kCallsRuntime;
        p.source += kRunner + values_ + rows_ + "extern const LrCase lr_cases[] = {\n" + cases_ + "    {}\n};\n" + bodies_ + code_ +
                    "extern const LrOurs lr_ours[] = {\n" + ours_rows_ + "    {}\n};\nstatic const LrScenario lr_scenarios[] = {\n" + scenarios_ + "    {}\n};\n" + settle() +
                    run_all(request_, runs(), "    lr_instead = &lr_ours_called;\n" + setup_ + "    lr_catch_crashes(lr_ended);\n    lr_expect();\n") + "#endif\n";
        return p;
    }

private:
    const Request& request_;
    const Session& session_;
    const Abi &abi_, &real_;
    const bool microsoft_;
    Random random_;
    Context c_;
    Program program_;
    std::vector<Row> rows_of_;
    std::deque<Made> made_;
    std::map<const Record*, const Made*> by_record_;
    std::string classes_, bodies_, values_, rows_, cases_, code_, ours_rows_, scenarios_, setup_;
    std::vector<std::string> expectations_, arrays_;
    int arrived_ = 0; // constructors with arguments, in lr_arrived
    size_t expected_of_seed_ = 0;  // of expectations_
    // Of lr_cases, those that the program calls, each with whether it does without the seed's classes, too; and those whose plan has an
    // address to return.
    std::map<int, bool> called_;
    std::set<int> returns_;
    std::map<int, unsigned> arriving_;     // how many arguments a constructor of these gets, without those that have no data
    // Of the functions that only this program has: those that C++ calls, and those that it calls if a plan here calls them, too, as both
    // do the same.
    std::map<int, bool> captured_, captured_if_called_; // as called_
    int arrived_of_seed_ = 0;
    void note(std::map<int, bool>& in, int of) const { in[of] |= !program_.of_seed; }
    std::vector<std::string> symbols_, ours_;
    std::map<std::pair<const Function*, StructorVariant>, int> known_cases_;
    std::map<std::string, int> known_operators_;
    int cases_made_ = 0, scenarios_made_ = 0;
    int next_id_ = 1;

    static std::string str(int64_t n) { return std::to_string(n); }
    // What needs no compiler. A line of both kinds of program, so that a row that is only compiled looks at it, too.
    void expect(const std::string& what, bool right) { expected_of_seed_ += program_.of_seed, expectations_.push_back("    lr_equal(\"" + what + "\", 1, " + (right ? "1" : "0") + ");\n"); }
    void mismatch(const std::string& what) { expect(what, false); }

    std::vector<std::string> runs() const {
        std::vector<std::string> all;
        for (int i = 0; i < scenarios_made_; ++i) all.push_back("    lr_play(lr_scenarios[" + str(i) + "]);\n");
        all.push_back("    lr_settle_all();\n");
        return all;
    }
    // What is only known at the end: whether every function that was called by a plan, in all of its calls, was called rightly.
    std::string settle() {
        const std::string count = str(cases_made_ + 1);
        std::string s = "LrByte lr_called[" + count + "][256], lr_captured[" + count + "][256], lr_arrived[" + str(arrived_ + 1) + "];\nstatic void lr_settle_all() {\n";
        program_.plan(static_cast<uint64_t>(arrived_ - arrived_of_seed_), false);
        program_.plan(static_cast<uint64_t>(arrived_of_seed_), true);
        for (const auto& c : called_) program_.plan(1 + (returns_.count(c.first) != 0), !c.second);
        for (const auto& c : captured_if_called_)
            if (called_.count(c.first)) captured_[c.first] |= c.second && called_[c.first];
        for (const auto& c : captured_) program_.plan(1 + arriving_[c.first], !c.second); // the call and its arguments
        return s + "    for (int i = 0; i < " + count + "; ++i) lr_settle(lr_called[i]), lr_settle(lr_captured[i]);\n    for (int i = 0; i < " + str(arrived_) +
               "; ++i)\n        if (lr_arrived[i]) lr_look(!(lr_arrived[i] & 2));\n}\n";
    }
    // An answer that this check relies on: the library must have it.
    template <class T> bool good(const std::string& what, const Result<T>& r) {
        if (!r) mismatch(what + ": " + r.error().message);
        return static_cast<bool>(r);
    }
    template <class T> void refused(const std::string& what, const Result<T>& r, Errc code) {
        ++program_.cases;
        if (r) mismatch(what + " is answered");
        else if (r.error().code != code) mismatch(what + " is refused for another reason: " + r.error().message);
        else expect(what + " is refused", true);
    }

    // A plan that this check relies on, or on a target without rules for calls yet, that the library declines it.
    bool has_plan(const std::string& what, const Result<CallPlan>& plan) {
        if (real_.facts.call_rules != CallRules::Unknown) return good(what, plan);
        refused(what, plan, Errc::Unsupported);
        return false;
    }

    // The library's answers about arrays and memory, for everything here, or with Request::mistake a wrong one.
    bool mistaken(const char* name) const { return request_.mistake == name; }
    bool forgets(QualType type) { return mistaken("no_arrays") || (mistaken("no_aligned_arrays") && layout_of(real_, type)->align > 8); }
    Result<ArrayCookie> cookie_of(QualType type) {
        if (forgets(type)) return Error{Errc::Unsupported, "forgotten on purpose"};
        Result<ArrayCookie> cookie = array_cookie(session_, type);
        if (cookie && mistaken("element_size_unsaid")) cookie->element_size_offset = -1;
        return cookie;
    }
    Result<Allocation> allocation_of(QualType type, Operator which) {
        const bool array = which == Operator::NewArray || which == Operator::DeleteArray;
        if (array && forgets(type)) return Error{Errc::Unsupported, "forgotten on purpose"};
        Result<Allocation> a = allocation(session_, type, which);
        if (!a || which != Operator::DeleteArray || !mistaken("arrays_freed_by_size") || a->function->scope || a->function->type->params.size() > 1) return a;
        FunctionType with_size = *a->function->type;
        with_size.params.push_back(size_type());
        Function* const f = c_.new_function();
        f->op = which;
        f->type = c_.function(with_size)->function;
        a->function = f;
        return a;
    }

    void make_rows() {
        const QualType i = c_.scalar(TypeKind::Int), d = c_.scalar(TypeKind::Double), f = c_.scalar(TypeKind::Float);
        Record* const small = c_.new_record();
        small->name = "LrSmall";
        small->complete = true;
        Record* const big = c_.new_record();
        big->name = "LrBig";
        big->complete = big->has_other_ctors = true;
        big->copy_ctor = Special::UserProvided;
        Field field;
        field.type = i;
        field.name = "a";
        small->fields.push_back(field);
        field.name = "b";
        small->fields.push_back(field);
        field.name = "v";
        field.type = c_.array(i, 6);
        big->fields.push_back(field);
        rows_of_.resize(5);
        rows_of_[1] = Row{{i}, {}, {"7"}, "p0 == 7"};
        rows_of_[2] = Row{{i, d, f, c_.record(small), i, i, i, i, d}, {}, {"1", "2.5", "3.5f", "LrSmall{4, 5}", "6", "7", "8", "9", "10.5"},
                          "p0 == 1 && p1 == 2.5 && p2 == 3.5f && p3.a == 4 && p3.b == 5 && p4 == 6 && p5 == 7 && p6 == 8 && p7 == 9 && p8 == 10.5"};
        rows_of_[3] = Row{{i}, {i, d}, {"1", "20", "2.5"}, "p0 == 1 && lr_more"};
        rows_of_[4] = Row{{c_.record(big), i}, {}, {"LrBig(30)", "31"}, "p0.v[0] == 30 && p0.v[1] == 31 && p0.v[2] == 32 && p0.v[3] == 33 && p0.v[4] == 34 && p0.v[5] == 35 && p1 == 31"};
        for (size_t r = 1; r < rows_of_.size(); ++r)
            for (size_t v = 0; v < rows_of_[r].values.size(); ++v)
                values_ += "static " + spell(type_of(rows_of_[r], v)) + " lr_v" + str(r) + "_" + str(v) + " = " + rows_of_[r].values[v] + ";\n";
    }
    static QualType type_of(const Row& r, size_t v) { return v < r.params.size() ? r.params[v] : r.extra[v - r.params.size()]; }
    static std::string arguments(const Row& r) {
        std::string s;
        for (const std::string& v : r.values) s += (s.empty() ? "" : ", ") + v;
        return "(" + s + ")";
    }

    // ---- Classes ----

    Function* member(Record& r, FunctionKind kind, QualType result, const std::vector<QualType>& params, bool variadic = false) {
        Function* f = c_.new_function();
        FunctionType type;
        type.result = result;
        type.params = params;
        type.variadic = variadic;
        f->kind = kind;
        f->type = c_.function(type)->function;
        f->scope = c_.scope_of(&r);
        r.methods.push_back(f);
        return f;
    }
    QualType align_type() {
        static_assert(sizeof(int) == 4, "");
        if (!align_) {
            Scope* s = c_.new_scope();
            s->name = "std";
            Enum* e = c_.new_enum();
            e->name = "align_val_t";
            e->scope = s;
            e->scoped = true;
            e->underlying = size_type();
            align_ = c_.enumeration(e);
        }
        return align_;
    }
    const Type* align_ = nullptr;
    QualType size_type() { return c_.scalar(real_.facts.long_size == real_.facts.pointer_size ? TypeKind::ULong : TypeKind::ULongLong); }

    Function* add_operator(Record& r, const Op& op) {
        const bool deletes = op.which == Operator::Delete || op.which == Operator::DeleteArray;
        const QualType none = c_.scalar(TypeKind::Void), address = c_.pointer(none);
        std::vector<QualType> params(1, deletes ? address : size_type());
        if (op.size) params.push_back(size_type());
        if (op.align) params.push_back(align_type());
        Function* f = member(r, FunctionKind::StaticMethod, deletes ? none : address, params);
        f->op = op.which;
        return f;
    }

    struct Wish {
        std::vector<Base> bases;
        bool virtual_dtor = false, ours = false, quiet = false;
        bool polymorphic = false; // also without a virtual destructor
        bool structors = true; // of its own
        unsigned signature = 0, align = 0;
        int id = 0;
        std::vector<Op> ops;
    };

    // Null if the library does not know the class.
    const Made* make(const Wish& w) {
        Record* const r = c_.new_record();
        Made m;
        m.record = r;
        m.id = w.id ? w.id : next_id_++;
        m.ours = w.ours;
        m.quiet = w.quiet;
        r->name = (w.ours ? "I" : "C") + str(m.id);
        r->complete = true;
        r->align = w.align;
        r->bases = w.bases;
        const QualType none = c_.scalar(TypeKind::Void);
        const bool is_virtual = w.virtual_dtor || has_virtual_dtor(*r);
        if (w.structors) {
            r->default_ctor = r->dtor = Special::UserProvided;
            m.plain = member(*r, FunctionKind::Constructor, none, {});
            m.signature = w.signature;
            const Row& row = rows_of_[w.signature];
            if (w.signature) {
                r->has_other_ctors = true;
                m.other = member(*r, FunctionKind::Constructor, none, row.params, !row.extra.empty());
            }
            m.dtor = member(*r, FunctionKind::Destructor, none, {});
            m.dtor->is_virtual = is_virtual;
            m.who = (is_virtual || w.polymorphic) && !w.quiet;
            if (m.who) {
                Function* who = member(*r, FunctionKind::Method, c_.scalar(TypeKind::Int), {});
                who->name = "who";
                who->is_virtual = true;
            }
        }
        for (const Op& op : w.ops) m.operators.push_back(add_operator(*r, op));
        Field f;
        f.name = "f";
        f.type = c_.scalar(TypeKind::Int);
        r->fields.push_back(f);
        const Result<RecordTraits> traits = record_traits(real_, *r);
        const Result<VirtualTables> tables = virtual_tables(real_, *r);
        if (!traits || !tables) {
            Asking(program_, "the class " + r->name).declined(traits ? tables.error() : traits.error());
            return nullptr;
        }
        made_.push_back(m);
        by_record_[r] = &made_.back();
        write(made_.back());
        return &made_.back();
    }
    static Base base(const Made* m, bool is_virtual) {
        Base b;
        b.record = m->record;
        b.is_virtual = is_virtual;
        return b;
    }

    // cl writes a vector deleting destructor itself for `new T[n]`; ours is only in the table of ours, so any name will do.
    static std::string own_name(const Made& m, const std::string& name) {
        return m.quiet && name.compare(0, 4, "??_E") == 0 ? "lr_vector_deleting_" + m.record->name : name;
    }

    // The symbols that only this program has.
    void add_ours(const Made& m) {
        const auto add = [&](const Function& f, StructorVariant v, char what) {
            Result<std::string> name = symbol_name(real_, f, v);
            if (name) name = own_name(m, *name);
            const unsigned signature = f.kind == FunctionKind::Constructor && &f == m.other ? m.signature : 0;
            const int of = case_of(f, v, signature);
            if (!good("the name of a function of " + m.record->name, name) || std::count(ours_.begin(), ours_.end(), *name)) return;
            ours_.push_back(*name);
            // Only what deletes a quiet class goes through our table. Where that has a destructor for arrays, it does all the work.
            const bool arrays = microsoft_ && !real_.facts.tables_have_scalar_destructors;
            const StructorVariant frees = arrays ? StructorVariant::VectorDeleting : StructorVariant::Deleting;
            const bool calls = what == 'X' ? v == frees : what == 'D' && microsoft_ ? !arrays : v == StructorVariant::Complete;
            if (m.quiet && calls) note(captured_, of);
            if (!m.quiet && what != 'X') note(captured_if_called_, of);
            int64_t shift = 0;
            if (f.kind == FunctionKind::Destructor && microsoft_) {
                const Result<StructorCall> call = structor_call(session_, *m.record, FunctionKind::Destructor, ObjectRole::Base);
                if (good("the destructor of " + m.record->name, call)) shift = call->this_offset;
            }
            const std::string id = str(m.id * 10 + (&f == m.other ? m.signature : 0)), n = m.record->name;
            ours_rows_ += "    {'" + std::string(1, what) + "', " + id + ", " + str(of) + ", " + str(shift) + ", " + (m.quiet ? "lr_table_" + n + " + LR_POINT_" + n : "nullptr") + ", ";
            const Result<ArrayCookie> cookie = cookie_of(c_.record(m.record));
            ours_rows_ += "sizeof(" + n + "), " + (good("the cookie of " + n, cookie) ? str(static_cast<int64_t>(cookie->size)) + ", " + str(cookie->count_offset) : "0, 0");
            for (int way = 0; way < 4; ++way) ours_rows_ += m.quiet ? ", lr_free" + str(way) + "_" + n : ", nullptr";
            ours_rows_ += "},\n";
        };
        for (const Function* f : {m.plain, m.other}) {
            if (!f) continue;
            add(*f, StructorVariant::Complete, 'C');
            if (!microsoft_) add(*f, StructorVariant::Base, 'C');
        }
        add(*m.dtor, StructorVariant::Base, 'D');
        if (!microsoft_) add(*m.dtor, StructorVariant::Complete, 'D');
        if (!m.dtor->is_virtual) return;
        add(*m.dtor, StructorVariant::Deleting, 'X');
        if (microsoft_) add(*m.dtor, StructorVariant::VectorDeleting, 'X');
        // What C++ refers to in the tables of classes below.
        const auto also = [&](const Result<std::string>& name) {
            if (!good("a symbol of " + m.record->name, name)) return;
            ours_.push_back(*name);
            ours_rows_ += "    {},\n";
        };
        for (const Function* f : m.record->methods)
            if (f->kind == FunctionKind::Method) also(symbol_name(real_, *f, StructorVariant::Complete));
        if (microsoft_ || real_.target.os == OS::Windows) return; // both compilers for MinGW write the type info into each file that needs it
        SpecialSymbol info;
        info.kind = SpecialKind::TypeInfo;
        info.type = c_.record(m.record);
        also(symbol_name(real_, info));
    }

    // The class and its functions, which other files could use, too.
    void write(const Made& m) {
        const Record& r = *m.record;
        const std::string n = r.name;
        std::string text = define(r, [](const Function&) { return std::string(";"); });
        const std::string inside = "    " + n + "() {}\n";
        const size_t at = text.find(inside);
        if (at != std::string::npos) text.replace(at, inside.size(), "");
        classes_ += text;
        for (const Function* op : m.operators) {
            const bool deletes = op->op == Operator::Delete || op->op == Operator::DeleteArray;
            const std::string what = op->op == Operator::New ? "'n'" : op->op == Operator::NewArray ? "'a'" : op->op == Operator::Delete ? "'d'" : "'e'";
            std::string size = deletes ? "-1" : "p0", align = "0";
            for (size_t i = 1; i < op->type->params.size(); ++i)
                (op->type->params[i].type->kind == TypeKind::Enum ? align : size) = (op->type->params[i].type->kind == TypeKind::Enum ? "static_cast<size_t>(p" : "(p") + str(i) + ")";
            classes_ += declare_operator(*op) + (deletes ? " LR_PUT(" + what + ", " + str(m.id) + ", p0, " : " LR_GET(" + what + ", " + str(m.id) + ", ") + size + ", " + align + ")\n";
        }
        if (!m.dtor) return;
        if (m.ours) return add_ours(m);
        classes_ += "#ifdef LR_STATIC\n" + n + "::" + n + "() {}\n" + n + "::~" + n + "() {}\n#endif\n";
        if (m.who) bodies_ += "int " + n + "::who() { return " + str(m.id) + "; }\nstatic LR_NOINLINE int lr_who_" + n + "(" + n + "* p) { return p->who(); }\n";
        for (const Function* f : {m.plain, m.other}) {
            if (!f) continue;
            const unsigned row = f == m.other ? m.signature : 0;
            const Row& with = rows_of_[row];
            std::string params, first;
            for (size_t i = 0; i < with.params.size(); ++i) params += (i ? ", " : "") + spell(with.params[i]) + " p" + str(i);
            if (!with.extra.empty()) params += ", ...";
            std::vector<const Record*> all;
            collect_virtual_bases(r, all);
            for (const Base& b : r.bases)
                if (!b.is_virtual) all.push_back(b.record);
            for (const Record* b : all) {
                const Made& of = *by_record_.at(b);
                first += (first.empty() ? " : " : ", ") + b->name + arguments(rows_of_[row ? of.signature : 0]);
            }
            // Our side names their tables and VTTs where the compiler does not see it, and Clang leaves out a VTT once inlining
            // removed the call that passes it. GCC keeps the VTT, and still inlines: it asks the declaration in the class.
            bodies_ += "LR_NOINLINE " + n + "::" + n + "(" + params + ")" + first + " {\n    f = " + field_value(m, row) + ";\n    " + began(m, row, "this") + "\n";
            if (!with.extra.empty())
                bodies_ += "    va_list list;\n    va_start(list, p0);\n    const bool lr_first = va_arg(list, int) == 20, lr_more = va_arg(list, double) == 2.5 && lr_first;\n    va_end(list);\n";
            if (row) arrived_of_seed_ += program_.of_seed;
            if (row) bodies_ += "    lr_arrive(" + str(arrived_++) + ", " + str(m.id) + ", " + with.arrived + ");\n";
            bodies_ += "}\n";
        }
        bodies_ += "LR_NOINLINE " + n + "::~" + n + "() { " + ended(m, "this") + " }\n";
    }
    // As `declare` writes it, and its parameters have names.
    static std::string declare_operator(const Function& f) {
        std::string s = declare(f, Spelling::Definition), params;
        for (size_t i = 0; i < f.type->params.size(); ++i) params += (i ? ", " : "") + spell(f.type->params[i]) + " p" + str(i);
        return s.replace(s.rfind('('), std::string::npos, "(" + params + ")");
    }
    static std::string field_value(const Made& m, unsigned row) { return str(m.id * 10 + static_cast<int>(row)); }
    // What the body of a constructor and a destructor writes down: also which function a virtual call finds at that time.
    static std::string began(const Made& m, unsigned row, const std::string& self) {
        return "lr_note('C', " + field_value(m, row) + ", " + self + ", " + asked(m, self) + ", 0);";
    }
    static std::string ended(const Made& m, const std::string& self) {
        return "lr_note('D', " + field_value(m, 0) + ", " + self + ", " + asked(m, self) + ", " + (m.quiet ? "0" : self + "->f") + ");";
    }
    static std::string asked(const Made& m, const std::string& self) {
        return m.who ? "lr_who_" + m.record->name + "(" + self + ")" : "0";
    }

    // ---- Calls ----

    // The row of lr_cases for a function, whose arguments are those of its signature.
    int case_of(const Function& f, StructorVariant variant, unsigned signature) {
        const auto known = known_cases_.insert(std::make_pair(std::make_pair(&f, variant), cases_made_));
        if (!known.second) return known.first->second;
        const Row& row = rows_of_[signature];
        const Result<CallPlan> plan = call_plan(session_, f, variant, row.extra);
        if (!has_plan("a constructor or destructor of " + f.scope->record->name, plan)) return add_case(CallPlan(), "none", {}, "{}");
        std::string values;
        std::vector<QualType> types = row.params;
        types.insert(types.end(), row.extra.begin(), row.extra.end());
        for (size_t i = 0; i < types.size(); ++i)
            values += value_row(plan->args[i], static_cast<size_t>(layout_of(real_, types[i])->size), "(const LrByte*)&lr_v" + str(signature) + "_" + str(i), "lr_ones", types[i]);
        for (const ArgPlan& a : plan->args) arriving_[cases_made_] += a.mode != ArgPlan::Ignore;
        const char* const kinds[] = {"complete", "base", "deleting", "vector deleting"};
        return add_case(*plan, std::string(kinds[static_cast<int>(variant)]) + (f.kind == FunctionKind::Constructor ? " constructor of " : " destructor of ") + f.scope->record->name,
                        types, values);
    }
    int add_case(const CallPlan& plan, const std::string& name, const std::vector<QualType>& types, const std::string& values) {
        const std::string id = str(cases_made_);
        unsigned count = 0;
        const std::string parts = part_rows(plan, count);
        rows_ += "static const LrValue lr_values_" + id + "[] = {" + values + "{LR_IGNORE, 0, 0, 1, nullptr, nullptr, nullptr}};\nstatic const LrPart lr_parts_" + id + "[] = {" + parts + "{}};\n";
        cases_ += "    {\"" + name + "\", lr_parts_" + id + ", " + str(count) + ", lr_values_" + id + ", " + str(static_cast<int64_t>(types.size())) + ", " + str(static_cast<int64_t>(plan.stack_size)) + ", " + str(static_cast<int64_t>(plan.stack_used)) + ", " +
                  str(static_cast<int64_t>(plan.stack_align)) + ", " + str(static_cast<int64_t>(plan.callee_pops)) + ", " + (plan.set_vector_count ? "1" : "0") + ", nullptr, nullptr, nullptr, " + str(static_cast<int64_t>(types.size())) + ", " +
                  (plan.returns_this ? "true" : "false") + "},\n";
        if (plan.returns_this && !plan.result.parts.empty()) returns_.insert(cases_made_);
        return cases_made_++;
    }
    int will_call(int of) { return note(called_, of), of; }
    std::string symbol(const Result<std::string>& name) {
        if (!good("a symbol", name)) return "nullptr";
        const auto at = std::find(symbols_.begin(), symbols_.end(), *name);
        const size_t n = static_cast<size_t>(at - symbols_.begin());
        if (at == symbols_.end()) symbols_.push_back(*name);
        return "lr_symbols[" + str(static_cast<int64_t>(n + 1)) + "]";
    }
    static std::string plus(int64_t n) { return n < 0 ? " - " + str(-n) : n ? " + " + str(n) : ""; }

    // Constructs or destroys an object at `at`, an address as C++ text, as structor_call() says.
    std::string structor(const Made& m, const Function* f, ObjectRole role, const std::string& at, const std::string& vtt = "nullptr") {
        if (!f) return "";
        const Result<StructorCall> call = structor_call(session_, *m.record, f->kind, role);
        if (!good("how to construct or destroy " + m.record->name, call)) return "";
        const std::string self = at + plus(call->this_offset);
        std::string s = "    lr_call(" + str(will_call(case_of(*f, call->variant, f == m.other ? m.signature : 0))) + ", " + symbol(symbol_name(real_, *f, call->variant)) + ", " + self + ", " + vtt + ", " +
                        str(call->most_derived) + ", 0, " + self + ");\n";
        if (!call->leaves_virtual_bases) return s;
        const Result<RecordLayout> layout = record_layout(real_, *m.record);
        for (size_t i = layout->virtual_bases.size(); i--;) {
            const Made& b = *by_record_.at(layout->virtual_bases[i].record);
            s += structor(b, b.dtor, ObjectRole::Base, at + plus(static_cast<int64_t>(layout->virtual_bases[i].offset)));
        }
        return s;
    }

    // A class of our own over these bases, by VirtualTables: what C++ does in the constructor and destructor of `m`.
    std::string by_hand(const Made& m, bool begins, unsigned row) {
        const Record& r = *m.record;
        const Result<VirtualTables> tables = virtual_tables(real_, r);
        const Result<RecordLayout> layout = record_layout(real_, r);
        std::string s, stores;
        const auto put = [&](uint64_t at, const SpecialSymbol& what, uint64_t point) {
            return "    lr_put_address(p" + plus(static_cast<int64_t>(at)) + ", static_cast<const char*>(" + symbol(symbol_name(real_, what)) + ")" + plus(static_cast<int64_t>(point)) + ");\n";
        };
        for (const Vtable& t : tables->vtables) stores += put(t.vptr_offset, t.symbol, t.address_point);
        for (const VtorDisp& v : tables->vtordisps) stores += "    memset(p" + plus(static_cast<int64_t>(v.offset)) + ", 0, 4);\n";
        std::vector<std::string> parts;
        SpecialSymbol vtt;
        vtt.kind = SpecialKind::Vtt;
        vtt.record = &r;
        const auto part = [&](const Record* b, uint64_t offset) {
            const Made& of = *by_record_.at(b);
            std::string sub = "nullptr";
            for (const SubVtt& v : tables->sub_vtts)
                if (v.base == b && v.offset == offset) sub = "static_cast<const char*>(" + symbol(symbol_name(real_, vtt)) + ")" + plus(v.first * 8);
            parts.push_back(structor(of, begins ? row && of.other ? of.other : of.plain : of.dtor, ObjectRole::Base, "p" + plus(static_cast<int64_t>(offset)), sub));
        };
        std::vector<const Record*> shared;
        collect_virtual_bases(r, shared);
        for (const Record* b : shared)
            for (const RecordLayout::VirtualBase& v : layout->virtual_bases)
                if (v.record == b) part(b, v.offset);
        for (size_t i = 0; i < r.bases.size(); ++i)
            if (!r.bases[i].is_virtual) part(r.bases[i].record, layout->base_offsets[i]);
        const std::string self = "reinterpret_cast<" + r.name + "*>(p)";
        if (begins) {
            for (const VbTable& t : tables->vbtables) s += put(t.vbptr_offset, t.symbol, 0);
            for (const std::string& p : parts) s += p;
            return s + stores + "    " + self + "->f = " + field_value(m, row) + ";\n    " + began(m, row, self) + "\n";
        }
        s = stores + "    " + ended(m, self) + "\n";
        for (size_t i = parts.size(); i--;) s += parts[i];
        return s;
    }

    // A call of the operator that allocation() names, for so many objects. `address` is what to free.
    std::string allocates(QualType type, Operator which, const std::string& address, uint64_t count) {
        const Result<Allocation> a = allocation_of(type, which);
        if (!good("the operator for " + spell(type), a)) return "";
        const Function& f = *a->function;
        const Result<std::string> name = symbol_name(real_, f, StructorVariant::Complete);
        const Result<CallPlan> plan = call_plan(session_, f, StructorVariant::Complete, {});
        if (!good("the operator for " + spell(type), name) || !has_plan(*name, plan)) return "";
        const auto known = known_operators_.insert(std::make_pair(*name, cases_made_));
        const std::string size = std::to_string(a->size(count));
        std::string s = "    lr_words[0] = (LrWord)(" + (address.empty() ? size : address) + ");\n";
        std::string values;
        for (size_t i = 0; i < f.type->params.size(); ++i) {
            values += value_row(plan->args[i], 8, "(const LrByte*)&lr_words[" + str(static_cast<int64_t>(i)) + "]", "lr_ones", f.type->params[i]);
            if (i) s += "    lr_words[" + str(static_cast<int64_t>(i)) + "] = " + (f.type->params[i].type->kind == TypeKind::Enum ? std::to_string(a->align) : size) + ";\n";
        }
        if (known.second) add_case(*plan, *name, f.type->params, values);
        return s + "    lr_call(" + str(will_call(known.first->second)) + ", " + symbol(name) + ", nullptr, nullptr, 0, 0, nullptr);\n";
    }

    // ---- Scenarios ----

    struct Way {
        std::string make, end; // bodies: `return` the object; `p` is it
    };
    void scenario(const std::string& name, const std::string& bytes, const Way& native, const Way& said, bool pairs = false) {
        const std::string id = str(scenarios_made_++);
        const Way* const ways[] = {&native, &said};
        for (int i = 0; i < 2; ++i)
            code_ += "static LR_NOINLINE void* lr_make" + str(i) + "_" + id + "() {\n" + ways[i]->make + "}\nstatic LR_NOINLINE void lr_end" + str(i) + "_" + id + "(void* at) {\n    char* const p = static_cast<char*>(at);\n    (void)p;\n" +
                     ways[i]->end + "}\n";
        scenarios_ += "    {\"" + name + "\", {lr_make0_" + id + ", lr_make1_" + id + "}, {lr_end0_" + id + ", lr_end1_" + id + "}, " + (pairs ? "true" : "false") + ", \"" + bytes + "\"},\n";
        program_.cases += pairs ? 1 : 3;
        program_.plan(pairs ? 1 : 2 * 3); // the log of each other way, and for one class the bytes, too
    }
    // See LrScenario::bytes.
    std::string bytes_of(const Record& r) {
        const Result<RecordLayout> layout = record_layout(real_, r);
        const Result<VirtualTables> tables = virtual_tables(real_, r);
        if (!good("the layout of " + r.name, layout)) return "";
        std::string bytes(static_cast<size_t>(layout->size), 'x');
        fields_of(r, 0, bytes);
        for (const RecordLayout::VirtualBase& v : layout->virtual_bases) fields_of(*v.record, v.offset, bytes);
        if (tables) {
            for (const Vtable& t : tables->vtables) bytes.replace(static_cast<size_t>(t.vptr_offset), 8, 8, 'p');
            for (const VbTable& t : tables->vbtables) bytes.replace(static_cast<size_t>(t.vbptr_offset), 8, 8, 'p');
            for (const VtorDisp& v : tables->vtordisps) bytes.replace(static_cast<size_t>(v.offset), 4, 4, 'd');
        }
        return bytes;
    }
    void fields_of(const Record& r, uint64_t at, std::string& bytes) {
        const Result<RecordLayout> layout = record_layout(real_, r);
        for (size_t i = 0; i < r.fields.size(); ++i) {
            const size_t size = static_cast<size_t>(layout_of(real_, r.fields[i].type)->size);
            bytes.replace(static_cast<size_t>(at + layout->field_bit_offsets[i] / 8), size, size, 'f');
        }
        for (size_t i = 0; i < r.bases.size(); ++i)
            if (!r.bases[i].is_virtual) fields_of(*r.bases[i].record, at + layout->base_offsets[i], bytes);
    }
    static std::string way_text(const std::string& var, const PointerWay& way) {
        std::string s;
        for (const PointerStep& step : way) {
            const std::string number = step.size == 8 ? "lr_number_at<long long>(" : "lr_number_at<int>(";
            if (step.kind == PointerStep::Add) s += "    " + var + " += " + str(step.offset) + ";\n";
            else if (step.kind == PointerStep::AddLoaded) s += "    " + var + " += " + number + "lr_address_at(" + var + ")" + plus(step.offset) + ");\n";
            else s += "    " + var + " -= " + number + var + plus(step.offset) + ");\n";
        }
        return s;
    }
    // `delete` through a pointer `q` to `from`, by its table. `returned` is what a Microsoft destructor gives back.
    std::string by_table(const Made& from, const VirtualCall& call, StructorVariant variant, const std::string& q, const std::string& returned) {
        return "    char* q = " + q + ";\n    char* self = q;\n" + way_text("q", call.to_vptr) + way_text("self", call.to_this) + "    lr_call(" + str(will_call(case_of(*from.dtor, variant, 0))) + ", lr_address_at(lr_address_at(q)" + plus(call.slot) +
               "), self, nullptr, 0, " + str(call.flags) + ", " + returned + ");\n";
    }

    void play(const Made& m) {
        const Record& r = *m.record;
        const std::string n = r.name, star = "(" + n + "*)p", bytes = bytes_of(r);
        const QualType type = c_.record(&r);
        const Result<RecordTraits> traits = record_traits(real_, r);
        const Result<RecordLayout> layout = record_layout(real_, r);
        const std::string size = str(static_cast<int64_t>(layout->size)), room = "    char* const p = static_cast<char*>(lr_get('p', 0, " + size + ", " + str(static_cast<int64_t>(layout->align)) + "));\n";
        const bool tables = m.dtor && m.dtor->is_virtual;
        for (unsigned row : {0u, m.signature}) {
            if (row == 0 && m.signature && r.bases.empty()) continue; // like the class without that signature
            const Function* const ctor = row ? m.other : m.plain;
            const std::string args = !m.plain ? "" : arguments(rows_of_[row]), title = n + args;
            // An object in memory that is there.
            const Way placed = {room + "    return ::new (LrPlace{p}) " + n + args + ";\n", m.dtor ? "    ((" + star + "))->" + n + "::~" + n + "();\n" : ""};
            if (m.plain) scenario(title, bytes, placed, Way{room + structor(m, ctor, ObjectRole::Complete, "p") + "    return p;\n", structor(m, m.dtor, ObjectRole::Complete, "p")});
            if (m.plain && !m.ours && !r.bases.empty()) scenario(title + " from its bases", bytes, placed, Way{room + by_hand(m, true, row) + "    return p;\n", by_hand(m, false, row)});
            if (tables && m.ours) { // C++ needs them for a delete
                Asking(program_, title).skipped("a class that is only declared has no tables");
                continue;
            }
            // new and delete
            const std::string makes = allocates(type, Operator::New, "", 1) + "    char* const p = lr_result_address();\n" + structor(m, ctor, ObjectRole::Complete, "p") + "    return p;\n";
            const Way native = {"    return new " + n + args + ";\n", "    delete " + star + ";\n"};
            if (!tables) {
                scenario("new and delete of " + title, bytes, native, Way{makes, structor(m, m.dtor, ObjectRole::Complete, "p") + allocates(type, Operator::Delete, "p", 1)});
                continue;
            }
            const Subobjects all(r);
            const std::map<const Record*, unsigned> times = all.copies();
            for (const Subobjects::Node& node : all.nodes) { // not by the map: its order changes from run to run
                const Made& from = *by_record_.at(node.record);
                if (times.at(node.record) != 1) {
                    Asking(program_, title).skipped(kTwice);
                    continue;
                }
                if (!from.dtor->is_virtual) {
                    Asking(program_, title).skipped("a delete through a base needs a virtual destructor there");
                    continue;
                }
                const Result<VirtualCall> call = virtual_call(session_, *node.record, from.dtor, StructorVariant::Deleting);
                if (!good("delete through " + from.record->name, call)) continue;
                const std::string q = "(" + from.record->name + "*)" + star;
                scenario("new of " + title + " and delete through " + from.record->name, bytes, Way{native.make, "    delete " + q + ";\n"},
                         Way{makes, by_table(from, *call, StructorVariant::Deleting, "(char*)" + q, "p")});
            }
        }
        if (tables && m.ours) return;
        array_of(m, *layout, false);
        if (r.bases.empty() && !request_.drops_group()) array_of(m, *layout, true); // or a mistake
    }

    // An array of three objects, or `nested`, of two arrays of three.
    void array_of(const Made& m, const RecordLayout& layout, bool nested) {
        const std::string n = m.record->name, size = str(static_cast<int64_t>(layout.size)), one = bytes_of(*m.record);
        const int64_t many = nested ? 6 : 3;
        std::string bytes;
        for (int64_t i = 0; i < many; ++i) bytes += one;
        const QualType object = c_.record(m.record), type = nested ? QualType(c_.array(object, 3)) : object;
        const Result<ArrayCookie> cookie = cookie_of(type);
        if (!m.dtor && real_.facts.cookies_ignore_aligned_delete && !cookie && cookie.error().code == Errc::Unsupported) {
            Asking(program_, "the cookie of " + n).declined(cookie.error()); // refusals() has one that must be
            return;
        }
        if (runs_in_optimizer(m)) in_optimizer(m, type, layout, nested);
        if (!good("the cookie of " + n, cookie)) return;
        const int64_t front = static_cast<int64_t>(cookie->size);
        const std::string step = "p + i * " + size, count = str(many);
        std::string make = allocates(type, Operator::NewArray, "", static_cast<uint64_t>(many)) + "    char* const memory = lr_result_address();\n    char* const p = memory" + plus(front) + ";\n";
        if (cookie->count_offset >= 0) make += "    lr_put_word(memory" + plus(cookie->count_offset) + ", " + count + ");\n";
        if (cookie->element_size_offset >= 0) make += "    lr_put_word(memory" + plus(cookie->element_size_offset) + ", " + size + ");\n";
        make += "    for (int i = 0; i < " + count + "; ++i) {\n    (void)i;\n" + structor(m, m.plain, ObjectRole::Complete, step) + "    }\n    return p;\n";
        std::string end = "    char* const memory = p" + plus(-front) + ";\n    const long long count = " + (cookie->count_offset >= 0 ? "lr_number_at<long long>(memory" + plus(cookie->count_offset) + ")" : count) +
                          ";\n    (void)count;\n";
        if (cookie->count_offset >= 0) end += "    lr_check_count(" + str(m.id) + ", count, " + count + ");\n", program_.plan(2); // in two of the ways
        end += "    for (int i = " + count + "; i--;) {\n" + structor(m, m.dtor, ObjectRole::Complete, step) + "    }\n" + allocates(type, Operator::DeleteArray, "memory", static_cast<uint64_t>(many));
        const Way native = nested ? Way{"    return new " + n + "[2][3];\n", "    delete[] (" + n + "(*)[3])p;\n"} : Way{"    return new " + n + "[3];\n", "    delete[] (" + n + "*)p;\n"};
        const std::string title = (nested ? "an array of arrays of " : "an array of ") + n;
        scenario(title, bytes, native, Way{make, end});
        if (!m.dtor || !m.dtor->is_virtual) return;
        const Result<VirtualCall> call = virtual_call(session_, *m.record, m.dtor, StructorVariant::VectorDeleting);
        const std::string what = "the destructor for arrays in the table of " + n;
        if (!microsoft_ || real_.facts.tables_have_scalar_destructors) refused(what, call, Errc::InvalidInput);
        else if (good(what, call)) scenario(title + " by its table", bytes, native, Way{make, by_table(m, *call, StructorVariant::VectorDeleting, "p", "p" + plus(-front))});
    }

    // For a compiler whose programs cannot run here. The table of a class is no number, and what a base does is no other than
    // what the class would do.
    static bool runs_in_optimizer(const Made& m) { return m.record->bases.empty() && !m.ours && !m.who && !(m.dtor && m.dtor->is_virtual); }
    // All of it is asked whatever the library answers, also where it says that there is nothing: the comparisons are counted here.
    void in_optimizer(const Made& m, QualType type, const RecordLayout& layout, bool nested) {
        const std::string n = m.record->name, no = "~size_t(0)", which = (nested ? "an array of arrays of " : "an array of ") + n;
        const uint64_t many = nested ? 6 : 3;
        const int words = 8; // of the memory: the cookie of the largest alignment here
        program_.plan_compiled(static_cast<uint64_t>(words) + 9);
        std::string text;
        const QualType object = c_.record(m.record);
        const Result<ArrayCookie> cookie = cookie_of(type);
        const Result<Allocation> makes = allocation_of(type, Operator::NewArray), frees = allocation_of(type, Operator::DeleteArray),
                                 makes_one = allocation_of(object, Operator::New), frees_one = allocation_of(object, Operator::Delete);
        // Each is missed under its own name; nothing below has an answer then.
        const bool has_cookie = good("the cookie of " + which, cookie), has_new = good("new of " + which, makes), has_delete = good("delete of " + which, frees),
                   has_new_one = good("new of " + n, makes_one), has_delete_one = good("delete of " + n, frees_one);
        if (!has_cookie || !has_new || !has_delete || !has_new_one || !has_delete_one) return;
        const auto takes = [](const Allocation& a, bool align) {
            for (size_t i = 1; i < a.function->type->params.size(); ++i)
                if ((a.function->type->params[i].type->kind == TypeKind::Enum) == align) return true;
            return false;
        };
        const auto number = [](uint64_t v) { return std::to_string(v); };
        const auto equal = [&](const std::string& what, const std::string& library, const std::string& compiler) {
            text += "    lr_equal(\"" + what + "\", " + library + ", " + compiler + ");\n";
        };
        const auto aligned = [&](const Allocation& a) { return takes(a, true) ? number(a.align) : "0"; };
        const auto sized = [&](const Allocation& a, uint64_t count) { return takes(a, false) ? number(a.size(count)) : no; };
        text += "    {\n    for (int i = 0; i < " + str(words) + "; ++i) reinterpret_cast<size_t*>(lr_arena)[i] = 77;\n    " +
                   (nested ? n + "(*p)[3] = new " + n + "[2][3];\n" : n + "* p = new " + n + "[3];\n") + "    lr_seen = p;\n";
        equal("memory for " + which, number(makes->size(many)), "lr_size");
        equal("alignment asked for " + which, aligned(*makes), "lr_align");
        equal("start " + number(cookie->size) + " of " + which, "1", "reinterpret_cast<unsigned char*>(p) == lr_got" + plus(static_cast<int64_t>(cookie->size)));
        for (int word = 0; word < words; ++word)
            equal("word " + str(word) + " in front of " + which, word * 8 == cookie->count_offset ? number(many) : word * 8 == cookie->element_size_offset ? number(layout.size) : "77",
                  "reinterpret_cast<size_t*>(lr_arena)[" + str(word) + "]");
        text += "    delete[] p;\n";
        equal("size freed of " + which, sized(*frees, many), "lr_size");
        equal("alignment freed of " + which, aligned(*frees), "lr_align");
        text += "    " + n + "* q = new " + n + ";\n    lr_seen = q;\n";
        equal("memory for " + n, number(makes_one->size(1)), "lr_size");
        equal("alignment asked for " + n, aligned(*makes_one), "lr_align");
        text += "    delete q;\n";
        equal("size freed of " + n, sized(*frees_one, 1), "lr_size");
        equal("alignment freed of " + n, aligned(*frees_one), "lr_align");
        arrays_.push_back(text + "    }\n");
    }

    // ---- What there is ----

    std::vector<const Made*> first_; // without bases: plain, with a virtual destructor, and both again declared only

    void plain_classes() {
        for (bool ours : {false, true})
            for (bool is_virtual : {false, true})
                for (unsigned signature = 0; signature < rows_of_.size(); ++signature) {
                    Wish w;
                    w.virtual_dtor = is_virtual;
                    w.ours = ours;
                    w.signature = signature;
                    if (const Made* m = make(w)) {
                        play(*m);
                        if (signature) first_.push_back(m);
                    }
                }
        for (unsigned align : {16, 32, 64})
            for (bool is_virtual : {false, true}) {
                Wish w;
                w.align = align;
                w.virtual_dtor = is_virtual;
                if (const Made* m = make(w)) play(*m);
            }
    }

    // Itanium: the tables of a class below would need tables and thunks that nobody defines.
    bool can_be_ours(const Record& r) const { return microsoft_ || !has_virtual_bases(r) || !has_virtual_functions(r); }

    const Made* derive(const std::vector<Base>& bases, unsigned signature, bool virtual_dtor, bool ours) {
        Wish w;
        w.bases = bases;
        w.signature = signature;
        w.virtual_dtor = virtual_dtor;
        if (ours) {
            Record trial;
            trial.bases = bases;
            w.ours = can_be_ours(trial) && !virtual_dtor;
        }
        const Made* const m = make(w);
        if (m) play(*m);
        return m;
    }

    void hierarchies() {
        // Every pair of the first ones, each virtual or not; the lists of arguments take turns.
        std::vector<const Made*> second;
        unsigned turn = 0;
        const size_t kinds[] = {0, 4, 8, 12}; // in first_: four lists of arguments for each kind
        for (size_t a : kinds)
            for (int b = -1; b < 4; ++b)
                for (unsigned way = 0; way < (b < 0 ? 2u : 4u); ++way) {
                    if (first_.size() < 16) return program_.is_wrong("the classes of the lifetime check: there are only " + std::to_string(first_.size()));
                    std::vector<Base> bases(1, base(first_[a + turn % 4], way & 1));
                    if (b >= 0) bases.push_back(base(first_[kinds[b] + (turn + 1) % 4], (way & 2) != 0));
                    ++turn;
                    if (const Made* m = derive(bases, turn % 5, turn % 7 == 0, false)) second.push_back(m);
                    if (const Made* m = derive(bases, (turn + 2) % 5, false, true))
                        if (m->ours) second.push_back(m);
                }
        // What derives from those: alone, and two over one base that they share.
        const std::vector<const Made*> all = second;
        for (size_t i = 0; i < all.size(); ++i) {
            ++turn;
            derive(std::vector<Base>(1, base(all[i], i % 3 == 0)), turn % 5, false, false);
        }
        for (size_t kind : kinds)
            for (unsigned way = 0; way < 4; ++way) {
                const Made* const shared = first_[kind + way];
                const Made *const left = derive({base(shared, true)}, 1 + way, way & 1, kind >= 8), *const right = derive({base(shared, true)}, 1 + (way + 1) % 4, false, false);
                if (!left || !right) continue;
                const Made* const both = derive({base(left, false), base(right, (way & 2) != 0)}, 1 + (way + 2) % 4, false, false);
                if (both) derive({base(first_[(kind + 4) % 16], false), base(both, (way & 1) != 0)}, way + 1, false, false);
            }
        // A virtual destructor in the second table of a virtual base.
        Wish without, with;
        without.polymorphic = with.virtual_dtor = true;
        const Made *const first = make(without), *const other = make(with);
        if (first && other) {
            play(*first);
            const Made* const middle = derive({base(first, false), base(other, false)}, 1, false, false);
            const Made* const below = middle ? derive({base(middle, true)}, 2, false, false) : nullptr;
            if (below) derive({base(first_[4], false), base(below, true)}, 3, false, false);
        }
        std::vector<const Made*> pool;
        for (const Made& m : made_)
            if (m.dtor && !(m.ours && !can_be_ours(*m.record))) pool.push_back(&m);
        program_.of_seed = true;
        for (unsigned n = 0; n < request_.count / 4; ++n) {
            std::vector<Base> bases;
            std::vector<const Record*> used;
            for (unsigned k = 1 + random_.below(3); k; --k) {
                const Made* const m = random_.pick(pool);
                const bool is_virtual = random_.chance(50);
                if (std::count(used.begin(), used.end(), m->record)) continue;
                used.push_back(m->record);
                bases.push_back(base(m, is_virtual));
            }
            Record trial;
            trial.bases = bases;
            const Subobjects all_of(trial);
            if (all_of.nodes.size() > 12 || !reachable(trial)) continue;
            const unsigned signature = random_.below(5);
            if (const Made* m = derive(bases, signature, random_.chance(20), false)) pool.push_back(m);
        }
        program_.of_seed = false;
    }
    // Whether no base is there twice: C++ could not name some constructors then.
    static bool reachable(const Record& r) {
        for (const auto& times : Subobjects(r).copies())
            if (times.second > 1) return false;
        return true;
    }

    // Every set of up to two operators of its own for each pair of new and delete, on small and on over-aligned classes.
    void operators() {
        std::vector<Op> forms;
        for (bool size : {false, true})
            for (bool align : {false, true})
                if (!align || real_.target.cxx_std >= 17) forms.push_back(Op{Operator::Delete, size, align});
        for (unsigned align : {0, 16, 32})
            for (bool structors : {false, true})
                for (size_t a = 0; a <= forms.size(); ++a)
                    for (size_t b = a; b <= forms.size(); ++b) {
                        if (a == b && a < forms.size()) continue;
                        Wish w;
                        w.align = align;
                        w.structors = structors;
                        for (size_t f : {a, b}) {
                            if (f == forms.size()) continue;
                            w.ops.push_back(forms[f]);
                            Op op = forms[f];
                            op.which = Operator::DeleteArray;
                            w.ops.push_back(op);
                        }
                        const Made* const m = make(w);
                        if (!m) continue;
                        play(*m);
                        if (a + 1 != b || structors) continue;
                        Wish below; // finds them in its base
                        below.bases.push_back(base(m, false));
                        below.structors = false;
                        if (const Made* d = make(below)) play(*d);
                    }
        for (unsigned align : {0, 32}) {
            Wish w;
            w.align = align;
            w.ops = {Op{Operator::New, false, false}, Op{Operator::NewArray, false, false}};
            if (const Made* m = make(w)) play(*m);
            if (real_.target.cxx_std < 17 || !align) continue;
            w.ops.insert(w.ops.end(), {Op{Operator::New, false, true}, Op{Operator::NewArray, false, true}});
            if (const Made* m = make(w)) play(*m);
        }
    }

    // Destructors of ours in a table of ours, which C++ calls for every kind of delete, next to a class that is all C++.
    void tables() {
        for (unsigned way = 0; way < 4; ++way) {
            Wish w;
            w.virtual_dtor = w.quiet = true;
            w.align = way & 1 ? 32 : 0;
            if (way & 2) w.ops = {Op{Operator::Delete, true, false}, Op{Operator::DeleteArray, true, false}};
            const Made* const theirs = make(w);
            if (!theirs) continue;
            w.ours = true;
            w.id = theirs->id;
            const Made* const ours = make(w);
            const std::string n = ours->record->name;
            const Result<VirtualTables> table = virtual_tables(real_, *ours->record);
            const Vtable& t = table->vtables[0];
            const std::string count = str(static_cast<int64_t>(t.entries.size())), point = str(-t.entries.front().offset / 8);
            bodies_ += "static void* lr_table_" + n + "[" + count + "];\nenum { LR_POINT_" + n + " = " + point + " };\n";
            for (size_t i = 0; i < t.entries.size(); ++i)
                if (t.entries[i].kind == VtableEntry::Function) setup_ += "    lr_table_" + n + "[" + str(static_cast<int64_t>(i)) + "] = " + symbol(own_name(*ours, *symbol_name(real_, t.entries[i]))) + ";\n";
            // What the class's own delete calls, and what the global one would.
            Wish without = w; // as large, for what it says about sizes
            without.ours = false;
            without.id = 0;
            without.ops.clear();
            const Made* const global = make(without);
            for (int free = 0; free < 4; ++free) {
                const Made& of = free < 2 ? *ours : *global;
                const Result<Allocation> a = allocation_of(c_.record(of.record), free & 1 ? Operator::DeleteArray : Operator::Delete);
                if (!good("what frees " + of.record->name, a)) {
                    bodies_ += "static void lr_free" + str(free) + "_" + n + "(void*, size_t) {}\n";
                    continue;
                }
                std::string args = "p";
                for (size_t i = 1; i < a->function->type->params.size(); ++i)
                    args += a->function->type->params[i].type->kind == TypeKind::Enum ? ", std::align_val_t(" + std::to_string(a->align) + ")"
                                                                                                   : ", " + std::to_string(a->fixed_size) + " + count * " + std::to_string(a->size_per_element);
                const std::string scope = a->function->scope ? of.record->name : "";
                bodies_ += "static void lr_free" + str(free) + "_" + n + "(void* p, size_t count) { (void)count; " + scope + "::operator delete" + (free & 1 ? "[]" : "") + "(" + args + "); }\n";
            }
            const auto both = [&](const std::string& make, const std::string& end) {
                Way ways[2];
                for (int i = 0; i < 2; ++i) {
                    const std::string name = i ? n : theirs->record->name;
                    const auto named = [&](std::string s) {
                        for (size_t at; (at = s.find('$')) != std::string::npos;) s.replace(at, 1, name);
                        return s;
                    };
                    ways[i].make = "    return " + named(make) + ";\n";
                    ways[i].end = "    " + named(end) + ";\n";
                }
                scenario(end + " with a table of ours for " + n, "", ways[0], ways[1], true);
            };
            both("new $", "delete ($*)p");
            both("new $", "::delete ($*)p");
            both("new $", "(($*)p)->~$()");
            both("new $[3]", "delete[] ($*)p");
            both("new $[3]", "::delete[] ($*)p");
        }
    }

    // What the library must not answer, and what C++ itself refuses.
    void refusals() {
        const auto one = [&](const std::string& name) {
            Record* r = c_.new_record();
            r->name = name;
            r->complete = true;
            Field f;
            f.name = "f";
            f.type = c_.scalar(TypeKind::Int);
            r->fields.push_back(f);
            return r;
        };
        const Op plain = {Operator::Delete, false, false};
        const std::string body = " { int f; ", use = "void lr_use(X* p) { delete p; }\n";
        const auto cxx = [&](const std::string& classes, const std::string& fine) {
            program_.refused.push_back(std::make_pair(prelude() + classes + use, prelude() + fine + use));
        };
        const std::string fine = "struct X {\npublic: int f; static void operator delete(void*); };\n";
        Record* r = one("Deleted");
        add_operator(*r, plain)->is_deleted = true;
        refused("a deleted operator delete", allocation(session_, c_.record(r), Operator::Delete), Errc::InvalidInput);
        cxx("struct X" + body + "static void operator delete(void*) = delete; };\n", fine);
        r = one("Hidden");
        add_operator(*r, plain)->access = Access::Private;
        refused("a private operator delete", allocation(session_, c_.record(r), Operator::Delete), Errc::InvalidInput);
        cxx("struct X {\nprivate: int f; static void operator delete(void*); };\n", fine);
        Record *const left = one("Left"), *const right = one("Right");
        add_operator(*left, plain);
        add_operator(*right, plain);
        r = one("Both");
        for (const Record* b : {left, right}) {
            Base from;
            from.record = b;
            r->bases.push_back(from);
        }
        refused("operators delete from two bases", allocation(session_, c_.record(r), Operator::Delete), Errc::Unsupported);
        const std::string two = "struct L { static void operator delete(void*); }; struct R { static void operator delete(void*); };\nstruct X : L, R {";
        cxx(two + " int f; };\n", two + " using L::operator delete; };\n");
        r = one("Private");
        r->bases.push_back(Base());
        r->bases[0].record = left;
        r->bases[0].access = Access::Private;
        refused("an operator delete of a private base", allocation(session_, c_.record(r), Operator::Delete), Errc::InvalidInput);

        r = one("Destroying");
        Record* const mark = one("destroying_delete_t");
        Scope* const space = c_.new_scope();
        space->name = "std";
        mark->scope = space;
        Function* const f = member(*r, FunctionKind::StaticMethod, c_.scalar(TypeKind::Void), {c_.pointer(c_.record(r)), c_.record(mark)});
        f->op = Operator::Delete;
        refused("a destroying operator delete", allocation(session_, c_.record(r), Operator::Delete), Errc::Unsupported);

        if (real_.facts.cookies_ignore_aligned_delete && real_.target.cxx_std >= 17) {
            r = one("Aligned"); // new[] of GCC writes no count and its delete[] reads one
            r->align = 32;
            add_operator(*r, Op{Operator::DeleteArray, true, true});
            refused("an array whose operator delete[] takes size and alignment", array_cookie(session_, c_.record(r)), Errc::Unsupported);
        }
        const Made& m = made_.front();
        refused("a deleting constructor", call_plan(session_, *m.plain, StructorVariant::Deleting, {}), Errc::InvalidInput);
        FunctionType odd = *m.plain->type;
        odd.conv = real_.facts.call_rules == CallRules::Win64 ? CallConv::SysV64 : CallConv::Win64;
        Function converted = *m.plain;
        converted.type = c_.function(odd)->function;
        refused("a constructor with a convention of its own", call_plan(session_, converted, StructorVariant::Complete, {}), Errc::Unsupported);
        if (!microsoft_) refused("a deleting destructor that is not virtual", call_plan(session_, *m.dtor, StructorVariant::Deleting, {}), Errc::InvalidInput);
        if (!microsoft_) refused("a destructor for arrays", call_plan(session_, *m.dtor, StructorVariant::VectorDeleting, {}), Errc::InvalidInput);
        r = one("Abstract");
        Function* const pure = member(*r, FunctionKind::Method, c_.scalar(TypeKind::Void), {});
        pure->name = "g";
        pure->is_virtual = pure->is_pure = true;
        refused("a complete object of an abstract class", structor_call(session_, *r, FunctionKind::Constructor, ObjectRole::Complete), Errc::InvalidInput);
        refused("an array of an abstract class", array_cookie(session_, c_.record(r)), Errc::InvalidInput);
    }
};
} // namespace

Program check_lifetime(const Request& request) { return Lifetime(request).finish(); }

} // namespace verify
