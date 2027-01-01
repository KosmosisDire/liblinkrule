// The questions the library answers. All of them take a Session: a target with its facts, and what earlier questions have worked
// out. Where no compiler has confirmed answers of that kind, they return Errc::Unverified (see evidence.hpp).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "linkrule/evidence.hpp"
#include "linkrule/model.hpp"
#include "linkrule/result.hpp"
#include "linkrule/target.hpp"

namespace linkrule {

struct Abi {
    Target target;
    AbiFacts facts;
    Seen seen[kQuestions] = {}; // how_seen() for each Question
};

Result<Abi> make_abi(const Target& target);

// What the library remembers between questions: the layouts and traits of every class that a question led to, its virtual tables
// once they were asked for, and the way to each virtual function that was. Everything else is quick to work out from those. Make one for each model and target, and keep it as long as the model:
//     const Session session(*make_abi(target));
//     record_layout(session, shape); virtual_tables(session, circle);   // the second knows Shape already
// Every question also takes an Abi in its place, which makes a Session for that one question, with nothing to look after.
//
// - It knows a class, and a virtual function, by its address. Once a question led to a class, as itself or as a base, field, parameter or the like of
//   something else, do not change or free the class or its functions, and do not complete one that was only declared: the answers would still be the
//   old ones. A model that changes needs a new Session. Classes that are added are no change.
// - One thread at a time, also for questions, which write down what they found. Threads with a Session each can ask about the
//   same model at the same time.
// - What a question returned does not depend on the Session and can outlive it.
class Records; // what it remembers, internal
class Session {
public:
    Session(const Abi& abi); // not explicit: see above. Copies the Abi
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    const Abi& abi() const;
    Records& records() const { return *records_; } // for the library itself

private:
    std::unique_ptr<Records> records_;
};

// ---- Layout -------------------------------------------------------------------------------------------------

Result<SizeAlign> layout_of(const Session& session, QualType type);

struct RecordLayout {
    uint64_t size = 0;
    uint64_t align = 1;
    // How many bytes a [[no_unique_address]] field of this class keeps from the next field, which may start there if its
    // alignment allows: 0 for an empty class, and `size` where the compiler reuses nothing. Not what a derived class
    // reserves: ask for the layout of that one.
    uint64_t data_size = 0;
    std::vector<uint64_t> field_bit_offsets; // one per Record::fields, from the start of the object
    std::vector<uint64_t> base_offsets;      // one per Record::bases, in bytes; a virtual base's is for a complete object
    struct VirtualBase {
        const Record* record;
        uint64_t offset;
    };
    std::vector<VirtualBase> virtual_bases; // direct and inherited, in layout order
    int64_t vptr_offset = -1;               // this class's own (or primary base's) vtable pointer, -1 for none
    int64_t vbptr_offset = -1;              // Microsoft: the virtual base table pointer, -1 for none
};

Result<RecordLayout> record_layout(const Session& session, const Record& record);

// ---- Class traits -------------------------------------------------------------------------------------------

struct RecordTraits {
    struct Member {
        enum State { Absent, Deleted, Usable }; // Absent: not declared, so a move falls back to the copy
        State state = Absent;
        bool trivial = false; // needs no code; when it is not Usable: whether it would have needed none
    };
    Member default_ctor, copy_ctor, move_ctor, copy_assign, move_assign, dtor;
    bool empty = false;              // std::is_empty
    bool polymorphic = false;        // has or inherits a virtual function
    bool dynamic = false;            // polymorphic, or has virtual bases
    bool abstract = false;
    bool standard_layout = false;    // std::is_standard_layout
    bool trivially_copyable = false; // std::is_trivially_copyable, as this compiler answers it
    // The older, stricter idea of plain data that the binary interface kept. Itanium: "POD for the purpose of layout",
    // whose tail padding is never reused. Microsoft: may be returned in a register, which for Clang there also
    // needs a usable copy or move constructor.
    bool abi_pod = false;
    bool trivial_for_calls = false;  // passed like a C struct: its bytes may be copied. Large ones can still go by address
};

Result<RecordTraits> record_traits(const Session& session, const Record& record);

// ---- Calls --------------------------------------------------------------------------------------------------

enum class RegClass {
    Int,   // general purpose
    Float, // xmm, v, d...
    X87,   // st(reg), only for results
};

// One piece of a value and the place it travels in. Two parts with the same value_offset are copies: the sender fills
// both, the receiver may read either (floating-point arguments of Windows variadic functions).
struct Part {
    enum Place { Register, Stack };
    Place place;
    RegClass reg_class;
    unsigned reg;          // the hardware number: x86-64 rcx is 1, xmm3 is 3, AArch64 x8 is 8, v0 is 0
    uint64_t stack_offset; // from the stack pointer at the call instruction, before any return address is pushed
    uint64_t value_offset; // where this piece sits in the value
    uint64_t size;         // how many bytes of the value it carries
    enum Extend { None, Zero, Sign } extend; // what the sender must do to the bits above `size`
    unsigned extend_to;                      // in bytes, when extend is not None
};

struct ArgPlan {
    enum Mode {
        Ignore,  // takes no place at all
        Direct,  // `parts` carry the value
        Pointer, // `parts` carry the address of a temporary the caller made
    };
    Mode mode = Direct;
    std::vector<Part> parts;
    // Pointer: the alignment to give the temporary. Not to rely on above 16: MSVC and GCC give no more in Win64 calls, nor
    // does GCC for a result, or on arm64 (seen in GCC 5 to 16).
    uint64_t temporary_align = 0;
    uint64_t temporary_size = 0;       // Pointer: how large the temporary is
    bool callee_destroys = false;      // the callee runs the destructor of the parameter
};

struct CallPlan {
    // Hidden arguments, in the order they were given places. The last three belong to constructors and destructors.
    enum Hidden {
        ReturnSlot,
        This,
        Vtt,           // an address: the part of the VTT for this base, see VirtualTables, also for who has to write the VTT
        MostDerived,   // an int: StructorCall::most_derived. Its place is behind all arguments, or with `...` behind `this`
        DeletingFlags, // an int. The sum of 1: free the memory, 2: it is an array, with a cookie, 4: with the global operator
                       // delete, also if the class has its own. Clang for Windows before 22 frees the object whatever is not 0,
                       // so send only what virtual_call() says. A destructor of your own that is in a table has to
                       // understand all of them: cl sends 0, 1, 3, 5 and 7, and with 2 `this` is the first element.
    };
    struct HiddenArg {
        Hidden what;
        Part part;
    };
    std::vector<HiddenArg> hidden;
    std::vector<ArgPlan> args;  // one per parameter, then one per variadic argument: that one is about the promoted value
    ArgPlan result;             // Pointer: written to ReturnSlot, whose address also comes back in `parts` if any
    // A constructor or destructor whose type says void, but which has to return an address in `result`: its `this`. That of a
    // Microsoft destructor with DeletingFlags is where the whole object starts, which can be in front of the `this` it got, and
    // with 2 in the flags where the memory of the array starts. Clang for Windows frees what it gets back from flags 0, so
    // this is a duty of the callee. As a caller do not use it after a virtual call: a thunk may return anything.
    bool returns_this = false;
    uint64_t stack_size = 0;    // argument area the caller reserves, any shadow space included
    // How much of it the arguments take, before it is rounded up. It belongs to the function that is called, which may write to
    // all of it, also where no part is: cl does. Behind it may be what the caller still needs.
    uint64_t stack_used = 0;
    uint64_t stack_align = 16;  // of the stack pointer at the call instruction
    uint64_t callee_pops = 0;   // bytes of the argument area the callee removes
    bool set_vector_count = false; // System V variadic calls: al holds the number of vector registers used. LLVM does it itself
};

// `self` is the class for a non-static member function, null otherwise. `variadic_args` are the types actually passed
// for `...`, before default argument promotion.
// The value of a reference is the address it refers to.
Result<CallPlan> call_plan(const Session& session, const FunctionType& type, const Record* self,
                           const std::vector<QualType>& variadic_args);

// ---- Calls in LLVM IR ---------------------------------------------------------------------------------------
// LLVM IR cannot name registers. This is the function type, with its attributes and calling convention, for which LLVM (15 and
// later, with opaque pointers) uses the places of a plan: for a call, and for a function that the other side calls.

struct LlvmType {
    enum Kind {
        Integer, // iN of any whole number of bytes: i8, i24, i64
        Float,   // 32: float, 64: double, 80: x86_fp80
        Vector,  // 128: <2 x double>, whatever the value is made of
        Pointer, // ptr
    };
    Kind kind;
    unsigned bits;
};

// One parameter, or one element of the result. Every attribute that has to be written is here; `size` and `align` are the
// numbers in sret([size x i8]) align `align` and byval([size x i8]) align `align`.
struct LlvmValue {
    enum What {
        Value,      // bytes of the value; of a reference it is the address
        Address,    // the address of a temporary with the value: see ArgPlan. A plain ptr
        ReturnSlot, // where the result is to be written
        This,       // as the result: what CallPlan::returns_this is about
        Vtt,        // this and the next two: CallPlan::Hidden
        MostDerived,
        DeletingFlags,
        Unused,     // only there so that LLVM leaves out a place, as the other side does: pass poison, and ignore it when called
    };
    What what;
    size_t arg;        // Value and Address: which of CallPlan::args
    LlvmType type;
    unsigned count;    // 0, or the type is a struct of so many `type`, one after the other, also for one: { double }
    uint64_t offset;   // Value: where its bytes start in the value,
    uint64_t size;     // and how many there are, which can be fewer than `type` has: then go through memory of its size
    // sret and byval only, else 0. What LLVM may rely on, and so has to be true. sret: never above 16, as some callers give no
    // more; for a call the slot still has to have ArgPlan::temporary_align. byval: what its place on the stack has, which can
    // be more than the class asks for, 16 for 12 chars: for a call the bytes must be at such an address as well.
    uint64_t align;
    Part::Extend extend; // signext or zeroext. As the attribute of the result, if that is what this is
    bool inreg;
    bool sret;
    bool byval;        // the parameter is a ptr to the bytes: LLVM copies them to the stack for a call, and a function finds
                       // them there
};

struct LlvmCall {
    enum Conv { C = 0, SysV64 = 78, Win64 = 79, Vectorcall = 80 }; // llvm::CallingConv: ccc, x86_64_sysvcc, win64cc, x86_vectorcallcc
    Conv conv = C; // of the function and of every call
    std::vector<LlvmValue> params;
    // The function type ends in `...`, and only the first `fixed` parameters are part of it. For a function that the other
    // side calls, these are all the answer is about: how to read what comes for `...` is not in the plan.
    bool variadic = false;
    size_t fixed = 0;
    std::vector<LlvmValue> result; // none: void, one: its type, several: a struct of them. None also with a ReturnSlot
};

// `plan` is the answer of call_plan() for `type`, which for a constructor or destructor is that of the Function. LLVM adds
// "@@8" and the like to the name of a function with Vectorcall unless it starts with '?' or '\1'.
Result<LlvmCall> llvm_call(const Session& session, const FunctionType& type, const CallPlan& plan);

// ---- Names --------------------------------------------------------------------------------------------------

// Microsoft constructors only have Complete, and only Microsoft has a destructor that deletes arrays as well.
enum class StructorVariant { Complete, Base, Deleting, VectorDeleting };

// The same for a declared function, from what symbol_name() takes, too. The only way to ask about constructors and
// destructors, which have more hidden arguments. `variant` is for those alone.
Result<CallPlan> call_plan(const Session& session, const Function& function, StructorVariant variant,
                           const std::vector<QualType>& variadic_args);

// ---- Names --------------------------------------------------------------------------------------------------

// The symbol as it is in the object file, with the platform's own prefix (macOS and 32-bit Windows add one).
// Microsoft's Complete destructor has another name if the class has virtual bases (??_D, not ??1), so for a class that is not complete
// that is an error. Base is ??1 for every class.
// A template argument cannot show everything about its parameter: TemplateArg::deduced_type and TemplateArg::unlike_param
// have to be set where they apply, or the name of a function template can be wrong without an error.
Result<std::string> symbol_name(const Session& session, const Function& function, StructorVariant variant);
Result<std::string> symbol_name(const Session& session, const Variable& variable);

// What a compiler makes by itself. A kind that the target's ABI does not have is Errc::Unsupported.
enum class SpecialKind {
    // Of the class `record`
    Vtable,             // `path` for Microsoft, whose classes have one for each base that brings its own
    Vtt,                // Itanium
    ConstructionVtable, // Itanium: the vtable of the base `path[0]` at `offset` while `record` is being constructed
    VirtualBaseTable,   // Microsoft, `path`
    BaseDescriptor,     // Microsoft RTTI: of `record` as a base, with `offset`, `vbptr_offset`, `vbtable_offset`, `attributes`
    BaseArray,          // Microsoft RTTI
    ClassHierarchy,     // Microsoft RTTI
    ObjectLocator,      // Microsoft RTTI, one for each vtable: `path`
    // Of `type`, as typeid sees it: without const and volatile
    TypeInfo,     // Microsoft: the type descriptor
    TypeInfoName, // Itanium
    // Of `variable`
    // Of its initialization. Microsoft: a thread_local variable in a template needs `is_inline` on the function, which says
    // that it is no explicit specialization. For others `index`, from 0 and in the order of the function, also of its blocks:
    // how many static variables are in front of it. thread_local ones never count. cl counts only variables that need a
    // guard, so not `static int c = 5;`. Clang counts every static variable in a function that several files can have: one
    // that is inline, a specialization that is not explicit, or a member of a class in such a function. In all others it
    // counts like cl. Those are also the ones that have a class or enum of an ordinary function in their template arguments,
    // in those of a class around them, or in their parameters or result, as `f<Local>`, `Box<Local*>::m` or
    // `inline void f(Local*)`. A result that is only deduced (`auto`) and the types of an extern "C" function do not count.
    // What is in an anonymous namespace counts there like a class of an ordinary function.
    Guard,
    ReferenceTemporary,      // what a reference is bound to: `index` in the variable, from 0 (Clang for Microsoft: from 1)
                             // The variable is a reference or has one in it
    ReferenceTemporaryGuard, // GCC, `index`; of a variable outside of functions
    ThreadWrapper,           // Itanium: the function that gives the address of a thread_local variable outside of functions
    ThreadInit,              // Itanium: the function that initializes it
    // Of the virtual function `function`. A destructor needs `variant`: Complete or Deleting, VectorDeleting for Microsoft
    Thunk,
    // Microsoft: what a pointer to the virtual `function` points to. It calls what the vtable has at `offset`
    VirtualCallThunk,
    // Of the C++ runtime, what a table has in the slot of a function that is pure or deleted. Both end the program.
    PureVirtual,
    DeletedVirtual,
};

// Offsets in bytes. They are part of the names and come from the layout of the classes; nothing here works them out.
struct SpecialSymbol {
    SpecialKind kind = SpecialKind::Vtable;
    // If it is `complete`, its bases and virtual functions say which tables and thunks it can have: a question about one that
    // it cannot have is Errc::InvalidInput.
    const Record* record = nullptr;
    // Microsoft: which of the tables of `record`. The base that brings a table has it with an empty path. A class takes over
    // the tables of its bases with their paths, and adds its own, if it has one, with an empty path. Only where two then have
    // the same path, each gets one more class at its end: the direct base of `record` that it came through (unless that is
    // already the last), or `record` itself for its own. So this is often not the base that declares the functions:
    //     struct VCov : virtual In {}; struct Last : VCov, virtual Tg {};   // In and Tg have virtual functions
    // Last has {VCov} and {Tg}, not {In}. Then `struct M : Last, C {}` has {VCov}, {Tg} and, for C, {}.
    std::vector<const Record*> path;
    QualType type;
    const Variable* variable = nullptr;
    unsigned index = 0;
    const Function* function = nullptr; // the one that is called in the end
    StructorVariant variant = StructorVariant::Complete;

    // ConstructionVtable: of the base in the class. BaseDescriptor: the same, but with a vbptr from the start of the virtual
    // base, so 0 for the virtual base itself:
    //     struct Td : Tx, Tb {}; struct Vm : virtual Td { int k; };   // Tx and Tb have a virtual function and an int
    // In Td, Tb has offset 16. In Vm, with vbptr_offset 0 and vbtable_offset 4, Td has offset 0 and attributes 80, and Tb
    // offset 16 and attributes 64, wherever Td is in Vm. Thunk: what is added to `this`, so mostly negative.
    int64_t offset = 0;
    // Thunk, Itanium: where the vtable has what is added to `this` as well
    int64_t vcall_offset = 0;
    // Thunk: what is added to the result, and where the result's vtable (Itanium) or vbtable has what is added as well.
    // Clang for Windows only has to know whether there is any; cl has no use for them.
    int64_t result_offset = 0;
    int64_t result_vbase_offset = 0;
    // Thunk, Microsoft
    // The result type that the thunk converts to. Only where the pointer changes on the way: the overridden function's class
    // is a virtual base of the returned one, or not at its offset 0. Empty otherwise, also where the types differ, as for
    // `Circle* clone()` over `Shape* clone()` in `struct Circle : Shape`, or `X*` over `const X*`.
    // Clang has it for every slot that a class got because of its result, also where this is the type of `function` itself.
    QualType adjusted_result;
    int64_t vtordisp_offset = 0; // from `this`: -4, or 0 for a thunk without vtordisp
    bool unknown = false;        // cl may leave out parts of this one, and which is not known: symbol_name() is Unsupported
    // Thunk with vtordisp, BaseDescriptor
    int64_t vbptr_offset = -1;  // of the vbptr in the class; for a thunk how far it is in front of `this`. -1 for none
    int64_t vbtable_offset = 0; // of the entry for the base in the vbtable
    // BaseDescriptor, about `record` as a base of one class: type_info() of that class has these. The sum of
    //     64 always, 16 if it is a virtual base, 2 if the class has more than one of it,
    //     4 if its own inheritance is private or protected,
    //     9 if the class cannot see it. Clang looks at the way to it from the nearest virtual base, which counts as a part of
    //       it, and says so if any step is private or protected. cl asks for classes, not for bases. If the way leads through
    //       a virtual base: whether the class can reach any base of this type by public steps alone. If not: the same at each
    //       step, from the class before it to the class after it.
    unsigned attributes = 0;
};
Result<std::string> symbol_name(const Session& session, const SpecialSymbol& symbol);

// ---- Virtual tables -----------------------------------------------------------------------------------------
//
// Of the usual form: whole addresses in every entry. Clang's relative tables (-fexperimental-relative-c++-abi-vtables,
// Fuchsia) and the signed pointers of arm64e are another ABI, which Target cannot name: never use these answers there.

// One step from an address `p` to another in the same object. A way is a list of them, done in order; all ABIs need no
// more than these three.
struct PointerStep {
    enum Kind {
        Add,       // p += offset
        AddLoaded, // p += *(int*)(*(char**)p + offset): p points to a pointer to a table, which has the number at `offset`
        SubStored, // p -= *(int*)(p + offset): Microsoft's vtordisp
    };
    Kind kind;
    int64_t offset;
    unsigned size; // of the signed number that is read: AddLoaded, SubStored
    int field;     // in MemberPointerUse::way: add to `offset` the number that the pointer has in this one of `fields`. Else -1
};
typedef std::vector<PointerStep> PointerWay; // empty: the same address

// How to call a virtual function of an object, from the address of its `record` part.
struct VirtualCall {
    PointerWay to_vptr; // to where the vtable pointer is
    int64_t slot = 0;   // where the table has the function: bytes from where the vtable pointer points
    PointerWay to_this; // to what the function gets as `this`
    int flags = -1;     // Microsoft destructors take an int behind `this`: 0 destroys, 1 also frees, 3 the same for new[]
                        // (cl, and Clang from 22 on). For delete[] of an array without objects nothing is called: there
                        // is no object to take the table from, the caller only frees the memory
    // Where that `this` is in an object of the function's own class, when nothing is derived from it. The body of an
    // override gets such a pointer and takes this off to find its object. Always 0 in the Itanium ABI.
    int64_t this_in_class = 0;
};
// `function` is from `record` or a base of it. A destructor needs `variant`: Complete or Deleting, and VectorDeleting
// where delete[] goes through the table: cl, and Clang for Windows from 22 on. Microsoft has one slot for all. A destructor that is not written: null, with `record` its class.
Result<VirtualCall> virtual_call(const Session& session, const Record& record, const Function* function,
                                 StructorVariant variant = StructorVariant::Complete);

struct VtableEntry {
    enum Kind { VcallOffset, VbaseOffset, OffsetToTop, // numbers as large as a pointer: `value`
                TypeInfo,                              // Microsoft: the complete object locator, not there with /GR-
                Function, Pure, Deleted,               // Pure, Deleted: a function of the C++ runtime that ends the program
                Zero };                                // a slot that nobody may call
    Kind kind;
    int64_t offset = 0; // bytes from where the vtable pointer points; negative in front of the functions
    int64_t value = 0;
    const Record* base = nullptr;          // VbaseOffset: whose
    const linkrule::Function* function = nullptr; // the final overrider, also for Pure, Deleted and Zero. One that is not
                                           // written (a destructor) belongs to the answer and lives as long
    StructorVariant variant = StructorVariant::Complete;
    // Function: from the `this` of a call through this slot to the one that `function` wants, and from its result to the
    // one that the caller wants (a null pointer stays null). If either has a step, the entry is a thunk that does it.
    // It is a thunk, too, if `symbol.unknown`: then `this_way` is empty because it is not known what cl does there while the
    // object is constructed. All else in the entry is right, and virtual_call() does not depend on it.
    PointerWay this_way, result_way;
    SpecialSymbol symbol; // of the thunk, type info, Pure or Deleted
};
// What the entry holds the address of. InvalidInput for a number and for Zero. Unsupported for a thunk whose name is not known
// (SpecialSymbol::unknown).
Result<std::string> symbol_name(const Session& session, const VtableEntry& entry);

struct Vtable {
    uint64_t vptr_offset = 0;   // in the object
    SpecialSymbol symbol;       // Itanium: one for all tables of a group
    uint64_t address_point = 0; // from the symbol to where the vtable pointer points
    std::vector<VtableEntry> entries;
};
struct VbTable { // Microsoft
    uint64_t vbptr_offset = 0;
    SpecialSymbol symbol;
    std::vector<const Record*> bases; // null for the first entry, which leads back to the class with this vbptr
    std::vector<int32_t> entries;     // from the vbptr
};
struct ConstructionVtables { // Itanium: what the vtable pointers of `base` are while its constructor or destructor runs
    const Record* base;
    uint64_t offset; // in the object
    SpecialSymbol symbol;
    std::vector<Vtable> tables; // their vptr_offset is in the whole object, too
};
struct VttEntry { // Itanium: the address where a vtable pointer points
    int construction; // index in `constructions`, -1 for the class's own tables
    unsigned table;
};
struct SubVtt { // Itanium: the part of the VTT that the constructor of this base gets
    const Record* base;
    uint64_t offset; // of the base
    unsigned first;  // index in `vtt`
};
struct VtorDisp { // Microsoft: four bytes in front of a virtual base, 0 in a finished object (see below)
    const Record* base;
    uint64_t offset;
};
// These may not be in a library that has the class, even next to its constructors. For certain they are only where the class has
// a key function (its first virtual function that is neither pure nor inline) and a file of the library defines it. Without one
// each file writes for itself what it uses, and an optimizer leaves out the rest, most often the VTT. Then write what you need
// from this answer: under the same symbols, if they are weak (Microsoft: a COMDAT that may be there several times), or under names
// of your own.
//
// What the constructor and the destructor of a class do with these, for an object of just this class:
//   Itanium: 1. construct the virtual bases, then the others. A base that has virtual bases itself gets, behind `this`, the
//               address of its part of the VTT (`sub_vtts`), whose pointers it uses instead of its own tables.
//            2. store all pointers of `vtables`. The bases have left theirs in the same places.
//   Microsoft: 1. store all pointers of `vbtables`: the bases already need them, and do not store them for a class above.
//              2. construct the virtual bases, then the others, telling each that it is not the whole object.
//              3. store all pointers of `vtables`, and 0 in every one of `vtordisps`: a base leaves the distance there between
//                 where its virtual base is and where it would be without a class above.
//   Then come the fields and the body. A destructor starts by storing the pointers of `vtables` and the zeros again, since a
//   class above has left its own; then body, fields, and the bases in the opposite order, with the same part of the VTT.
struct VirtualTables {
    std::vector<Vtable> vtables; // in the order of the ABI
    std::vector<VbTable> vbtables;
    std::vector<VtorDisp> vtordisps;
    std::vector<ConstructionVtables> constructions;
    std::vector<VttEntry> vtt; // empty without virtual bases; its symbol is SpecialKind::Vtt
    std::vector<SubVtt> sub_vtts;
    std::shared_ptr<const void> owned; // the functions that nobody wrote
};
// Also for a class that is not C++: describe it as a C++ compiler would see it, and fill its tables from the answer.
Result<VirtualTables> virtual_tables(const Session& session, const Record& record);

// ---- Classes of the language's own ----------------------------------------------------------------------------

// A class that exists in no C++: an object of it is one of `base` for everybody who knows that, and calls the language's functions.
// virtual_tables() has the tables to write, with the functions below in their slots. A wrapper that CallsForPart makes the part of the base,
// behind it the language stores the pointers to its own tables.
struct DerivedClass {
    const Record* record = nullptr;
    // One for each that was asked for, in that order: the language's own function, with the type and access of the one it overrides.
    std::vector<const Function*> functions;
};
// `functions` are virtual ones of `base` or a base of it: each is overridden as `base` has it last. Those that are left out stay as they are, a
// pure one as well: RecordTraits::abstract says whether one is. The class is public, outside of namespaces, and nothing is in it but the base.
// InvalidInput: a function that is not virtual, not of this class, final there or asked for twice, also under the name that another base has for it; a
// destructor, which the class has by itself; a `base` that is final, a union or not complete, or whose destructor is private or deleted; a
// name that a class of the context has already. What is made is in `context`.
Result<DerivedClass> derived_class(const Session& session, Context& context, const std::string& name, const Record& base,
                                   const std::vector<const Function*>& functions);

// ---- Pointers to members -------------------------------------------------------------------------------------
//
// How `int C::*` and `void (C::*)()` are stored, made, compared, converted and used. call_plan() says how one is passed.
// Two questions of evidence.hpp: member_pointer_layout(), member_pointer_to() and member_pointer_conversion() are answered where a
// compiler's constants agreed (Question::MemberPointers), member_pointer_use() only where programs ran (MemberPointerUse).
//
// Microsoft's form follows from the class and from where the source first needed the size of such a pointer: before the class,
// inside or after it. Record::member_pointers_needed says so, and nothing here can check it:
// - Not told of InsideClass, the answers for cl are wrong for a class with virtual functions and with bases that have none and would
//   all be at offset zero without its new vtable pointer, as an only base is: 16 bytes instead of 8 for functions, and an Offset
//   that is not there. Every other class has the same form inside and after. Clang refuses these classes, or the form is the same.
// - Not told of BeforeClass, they are wrong for every class.
// __single_inheritance and the like choose nothing: cl and Clang refuse one that the
// class would not have anyway. /vms, /vmm, /vmv and #pragma pointers_to_members(full_generality, ...) with a form behind it
// can give a class another one, and are not described: the answers are for builds without them.

// One signed number in the pointer. Bytes that no field has are padding: compilers leave anything there.
struct MemberPointerField {
    enum Kind {
        Function,      // The address of the function. Itanium: of a virtual one, where the vtable has it instead, as
                       // VirtualCall::slot, and 1 more if MemberPointerUse::virtual_field is this field
        Offset,        // what is added to the address of the object, or after the vbtable to where that led
        VbptrOffset,   // Microsoft, incomplete class: where the vbtable pointer is in the object
        VbtableOffset, // Microsoft: where the vbtable has the way to the virtual base with the member. 0: it is in none
    };
    Kind kind;
    unsigned offset, size;
    int64_t null; // What to store here for a null pointer. The numbers behind the Function of a null one are not fixed: Clang for
                  // Windows can store -1 as VbtableOffset where this says 0. See member_pointer_use() for how to tell one.
};
struct MemberPointerLayout {
    std::vector<MemberPointerField> fields;
};
// `type` is a TypeKind::MemberPointer.
Result<MemberPointerLayout> member_pointer_layout(const Session& session, QualType type);

struct MemberPointerUse {
    // Itanium, functions: the field whose lowest bit is set if the function is virtual, 0 or 1. Else -1: Microsoft's compilers
    // point to a small function that calls through the table (SpecialKind::VirtualCallThunk).
    int virtual_field = -1;
    PointerWay way;       // from the object to the field, or to the `this` of the function
    int skip_unless = -1; // Microsoft, incomplete class: if the number in this field is 0, only the last step of `way` is done
    unsigned shift = 0;   // 1 where the lowest bit of the number that `way` adds is not part of it (Arm, WebAssembly: functions)
};
// To use one that is not null, with `n[i]` the number in MemberPointerLayout::fields[i], read as signed, and `object` the address of an object
// of the class in the type:
//     p = object
//     for each step of `way`, or only the last one if skip_unless >= 0 and n[skip_unless] == 0:
//         do it as PointerStep says; one with `field` f has the offset  offset + (n[f] >> shift)
//     data:     p is the address of the field
//     function: p is its `this`, and what to call is
//               n[0]                                    if virtual_field is -1, or the lowest bit of n[virtual_field] is 0
//               *(function*)(*(char**)p + n[0] - 1)     if virtual_field is 0: the vtable is that of p, not of `object`
//               *(function*)(*(char**)p + n[0])         if virtual_field is 1 (Arm, WebAssembly)
// It gets its arguments as call_plan() says for a member function of that type.
//
// Data: null if every field is as its `null` says; two are equal if all fields are.
// Function: null if n[0] is 0 and, with virtual_field 1, the lowest bit of n[1] is 0 as well; whatever else is in it. Two are
// equal if both are null, or all fields are equal.
// cl from 19.43 on and Clang store another null for data members of some classes with virtual functions (-1 and 0): between
// files of the two a null pointer is not null, and a pointer to what is at 0 cannot be told from one.
// `type` is a TypeKind::MemberPointer.
Result<MemberPointerUse> member_pointer_use(const Session& session, QualType type);

struct MemberPointerValue {
    std::vector<int64_t> numbers; // one per field, as they are stored. Function: 0 if the address of a symbol belongs there
    const Function* function = nullptr; // whose address that is, or for whose call the thunk is
    // Microsoft, virtual functions. Every file that makes such a pointer writes this function, and the linker keeps one
    // (COMDAT). It only loads the vtable pointer that `this` points to, and jumps to what the table has at
    // `thunk.offset`: every register but one that calls destroy (rax, x9...) and the stack stay as they are.
    // Any function that does the same works, but only one with this symbol is equal to C++'s own pointers.
    SpecialSymbol thunk;
};
// A pointer to a function of the class or of a base of it that member_pointer_conversion() can start from, virtual or not. The
// types must be the same but for noexcept and the convention. Unsupported if the form of the pointer has no room for the way to
// that base, which happens with a form that was fixed inside the class: cl's own pointer has a wrong `this` then.
// Also for cl, only with virtual bases, if the function is in several virtual tables and it is not known which one C++'s pointer names:
// another would work, but not be equal to it.
Result<MemberPointerValue> member_pointer_to(const Session& session, QualType type, const Function& function);
// A pointer to what is at `offset` in the class `in`, which is that of `type` or a base of it: a field that is no
// bit-field. record_layout() has its place; in an unnamed struct or union it is the sum of the two. A field of a base is asked
// for with the base as `in`; InvalidInput for the place of a virtual base in `in`, which is another one in a derived class.
Result<MemberPointerValue> member_pointer_to(const Session& session, QualType type, const Record& in, uint64_t offset);
// What the Function field holds the address of. InvalidInput if it holds none.
Result<std::string> symbol_name(const Session& session, const MemberPointerValue& value);

// A null pointer becomes the null pointer of the new type. For any other, take the case with its VbtableOffset (0 if it has
// no such field), add `add` to Offset, as it is stored, and put the others in their fields. Function stays as it is.
// A pointer without a case points to a member that the new class does not have, and so does one whose sum is not 0 where the new
// type has no Offset.
struct MemberPointerConversion {
    struct Case {
        int64_t from_vbtable_offset;
        int64_t add;
        int64_t vbptr_offset, vbtable_offset;
    };
    std::vector<Case> cases;
};
// Both are pointers to data members or both to functions, and one class is a base of the other, which is there once and not
// virtual or in a virtual one: C++ converts no others (cl does, from a virtual base).
// If one of the classes has virtual bases, the conversions of the compilers for Windows can be wrong themselves: what cl gives
// can lead to another field, what Clang gives for a function in a virtual base to another function (docs/verification.md). The
// answer is what works.
Result<MemberPointerConversion> member_pointer_conversion(const Session& session, QualType from, QualType to);

// ---- Constructors, destructors and arrays -------------------------------------------------------------------

enum class ObjectRole {
    Complete, // an object, a field or an element of an array
    Base,     // a base in an object of another class, virtual or not
};
// Which function constructs or destroys an object, and what it needs. The symbol is there for certain only if the class declares
// the constructor or destructor and defines it outside of the class in some file. A trivial one need not be called. The tables
// and the VTT that you name yourself, for a base or an object made by hand, may be missing even then: see VirtualTables.
struct StructorCall {
    StructorVariant variant = StructorVariant::Complete; // for symbol_name() and call_plan()
    int64_t this_offset = 0; // from the address of the object to `this`: Microsoft, where a virtual base has a virtual destructor
    int most_derived = -1;   // the value for CallPlan::MostDerived, -1 where there is none
    // The function destroys all but the virtual bases, and the caller destroys those afterwards: each of
    // RecordLayout::virtual_bases as an ObjectRole::Base, the last one first. Microsoft: a variant that does both exists, but
    // each file makes it for itself (??_D), so a library need not have it.
    bool leaves_virtual_bases = false;
};
// `kind` is Constructor or Destructor. How a class of your own constructs its bases is in VirtualTables. `delete` of an object
// with a virtual destructor is a virtual_call() with StructorVariant::Deleting, which also frees the memory. Without a virtual one
// it is this call for a Complete object, then allocation(Delete).
Result<StructorCall> structor_call(const Session& session, const Record& record, FunctionKind kind, ObjectRole role);

// The constructor without parameters, or the destructor, of a class where nobody wrote one: no header declares it and no library has it, but
// a wrapper can call it. InvalidInput if somebody wrote it, which then is a Function of its own, or if the class has none that can be used.
// Each call makes a new one, in `context`.
Result<const Function*> unwritten_structor(const Session& session, Context& context, const Record& record, FunctionKind kind);

// What new[] keeps in front of the first element, so that delete[] knows how many there are. All offsets are from the start of
// the memory, where the array starts `size` bytes later. Without a cookie (`size` 0) nobody but the program knows the count.
struct ArrayCookie {
    uint64_t size = 0;
    int64_t count_offset = -1;        // of the count, as large as a pointer. Of `T[n][3]` it counts the T
    int64_t element_size_offset = -1; // of the size of a T, as large as a pointer; -1: not there
};
// `element` is what new[] is asked for. delete[] destroys the elements from the last to the first and then frees the memory.
// With cl, and Clang for Windows from 22 on, it is a virtual_call() with VectorDeleting if the destructor is virtual.
// Not described: what becomes of an array when a constructor throws, and the error for a count that is too large.
Result<ArrayCookie> array_cookie(const Session& session, QualType element);

// The operator new or delete that a new or delete expression calls, of the class or its bases, or the global one.
struct Allocation {
    const Function* function = nullptr; // its parameters say what to pass: size(count) to a new, the start of the memory to a
                                        // delete, and then perhaps size(count) (a size_t) and `align` (a std::align_val_t)
    uint64_t fixed_size = 0, size_per_element = 0, align = 1;
    std::shared_ptr<const void> owned;  // the global functions, which nobody wrote

    // `count` as in the cookie: the elements that are no arrays themselves; 1 for an object. For an array it is all the memory
    // with its cookie, except for a delete[] without one: there cl and Clang for Windows pass the size of one element.
    uint64_t size(uint64_t count) const { return fixed_size + count * size_per_element; }
};
// `which` is New, NewArray, Delete or DeleteArray; `type` that of the object or element. The global operator delete with a size
// and the one without free the same memory, and compilers differ in which they call: this is the one that this compiler calls
// without a flag about it. Where array_cookie() has no answer, new and delete of the array have none either.
// A function that is deleted or not public is Errc::InvalidInput. Unsupported: operators from several bases, and a destroying
// operator delete (C++20), before which nobody may call the destructor.
Result<Allocation> allocation(const Session& session, QualType type, Operator which);

// ---- Type info ----------------------------------------------------------------------------------------------
//
// The objects behind typeid, dynamic_cast and catch, for 64-bit targets. Each is numbers and addresses in a row, and perhaps
// a text behind them: writing them out gives what the compiler writes, and the kinds say what to read.

enum class Linking {
    // Every file that needs it writes it, and the linker keeps one (weak or COMDAT). There are two exceptions.
    // A C++ class with a key function (its first virtual function that is neither pure nor inline) has its objects in the file
    // that defines this function, except on Windows: never write them, refer to their symbols. The model does not know key
    // functions, so the answer is Shared for these, too. A class made from a template, or inside one, has no key function: write
    // its objects like any other's. Only an explicit specialization (`template <> struct Box<char> {...}`) can have one.
    // A class of your own that only one file writes can have ordinary, strong objects.
    Shared,
    Internal, // each file has its own, as something in the type is not known outside of it
    Runtime,  // the C++ library has it: refer to it, do not write it
};
struct TypeInfoField {
    enum Kind {
        Vtable, // of the class of the C++ runtime that the object belongs to: symbol.record->name is "__si_class_type_info"...
        // Itanium
        // On Apple's systems for 64-bit Arm `value` is the highest bit if the object is Shared: libc++ then compares the texts.
        // It does that only if both objects have the bit. One with it never equals one without, so leave it out exactly
        // where the object is strong: a second object with the bit for a class with a key function would be another type.
        Name,
        Flags, // __vmi_class: 1 a base comes twice, 2 a virtual one does. Pointers: 1 const, 2 volatile, 4 restrict, 8 to an
               // incomplete type, 16 to a member of an incomplete class, 64 noexcept. A class of a template that
               // nothing has instantiated is not complete
        BaseCount, BaseType,
        BaseOffset, // times 256, and 1 if it is virtual, 2 if public. Of a virtual base: where its vtable has the offset
        Pointee, MemberOf,
        // Microsoft
        Spare,                                       // 0. The runtime keeps the readable name there, so it must be writable
        Signature, TableOffset, VtorDisp,            // locator: 1, where the vtable pointer is, and 4 or more if a vtordisp is
                                                     // in front of the virtual base with it: how far
        Type, Hierarchy, Self,
        HierarchyFlags,                              // 1 a class has several bases, 2 and some are virtual, 4 a class comes twice.
                                                     // cl sets 4 for some of these classes only; nothing reads it
        Bases, Descriptor,                           // BaseCount says how many. What compilers write behind them has no meaning
        ContainedBases, OffsetInBase, VbptrOffset, VbtableOffset, Attributes, // as in SpecialSymbol
    };
    enum Form { Number, Address, ImageRelative }; // ImageRelative: how far it is from the start of the program or DLL
    Kind kind;
    Form form;
    unsigned offset, size; // in the object
    int64_t value;         // the number, or what is added to the address of `symbol`
    SpecialSymbol symbol;  // TypeInfo of another type or ClassHierarchy of another class: type_info_of() that one has it
};
struct TypeInfoObject {
    SpecialSymbol symbol; // its kind says what this is
    Linking linking;
    std::vector<TypeInfoField> fields;
    std::string text; // the name, behind the fields and with a zero at its end; empty if there is none
};
struct TypeInfo {
    std::vector<TypeInfoObject> objects; // the first is the one that typeid gives
    std::shared_ptr<const void> owned;   // the classes and types that nobody wrote
};
// Itanium: the object and its name. Microsoft: the type descriptor, and for a class what its vtables and those of classes
// derived from it need: hierarchy, base array, descriptors and a locator for each vtable.
// (Not called type_info: Microsoft's compilers have a class of that name outside of every namespace.)
Result<TypeInfo> type_info_of(const Session& session, QualType type);

} // namespace linkrule
