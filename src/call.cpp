// Where arguments, hidden arguments and results travel. Three steps, each written once:
//   1. rules_for: the registers and habits of a calling convention, as data
//   2. classify_*: one per ABI document, says what a value needs (a Shape) without knowing what came before it
//   3. Assigner: hands out registers and stack to shapes; used for parameters, `this`, the return slot, variadic
//      arguments and results alike
#include <algorithm>

#include "evidence.hpp"
#include "records.hpp"

namespace linkrule {

namespace {
struct Rules {
    CallRules document;
    std::vector<unsigned> int_regs, float_regs;       // for arguments, in the order they are used
    std::vector<unsigned> int_results, float_results; // the same for results
    int slot_reg = -1;                  // a register that only ever holds the return slot; -1: it is the first argument
    bool slot_comes_back = true;        // its address is returned in the first integer result register
    bool by_position = false;           // the n-th argument uses the n-th register of either class, or the n-th stack slot
    bool vectorcall = false;            // vectors travel in registers, and so do homogeneous classes, placed last
    bool stack_closes_registers = false; // after one value did not fit, its register class is not used again
    uint64_t shadow = 0;                // reserved below the first stack argument for the callee
    bool variadic_floats_twice = false; // floating-point values for `...`: in the integer register as well
    bool counts_vectors = false;        // variadic: al holds the number of vector registers used
};

std::vector<unsigned> first(unsigned n) {
    std::vector<unsigned> v;
    for (unsigned i = 0; i < n; ++i) v.push_back(i);
    return v;
}

// x86-64 hardware numbers
enum : unsigned { rax = 0, rcx = 1, rdx = 2, rsi = 6, rdi = 7, r8 = 8, r9 = 9 };

Result<Rules> rules_for(const AbiFacts& f, CallConv conv) {
    Rules r;
    r.document = f.call_rules;
    switch (conv) {
    case CallConv::Default:
    case CallConv::Cdecl:
    case CallConv::Stdcall: // these only mean something on 32-bit x86; 64-bit compilers accept and ignore them
    case CallConv::Fastcall:
    case CallConv::Thiscall: break;
    case CallConv::Vectorcall:
        if (!f.has_vectorcall) return unsupported("no compiler has confirmed __vectorcall on this target");
        break;
    case CallConv::SysV64:
    case CallConv::Win64:
        if (!(conv == CallConv::SysV64 ? f.has_sysv_abi : f.has_ms_abi))
            return unsupported("the compiler has no working attribute for this calling convention on this target");
        r.document = conv == CallConv::SysV64 ? CallRules::SysV64 : CallRules::Win64;
        break;
    }
    switch (r.document) {
    case CallRules::Win64: // learn.microsoft.com, "x64 calling convention"
        r.int_regs = {rcx, rdx, r8, r9};
        r.float_regs = first(4);
        r.int_results = {rax};
        r.float_results = {0};
        r.by_position = true;
        r.shadow = 32;
        r.variadic_floats_twice = true;
        if (conv == CallConv::Vectorcall) { // learn.microsoft.com, "__vectorcall"
            r.float_regs = first(6);
            r.float_results = first(4);
            r.vectorcall = true;
        }
        return r;
    case CallRules::SysV64: // System V AMD64 psABI, 3.2.3
        r.int_regs = {rdi, rsi, rdx, rcx, r8, r9};
        r.float_regs = first(8);
        r.int_results = {rax, rdx};
        r.float_results = first(2);
        r.counts_vectors = true;
        return r;
    case CallRules::Aapcs64: // AAPCS64, 6.8.2 and 6.9. What confirmed Apple's variant: docs/verification.md
        r.int_regs = first(8);
        r.float_regs = first(8);
        r.int_results = first(2);
        r.float_results = first(4);
        r.slot_reg = 8;
        r.slot_comes_back = false;
        r.stack_closes_registers = true;
        return r;
    case CallRules::Unknown: break;
    }
    return unsupported("the calling convention of this target is not implemented yet");
}

// ---- What a value needs -------------------------------------------------------------------------------------

struct Piece {
    RegClass reg_class;
    uint64_t offset, size;
};

enum class Use { Param, Variadic, Result };

struct Shape {
    enum How {
        Nothing,
        Registers, // `pieces`, all of them or none: then the whole value goes on the stack
        Stack,     // always on the stack; a result: written to the return slot
        Address,   // the caller makes a temporary and passes its address; a result: as for Stack
    };
    How how = Registers;
    std::vector<Piece> pieces;
    uint64_t size = 0;
    uint64_t align = 1;
    Part::Extend extend = Part::None; // to 32 bits
    bool is_nullptr = false, is_float128 = false;
    bool is_int128 = false, is_atomic = false;
    bool callee_destroys = false;
    bool address_if_full = false; // without a register for it, its address is passed instead
    bool placed_last = false;     // in any registers left when all other arguments have theirs
    bool never_on_stack = false; // takes a register if there is one, and else no place at all
    uint64_t other_align = 0;           // some code of the compiler looks for it on the stack at this alignment instead,
    const char* other_reason = nullptr; // for this reason
    bool float_pair = false;            // System V: two floats in one register
    bool whole_slots = false; // takes multiples of 8 bytes on the stack even where scalars are packed
};

const Type& scalar_type(TypeKind kind) {
    struct Table {
        Type types[static_cast<size_t>(TypeKind::Pointer) + 1]; // a pointer to anything: its element is not set
        Table() : types() {
            for (size_t i = 0; i <= static_cast<size_t>(TypeKind::Pointer); ++i)
                types[i].kind = static_cast<TypeKind>(i);
        }
    };
    static const Table table;
    return table.types[static_cast<size_t>(kind)];
}

bool is_floating(const Type& t) {
    switch (t.kind) {
    case TypeKind::Float16:
    case TypeKind::Float:
    case TypeKind::Double:
    case TypeKind::LongDouble:
    case TypeKind::Float128: return true;
    default: return false;
    }
}

bool is_x87(const AbiFacts& f, const Type& t) {
    return t.kind == TypeKind::LongDouble && f.long_double_format == FloatFormat::X87;
}

bool is_signed(const AbiFacts& f, const Type& t) {
    switch (t.kind) {
    case TypeKind::Char: return f.char_signed;
    case TypeKind::WChar: return f.wchar_signed;
    case TypeKind::SChar:
    case TypeKind::Short:
    case TypeKind::Int:
    case TypeKind::Long:
    case TypeKind::LongLong:
    case TypeKind::Int128: return true;
    default: return false;
    }
}

// Default argument promotions, C++ [conv.prom] and [expr.call]. A scoped enumeration is not promoted.
const Type& promoted(const AbiFacts& f, const Type& type) {
    const Type* t = &type;
    if (t->kind == TypeKind::Enum && !t->enumeration->scoped) t = t->enumeration->underlying.type;
    switch (t->kind) {
    case TypeKind::Bool:
    case TypeKind::Char:
    case TypeKind::SChar:
    case TypeKind::UChar:
    case TypeKind::Short:
    case TypeKind::UShort:
    case TypeKind::Char8:
    case TypeKind::Char16: return scalar_type(TypeKind::Int);
    case TypeKind::Char32: return scalar_type(TypeKind::UInt);
    case TypeKind::WChar: return scalar_type(f.wchar_size == 4 && !f.wchar_signed ? TypeKind::UInt : TypeKind::Int);
    case TypeKind::Float: return scalar_type(TypeKind::Double);
    case TypeKind::NullPtr: return f.nullptr_stays_unnamed ? *t : scalar_type(TypeKind::Pointer);
    default: return *t;
    }
}

Type class_type(const Record& r) {
    Type t = Type();
    t.kind = TypeKind::Record;
    t.record = &r;
    return t;
}

// A value is what its scalars are: a class, an array and a complex number are taken apart into these.
struct Leaf {
    enum Kind { Integer, Float, Vector };
    Kind kind;
    uint64_t bit_offset, bits;
};

// "Unnamed bit-fields [...] are ignored", says System V 3.2.3, but not every compiler does.
bool unnamed_is_integer(const AbiFacts& f, const Record& r, const Field& field) {
    return field.bit_width ? f.unnamed_bitfields_are_integers : f.zero_bitfields_fill_unions && r.tag == Tag::Union;
}

// Clang's idea of an empty class: a member of an empty class type is data after all, unless it may share its address.
bool is_empty(const Records& all, const Record& r) {
    for (const Base& b : r.bases)
        if (!is_empty(all, *b.record)) return false;
    for (const Field& f : r.fields) {
        const Record* shared = all.overlapping_class(f);
        if (!(shared && is_empty(all, *shared)) && !(f.is_bitfield && f.name.empty())) return false;
    }
    return true;
}

void add_leaves(Records& records, const Type& t, uint64_t at, std::vector<Leaf>& out) {
    if (t.kind == TypeKind::Enum) return add_leaves(records, *t.enumeration->underlying.type, at, out);
    if (t.kind == TypeKind::Array || t.kind == TypeKind::Complex) {
        const uint64_t step = records.size_of(t.element)->size * 8;
        const uint64_t count = t.kind == TypeKind::Complex ? 2 : t.count;
        for (uint64_t i = 0; i < count; ++i) add_leaves(records, *t.element.type, at + i * step, out);
        return;
    }
    if (t.kind != TypeKind::Record) {
        const Leaf::Kind kind = t.kind == TypeKind::Vector ? Leaf::Vector : is_floating(t) ? Leaf::Float : Leaf::Integer;
        out.push_back(Leaf{kind, at, records.size_of(&t)->size * 8});
        return;
    }
    const Record& r = *t.record;
    const Result<ClassLayout>& l = records.layout(r);
    const AbiFacts& f = records.facts();
    // Clang skips a class of nothing else, as it does an empty one.
    const bool wide_counts = f.homogeneous_counts_unnamed && !is_empty(records, r);
    for (size_t i = 0; i < r.bases.size(); ++i)
        add_leaves(records, class_type(*r.bases[i].record), at + l->base_offsets[i] * 8, out);
    for (size_t i = 0; i < r.fields.size(); ++i) {
        const Field& field = r.fields[i];
        const uint64_t offset = at + l->field_bit_offsets[i];
        if (!field.is_bitfield) add_leaves(records, *field.type.type, offset, out);
        else if (!field.name.empty() || (field.bit_width && wide_counts) || unnamed_is_integer(f, r, field))
            out.push_back(Leaf{Leaf::Integer, offset, field.bit_width}); // else: padding
    }
}

// The alignment a class gets from its parts, without an alignas of its own: AAPCS64 5.6, "natural alignment".
uint64_t natural_align(Records& records, const Type& t) {
    if (t.kind != TypeKind::Record) return records.size_of(&t)->align;
    const Record& r = *t.record;
    uint64_t align = 1;
    const AbiFacts& facts = records.facts();
    for (const Base& b : r.bases)
        if (is_empty(records, *b.record) ? facts.empty_bases_align_args : facts.bases_align_args)
            align = std::max(align, records.layout(*b.record)->nv_align);
    for (const Field& f : r.fields) {
        const Record* shared = records.overlapping_class(f);
        if (!facts.empty_fields_align_args && shared && is_empty(records, *shared)) continue;
        uint64_t own = r.packed ? 1 : records.size_of(f.type)->align;
        if (r.pack) own = std::min<uint64_t>(own, r.pack);
        align = std::max(align, std::max<uint64_t>(own, f.align));
    }
    return align;
}

// Whether there is anything to pass at all: unlike is_empty, a member of an empty class type is nothing. With `facts` an
// unnamed bit-field that this compiler takes for an integer is something, too.
bool has_data(const Type& t, const AbiFacts* facts = nullptr) {
    if (t.kind == TypeKind::Array) return t.count && has_data(*t.element.type, facts);
    if (t.kind != TypeKind::Record) return true;
    for (const Base& b : t.record->bases)
        if (has_data(class_type(*b.record), facts)) return true;
    for (const Field& f : t.record->fields)
        if (f.is_bitfield ? !f.name.empty() || (facts && unnamed_is_integer(*facts, *t.record, f)) : has_data(*f.type.type, facts))
            return true;
    return false;
}

// Whether an empty class inside keeps it from being homogeneous. As a member of a struct one takes room, so only bases,
// [[no_unique_address]] members and members of unions are left to ask about.
bool empty_part_counts(const Records& all, const Record& r) {
    const AbiFacts& f = all.facts();
    for (const Field& field : r.fields) {
        const Type* t = field.type.type;
        while (t->kind == TypeKind::Array) t = t->element.type;
        if (t->kind != TypeKind::Record) continue;
        if (!has_data(*t) && ((r.tag == Tag::Union && f.homogeneous_counts_empty) ||
                              (all.overlaps(field) && f.homogeneous_counts_empty_fields)))
            return true;
        if (empty_part_counts(all, *t->record)) return true;
    }
    for (const Base& b : r.bases)
        if ((f.homogeneous_counts_empty_bases && !has_data(class_type(*b.record))) || empty_part_counts(all, *b.record)) return true;
    return false;
}

// What compilers treat as a struct. A member pointer is one or more numbers: Microsoft's takes 12 bytes even for a data
// member, if the class is not complete.
bool is_aggregate(const Type& t) {
    return t.kind == TypeKind::Record || t.kind == TypeKind::Complex || t.kind == TypeKind::MemberPointer;
}

void add_eightbytes(Shape& s) {
    for (uint64_t at = 0; at < s.size; at += 8)
        s.pieces.push_back(Piece{RegClass::Int, at, std::min<uint64_t>(8, s.size - at)});
}

// The one value that a struct consists of, through structs and arrays of one element; null if there is no such thing.
// Older GCCs treat the struct like that value.
const Type* lone_value(const Type& t) {
    if (t.kind == TypeKind::Array) return t.count == 1 ? lone_value(*t.element.type) : nullptr;
    if (t.kind != TypeKind::Record) return &t;
    if (t.record->tag == Tag::Union) return nullptr;
    const Type* found = nullptr;
    const auto add = [&found](const Type& part) {
        if (!has_data(part)) return true;
        if (found) return false;
        found = lone_value(part);
        return found != nullptr;
    };
    for (const Base& b : t.record->bases)
        if (!add(class_type(*b.record))) return nullptr;
    for (const Field& f : t.record->fields)
        if (f.is_bitfield ? !f.name.empty() || f.bit_width : !add(*f.type.type)) return nullptr;
    return found;
}

// AAPCS64 5.9.5: one to four floating-point or vector members of one size and nothing else, not even padding.
bool add_homogeneous(const Records& records, const Type& t, const std::vector<Leaf>& leaves, Shape& s) {
    const AbiFacts& f = records.facts();
    if (t.kind == TypeKind::Record && empty_part_counts(records, *t.record)) {
        const Type* lone = f.homogeneous_lone_vectors ? lone_value(t) : nullptr;
        if (!lone || lone->kind != TypeKind::Vector) return false;
    }
    if (leaves.empty() || leaves[0].kind == Leaf::Integer) return false;
    const uint64_t each = leaves[0].bits / 8, count = s.size / each;
    if (count > 4 || s.size % each) return false;
    bool filled[4] = {false, false, false, false};
    for (const Leaf& leaf : leaves) {
        if (leaf.kind != leaves[0].kind || leaf.bits != each * 8 || leaf.bit_offset % (each * 8)) return false;
        filled[leaf.bit_offset / (each * 8)] = true;
    }
    for (uint64_t i = 0; i < count; ++i)
        if (!filled[i]) return false;
    for (uint64_t i = 0; i < count; ++i) s.pieces.push_back(Piece{RegClass::Float, i * each, each});
    return true;
}

// A "homogeneous vector aggregate" of __vectorcall. An 8-byte vector is no vector type for it.
bool add_vectorcall_class(const Records& records, const Type& t, const std::vector<Leaf>& leaves, Shape& s) {
    if (!is_aggregate(t) || (!leaves.empty() && leaves[0].kind == Leaf::Vector && leaves[0].bits == 64)) return false;
    s.placed_last = add_homogeneous(records, t, leaves, s);
    return s.placed_last;
}

// Whether an 8-byte vector argument travels by address in Win64. A class that holds one never does.
bool small_vector_by_address(const AbiFacts& f, const Type& t, uint64_t size) {
    if (t.kind != TypeKind::Vector || size != 8) return false;
    return f.win64_small_vectors_by_address ||
           (t.element.type->kind == TypeKind::Float && f.win64_float_pairs_by_address);
}

void classify_win64(const Records& records, const Rules& rules, const Type& t, const std::vector<Leaf>& leaves, bool result,
                    Shape& s) {
    const AbiFacts& f = records.facts();
    if (rules.vectorcall && add_vectorcall_class(records, t, leaves, s)) return;
    if (result && f.win64_empty_args_skip_stack && !has_data(t)) {
        s.how = Shape::Nothing; // whatever its size, and without a return slot
        return;
    }
    if (rules.vectorcall && t.kind == TypeKind::Vector) {
        s.pieces.push_back(Piece{RegClass::Float, 0, s.size});
        s.address_if_full = true;
        s.align = 16; // of the temporary, for 8-byte vectors as well
        return;
    }
    const bool power_of_two = (s.size & (s.size - 1)) == 0;
    const Type* lone = f.win64_lone_floats_in_xmm && t.kind == TypeKind::Record ? lone_value(t) : nullptr;
    if (lone && ((lone->kind == TypeKind::Float && s.size == 4) || (lone->kind == TypeKind::Double && s.size == 8))) {
        s.pieces.push_back(Piece{RegClass::Float, 0, s.size});
    } else if (is_aggregate(t)) { // whatever is inside: a struct of one float travels in an integer register
        if (s.size <= 8 && power_of_two) s.pieces.push_back(Piece{RegClass::Int, 0, s.size});
        else s.how = Shape::Address;
    } else if (small_vector_by_address(f, t, s.size)) {
        if (result) {
            s.pieces.push_back(Piece{f.win64_small_vectors_by_address ? RegClass::Float : RegClass::Int, 0, 8});
        } else {
            s.how = Shape::Address;
            if (f.win64_small_vectors_by_address) s.align = 16;
        }
    } else if (s.size <= 8) {
        s.pieces.push_back(Piece{is_floating(t) ? RegClass::Float : RegClass::Int, 0, s.size});
    } else if (result && t.kind == TypeKind::LongDouble && !f.win64_long_double_in_memory) {
        s.pieces.push_back(Piece{RegClass::X87, 0, 10});
    } else if (result && !is_x87(f, t) && !(t.kind == TypeKind::Float128 && f.win64_float128_in_memory)) {
        s.pieces.push_back(Piece{RegClass::Float, 0, s.size}); // __int128 and __m128 come back in xmm0
    } else {
        s.how = Shape::Address;
    }
}

// System V AMD64 psABI 3.2.3: each of the two eightbytes of a value gets a class. Merging depends on the order, so a
// class inside a class is worked out by itself first, exactly as the document says.
struct Eightbytes {
    enum Class { None, Int, Sse, SseUp, X87, X87Up, Memory };
    Class of[2];
    bool in_class = false; // or a scalar on its own
    Eightbytes() : of{None, None} {}

    void merge(uint64_t i, Class c) {
        Class& old = of[i];
        if (old == c || c == None) return;
        if (old == None) old = c;
        else if (old == Memory || c == Memory) old = Memory;
        else if (old == Int || c == Int) old = Int;
        else if (old == X87 || old == X87Up || c == X87 || c == X87Up) old = Memory;
        else old = Sse;
    }

    // One member at `at` bits from the start of the whole value. Of more than 16 bytes only vectors_in_bases() asks; what
    // starts after them then counts for the second eightbyte, and what is larger than one for both, as in Clang.
    void add(Records& records, const Type& t, uint64_t at) {
        if (t.kind == TypeKind::Enum) return add(records, *t.enumeration->underlying.type, at);
        if (t.kind == TypeKind::Record || t.kind == TypeKind::Array || t.kind == TypeKind::Complex) {
            // "a non-trivial copy constructor": a union can be trivial to pass although a member is not. Clang then puts it on
            // the stack; for GCC such a union is not trivial itself.
            if (t.kind == TypeKind::Record && !records.calls(*t.record)->by_value) return merge(0, Memory);
            Eightbytes inner;
            inner.in_class = in_class || t.kind == TypeKind::Record;
            inner.add_parts(records, t, at);
            if (inner.of[1] == SseUp && inner.of[0] != Sse) inner.of[1] = Sse; // step 5, the clean-up after merging
            if (inner.of[1] == X87Up && inner.of[0] != X87 && !records.facts().lone_x87up_is_sse) inner.of[0] = Memory;
            for (uint64_t i = 0; i < 2; ++i) merge(i, inner.of[i]);
            return;
        }
        if (t.kind == TypeKind::Atomic) return records.facts().atomics_are_memory ? merge(0, Memory) : add(records, *t.element.type, at);
        const SizeAlign l = *records.size_of(&t);
        const bool two = l.size > 8;
        const uint64_t first = two ? 0 : std::min<uint64_t>(at / 64, 1);
        if (at % (l.align * 8)) return merge(0, Memory); // step 1: "or it contains unaligned fields"
        if (t.kind == TypeKind::Vector && l.size == 8 && at >= 128) return; // Clang overlooks these
        if (t.kind == TypeKind::Vector || is_floating(t)) {
            if (in_class && l.size == 8 && t.kind == TypeKind::Vector && t.element.type->kind == TypeKind::Float &&
                records.facts().float_pairs_in_classes_are_memory)
                return merge(0, Memory);
            if (in_class && t.kind == TypeKind::Float128 && records.facts().float128_is_memory) return merge(0, Memory);
            const bool x87 = is_x87(records.facts(), t);
            merge(first, x87 ? X87 : Sse);
            if (two) merge(1, x87 ? X87Up : SseUp);
        } else {
            merge(first, t.kind == TypeKind::NullPtr && records.facts().nullptr_is_memory ? Memory : Int);
            if (two) merge(1, Int);
        }
    }

    void add_parts(Records& records, const Type& t, uint64_t at) {
        if (t.kind != TypeKind::Record) {
            const uint64_t step = records.size_of(t.element)->size * 8, count = t.kind == TypeKind::Complex ? 2 : t.count;
            for (uint64_t i = 0; i < count; ++i) add(records, *t.element.type, at + i * step);
            return;
        }
        const Record& r = *t.record;
        const Result<ClassLayout>& l = records.layout(r);
        for (size_t i = 0; i < r.bases.size(); ++i) add(records, class_type(*r.bases[i].record), at + l->base_offsets[i] * 8);
        for (size_t i = 0; i < r.fields.size(); ++i) {
            const Field& field = r.fields[i];
            const uint64_t offset = at + l->field_bit_offsets[i];
            if (!field.is_bitfield) add(records, *field.type.type, offset);
            else if (!field.name.empty() || unnamed_is_integer(records.facts(), r, field))
                for (uint64_t e = offset / 64; e <= (offset + std::max(field.bit_width, 1u) - 1) / 64; ++e)
                    merge(std::min<uint64_t>(e, 1), Int);
        }
    }
};

// Clang before 21 sends a class above 16 bytes to memory when it comes to a field of it, but does not ask at its bases: with
// a vector in one, and no data of its own, the whole class then goes for a larger vector. `at`: where it is in the whole, in bits.
bool vectors_in_bases(Records& records, const Record& r, uint64_t at = 0) {
    for (const Field& field : r.fields)
        if (!field.is_bitfield || !field.name.empty()) return false;
    const Result<ClassLayout>& l = records.layout(r);
    for (size_t i = 0; i < r.bases.size(); ++i)
        if (records.layout(*r.bases[i].record)->size > 16 && !vectors_in_bases(records, *r.bases[i].record, at + l->base_offsets[i] * 8))
            return false;
    Eightbytes e;
    e.add(records, class_type(r), at);
    return e.of[0] == Eightbytes::Sse && e.of[1] == Eightbytes::SseUp;
}

void classify_sysv64(Records& records, const Type& t, bool result, Shape& s) {
    const AbiFacts& f = records.facts();
    // GCC since 8 gives unnamed bit-fields registers, but to the stack a class of nothing else is empty.
    const bool no_stack = !has_data(t) && s.size <= f.empty_args_on_stack_above;
    if (!has_data(t, &f) || (no_stack && s.size > 16)) {
        const uint64_t limit = result ? std::max(16u, f.empty_args_on_stack_above) : f.empty_args_on_stack_above;
        s.how = s.size > limit ? Shape::Stack : Shape::Nothing;
        return;
    }
    if (s.size > 16) {
        s.how = Shape::Stack;
        if (result && t.kind == TypeKind::Complex && is_x87(f, *t.element.type)) { // class COMPLEX_X87: st(0) and st(1)
            s.how = Shape::Registers;
            for (uint64_t at = 0; at < 32; at += 16) s.pieces.push_back(Piece{RegClass::X87, at, 10});
        }
        return;
    }
    s.never_on_stack = no_stack;
    Eightbytes e;
    if (t.kind == TypeKind::NullPtr) e.merge(0, Eightbytes::Int); // alone it does get a register from every compiler
    else e.add(records, t, 0);
    // Only now: inside a class around it, it still merges as the half of a long double (Clang 11 to 22 for macOS).
    if (e.of[1] == Eightbytes::X87Up && e.of[0] != Eightbytes::X87 && f.lone_x87up_is_sse) e.of[1] = Eightbytes::Sse;
    const bool x87 = e.of[0] == Eightbytes::X87;
    if (e.of[0] == Eightbytes::Memory || e.of[1] == Eightbytes::Memory || (x87 && !result)) {
        s.how = Shape::Stack;
        return;
    }
    for (uint64_t i = 0; i < 2; ++i) {
        const uint64_t size = s.size > i * 8 ? std::min<uint64_t>(s.size - i * 8, 8) : 0;
        if (e.of[i] == Eightbytes::Int) s.pieces.push_back(Piece{RegClass::Int, i * 8, size});
        if (e.of[i] == Eightbytes::Sse) s.pieces.push_back(Piece{RegClass::Float, i * 8, i == 0 && e.of[1] == Eightbytes::SseUp ? 16 : size});
        if (e.of[i] == Eightbytes::X87) s.pieces.push_back(Piece{RegClass::X87, 0, 10});
    }
}

void classify_aapcs64(Records& records, const Type& t, const std::vector<Leaf>& leaves, Use use, Shape& s) {
    const bool result = use == Use::Result;
    const AbiFacts& f = records.facts();
    const bool aggregate = is_aggregate(t);
    const bool empty = t.kind == TypeKind::Record && is_empty(records, *t.record);
    if (empty && (result ? f.empty_results_ignored : f.empty_args_ignored)) {
        s.how = Shape::Nothing;
    } else if (empty && !result && f.empty_args_are_a_byte) {
        s.size = s.align = 1;
        s.pieces.push_back(Piece{RegClass::Int, 0, 1});
    } else if (add_homogeneous(records, t, leaves, s)) {
        const uint64_t natural = natural_align(records, t), element = s.pieces[0].size, whole = s.align;
        s.align = f.homogeneous_align == HomogeneousAlign::Elements ? element
                  : f.homogeneous_align == HomogeneousAlign::Larger ? std::max(natural, element)
                                                                    : natural;
        if (use == Use::Variadic && f.variadic_args_on_stack && aggregate) {
            s.other_align = whole;
            s.align = 8;
            s.other_reason = "this compiler passes a homogeneous class for `...` at 8 bytes, but va_arg looks for it at 16";
        } else if (use == Use::Variadic) {
            s.other_align = natural;
            s.other_reason = "this compiler aligns a homogeneous class for `...` in another way than its va_arg";
        }
        if (aggregate && s.pieces.size() == 1 && f.lone_element_aligns_twice) {
            s.other_align = element;
            s.other_reason = "this compiler aligns a homogeneous class of one element differently when it optimizes";
        }
    } else if (aggregate && s.size > 16) {
        s.how = Shape::Address; // 6.8.2 B.4
    } else {
        add_eightbytes(s);
        s.whole_slots = aggregate;
        if (!f.stack_args_packed) s.align = natural_align(records, t);
    }
}

// Whether only the second 8 bytes of a class hold data, so that it takes one register for them.
bool half_empty(const Shape& s) { return s.how == Shape::Registers && s.pieces.size() == 1 && s.pieces[0].offset == 8; }

// Whether everything inside the value is something whose way is known.
Result<bool> check_parts(Records& records, const Rules& rules, const Type& t) {
    const AbiFacts& f = records.facts();
    switch (t.kind) {
    case TypeKind::Array:
    case TypeKind::Complex: return check_parts(records, rules, *t.element.type);
    case TypeKind::Record:
        for (const Base& b : t.record->bases) {
            const Result<bool> ok = check_parts(records, rules, class_type(*b.record));
            if (!ok) return ok;
        }
        for (const Field& field : t.record->fields) {
            const Result<bool> ok = check_parts(records, rules, *field.type.type);
            if (!ok) return ok;
        }
        return true;
    case TypeKind::Float16: return unsupported("passing _Float16 is not confirmed by a compiler yet");
    case TypeKind::MemberPointer:
        // Of a pointer to a data member 8 bytes on the stack are torn apart, and of 12 only 8 are passed.
        if (rules.document == CallRules::SysV64 && f.cxx_abi == CxxAbi::Microsoft &&
            (t.element.type->kind == TypeKind::FunctionProto || records.size_of(&t)->size > 4))
            return unsupported(
                "Clang cannot compile larger member pointers in sysv_abi functions with the Microsoft C++ ABI, or tears them apart");
        return true;
    case TypeKind::Vector: {
        const SizeAlign l = *records.size_of(&t);
        if (!f.gnu_vectors && l.size == 8) return unsupported("the compiler has no __m64 on this target");
        // Others travel in ways that depend on compiler flags such as -mavx, which a Target does not hold.
        if ((l.size != 8 && l.size != 16) || t.count < 2)
            return unsupported("passing vectors other than those of 8 and 16 bytes");
        return true;
    }
    default: return true;
    }
}

Result<Shape> classify(Records& records, const Rules& rules, QualType type, Use use, bool member_function) {
    const AbiFacts& f = records.facts();
    const bool result = use == Use::Result;
    Shape s;
    if (!type.type) return invalid("no type given");
    if (result && type.type->kind == TypeKind::Void) {
        s.how = Shape::Nothing;
        return s;
    }
    const Type* t = use == Use::Variadic ? &promoted(f, *type.type) : type.type;
    const bool atomic = t->kind == TypeKind::Atomic; // travels like its value, but nobody extends it
    if (atomic) {
        const Result<SizeAlign> whole = records.size_of(t);
        if (!whole) return whole.error();
        if (use == Use::Variadic) return invalid("a value for `...` is no longer _Atomic");
        t = t->element.type;
        if (is_aggregate(*t) || t->kind == TypeKind::Vector || whole->size > 8)
            return unsupported("passing an _Atomic class, complex number, vector, pointer to member or 16-byte number by value");
    }
    const bool scoped = t->kind == TypeKind::Enum && t->enumeration->scoped;
    if (t->kind == TypeKind::Enum) t = t->enumeration->underlying.type;
    if (t->kind == TypeKind::Array || t->kind == TypeKind::FunctionProto)
        return invalid("arrays and functions are passed as pointers: describe them as such");
    const Result<SizeAlign> layout = records.size_of(t);
    if (!layout) return layout.error();
    const Result<bool> known = check_parts(records, rules, *t);
    if (!known) return known.error();
    s.size = layout->size;
    s.align = layout->align;
    s.is_nullptr = t->kind == TypeKind::NullPtr;
    s.is_float128 = t->kind == TypeKind::Float128;
    s.is_int128 = t->kind == TypeKind::Int128 || t->kind == TypeKind::UInt128;
    s.is_atomic = atomic;
    std::vector<Leaf> leaves;
    if (s.size <= 64) add_leaves(records, *t, 0, leaves); // larger ones never travel in registers
    // How the class itself travels then. Only its address, as of one with a copy of its own, is the same everywhere.
    const char* const kEmptyArray = "passing a class with an array without elements by value: how it travels differs between compilers, and in GCC between C and C++";
    const bool empty_array = t->kind == TypeKind::Record && holds_empty_array(*t->record);
    if (empty_array && rules.vectorcall) {
        Shape homogeneous = s;
        if (leaves.empty() || add_vectorcall_class(records, *t, leaves, homogeneous)) return unsupported(kEmptyArray);
    }
    if (rules.vectorcall && result && f.vectorcall_returns_any_class && add_vectorcall_class(records, *t, leaves, s)) return s;

    if (t->kind == TypeKind::Record) {
        const Result<RecordTraits>& traits = records.traits(*t->record);
        if (!traits) return traits.error();
        const Result<CallTraits>& calls = records.calls(*t->record);
        if (!calls) return calls.error();
        const bool microsoft = f.cxx_abi == CxxAbi::Microsoft;
        const bool destroyed = !traits->dtor.trivial;
        const CopyFunctions& ctors = records.copies(*t->record).ctors;
        const bool copied = ctors.may_run_code();
        if (use == Use::Variadic && (!calls->by_value || copied || destroyed))
            return unsupported("passing a class with its own copy or destructor for `...`");
        // Microsoft's callee always destroys its parameters. Itanium's caller does, unless trivial_abi lets it travel by value.
        s.callee_destroys = !result && destroyed && (microsoft || calls->by_value);
        // Microsoft returns classes from member functions, and anything that is not plain data, through the slot.
        const bool by_bytes = microsoft && result ? !member_function && traits->abi_pod &&
                                                        (calls->by_value || !f.results_need_trivial_copy)
                                                  : calls->by_value;
        if (!by_bytes) {
            // Of a homogeneous class only the copy counts, not the destructor. Seen in MSVC 19.43, 19.44, 19.50 and Clang 20.
            if (rules.vectorcall && !result && ctors.can_copy && calls->copy &&
                add_vectorcall_class(records, *t, leaves, s))
                return s;
            if (rules.vectorcall && !result && !f.vectorcall_heeds_copies && add_vectorcall_class(records, *t, leaves, s))
                return unsupported("this compiler copies the bytes of a homogeneous class, whatever its copy constructor");
            s.how = Shape::Address;
            return s;
        }
        if (traits->dynamic) return unsupported("passing a class with a vtable pointer by value");
        if (empty_array) return unsupported(kEmptyArray);
    }

    if (t->kind == TypeKind::Float128 && !result && rules.document == CallRules::Win64 && !f.win64_float128_in_memory)
        return unsupported("this compiler passes __float128 to an ms_abi function in a way of its own");
    if (s.is_int128 && rules.document == CallRules::Win64 && !f.win64_int128_by_address)
        return unsupported("this compiler passes __int128 to an ms_abi function in a way of its own");
    if (!has_data(*t) && use == Use::Variadic && rules.document == CallRules::SysV64 &&
        f.va_arg_skips_empty)
        return unsupported("this compiler passes nothing for a class without data, but va_arg skips room for it");
    if (t->kind == TypeKind::Float128 && use == Use::Variadic && rules.document == CallRules::SysV64 &&
        f.float128_is_memory)
        return unsupported("this compiler passes a __float128 for `...` in a register, but va_arg does not look there");
    if (t->kind == TypeKind::Vector && s.size == 8 && !is_floating(*t->element.type) && f.win64_int_vectors_widened &&
        rules.document == CallRules::Win64)
        return unsupported("this compiler widens the elements of an 8-byte integer vector for an ms_abi function");
    if (use == Use::Variadic && rules.document == CallRules::Win64 && small_vector_by_address(f, *t, s.size))
        return unsupported("this compiler passes an 8-byte vector for `...` by address but reads it as a value");
    if (!has_data(*t) && use == Use::Variadic && rules.document == CallRules::Win64 &&
        f.win64_empty_args_skip_stack)
        return unsupported("this compiler passes a class without data for `...` in a register, but va_arg does not skip it");
    if (t->kind == TypeKind::Vector && result && member_function && f.vectors_are_classes && !rules.vectorcall) {
        s.how = Shape::Address;
        return s;
    }

    if (use == Use::Variadic && rules.document == CallRules::Aapcs64 && f.empty_args_are_a_byte && s.size > 8 &&
        t->kind == TypeKind::Record && is_empty(records, *t->record))
        return unsupported("this compiler passes an empty class for `...` as one byte, but va_arg skips its size");

    const bool extended = rules.document != CallRules::Win64 &&
                          (result ? f.results_extended_to_int : f.args_extended_to_int) &&
                          (!scoped || f.scoped_enums_extended);
    if (extended && !atomic && !is_aggregate(*t) && !is_floating(*t) && s.size < 4)
        s.extend = is_signed(f, *t) ? Part::Sign : Part::Zero;

    switch (rules.document) {
    case CallRules::Win64:
        classify_win64(records, rules, *t, leaves, result, s);
        s.never_on_stack = !has_data(*t) && s.how == Shape::Registers && f.win64_empty_args_skip_stack;
        break;
    case CallRules::SysV64:
        if (f.vector_bases_in_registers && t->kind == TypeKind::Record && s.size > 16 && s.size <= 64 &&
            vectors_in_bases(records, *t->record))
            return unsupported("this compiler passes a class above 16 bytes in registers if its data are vectors in its bases");
        classify_sysv64(records, *t, result, s);
        s.float_pair = is_aggregate(*t) && s.size == 8 && !s.pieces.empty() && s.pieces[0].reg_class == RegClass::Float &&
                       std::any_of(leaves.begin(), leaves.end(), [](const Leaf& l) {
                           return l.kind == Leaf::Float && l.bits == 32 && l.bit_offset == 32;
                       });
        if (use == Use::Variadic && half_empty(s) && f.va_arg_misreads_half_empty)
            return unsupported("this compiler's va_arg reads the wrong half of a class with data only after 8 bytes");
        break;
    case CallRules::Aapcs64: classify_aapcs64(records, *t, leaves, use, s); break;
    case CallRules::Unknown: return unsupported("the calling convention of this target is not implemented yet");
    }
    return s;
}

// A pointer the call itself needs: `this`, the return slot, the address of a temporary.
Shape address_shape(const AbiFacts& f) {
    Shape s;
    s.size = s.align = f.pointer_size;
    s.pieces.push_back(Piece{RegClass::Int, 0, s.size});
    return s;
}

// ---- Handing out registers and stack ------------------------------------------------------------------------

class Assigner {
public:
    Assigner(const AbiFacts& f, const std::vector<unsigned>& ints, const std::vector<unsigned>& floats,
             const Rules& rules)
        : f_(f), rules_(rules), ints_(ints), floats_(floats), float_used_(floats.size(), false),
          believed_free_(floats.size()), stack_(rules.shadow) {}

    // `variadic_arg`: the value is passed for `...`. `floats_twice`: see AbiFacts::win64_named_floats_twice.
    ArgPlan place(const Shape& s, bool variadic_arg = false, bool floats_twice = false) {
        if (s.how == Shape::Nothing) return nowhere(s);
        if (s.how == Shape::Address && s.callee_destroys) destroyed_temporary_ = true;
        if (s.placed_last) return place_last(s, reserve());
        if (s.how == Shape::Address) return address_of(s, place(address_shape(f_), variadic_arg));
        ArgPlan plan;
        plan.callee_destroys = s.callee_destroys;
        if (rules_.by_position) return place_at(s, position_, floats_twice);
        if ((variadic_arg && f_.variadic_args_on_stack) || !take_registers(s, plan)) {
            if (s.never_on_stack) return nowhere(s);
            plan.parts.push_back(take_stack(s, f_.stack_args_packed && !variadic_arg && !s.whole_slots));
        }
        return plan;
    }

    // Called before each argument in the source, and `this`, but not before a return slot.
    void next_written() { ++written_; }

    // A Shape that is placed last keeps its position, and gets its registers when every other argument has its own.
    size_t reserve() {
        stack_ = std::max<uint64_t>(stack_, (position_ + 1) * 8);
        return position_++;
    }
    // Clang gives it a place on the stack only if it goes by address.
    ArgPlan place_late(const Shape& s) {
        const ArgPlan plan = place_last(s, position_);
        if (plan.mode == ArgPlan::Pointer) reserve();
        return plan;
    }
    // Whether everything from here on is behind the arguments that vector registers belong to.
    bool is_late() const { return position_ >= floats_.size(); }
    ArgPlan place_last(const Shape& s, size_t position) {
        std::vector<size_t> free;
        for (size_t i = 0; i < floats_.size(); ++i)
            if (!float_used_[i]) free.push_back(i);
        if (std::min(free.size(), believed_free_) < s.pieces.size()) {
            // Clang does not count 8-byte vectors when it decides this, and then uses one register for two members.
            if (believed_free_ >= s.pieces.size())
                declined_ = "this compiler runs out of registers for a homogeneous class next to 8-byte vectors";
            return address_of(s, at_position(address_shape(f_), position, false));
        }
        believed_free_ -= s.pieces.size();
        ArgPlan plan;
        plan.callee_destroys = s.callee_destroys;
        for (size_t i = 0; i < s.pieces.size(); ++i) {
            float_used_[free[i]] = true;
            plan.parts.push_back(in_register(s, s.pieces[i], floats_[free[i]]));
        }
        return plan;
    }

    // Set when the compiler departs from the document in a way that no plan follows.
    const char* declined() const {
        if (f_.vectorcall_loses_sixth_vector && sixth_vector_ && destroyed_temporary_)
            return "this compiler's callers and callees disagree about a vector as sixth argument next to a temporary with a "
                   "destructor";
        return declined_;
    }
    uint64_t stack_used() const { return stack_; }
    bool padded_above_16() const { return padded_above_16_; } // room was left before a value aligned to more than 16
    uint64_t stack_align() const { return stack_align_; }

private:
    static ArgPlan nowhere(const Shape& s) {
        ArgPlan plan;
        plan.mode = ArgPlan::Ignore;
        plan.callee_destroys = s.callee_destroys; // even without data there is an object to destroy
        return plan;
    }

    static ArgPlan address_of(const Shape& s, ArgPlan plan) {
        plan.mode = ArgPlan::Pointer;
        plan.temporary_align = s.align;
        plan.temporary_size = s.size;
        plan.callee_destroys = s.callee_destroys;
        return plan;
    }

    static Part in_register(const Shape& s, const Piece& p, unsigned reg) {
        Part part = Part();
        part.place = Part::Register;
        part.reg_class = p.reg_class;
        part.reg = reg;
        part.value_offset = p.offset;
        part.size = p.size;
        part.extend = s.extend;
        part.extend_to = s.extend == Part::None ? 0 : 4;
        return part;
    }

    static Part on_stack(const Shape& s, uint64_t offset, bool extended) {
        Part part = Part();
        part.place = Part::Stack;
        part.reg_class = s.pieces.empty() ? RegClass::Int : s.pieces[0].reg_class;
        part.stack_offset = offset;
        part.size = s.size;
        part.extend = extended ? s.extend : Part::None;
        part.extend_to = part.extend == Part::None ? 0 : 4;
        return part;
    }

    ArgPlan place_at(const Shape& s, size_t position, bool floats_twice) {
        if (s.never_on_stack && position >= ints_.size()) return nowhere(s); // and the position is still free
        reserve();
        return at_position(s, position, floats_twice);
    }

    ArgPlan at_position(const Shape& s, size_t position, bool floats_twice) {
        const bool is_float = s.pieces[0].reg_class == RegClass::Float;
        ArgPlan plan;
        plan.callee_destroys = s.callee_destroys;
        if (is_float && !(s.address_if_full && s.size == 8) &&
            (f_.vectorcall_counts_written ? written_ <= floats_.size() : position < floats_.size()))
            --believed_free_;
        if (position >= (is_float ? floats_ : ints_).size()) {
            if (s.address_if_full) return address_of(s, at_position(address_shape(f_), position, false));
            plan.parts.push_back(on_stack(s, position * 8, true));
            return plan;
        }
        plan.parts.push_back(in_register(s, s.pieces[0], (is_float ? floats_ : ints_)[position]));
        if (is_float) float_used_[position] = true;
        if (s.address_if_full && position == 5) sixth_vector_ = true;
        if (is_float && floats_twice) {
            Piece copy = s.pieces[0];
            copy.reg_class = RegClass::Int;
            plan.parts.push_back(in_register(s, copy, ints_[position]));
        }
        return plan;
    }

    bool take_registers(const Shape& s, ArgPlan& plan) {
        if (s.how == Shape::Stack) return false;
        size_t ints = 0, floats = 0;
        for (const Piece& p : s.pieces) {
            if (p.reg_class == RegClass::Int) ++ints;
            if (p.reg_class == RegClass::Float) ++floats;
        }
        // AAPCS64 C.10: "If the argument has an alignment of 16 then the NGRN is rounded up to the next even number."
        if (rules_.document == CallRules::Aapcs64 && f_.wide_args_start_even && ints && s.align == 16)
            next_int_ = round_up(next_int_, 2);
        const bool uncounted_half = rules_.document == CallRules::SysV64 && half_empty(s) && floats && f_.half_empty_floats_uncounted;
        if (next_int_ + ints > ints_.size() || next_float_ + floats > floats_.size()) {
            if (uncounted_half) // the compiler sees no need for a register, so it always finds enough
                declined_ = "this compiler puts only half of a half empty class on the stack";
            // Its parts then travel one by one: some in a register, or on the stack without the room for padding. A pair of
            // floats goes there as a vector, with 8 more bytes behind it.
            if (uncounted_ints_ + uncounted_floats_ && ints + floats && (s.size > 8 || s.float_pair) &&
                next_int_ - uncounted_ints_ + ints <= ints_.size() &&
                next_float_ - uncounted_floats_ + floats <= floats_.size())
                declined_ = "after a nullptr_t, an _Atomic, a __float128 or a half empty class this compiler tears or misplaces a value that no longer "
                            "fits the registers";
            if (s.is_int128 && rules_.document == CallRules::SysV64 && !f_.sysv_int128_stays_whole)
                declined_ = "this compiler splits or misplaces an __int128 for which two registers are not left";
            if (rules_.stack_closes_registers) { // AAPCS64 C.3 and C.13
                if (ints) next_int_ = ints_.size();
                if (floats) next_float_ = floats_.size();
            }
            return false;
        }
        if (s.is_nullptr && f_.nullptr_is_memory && rules_.document == CallRules::SysV64) ++uncounted_ints_;
        if (s.is_atomic && f_.atomics_are_memory && rules_.document == CallRules::SysV64) uncounted_ints_ += ints, uncounted_floats_ += floats;
        if (uncounted_half || (s.is_float128 && f_.float128_is_memory && rules_.document == CallRules::SysV64))
            ++uncounted_floats_;
        for (const Piece& p : s.pieces)
            plan.parts.push_back(in_register(s, p, p.reg_class == RegClass::X87     ? x87_++
                                                   : p.reg_class == RegClass::Float ? floats_[next_float_++]
                                                                                    : ints_[next_int_++]));
        return true;
    }

    Part take_stack(const Shape& s, bool packed) {
        const uint64_t slot = packed ? 1 : 8;
        // AAPCS64 C.14 only knows 8 and 16.
        const uint64_t align = rules_.document == CallRules::Aapcs64 ? std::min<uint64_t>(s.align, 16) : s.align;
        // The stack itself is only aligned to 16, so for more the place depends on where it starts.
        if ((s.other_align > 16 && f_.va_arg_aligns_above_16) ||
            (s.other_align && round_up(stack_, std::max(align, slot)) != round_up(stack_, std::max(std::min<uint64_t>(s.other_align, 16), slot))))
            declined_ = s.other_reason;
        const uint64_t start = round_up(stack_, std::max(align, slot));
        padded_above_16_ |= s.align > 16 && start != stack_;
        stack_ = start;
        stack_align_ = std::max(stack_align_, align);
        const Part part = on_stack(s, stack_, !packed);
        stack_ += round_up(s.size, slot);
        return part;
    }

    const AbiFacts& f_;
    const Rules& rules_;
    const std::vector<unsigned>& ints_;
    const std::vector<unsigned>& floats_;
    std::vector<bool> float_used_;           // by position
    size_t position_ = 0;                    // by position
    size_t believed_free_;                   // by position: how many the compiler thinks homogeneous classes can have
    size_t written_ = 0;                     // arguments so far, see next_written()
    size_t next_int_ = 0, next_float_ = 0;   // one after the other
    size_t uncounted_ints_ = 0, uncounted_floats_ = 0;
    bool padded_above_16_ = false;
    bool sixth_vector_ = false, destroyed_temporary_ = false;
    const char* declined_ = nullptr;
    unsigned x87_ = 0;
    uint64_t stack_;
    uint64_t stack_align_ = 16;
};
} // namespace

namespace {
// What a constructor or destructor takes and returns that its declaration does not show.
struct Structor {
    std::vector<CallPlan::Hidden> behind_this, last;
    bool returns_this = false;
};

Result<CallPlan> plan_call(Records& records, const FunctionType& type, const Record* self, const Structor& structor,
                           const std::vector<QualType>& variadic_args) {
    const Abi& abi = records.abi();
    if (!may_answer(abi, Question::Calls)) return unverified(abi.target, Question::Calls);
    const AbiFacts& f = abi.facts;
    if (!variadic_args.empty() && !type.variadic) return invalid("variadic arguments for a function without `...`");
    Result<Rules> rules = rules_for(f, type.conv);
    if (!rules) return rules.error();
    if (type.variadic && rules->vectorcall) return unsupported("a variadic function cannot be __vectorcall");
    Result<Shape> result = classify(records, *rules, type.result, Use::Result, self != nullptr);
    if (!result) return result.error();
    if (structor.returns_this) result = address_shape(f);
    if (f.sysv_x87_results_moved && rules->document == CallRules::SysV64 && !result->pieces.empty() &&
        result->pieces[0].reg_class == RegClass::X87)
        return unsupported("this compiler returns a long double from a sysv_abi function through a hidden slot on Windows");

    CallPlan plan;
    plan.returns_this = structor.returns_this;
    Assigner args(f, rules->int_regs, rules->float_regs, *rules);
    const bool slot = result->how == Shape::Stack || result->how == Shape::Address;
    const auto hide = [&](CallPlan::Hidden what) {
        if (what != CallPlan::ReturnSlot) args.next_written();
        Shape s = address_shape(f);
        if (what == CallPlan::MostDerived || what == CallPlan::DeletingFlags) s.size = s.align = s.pieces[0].size = 4;
        CallPlan::HiddenArg h = {what, args.place(s).parts[0]};
        plan.hidden.push_back(h);
    };
    // Itanium 3.1.3.1 makes the return slot the very first argument. Microsoft puts `this` before it for a class or a vector,
    // but not for a member pointer, nor Clang for its _Complex (seen in MSVC 19.43 and 19.50 and Clang 20).
    const TypeKind returned = type.result.type->kind;
    const bool this_first =
        f.cxx_abi == CxxAbi::Microsoft && (returned == TypeKind::Record || returned == TypeKind::Vector);
    if (self && this_first) hide(CallPlan::This);
    if (slot && rules->slot_reg < 0) {
        hide(CallPlan::ReturnSlot);
    } else if (slot) {
        CallPlan::HiddenArg h = {CallPlan::ReturnSlot, Part()};
        h.part.reg = static_cast<unsigned>(rules->slot_reg);
        h.part.size = f.pointer_size;
        plan.hidden.push_back(h);
    }
    if (self && !this_first) hide(CallPlan::This);
    for (CallPlan::Hidden what : structor.behind_this) hide(what);

    struct Last {
        size_t arg, position;
        Shape shape;
    };
    std::vector<Last> last;
    const auto settle = [&] {
        for (const Last& l : last) plan.args[l.arg] = args.place_last(l.shape, l.position);
        last.clear();
    };
    const bool unnamed_only = type.params.empty() && !self;
    for (size_t i = 0; i < type.params.size() + variadic_args.size(); ++i) {
        const bool extra = i >= type.params.size();
        args.next_written();
        Result<Shape> s = classify(records, *rules, extra ? variadic_args[i - type.params.size()] : type.params[i],
                                   extra ? Use::Variadic : Use::Param, self != nullptr);
        if (!s) return s.error();
        // GCC's va_start believes that a named class without data is on the stack above 16 bytes, and only then.
        if (type.variadic && !extra && rules->document == CallRules::SysV64 && !has_data(*type.params[i].type) &&
            (s->size > f.empty_args_on_stack_above) != (s->size > 16))
            return unsupported("this compiler's va_start miscounts a named class without data of this size");
        const bool twice = type.variadic && rules->variadic_floats_twice &&
                           (extra ? !(unnamed_only && f.win64_unnamed_floats_once) : f.win64_named_floats_twice);
        if (s->placed_last && args.is_late() && !f.vectorcall_keeps_late_slots) {
            settle(); // no argument after this one can take a vector register away from those before it
            plan.args.push_back(args.place_late(*s));
            continue;
        }
        if (s->placed_last) last.push_back(Last{i, args.reserve(), *s});
        plan.args.push_back(s->placed_last ? ArgPlan() : args.place(*s, extra, twice));
        if (type.variadic && !extra && args.padded_above_16() && f.va_start_misses_padding)
            return unsupported("this compiler's va_start forgets the room before a named class aligned to more than 16 bytes");
        if (type.variadic && !extra && rules->document == CallRules::SysV64 && s->never_on_stack &&
            plan.args.back().mode == ArgPlan::Ignore)
            return unsupported("this compiler's va_start miscounts a named class without data when the registers are full");
    }
    if (type.variadic && rules->document == CallRules::Win64 && f.win64_empty_args_skip_stack) {
        bool empty = false, stack = false;
        for (size_t i = 0; i < type.params.size(); ++i)
            for (const Part& p : plan.args[i].parts) {
                if (p.place == Part::Stack) stack = true;
                else if (!has_data(*type.params[i].type)) empty = true;
            }
        if (empty && !stack) return unsupported("this compiler's va_start miscounts a named class without data in a register");
    }
    for (CallPlan::Hidden what : structor.last) hide(what);
    settle();

    if (args.declined()) return unsupported(args.declined());

    Assigner results(f, rules->int_results, rules->float_results, *rules);
    if (!slot) {
        plan.result = results.place(*result);
    } else {
        if (rules->slot_comes_back) plan.result = results.place(address_shape(f));
        plan.result.mode = ArgPlan::Pointer;
        plan.result.temporary_align = result->align;
        plan.result.temporary_size = result->size;
    }
    plan.stack_align = args.stack_align();
    plan.stack_used = args.stack_used();
    plan.stack_size = round_up(plan.stack_used, plan.stack_align);
    plan.set_vector_count = type.variadic && rules->counts_vectors;
    return plan;
}
} // namespace

Result<CallPlan> call_plan(const Session& session, const FunctionType& type, const Record* self,
                           const std::vector<QualType>& variadic_args) {
    return plan_call(session.records(), type, self, Structor(), variadic_args);
}

Result<CallPlan> call_plan(const Session& session, const Function& function, StructorVariant variant,
                           const std::vector<QualType>& variadic_args) {
    const Abi& abi = session.abi();
    if (!function.type) return invalid("the function has no type");
    const bool constructor = function.kind == FunctionKind::Constructor, destructor = function.kind == FunctionKind::Destructor;
    const bool has_this = constructor || destructor || function.kind == FunctionKind::Method || function.kind == FunctionKind::Conversion;
    const Record* const self = has_this && function.scope ? function.scope->record : nullptr;
    if (has_this && !self) return invalid("a member function without its class");
    Structor structor;
    if (!constructor && !destructor) return plan_call(session.records(), *function.type, self, structor, variadic_args);

    if (!may_answer(abi, Question::Lifetime)) return unverified(abi.target, Question::Lifetime);
    if (!self->complete) return invalid("'" + self->name + "' is not complete");
    if (function.type->conv != CallConv::Default) return unsupported("constructors and destructors with a calling convention of their own");
    const bool microsoft = abi.facts.cxx_abi == CxxAbi::Microsoft, virtual_bases = has_virtual_bases(*self);
    const bool deletes = variant == StructorVariant::Deleting || variant == StructorVariant::VectorDeleting;
    if (constructor && deletes) return invalid("a constructor has no deleting variant");
    if (!microsoft && variant == StructorVariant::VectorDeleting) return invalid("only the Microsoft ABI has a destructor that deletes arrays");
    if (!microsoft && deletes && !has_virtual_dtor(*self)) return invalid("only a virtual destructor has a deleting variant");
    if (!microsoft) {
        if (variant == StructorVariant::Base && virtual_bases) structor.behind_this.push_back(CallPlan::Vtt);
        structor.returns_this = abi.facts.structors_return_this && !deletes;
    } else if (constructor) {
        // Behind the other arguments, unless nobody but the caller knows how many those are.
        if (virtual_bases) (function.type->variadic ? structor.behind_this : structor.last).push_back(CallPlan::MostDerived);
        structor.returns_this = true;
    } else if (deletes) {
        structor.behind_this.push_back(CallPlan::DeletingFlags);
        structor.returns_this = true;
    }
    return plan_call(session.records(), *function.type, self, structor, variadic_args);
}

} // namespace linkrule
