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
    uint64_t nv_size = 0; // without virtual bases: what a derived class reserves for this base
    uint64_t nv_align = 1;
    uint64_t data_size = 0;                  // where a derived class or the next field may start reusing tail padding
    bool is_empty = false;                   // std::is_empty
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

<<<<<<< HEAD
=======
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
    // whose tail padding is never reused. Microsoft: may be returned in a register.
    bool abi_pod = false;
    bool trivial_for_calls = false;  // passed like a C struct: in registers or copied by its bytes, never by address
};

Result<RecordTraits> record_traits(const Abi& abi, const Record& record);

>>>>>>> origin/main
// ---- Calls --------------------------------------------------------------------------------------------------

enum class RegClass { Int, Float }; // Int: general purpose. Float: xmm, v, d...

// One piece of a value and the place it travels in.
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
    uint64_t temporary_align = 0;      // Pointer: the alignment the temporary must have
    bool callee_destroys = false;      // the callee runs the destructor of the parameter
};

struct CallPlan {
    enum Hidden { ReturnSlot, This }; // hidden arguments, in the order they were given places
    struct HiddenArg {
        Hidden what;
        Part part;
    };
    std::vector<HiddenArg> hidden;
    std::vector<ArgPlan> args;  // one per parameter, then one per variadic argument
    ArgPlan result;             // Pointer: written to ReturnSlot, whose address also comes back in `parts` if any
    uint64_t stack_size = 0;    // argument area the caller reserves, any shadow space included
    uint64_t stack_align = 16;  // of the stack pointer at the call instruction
    uint64_t callee_pops = 0;   // bytes of the argument area the callee removes
    bool set_vector_count = false; // System V variadic calls: al holds the number of vector registers used
};

// `self` is the class for a non-static member function, null otherwise. `variadic_args` are the types actually passed
// for `...`, before default argument promotion.
Result<CallPlan> call_plan(const Abi& abi, const FunctionType& type, const Record* self,
                           const std::vector<QualType>& variadic_args);

// ---- Names --------------------------------------------------------------------------------------------------

enum class StructorVariant { Complete, Base, Deleting }; // Microsoft constructors only have Complete

// The symbol as it is in the object file, with the platform's own prefix (macOS and 32-bit Windows add one).
Result<std::string> symbol_name(const Abi& abi, const Function& function, StructorVariant variant);
Result<std::string> symbol_name(const Abi& abi, const Variable& variable);

} // namespace linkrule
