// Virtual tables. One check compares every entry of every table with the compiler's assembly; the other is a program that
// calls through the tables as the library says, and puts tables of its own in their place.
#include <algorithm>
#include <deque>
#include <set>

#include "src/overriders.hpp" // Subobjects
#include "verify/check.hpp"
#include "verify/generate.hpp"
#include "verify/objects_runtime.hpp"

using namespace linkrule;

namespace verify {

bool can_be_built(const Abi& abi, const Record& r) {
    const Result<RecordTraits> t = record_traits(abi, r);
    if (t && t->abstract) { // by a class below it, which has to build and destroy its virtual bases
        Record below;
        below.complete = true;
        below.bases.push_back(Base());
        below.bases[0].record = &r;
        below.default_ctor = Special::Defaulted;
        const Result<RecordTraits> b = record_traits(abi, below);
        if (!b || b->default_ctor.state != RecordTraits::Member::Usable || b->dtor.state != RecordTraits::Member::Usable) return false;
    }
    return t && t->dynamic && t->default_ctor.state == RecordTraits::Member::Usable && t->dtor.state == RecordTraits::Member::Usable;
}

// The copy constructor of a class copies its fields, its own bases and all virtual ones. cl cannot write it (error C2594) if one
// of these bases is in the class a second time.
static bool cl_copies(const Record& r) {
    const Subobjects all(r);
    const std::map<const Record*, unsigned> times = all.copies();
    for (const auto& base : all.virtuals)
        if (times.at(base.first) != 1) return false;
    for (const Base& b : r.bases)
        if (times.at(b.record) != 1 || !cl_copies(*b.record)) return false;
    for (const Field& f : r.fields) {
        const Type* t = f.type.type;
        while (t->kind == TypeKind::Array) t = t->element.type;
        if (t->kind == TypeKind::Record && !cl_copies(*t->record)) return false;
    }
    return true;
}

// GCC cannot write a copy constructor for a class with `T x[]`, whatever T is ("initializer for flexible array member").
// Asked: 13.1, 13.2 and 15.2 for Windows. The others are taken to be the same, which can only cost a class.
// It has nothing to write where the copy is trivial, or for `T x[0]`, and one that a user wrote is not its own.
static bool gcc_copies(const Abi& abi, const Record& r) {
    const Result<RecordTraits> t = record_traits(abi, r);
    if (r.copy_ctor == Special::UserProvided || (t && t->copy_ctor.trivial)) return true;
    for (const Base& b : r.bases)
        if (!gcc_copies(abi, *b.record)) return false;
    for (const Field& f : r.fields) {
        const Type* type = f.type.type;
        if (type->kind == TypeKind::Array && type->unsized) return false;
        while (type->kind == TypeKind::Array && type->count) type = type->element.type;
        if (type->kind == TypeKind::Record && !gcc_copies(abi, *type->record)) return false;
    }
    return true;
}

static bool copies_in_cxx(const Abi& abi, const Record& r) {
    const Result<RecordTraits> t = record_traits(abi, r);
    // Else the tables are where its copy constructor is, and that is nowhere.
    const bool defined = r.copy_ctor != Special::UserProvided &&
                         std::none_of(r.more_copy_ctors.begin(), r.more_copy_ctors.end(), [](const CopyFunction& f) { return f.written == Special::UserProvided; });
    return t && t->dynamic && !t->abstract && defined && t->copy_ctor.state == RecordTraits::Member::Usable && t->dtor.state == RecordTraits::Member::Usable;
}
bool gcc_refuses_copy(const Abi& abi, const Record& r) { return abi.target.compiler == Compiler::Gcc && copies_in_cxx(abi, r) && !gcc_copies(abi, r); }
bool can_be_copied(const Abi& abi, const Record& r) {
    return copies_in_cxx(abi, r) && !gcc_refuses_copy(abi, r) && (abi.target.compiler != Compiler::Msvc || cl_copies(r));
}

const char* why_no_object(const Abi& abi, const Record& r) {
    const Result<RecordTraits> t = record_traits(abi, r);
    if (t && t->abstract) return "an abstract class has no object of its own";
    return can_be_built(abi, r) ? nullptr : "no object can be made of this class";
}

bool can_be_base(const Abi& abi, const Record& r) { return abi.target.compiler == Compiler::Gcc || !holds_empty_array(r, abi.target.compiler != Compiler::Msvc); }

std::string making(const Record& r, bool abstract, bool only_copied) {
    const std::string use = "LrUse" + r.name;
    if (abstract) return "struct " + use + " final : " + r.name + " { " + use + "(); };\n" + use + "::" + use + "() {}\n";
    if (only_copied) return "void lr_copy_" + r.name + "(void* p, const " + r.name + "& x) { new (LrPlace{p}) " + r.name + "(x); }\n";
    return "void lr_make_" + r.name + "(void* p) { new (LrPlace{p}) " + r.name + "; }\n";
}

bool has_broken_tables(const Abi& abi, const Record& r) {
    if (abi.facts.cxx_abi != CxxAbi::Microsoft || abi.target.compiler != Compiler::Clang) return false;
    for (const Function* f : r.methods)
        if (f->is_deleted) return true;
    for (const Base& b : r.bases)
        if (has_broken_tables(abi, *b.record)) return true;
    return false;
}

// Where the table is that the new functions of the class go into: its own, or that of the first base with one. -1 for none.
static int64_t own_table(const Abi& abi, const Record& r) {
    const Result<RecordLayout> layout = record_layout(abi, r);
    if (!layout) return -1;
    for (size_t i = 0; i < r.bases.size(); ++i) {
        const int64_t inside = r.bases[i].is_virtual ? -1 : own_table(abi, *r.bases[i].record);
        if (inside >= 0) return static_cast<int64_t>(layout->base_offsets[i]) + inside;
    }
    return layout->vptr_offset;
}

bool has_new_function_in_moved_table(const Abi& abi, const Record& r) {
    if (abi.facts.cxx_abi != CxxAbi::Microsoft || abi.target.compiler != Compiler::Clang) return false;
    for (const Base& b : r.bases)
        if (has_new_function_in_moved_table(abi, *b.record)) return true;
    for (const Field& f : r.fields)
        if (const Record* record = record_of(f.type))
            if (record != &r && has_new_function_in_moved_table(abi, *record)) return true;
    for (const Function* f : r.methods) {
        std::vector<std::pair<const Record*, const Function*>> overridden;
        find_overridden(r, *f, overridden);
        if (f->is_virtual && overridden.empty()) return own_table(abi, r) > 0;
    }
    return false;
}

Result<VirtualTables> whole_tables(const Session& session, const Record& record) {
    Result<VirtualTables> tables = virtual_tables(session, record);
    if (!tables) return tables;
    Abi all = session.abi();
    all.facts.vtordisp_thunks_are_partial = false;
    Result<VirtualTables> whole = tables;
    for (size_t t = 0; t < tables->vtables.size(); ++t)
        for (size_t e = 0; e < tables->vtables[t].entries.size(); ++e) {
            VtableEntry& entry = tables->vtables[t].entries[e];
            if (!entry.symbol.unknown) continue;
            if (!whole || whole->vtables[t].entries[e].symbol.unknown) whole = virtual_tables(all, record);
            if (!whole) return whole;
            entry = whole->vtables[t].entries[e];
        }
    return tables;
}

namespace {
// Request::mistake: a class whose earlier names, or the __unaligned behind its functions, nobody told the library about. For a class that
// is written out already.
void forget(const Request& request, const Record& r) {
    if (request.mistake == "earlier_names_unsaid") const_cast<Record&>(r).earlier_names.clear();
    if (request.mistake != "unaligned_unsaid") return;
    static std::deque<FunctionType> types; // the old ones are those of other classes, too
    for (const Function* f : r.methods) {
        if (!(f->type->this_quals & QualUnaligned)) continue;
        types.push_back(*f->type);
        types.back().this_quals &= ~unsigned(QualUnaligned);
        const_cast<Function*>(f)->type = &types.back();
    }
}

void generate(Generator& generator, const Request& request) {
    generator.every_small_table();
    generator.every_earlier_name();
    generator.every_small_hierarchy();
    generator.every_restricted_override();
    generator.every_unaligned_override();
    generator.every_vtordisp_pragma();
    Features features;
    features.bases = features.overriding = true;
    generator.random_records(request.count * 3, features);
    generator.every_moved_base();
    generator.random_vtordisps(request.count);
}

// What Record::earlier_names cannot mean has to be refused, not left out: a name behind the end, and one of no function.
std::string refusals(const Abi& abi, const Abi& real) {
    if (abi.facts.cxx_abi != CxxAbi::Microsoft) return "";
    Context context;
    FunctionType type;
    type.result = context.scalar(TypeKind::Void);
    Record r;
    r.name = "Refused", r.complete = true;
    Function f;
    f.name = "f", f.kind = FunctionKind::Method, f.is_virtual = true;
    f.scope = context.scope_of(&r), f.type = context.function(type)->function;
    r.methods.push_back(&f);
    std::string wrong;
    for (size_t shape = 0; shape < 4; ++shape) { // in front of f, behind it, behind the end, and of nothing
        EarlierName name;
        name.function = shape == 3 ? nullptr : &f, name.before = shape % 3;
        r.earlier_names.assign(1, name);
        const Result<VirtualTables> tables = virtual_tables(abi, r);
        if (shape < 2 ? bool(tables) : !tables && tables.error().code == Errc::InvalidInput) continue;
        wrong += "earlier name " + std::to_string(shape) + (tables ? " is accepted" : ": " + tables.error().message) + "\n";
    }
    EarlierName used;
    used.function = &f, used.what = EarlierName::Used;
    r.earlier_names.assign(1, used);
    const Result<VirtualTables> tables = virtual_tables(abi, r); // cl has no slot for f then
    if (bool(tables) == (real.target.compiler == Compiler::Msvc)) wrong += std::string("a used name is ") + (tables ? "answered\n" : "declined\n");
    return wrong;
}

// A mistake on purpose: the library declines what it can answer.
bool forgotten(const Request& request, const VirtualTables& tables, Asking& asking) {
    if (request.mistake != "virtual_bases_declined" || (tables.vtt.empty() && tables.vbtables.empty())) return false;
    asking.declined(Error{Errc::Unsupported, "a virtual base"});
    return true;
}

class Tables {
public:
    Tables(const Request& request, Program& program) : request_(request), session_(request.session), abi_(request.abi), program_(program) {}

    // Of a class that is `asked` for the compiler has to have every table that an object of it needs.
    void add(const Record& r, bool abstract, bool asked) {
        Asking asking(program_, "the tables of " + r.name);
        const Result<VirtualTables> tables = virtual_tables(session_, r);
        if (!tables) return asking.declined(tables.error());
        if (forgotten(request_, *tables, asking)) return;
        const size_t before = program_.tables.size();
        counts_ = asked;
        partly_ = 0;
        add(r, *tables, abstract, asked, asking);
        asking.compare("", static_cast<unsigned>(program_.tables.size() - before) - partly_);
    }

private:
    const Request& request_;
    const Session& session_;
    const Abi& abi_;
    Program& program_;
    bool counts_ = true;
    unsigned partly_ = 0; // entries of this class whose thunk the library does not know

    void add(const Record& r, const VirtualTables& answer, bool abstract, bool asked, Asking& asking) {
        const VirtualTables* const tables = &answer;
        for (const VbTable& t : tables->vbtables)
            if (!asked || abstract) unused(t.symbol); // only a whole object uses these
        for (const Vtable& t : tables->vtables)
            if (!asked || (abstract && !tables->vtt.empty())) unused(t.symbol);
        for (const ConstructionVtables& c : tables->constructions)
            if (!asked || abstract) unused(c.symbol);
        const bool itanium = abi_.facts.cxx_abi == CxxAbi::Itanium;
        add_group(tables->vtables, asking);
        for (const ConstructionVtables& c : tables->constructions) add_group(c.tables, asking);
        for (const VbTable& t : tables->vbtables) {
            const std::string table = name(symbol_name(session_, t.symbol));
            for (size_t i = 0; i < t.entries.size(); ++i) add_word(table, static_cast<int64_t>(i * 4), std::to_string(t.entries[i]));
        }
        if (!itanium || !has_virtual_bases(r)) return;
        SpecialSymbol vtt;
        vtt.kind = SpecialKind::Vtt;
        vtt.record = &r;
        const std::string table = name(symbol_name(session_, vtt));
        for (size_t i = 0; i < tables->vtt.size(); ++i) {
            const VttEntry& e = tables->vtt[i];
            const Vtable& to = e.construction < 0 ? tables->vtables[e.table] : tables->constructions[static_cast<size_t>(e.construction)].tables[e.table];
            add_word(table, static_cast<int64_t>(i * abi_.facts.pointer_size), name(symbol_name(session_, to.symbol)) + "+" + std::to_string(to.address_point));
        }
        if (!asked || abstract) unused(vtt);
    }
    static std::string name(const Result<std::string>& n) { return n ? *n : "<" + n.error().message + ">"; }
    void add_word(const std::string& table, int64_t offset, const std::string& value) {
        std::string line = table + "\t" + std::to_string(offset) + "\t" + value;
        for (char& c : line) c = c == ' ' ? '_' : c == '\t' ? ' ' : c;
        program_.tables.push_back(line);
        program_.cases += counts_;
    }
    // The start of the name, which every thunk of the function has, and a star for the rest.
    std::string thunk_of(const VtableEntry& e) const {
        SpecialSymbol some = e.symbol;
        some.unknown = false;
        some.vtordisp_offset = -4; // any
        const std::string plain = name(symbol_name(session_, *e.function, e.variant)), thunk = name(symbol_name(session_, some));
        const size_t length = std::min(plain.size(), thunk.size());
        return plain.substr(0, static_cast<size_t>(std::mismatch(plain.begin(), plain.begin() + static_cast<std::ptrdiff_t>(length), thunk.begin()).first - plain.begin())) + "*";
    }
    void unused(const SpecialSymbol& s) { program_.unused_tables.push_back(name(symbol_name(session_, s))); }
    void add_group(const std::vector<Vtable>& tables, Asking& asking) {
        for (const Vtable& t : tables) {
            const std::string table = name(symbol_name(session_, t.symbol));
            bool stopped = false;
            for (const VtableEntry& e : t.entries) {
                std::string value = std::to_string(e.value);
                if (e.kind >= VtableEntry::TypeInfo && e.kind != VtableEntry::Zero) value = name(symbol_name(session_, e));
                // A bug of Clang: behind a pure or deleted function whose thunk it leaves out, it forgets the other thunks.
                stopped |= abi_.facts.cxx_abi == CxxAbi::Microsoft && abi_.target.compiler == Compiler::Clang &&
                           (e.kind == VtableEntry::Pure || e.kind == VtableEntry::Deleted);
                if (stopped && e.symbol.function) value = "unknown:Clang forgets the thunks behind a pure or deleted function";
                if (e.symbol.unknown) { // compared as far as it is known, and not counted as compared
                    value = thunk_of(e);
                    asking.declined(symbol_name(session_, e).error());
                    ++partly_;
                }
                add_word(table, static_cast<int64_t>(t.address_point) + e.offset, value);
            }
        }
    }
};
} // namespace

Program check_tables(const Request& request) {
    Context context;
    Generator generator(context, request.real, request.seed);
    generate(generator, request);
    generator.every_early_conversion();
    generator.every_implicit_equality(); // not where programs run: nothing of its body could say who it is
    Program program;
    generator.tell(request, program);
    const std::string refused = refusals(request.abi, request.real);
    if (!refused.empty()) program.is_wrong(refused);
    program.source = prelude();
    if (request.real.target.cxx_std >= 20) program.source += R"(
#if defined(_MSC_VER) && !defined(__clang__)
#include <compare> // cl takes nothing else
#else
namespace std { // not every target has it here, and libc++ puts it in a namespace of its own
struct strong_ordering {
    signed char value;
    static const strong_ordering less, equal, equivalent, greater;
    friend constexpr bool operator==(strong_ordering a, int) { return a.value == 0; }
    friend constexpr bool operator!=(strong_ordering a, int) { return a.value != 0; }
    friend constexpr bool operator<(strong_ordering a, int) { return a.value < 0; }
    friend constexpr bool operator>(strong_ordering a, int) { return a.value > 0; }
};
inline constexpr strong_ordering strong_ordering::less{-1}, strong_ordering::equal{0}, strong_ordering::equivalent{0}, strong_ordering::greater{1};
}
#endif
)";
    for (const Enum* e : generator.enums()) program.source += define(*e);
    Tables tables(request, program);
    std::string uses;
    size_t question = 0;
    for (const Record* r : generator.records()) {
        program.source += define(*r);
        forget(request, *r);
        program.of_seed = generator.of_seed(*r);
        const Result<RecordTraits> traits = record_traits(request.real, *r);
        if (!traits) Asking(program, r->name).declined(traits.error());
        if (!traits || !traits->dynamic) continue;
        const bool kept = r->bases.empty() && r->dtor == Special::Deleted && has_virtual_dtor(*r);
        if (request.drops_group() && question++ % 16 == 0) continue;
        const bool abstract = traits->abstract;
        const bool built = kept || can_be_built(request.real, *r), copied = !built && can_be_copied(request.real, *r);
        const bool asked = copied || (built && (!abstract || can_be_base(request.real, *r)));
        if (built && !asked) Asking(program, r->name).skipped(kNoBase);
        if (!built && gcc_refuses_copy(request.real, *r)) Asking(program, r->name).skipped(kNoCopy);
        tables.add(*r, abstract, asked);
        if (!asked) continue; // a destructor of another class may still need its tables
        uses += making(*r, abstract, copied);
    }
    program.source += uses;
    return program;
}

namespace {
// Every function writes down who it is and its `this`. A virtual function is called as C++ does it and as the library says,
// through each base; then the object gets tables made from the library's answer, whose functions write down the same, and
// C++ calls those.
const char* const kRunner = R"(
#define LR_FREES(...) { lr_note(LrFreed, p); }
void operator delete(void* p) noexcept LR_FREES()
void operator delete[](void* p) noexcept LR_FREES()
void operator delete(void* p, size_t) noexcept LR_FREES()
void operator delete[](void* p, size_t) noexcept LR_FREES()
#ifdef __cpp_aligned_new
void operator delete(void* p, std::align_val_t) noexcept LR_FREES()
void operator delete[](void* p, std::align_val_t) noexcept LR_FREES()
void operator delete(void* p, size_t, std::align_val_t) noexcept LR_FREES()
void operator delete[](void* p, size_t, std::align_val_t) noexcept LR_FREES()
#endif

struct LrCall {
    const char* what;
    LrShape shape;
    void* (*native)(void*);
    int to_vptr, to_this; // in lr_steps
    long long slot;
    int flags, function; // in lr_functions, or -1
    void* (*said)(void* function, void* self); // LrValue: takes and returns a class by value
};
struct LrClass { int first, count; }; // in lr_calls
struct LrBase { int of; void* (*to)(void*); int last, lasts; }; // in lr_classes; in lr_finals
struct LrWord { int kind; long long value; int way, result_way; }; // 0 a number, 1 type info, 2 a function or destructor, 3 nobody's
struct LrTable { long long vptr; int first, count, point; bool numbers32; }; // in lr_words; the last for a vbtable
#if !defined(_WIN32) || defined(__GNUC__)
#define LR_VTT(name, symbol) extern "C" const void* const name[] __asm__(symbol);
#endif
#ifdef __OPTIMIZE__ // then the compiler may do without the VTT itself
#undef LR_VTT
#define LR_VTT(name, symbol)
#define LR_VTT_OF(name) nullptr
#else
#define LR_VTT_OF(name) name
#endif
struct LrPart { const char* what; long long offset; void* (*to)(void*); }; // a base of the object
struct LrBuilt { int who; long long offset, vptr; int entry; }; // in the constructor of the base at `offset`: this pointer has this entry of the VTT
struct LrObject {
    const char* name;
    unsigned long long size;
    void (*make)(void*);
    int base, bases, table, tables;
    long long this_of_destructor;
    int vtordisp, vtordisps; // in lr_vtordisps
    int part, parts, built, builts; // in lr_parts, lr_builts
    const void* const* vtt; // or null
    int inside, insides; // in lr_insides
};
struct LrFunction { long long this_in_class; void* (*result)(); bool value; int owner; };
extern const int lr_insides[]; // the owners of functions that are in an object
extern const LrCall lr_calls[];
extern const LrClass lr_classes[];
extern const LrBase lr_bases[];
extern const LrFinal lr_finals[];
extern const int lr_lost_slot; // Request::mistake: how far the library's slot is off where cl's own is lost
extern const LrWord lr_words[];
extern const LrTable lr_tables[];
extern const long long lr_vtordisps[];
extern const LrPart lr_parts[];
extern const LrBuilt lr_builts[];
extern const LrFunction lr_functions[];

static const LrWord* lr_slots[LR_SLOTS]; // what stands for each function of the tables in use
static int lr_table_of[LR_SLOTS]; // and in which table
static int lr_entered, lr_last_entered;
static void* lr_enter(int slot, void* self, int flags) {
    const LrWord& word = *lr_slots[slot];
    ++lr_entered;
    lr_last_entered = slot;
    if (word.kind != 2) {
        lr_note(LrNobody, self);
        return nullptr;
    }
    char* p = static_cast<char*>(lr_walk(self, word.way));
    if (word.value < 0) {
#ifdef _MSC_VER
        lr_note(flags & 2 ? LrDeletedArray : flags & 1 ? LrDeleted : LrDestroyed, p);
#else
        lr_note(static_cast<int>(word.value), p);
#endif
        return self;
    }
    const LrFunction& f = lr_functions[word.value];
    lr_note(static_cast<int>(word.value), p - f.this_in_class);
    void* result = f.result ? f.result() : nullptr;
    return result ? lr_walk(result, word.result_way) : nullptr;
}
typedef void* (*LrStub)(void*, int);
template <int Slot> LR_NOINLINE void* lr_stub(void* self, int flags) { return lr_enter(Slot, self, flags); }
#define LR_4(n) lr_stub<n>, lr_stub<n + 1>, lr_stub<n + 2>, lr_stub<n + 3>
#define LR_16(n) LR_4(n), LR_4(n + 4), LR_4(n + 8), LR_4(n + 12)
#define LR_64(n) LR_16(n), LR_16(n + 16), LR_16(n + 32), LR_16(n + 48)
#define LR_256(n) LR_64(n), LR_64(n + 64), LR_64(n + 128), LR_64(n + 192)
static const LrStub lr_stubs[LR_SLOTS] = {LR_256(0), LR_256(256)};

static int lr_value_slots[16];
#ifdef _MSC_VER // see lr_said
template <class V, int N> V* lr_value_stub(void* self, V* result, V v) {
    lr_enter(lr_value_slots[N], self, 0);
    *result = lr_next(v);
    return result;
}
#else
template <class V, int N> V lr_value_stub(void* self, V v) {
    lr_enter(lr_value_slots[N], self, 0);
    return lr_next(v);
}
#endif
#define LR_VALUES_4(V, n) (void*)lr_value_stub<V, n>, (void*)lr_value_stub<V, n + 1>, (void*)lr_value_stub<V, n + 2>, (void*)lr_value_stub<V, n + 3>
extern void* const lr_value_stubs[16];

static const char *lr_object_now = "", *lr_what_now = "", *lr_step_now = "";
static void lr_crashed(int) {
    printf("CRASH in %s, %s, %s\n", lr_object_now, lr_what_now, lr_step_now);
    _Exit(1);
}
static void lr_wrong(const char* how, const LrLog& wanted, const LrLog& got, const void* object) {
    const LrEvent none = {0, object};
    int i = 0;
    while (i < wanted.count && i < got.count && i < 999 && wanted.events[i].who == got.events[i].who && wanted.events[i].self == got.events[i].self) ++i;
    const LrEvent a = i < wanted.count ? wanted.events[i] : none, b = i < got.count ? got.events[i] : none;
    printf("MISMATCH %s, %s %s: call %d is of %d at %lld, the compiler has %d at %lld; %d and %d calls\n", lr_object_now, lr_what_now, how, i,
           b.who, static_cast<long long>(static_cast<const char*>(b.self) - static_cast<const char*>(object)), a.who,
           static_cast<long long>(static_cast<const char*>(a.self) - static_cast<const char*>(object)), got.count, wanted.count);
}

alignas(64) static unsigned char lr_room[64 + LR_SIZE];
static unsigned char* const lr_place = lr_room + 64;
static long long lr_made[LR_WORDS];
static const LrObject* lr_watched; // whose constructors look at their pointers
static unsigned char lr_seen[LR_BUILTS];
static void lr_in_constructor(int who, const void* self) {
    if (!lr_watched) return;
    for (int i = 0; i < lr_watched->builts; ++i) {
        const LrBuilt& b = lr_builts[lr_watched->built + i];
        if (b.who != who || lr_place + b.offset != self) continue;
        const void* pointer;
        memcpy(&pointer, lr_place + b.vptr, sizeof pointer);
        const bool same = pointer == lr_watched->vtt[b.entry];
        lr_seen[i] = same ? 1 : 2;
        if (!same) printf("MISMATCH %s: entry %d of the VTT is not the pointer at %lld in the constructor of the base at %lld\n", lr_watched->name, b.entry, b.vptr, b.offset);
    }
}
LR_NOINLINE static void lr_make(const LrObject& o) {
    const long long one = 1; // how many objects delete[] finds, in front of the first
    for (int i = 0; i < 64; i += 8) memcpy(lr_room + i, &one, 8);
    memset(lr_place, 0xCD, o.size);
    o.make(lr_place);
}
// delete[] finds the number of objects in front of its pointer, inside the object if that points to a base. With 0 it
// calls nothing, so what is 0 there becomes 1. That leaves a vtordisp alone, which is the last 4 of the 8 bytes.
// Microsoft's ABI has the number as far in front as the class is aligned, but cl no more than 16 bytes without an aligned new.
template <class T> LR_NOINLINE T* lr_some(T* p) {
    size_t before = 8;
#ifdef _MSC_VER
    if (alignof(T) > before) before = alignof(T);
#if !defined(__clang__) && !defined(__cpp_aligned_new)
    if (before > 16) before = 16;
#endif
#endif
    char* const at = reinterpret_cast<char*>(p) - before;
    long long count;
    memcpy(&count, at, 8);
    const int one = 1;
    if (!count) memcpy(at, &one, 4);
    return p;
}
)"
// In two pieces: cl takes no literal above 16 KB.
R"(// cl can call the slot of another result (docs/verification.md). Only believed where the library's call gives what C++ itself makes
// of the result of the function that ran, as a pointer to the class that was asked for, and cl's own call does not.
static bool lr_is_lost(const LrCall& call, bool strayed, void* result, void* got) {
#if defined(_MSC_VER) && !defined(__clang__)
    void* const right = lr_log.count == 1 ? lr_right(call.function, lr_log.events[0].who) : nullptr;
    return right && got == right && (strayed || result != got);
#else
    (void)call, (void)strayed, (void)result, (void)got;
    return false;
#endif
}
// Which function a call through this base has to run, and with which `this`, as C++ itself converts to it; null if that is not known.
static const LrFinal* lr_final_of(const LrBase& base, const LrCall& call) {
    for (int i = base.last; i < base.last + base.lasts; ++i)
        if (lr_finals[i].asked == call.function && lr_finals[i].to) return &lr_finals[i];
    return nullptr;
}
// Calls it as C++ does. The wrong slot of cl can be behind the end of the table: whether that crashed, or was in the table of
// another class and ran a function that C++ cannot mean: one of a class that is not in the object, or one without such a result,
// which overrides nothing that has one. That can be a destructor, and those of the bases run after it.
static bool lr_call_strays(const LrObject& o, const LrCall& call, void* q, void*& result) {
#if defined(_MSC_VER) && !defined(__clang__)
    if (call.function >= 0 && lr_functions[call.function].result) {
        __try {
            result = call.native(q);
        } __except (GetExceptionCode() == 0xC0000005 || GetExceptionCode() == 0xC000001D) { // memory, instruction
            return true;
        }
        if (!lr_log.count || lr_log.events[0].who < 0) return false;
        const LrFunction& ran = lr_functions[lr_log.events[0].who];
        for (int i = o.inside; i < o.inside + o.insides; ++i)
            if (lr_insides[i] == ran.owner) return !ran.result;
        return true;
    }
#else
    (void)o;
#endif
    result = call.native(q);
    return false;
}
LR_NOINLINE static void lr_put_tables(const LrObject& o) {
    int slot = 0, next = 0, values = 0;
    for (int t = o.table; t < o.table + o.tables; ++t) {
        const LrTable& table = lr_tables[t];
        const char* old;
        memcpy(&old, lr_place + table.vptr, sizeof old);
        long long* const first = lr_made + next;
        int* const small = reinterpret_cast<int*>(first);
        for (int i = 0; i < table.count; ++i) {
            const LrWord& word = lr_words[table.first + i];
            if (table.numbers32) small[i] = static_cast<int>(word.value);
            else if (word.kind == 0) first[i] = word.value;
            else if (word.kind == 1) memcpy(first + i, old + (i - table.point) * 8, 8);
            else {
                lr_slots[slot] = &word;
                lr_table_of[slot] = t;
                const bool value = word.kind == 2 && word.value >= 0 && lr_functions[word.value].value;
                if (value && values == 16) printf("MISMATCH %s: too many functions with a class by value\n", o.name), _Exit(1);
                if (value) lr_value_slots[values] = slot;
                const LrStub stub = lr_stubs[slot++];
                if (value) memcpy(first + i, &lr_value_stubs[values++], 8);
                else memcpy(first + i, &stub, 8);
            }
        }
        next += table.count;
        const void* const point = table.numbers32 ? static_cast<void*>(small + table.point) : first + table.point;
        memcpy(lr_place + table.vptr, &point, sizeof point);
    }
}
LR_NOINLINE static void* lr_call_as_said(const LrCall& call, void* q) {
    const char* table;
    void* function;
    memcpy(&table, lr_walk(q, call.to_vptr), sizeof table);
    memcpy(&function, table + call.slot, sizeof function);
    void* const self = lr_walk(q, call.to_this);
    if (call.shape < LrDestroy) return lr_call(call.shape, function, self, call.said);
    if (call.flags < 0) reinterpret_cast<void (*)(void*)>(function)(self);
    else reinterpret_cast<void* (*)(void*, unsigned)>(function)(self, static_cast<unsigned>(call.flags));
    return nullptr;
}

static void lr_check(const LrObject& o) {
    static LrLog wanted, entered;
    lr_object_now = o.name;
    lr_what_now = "vtordisps";
    lr_step_now = "while it is made";
    memset(lr_seen, 0, sizeof lr_seen);
    lr_watched = o.vtt ? &o : nullptr;
    lr_make(o);
    lr_watched = nullptr;
#ifdef __OPTIMIZE__
    if (!o.vtt && o.builts) lr_leave("uncompared", "an optimized program may do without the VTT", o.builts);
#endif
    for (int i = 0; o.vtt && i < o.builts; ++i)
        if (!lr_look(lr_seen[i] + LR_SHIFT == 1) && !lr_seen[i]) printf("MISMATCH %s: the base at %lld is never built\n", o.name, lr_builts[o.built + i].offset);
    for (int i = o.part; i < o.part + o.parts; ++i) {
        const long long at = static_cast<unsigned char*>(lr_parts[i].to(lr_place)) - lr_place;
        if (!lr_look(at + LR_SHIFT == lr_parts[i].offset)) printf("MISMATCH %s: %s is at %lld, the library says %lld\n", o.name, lr_parts[i].what, at, lr_parts[i].offset);
    }
    for (int i = 0; i < o.vtordisps; ++i) {
        const long long at = lr_vtordisps[o.vtordisp + i];
        int value = 1;
        if (at >= 0 && at + 4 <= static_cast<long long>(o.size)) memcpy(&value, lr_place + at, 4);
        if (!lr_look(value + LR_SHIFT == 0)) printf("MISMATCH %s: no vtordisp at %lld\n", o.name, lr_vtordisps[o.vtordisp + i]);
    }
    for (int b = o.base; b < o.base + o.bases; ++b) {
        const LrBase& base = lr_bases[b];
        const LrClass& c = lr_classes[base.of];
        for (int n = c.first; n < c.first + c.count; ++n) {
            const LrCall& call = lr_calls[n];
            const bool destructor = call.shape >= LrDestroy;
            lr_what_now = call.what;
            lr_step_now = "as C++ calls it";
            lr_make(o);
            void* const q = base.to(lr_place);
            lr_log.count = 0;
            void* result = nullptr;
            bool strayed = lr_call_strays(o, call, q, result);
            wanted = lr_log;
            const LrFinal* const due = lr_final_of(base, call);
            strayed = strayed || (!destructor && due && lr_misses(*due, wanted, lr_place));

            if (strayed) { // cl's own call is all that can go through the library's tables, too
                lr_step_now = "as the library says";
                lr_make(o);
                lr_log.count = 0;
                LrCall said = call;
                said.slot += lr_lost_slot;
                void* const got = lr_call_as_said(said, q);
                // C++'s call says nothing here.
                const bool right = due && lr_is_final(*due, lr_log, lr_place) && lr_is_lost(call, strayed, result, got);
                if (!lr_look(right)) printf("MISMATCH %s, %s: crashed, ran another function or one with another `this` as C++ calls it\n", o.name, call.what);
                // Only cl's call through the library's tables cannot be made. The library's own has to find the function there, too.
                lr_leave("miscompiled", "cl calls the slot of another result", 1);
                entered = lr_log;
                lr_step_now = "through the library's tables";
                lr_make(o);
                if (LR_ALONE != LR_tables_beside_slip) lr_put_tables(o);
                lr_log.count = lr_entered = 0;
                if (base.to(lr_place) == q) lr_call_as_said(said, q);
                if (!lr_look(lr_entered == 1 && lr_same(entered, lr_log))) printf("MISMATCH %s, %s: the library's call does not find the right function in the library's tables\n", o.name, call.what);
                continue;
            }

            // This comes first: a wrong slot reaches another of our functions here, but anything in a table of C++.
            lr_step_now = "through the library's tables";
            lr_make(o);
            lr_put_tables(o);
            void* const through = base.to(lr_place);
            if (through != q) {
                lr_look(false);
                printf("MISMATCH %s, %s: the base is elsewhere with the library's tables\n", o.name, call.what);
                continue;
            }
            entered = wanted;
            if (destructor) {
                entered.count = 1;
                entered.events[0] = LrEvent{call.shape == LrDeleteArray ? LrDeletedArray : call.shape == LrDelete ? LrDeleted : LrDestroyed, lr_place + o.this_of_destructor};
            }
            lr_log.count = lr_entered = 0;
            void* const last = call.native(q);
            const bool through_them = lr_same(entered, lr_log), another = !destructor && (result != last || LR_ALONE == LR_call_result);
            if (lr_look(lr_entered == 1 && through_them && !another)) {}
            else if (lr_entered != 1) printf("MISMATCH %s, %s: did not go through the library's tables\n", o.name, call.what);
            else if (!through_them) lr_wrong("through the library's tables", entered, lr_log, lr_place);
            else printf("MISMATCH %s, %s: another result through the library's tables\n", o.name, call.what);
            // Both in our tables, where no slot leads out of them. The library's call may take another base's table than C++, but must reach
            // the same function with the same `this`; in the same table it enters the same slot. That cl calls the slot of another result
            // is no mistake of the library, see lr_is_lost.
            const int entered_slot = lr_last_entered;
            lr_log.count = lr_entered = 0;
            void* const mine = lr_call_as_said(call, q);
            const bool reached = lr_same(entered, lr_log);
            const bool other_slot = (lr_last_entered != entered_slot || LR_ALONE == LR_entered_slot) && lr_table_of[lr_last_entered] == lr_table_of[entered_slot] && !(!destructor && lr_is_lost(call, strayed, result, mine));
            if (lr_look(lr_entered == 1 && reached && !other_slot)) {}
            else if (lr_entered != 1) printf("MISMATCH %s, %s: the library's call entered %d of the library's tables' functions\n", o.name, call.what, lr_entered);
            else if (!reached) lr_wrong("as the library says, in its own tables", entered, lr_log, lr_place);
            else printf("MISMATCH %s, %s: slot %d of the tables, the compiler calls %d\n", o.name, call.what, lr_last_entered, entered_slot);

            lr_step_now = "as the library says";
            lr_make(o);
            lr_log.count = 0;
            void* const got = lr_call_as_said(call, q);
            const bool called = lr_same(wanted, lr_log), other = !destructor && call.native && (result != got || LR_ALONE == LR_call_result) && result;
            if (called && !destructor && result != got && lr_is_lost(call, strayed, result, got)) lr_leave("miscompiled", "cl calls the slot of another result", 1);
            else if (lr_look(called && !other)) {}
            else if (!called) lr_wrong("as the library says", wanted, lr_log, lr_place);
            else printf("MISMATCH %s, %s: another result\n", o.name, call.what);
        }
    }
}
)";

int64_t point_of(const Vtable& t, int64_t pointer) { return -t.entries.front().offset / pointer; }

// Writes the program's data: what the library says about each class, once, and the objects to try it on.
class Calls {
public:
    Calls(const Request& request, Program& program)
        : most_slots_(request.mistake == "tables_too_small" ? 8 : kSlots), request_(request), session_(request.session), abi_(request.abi), real_(request.real), program_(program) {
        way(PointerWay());
    }

    std::string body(const Function& f) { return noting_body(id(f), f); }

    // Its place in lr_functions. A pure one has it, too: it has no body, but it can be called, and another overrides it.
    int id(const Function& f) {
        const auto known = ids_.insert(std::make_pair(&f, static_cast<int>(ids_.size())));
        const int number = known.first->second;
        if (!known.second) return number;
        const Record& r = *f.scope->record;
        const bool returns = f.type->result.type->kind == TypeKind::Pointer;
        // Fresh: forget() may still change the class, and then no Session may know it. The calls to compare are asked in add_call().
        const Result<VirtualCall> call = virtual_call(abi_, r, &f);
        functions_ += "    {" + std::to_string(call ? call->this_in_class : 0) + ", ";
        const std::string result = returns ? spell(f.type->result.type->element) : "";
        const std::string value = value_of(f);
        functions_ += returns ? "lr_any_result<" + result + ">" : "nullptr";
        const int owner = owners_.insert(std::make_pair(f.scope->record, static_cast<int>(owners_.size()))).first->second;
        functions_ += (value.empty() ? ", false, " : ", true, ") + std::to_string(owner) + "},\n";
        results_.add(number, f);
        return number;
    }

    // The class that a function takes and returns by value; all of them have the same.
    std::string value_of(const Function& f) {
        if (f.type->result.type->kind != TypeKind::Record) return "";
        value_ = spell(f.type->result);
        return value_;
    }

    void add(const Record& r) {
        Asking asking(program_, "an object of " + r.name);
        const Result<VirtualTables> tables = whole_tables(session_, r);
        const Result<RecordLayout> layout = record_layout(real_, r);
        if (!tables || !layout) return asking.declined(tables ? layout.error() : tables.error());
        if (forgotten(request_, *tables, asking)) return;
        const int64_t pointer = abi_.facts.pointer_size;
        std::string words, rows, vtordisps;
        int slots = 0, word = words_, count = 0;
        for (const Vtable& t : tables->vtables) {
            rows += "    {" + std::to_string(t.vptr_offset) + ", " + std::to_string(word) + ", " + std::to_string(t.entries.size()) + ", " +
                    std::to_string(point_of(t, pointer)) + ", false},\n";
            for (const VtableEntry& e : t.entries) words += entry(e, slots);
            word += static_cast<int>(t.entries.size());
            ++count;
        }
        for (const VbTable& t : tables->vbtables) {
            rows += "    {" + std::to_string(t.vbptr_offset) + ", " + std::to_string(word) + ", " + std::to_string(t.entries.size()) + ", 0, true},\n";
            for (int32_t e : t.entries) words += "    {0, " + std::to_string(e) + ", 0, 0},\n";
            word += static_cast<int>(t.entries.size());
            ++count;
        }
        if (slots > most_slots_ || word - words_ > kWords || layout->size > kSize)
            return program_.is_wrong(r.name + ", or the program is too small for its tables: raise kSlots, kWords or kSize");
        const Subobjects all(r); // its order, and not that of the map: a seed always gives the same program
        const std::map<const Record*, unsigned> times = all.copies();
        const std::string& n = r.name;
        std::string bases;
        int found = 0;
        for (const Subobjects::Node& node : all.nodes) {
            const Record& base = *node.record;
            const Result<RecordTraits> traits = record_traits(real_, base);
            if (!traits) return asking.declined(traits.error());
            if (!traits->dynamic) continue;
            if (times.at(&base) != 1) {
                asking.skipped(kTwice);
                continue;
            }
            const int c = class_of(base);
            asking.skipped(kTwice, left_.at(&base).twice); // for each object: a class is in several parts
            asking.skipped("nothing can call a deleted function", left_.at(&base).deleted);
            if (c < 0) {
                asking.skipped("a base without a virtual function that can be called");
                continue;
            }
            ++found;
            asking.compare("", 3 * counts_[c]); // see lr_check()
            program_.cases += 3 * counts_[c];
            const int last = finals_;
            const size_t at = static_cast<size_t>(&node - all.nodes.data());
            for (size_t in = 0; in < all.nodes.size(); ++in)
                for (const Function* f : all.nodes[in].record->methods)
                    if ((in == at || all.contains(at, in)) && f->is_virtual && !f->is_deleted && f->type->result.type->kind == TypeKind::Pointer) {
                        finals_text_ += "    " + final_of(all, in, *f, real_.facts.overriders_compare_classes, [this](const Function& g) { return id(g); },
                                                          [&](const Record& to) { return conversion(r, to); }) + ",\n";
                        ++finals_;
                    }
            bases += "    {" + std::to_string(c) + ", " + conversion(r, base) + ", " + std::to_string(last) + ", " + std::to_string(finals_ - last) + "},\n";
        }
        if (!found) return asking.skipped("no function to call through the tables");
        for (const VtorDisp& v : tables->vtordisps) vtordisps += std::to_string(v.offset) + ", ";
        code_ += "static void lr_make_" + n + "(void* p) { new (LrPlace{p}) " + n + "; }\n";
        const Result<VirtualCall> destructor = virtual_call(session_, r, nullptr, StructorVariant::Complete);
        const std::string parts = parts_of(r, *tables, times, asking), builts = builts_of(*tables, asking);
        const int part_count = static_cast<int>(std::count(parts.begin(), parts.end(), '\n')), built_count = static_cast<int>(std::count(builts.begin(), builts.end(), '\n'));
        std::string vtt = "nullptr";
        if (built_count > kBuilts) program_.is_wrong(r.name + ", or the program is too small for its VTT: raise kBuilts");
        if (built_count) {
            SpecialSymbol s;
            s.kind = SpecialKind::Vtt;
            s.record = &r;
            const Result<std::string> symbol = symbol_name(session_, s);
            code_ += "LR_VTT(lr_vtt_" + n + ", \"" + (symbol ? *symbol : symbol.error().message) + "\")\n";
            if (request_.mistake != "vtt_not_compared") vtt = "LR_VTT_OF(lr_vtt_" + n + ")";
        }
        if (built_count) program_.may_leave["an optimized program may do without the VTT"] += static_cast<unsigned>(built_count);
        int inside = 0;
        for (const Subobjects::Node& node : all.nodes) {
            const auto owner = owners_.find(node.record);
            if (owner == owners_.end()) continue;
            insides_text_ += std::to_string(owner->second) + ", ";
            ++inside;
        }
        program_.cases += static_cast<unsigned>(part_count + built_count);
        asking.compare("", static_cast<unsigned>(part_count + built_count) + static_cast<unsigned>(tables->vtordisps.size()));
        objects_ += "    {\"" + n + "\", " + std::to_string(layout->size) + ", lr_make_" + n + ", " + std::to_string(bases_) + ", " + std::to_string(found) +
                    ", " + std::to_string(tables_) + ", " + std::to_string(count) + ", " + std::to_string(destructor ? destructor->this_in_class : 0) + ", " +
                    std::to_string(vtordisps_) + ", " + std::to_string(tables->vtordisps.size()) + ", " + std::to_string(parts_) + ", " + std::to_string(part_count) + ", " +
                    std::to_string(builts_) + ", " + std::to_string(built_count) + ", " + vtt + ", " + std::to_string(insides_) + ", " + std::to_string(inside) + "},\n";
        insides_ += inside;
        runs_.push_back("    lr_check(lr_objects[" + std::to_string(runs_.size()) + "]);\n");
        parts_text_ += parts;
        builts_text_ += builts;
        parts_ += part_count;
        builts_ += built_count;
        bases_text_ += bases;
        words_text_ += words;
        tables_text_ += rows;
        vtordisps_text_ += vtordisps;
        bases_ += found;
        words_ = word;
        tables_ += count;
        vtordisps_ += static_cast<int>(tables->vtordisps.size());
    }

    // A constructor with a body looks at the vtable pointers that it has got.
    std::string define(const Record& r) {
        std::string text = verify::define(r, [&](const Function& f) { return f.scope ? body(f) : std::string(); });
        const std::string empty = "    " + r.name + "() {}\n";
        const size_t at = r.default_ctor == Special::UserProvided ? text.find(empty) : std::string::npos;
        if (at == std::string::npos) return text;
        const int id = static_cast<int>(constructors_.size());
        constructors_[&r] = id;
        return text.replace(at, empty.size(), "    " + r.name + "() { lr_in_constructor(" + std::to_string(id) + ", this); }\n");
    }

    std::string finish(const Request& request, const std::string& classes) const {
        const auto table = [](const std::string& type, const std::string& name, const std::string& rows, const std::string& last) {
            return "const " + type + " " + name + "[] = {\n" + rows + "    " + last + "};\n";
        };
        return prelude() + "#ifdef __cpp_aligned_new\n#define _ALLOW_COMPILER_AND_STL_VERSION_MISMATCH // Microsoft's headers want the newest Clang\n#include <new>\n#endif\n#define LR_SLOTS " + std::to_string(kSlots) + "\n#define LR_WORDS " + std::to_string(kWords) + "\n#define LR_BUILTS " + std::to_string(kBuilts) + "\n#define LR_SIZE " +
               std::to_string(kSize) + "\n" + kObjects + kRunner + classes + "template <class T> void* lr_any_result() { return lr_result<T>(); }\n" + code_ + results_.table() +
               "void* const lr_value_stubs[16] = {" + (value_.empty() ? "" : "LR_VALUES_4(" + value_ + ", 0), LR_VALUES_4(" + value_ + ", 4), LR_VALUES_4(" + value_ + ", 8), LR_VALUES_4(" + value_ + ", 12)") + "};\n" +
               ways_.table() + table("LrCall", "lr_calls", calls_text_, "{}") +
               table("LrClass", "lr_classes", classes_text_, "{}") + table("LrBase", "lr_bases", bases_text_, "{}") +
               table("LrFinal", "lr_finals", finals_text_, "{}") + "const int lr_lost_slot = " + (request_.mistake == "lost_slot" ? "-8" : "0") + ";\n" +
               table("LrWord", "lr_words", words_text_, "{}") + table("LrTable", "lr_tables", tables_text_, "{}") +
               table("long long", "lr_vtordisps", vtordisps_text_, "0") + table("LrFunction", "lr_functions", functions_, "{}") +
               table("int", "lr_insides", insides_text_, "0") +
               table("LrPart", "lr_parts", parts_text_, "{}") + table("LrBuilt", "lr_builts", builts_text_, "{}") +
               "static " + table("LrObject", "lr_objects", objects_, "{}") + run_all(request, runs_, "    lr_catch_crashes(lr_crashed);\n");
    }

private:
    const int most_slots_;
    static const int kSlots = 512, kWords = 4096, kSize = 65536, kBuilts = 1024;
    const Request& request_;
    const Session& session_;
    const Abi &abi_, &real_;
    Program& program_;
    std::map<const Function*, int> ids_;
    std::map<const Record*, int> constructors_;
    std::map<const Record*, int> owners_; // the classes of the functions
    Results results_;
    std::set<std::string> conversions_;
    std::map<const Record*, int> known_; // in lr_classes; -1 for one with nothing to call
    std::vector<unsigned> counts_;
    std::vector<std::string> runs_; // one for each object
    Ways ways_;
    struct Left { unsigned twice = 0, deleted = 0; };
    std::map<const Record*, Left> left_; // what class_of() can call no function for
    int calls_ = 0, bases_ = 0, words_ = 0, tables_ = 0, vtordisps_ = 0, parts_ = 0, builts_ = 0, insides_ = 0, finals_ = 0;
    std::string value_, code_, functions_, calls_text_, classes_text_, bases_text_, words_text_, tables_text_, vtordisps_text_, objects_, parts_text_, builts_text_, insides_text_, finals_text_;

    std::string conversion(const Record& r, const Record& base) {
        const std::string name = "lr_to_" + r.name + "_" + base.name;
        if (conversions_.insert(name).second) code_ += "static void* " + name + "(void* p) { return (" + base.name + "*)(" + r.name + "*)p; }\n";
        return name;
    }
    // Every base that the tables name, with its place as they give it. C++ cannot reach one that is there several times.
    std::string parts_of(const Record& r, const VirtualTables& tables, const std::map<const Record*, unsigned>& times, Asking& asking) {
        std::string rows;
        const auto part = [&](const char* what, const Record* base, int64_t offset) {
            if (base != &r && times.at(base) != 1) asking.skipped(kTwice);
            else if (base != &r)
                rows += "    {\"" + std::string(what) + " " + base->name + "\", " + std::to_string(offset + 8 * (request_.mistake == "base_places_moved")) + ", " + conversion(r, *base) + "},\n";
        };
        for (const Vtable& t : tables.vtables)
            for (const VtableEntry& e : t.entries)
                if (e.kind == VtableEntry::VbaseOffset) part("the vtable's", e.base, static_cast<int64_t>(t.vptr_offset) + e.value);
        for (const VbTable& t : tables.vbtables)
            for (size_t i = 0; i < t.entries.size(); ++i)
                if (t.bases[i]) part("the vbtable's", t.bases[i], static_cast<int64_t>(t.vbptr_offset) + t.entries[i]);
        for (const VtorDisp& v : tables.vtordisps) part("the vtordisp's", v.base, static_cast<int64_t>(v.offset) + 4);
        for (const ConstructionVtables& c : tables.constructions) part("the construction vtable's", c.base, static_cast<int64_t>(c.offset));
        for (const SubVtt& s : tables.sub_vtts) part("the VTT's", s.base, static_cast<int64_t>(s.offset));
        return rows;
    }
    // Which entries of the VTT a constructor finds in the object: the first of its own part, and one for each pointer.
    std::string builts_of(const VirtualTables& tables, Asking& asking) {
        std::string rows;
        const auto built = [&](const Record* base, uint64_t offset, uint64_t vptr, size_t entry) {
            const auto id = constructors_.find(base);
            if (id == constructors_.end()) asking.skipped("nobody can look into a constructor that the compiler writes");
            else
                rows += "    {" + std::to_string(id->second) + ", " + std::to_string(offset) + ", " + std::to_string(vptr) + ", " + std::to_string(entry) + "},\n";
        };
        for (const SubVtt& s : tables.sub_vtts) built(s.base, s.offset, s.offset, s.first);
        for (size_t i = 0; i < tables.vtt.size(); ++i) {
            if (tables.vtt[i].construction < 0) continue;
            const ConstructionVtables& c = tables.constructions[static_cast<size_t>(tables.vtt[i].construction)];
            built(c.base, c.offset, c.tables[tables.vtt[i].table].vptr_offset, i);
        }
        return rows;
    }

    std::string way(const PointerWay& w) { return std::to_string(ways_.add(w)); }
    std::string entry(const VtableEntry& e, int& slots) {
        if (e.kind < VtableEntry::TypeInfo) return "    {0, " + std::to_string(e.value) + ", 0, 0},\n";
        if (e.kind == VtableEntry::TypeInfo) return "    {1, 0, 0, 0},\n";
        ++slots;
        if (e.kind != VtableEntry::Function) return "    {3, 0, 0, 0},\n";
        const bool destructor = e.function->kind == FunctionKind::Destructor;
        const int who = !destructor ? id(*e.function) : e.variant == StructorVariant::Complete ? -2 : -3;
        return "    {2, " + std::to_string(who) + ", " + way(e.this_way) + ", " + way(e.result_way) + "},\n";
    }

    void add_call(const Record& r, const Record& from, const Function* f, StructorVariant variant) {
        const Result<VirtualCall> call = virtual_call(session_, r, f, variant);
        if (!call) return Asking(program_, "a call of a function of " + r.name).declined(call.error());
        const bool destructor = !f || f->kind == FunctionKind::Destructor, returns = f && f->type->result.type->kind == TypeKind::Pointer;
        const bool takes = !destructor && !f->type->params.empty();
        const std::string self = "((" + from.name + "*)(" + r.name + "*)p)", number = std::to_string(calls_++);
        const std::string deletes = !destructor || variant == StructorVariant::Complete ? "" : variant == StructorVariant::Deleting ? "delete" : "delete[]";
        const std::string value = destructor ? "" : value_of(*f);
        const std::string what = destructor ? (deletes.empty() ? "->~" + from.name + "()" : "") : "->" + called(*f) + (!value.empty() ? "(lr_value<" + value + ">())" : takes ? "((" + spell(f->type->params[0]) + ")0)" : "()");
        if (!value.empty()) code_ += "LR_NOINLINE static void* lr_native" + number + "(void* p) { return lr_sum(" + self + what + "); }\n";
        else code_ += "LR_NOINLINE static void* lr_native" + number + "(void* p) { " + (returns && !destructor ? "return (void*)" : deletes + " ") + (deletes == "delete[]" ? "lr_some(" + self + ")" : self) + what +
                 "; " + (returns && !destructor ? "" : "return nullptr; ") + "}\n";
        calls_text_ += "    {\"" + (what.empty() ? deletes : what.substr(2)) + " of " + from.name + " in " + r.name + "\", " +
                       (!value.empty() ? "LrValue" : !destructor ? takes ? "LrNumber" : "LrPlain" : what.empty() ? deletes == "delete" ? "LrDelete" : "LrDeleteArray" : "LrDestroy") + ", lr_native" + number + ", " +
                       way(call->to_vptr) + ", " + way(call->to_this) + ", " + std::to_string(call->slot) + ", " + std::to_string(call->flags) + ", " + std::to_string(destructor ? -1 : id(*f)) + ", " + (value.empty() ? "nullptr" : "lr_said<" + value + ">") + "},\n";
    }

    void add_deletes(const Record& r, const Record& from, const Function* f) {
        add_call(r, from, f, StructorVariant::Deleting);
        // Only cl calls a virtual function for delete[]. Asked where either says so: a wrong fact must not leave it out, and shows where it adds it.
        if (abi_.facts.cxx_abi == CxxAbi::Microsoft && !(real_.facts.tables_have_scalar_destructors && abi_.facts.tables_have_scalar_destructors)) add_call(r, from, f, StructorVariant::VectorDeleting);
    }

    // Every call of a virtual function of the class and its bases, from a pointer to the class.
    int class_of(const Record& r) {
        const auto known = known_.find(&r);
        if (known != known_.end()) return known->second;
        const int first = calls_;
        left_[&r]; // nothing yet
        const Subobjects all(r);
        const std::map<const Record*, unsigned> times = all.copies();
        for (const Subobjects::Node& node : all.nodes) {
            const Record& base = *node.record;
            if (times.at(&base) != 1) {
                ++left_[&r].twice;
                continue;
            }
            bool written = false;
            for (const Function* f : base.methods) {
                if (!f->is_virtual) continue;
                if (request_.drops_group() && f->kind != FunctionKind::Destructor && f->type->result.type->kind == TypeKind::Pointer) continue;
                if (f->is_deleted) {
                    ++left_[&r].deleted;
                    continue;
                }
                const bool destructor = f->kind == FunctionKind::Destructor;
                written |= destructor;
                add_call(r, base, f, StructorVariant::Complete);
                if (destructor) add_deletes(r, base, f);
            }
            if (written || &base != &r || !has_virtual_dtor(r)) continue;
            add_call(r, r, nullptr, StructorVariant::Complete);
            add_deletes(r, r, nullptr);
        }
        const int count = calls_ - first;
        if (count) {
            classes_text_ += "    {" + std::to_string(first) + ", " + std::to_string(count) + "},\n";
            counts_.push_back(static_cast<unsigned>(count));
        }
        return known_[&r] = count ? static_cast<int>(counts_.size()) - 1 : -1;
    }
};
} // namespace

Program check_vtables(const Request& request) {
    Context context;
    Generator generator(context, request.real, request.seed);
    generate(generator, request);
    Program program;
    generator.tell(request, program);
    std::string classes;
    for (const Enum* e : generator.enums()) classes += define(*e);
    Calls calls(request, program);
    size_t question = 0;
    for (const Record* r : generator.records()) {
        classes += calls.define(*r);
        forget(request, *r);
        program.of_seed = generator.of_seed(*r);
        const Result<RecordTraits> traits = record_traits(request.real, *r);
        if (traits && !traits->dynamic) continue; // has no tables
        const char* const why = has_broken_tables(request.real, *r)
                                    ? kBrokenTables
                                    : why_no_object(request.real, *r);
        if (why || !traits) { // once for all parts
            if (request.part) continue;
            Asking asking(program, r->name);
            if (why) asking.skipped(why);
            else asking.declined(traits.error());
            continue;
        }
        if (!request.asks(question++)) continue;
        calls.add(*r);
    }
    program.source = calls.finish(request, classes);
    return program;
}

} // namespace verify
