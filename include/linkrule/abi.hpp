// The questions the library answers. All of them take an Abi: a target with its facts worked out once.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "linkrule/model.hpp"
#include "linkrule/result.hpp"
#include "linkrule/target.hpp"

namespace linkrule {

struct Abi {
    Target target;
    AbiFacts facts;
};

Result<Abi> make_abi(const Target& target);

// ---- Layout -------------------------------------------------------------------------------------------------

Result<SizeAlign> layout_of(const Abi& abi, QualType type);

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

Result<RecordLayout> record_layout(const Abi& abi, const Record& record);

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

Result<RecordTraits> record_traits(const Abi& abi, const Record& record);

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
    bool callee_destroys = false;      // the callee runs the destructor of the parameter
};

struct CallPlan {
    enum Hidden { ReturnSlot, This }; // hidden arguments, in the order they were given places
    struct HiddenArg {
        Hidden what;
        Part part;
    };
    std::vector<HiddenArg> hidden;
    std::vector<ArgPlan> args;  // one per parameter, then one per variadic argument: that one is about the promoted value
    ArgPlan result;             // Pointer: written to ReturnSlot, whose address also comes back in `parts` if any
    uint64_t stack_size = 0;    // argument area the caller reserves, any shadow space included
    uint64_t stack_align = 16;  // of the stack pointer at the call instruction
    uint64_t callee_pops = 0;   // bytes of the argument area the callee removes
    bool set_vector_count = false; // System V variadic calls: al holds the number of vector registers used
};

// `self` is the class for a non-static member function, null otherwise. `variadic_args` are the types actually passed
// for `...`, before default argument promotion.
// The value of a reference is the address it refers to.
Result<CallPlan> call_plan(const Abi& abi, const FunctionType& type, const Record* self,
                           const std::vector<QualType>& variadic_args);

// ---- Names --------------------------------------------------------------------------------------------------

// Microsoft constructors only have Complete, and only Microsoft has a destructor that deletes arrays as well.
enum class StructorVariant { Complete, Base, Deleting, VectorDeleting };

// The symbol as it is in the object file, with the platform's own prefix (macOS and 32-bit Windows add one).
Result<std::string> symbol_name(const Abi& abi, const Function& function, StructorVariant variant);
Result<std::string> symbol_name(const Abi& abi, const Variable& variable);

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
    // Thunk, Itanium: where the vtable has what is added to `this` as well, and the same for the result
    int64_t vcall_offset = 0;
    int64_t result_offset = 0;
    int64_t result_vbase_offset = 0;
    // Thunk, Microsoft
    // The result type that the thunk converts to. Only where the pointer changes on the way: the overridden function's class
    // is a virtual base of the returned one, or not at its offset 0. Empty otherwise, also where the types differ, as for
    // `Circle* clone()` over `Shape* clone()` in `struct Circle : Shape`, or `X*` over `const X*`.
    QualType adjusted_result;
    int64_t vtordisp_offset = 0; // from `this`: -4, or 0 for a thunk without vtordisp
    // Thunk with vtordisp, BaseDescriptor
    int64_t vbptr_offset = -1;  // of the vbptr in the class; for a thunk how far it is in front of `this`. -1 for none
    int64_t vbtable_offset = 0; // of the entry for the base in the vbtable
    // BaseDescriptor, about `record` as a base of one class, which itself has 64. A base has 64, and
    //     16 if it is a virtual base, 2 if the class has more than one of it,
    //     4 if its own inheritance is private or protected,
    //     9 if that is so for it or for a class on the way to it. Clang only looks at the way from the nearest virtual base,
    //       which counts as a part of it: in `struct D : private M`, `struct M : virtual V`, V has 89 with cl and 80 with Clang.
    // For a virtual base that is inherited in several ways, some of them private, cl and Clang differ in more than this.
    unsigned attributes = 0;
};
Result<std::string> symbol_name(const Abi& abi, const SpecialSymbol& symbol);

} // namespace linkrule
