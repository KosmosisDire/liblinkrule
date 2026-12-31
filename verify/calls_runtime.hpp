// The fixed part of every program that calls by a plan, as text. It follows the tables that call_plan() filled, and
// nothing else: it reads and writes only the places a plan names, and everything else holds garbage.
#pragma once
#include <string>

#include "linkrule/abi.hpp"

namespace verify {

// The rows of the tables below, written in calls.cpp: every part of a plan, how many there are, and one value.
std::string part_rows(const linkrule::CallPlan& plan, unsigned& count);
std::string value_row(const linkrule::ArgPlan& a, size_t size, const std::string& bytes, const std::string& mask, linkrule::QualType t);

const char* const kCallsRuntime = R"LR(
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("no-strict-aliasing") // GCC 7 to 16 at -O2: va_arg gives a class of vectors wrong bytes
#endif
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#ifdef _MSC_VER
#include <malloc.h>
#define LR_NOINLINE __declspec(noinline)
#define LR_ALLOCA _alloca
#else
#define LR_NOINLINE __attribute__((noinline))
#define LR_ALLOCA __builtin_alloca
#endif
#if defined(__GNUC__) && !defined(__clang__)
#define LR_CALLEE __attribute__((no_icf)) // GCC 8 and 9 at -O2 crash when they merge two that differ in their convention
#else
#define LR_CALLEE
#endif
typedef unsigned char LrByte;
struct LrOther;
typedef unsigned long long LrWord;
enum { LR_CALL = 249, LR_VTT, LR_MOST_DERIVED, LR_FLAGS, LR_THIS = 253, LR_SLOT = 254, LR_RESULT = 255 };   // LrPart::arg of what is not an argument
enum { LR_INT, LR_FLOAT, LR_X87, LR_STACK };              // LrPart::place
enum { LR_IGNORE, LR_DIRECT, LR_POINTER };                // LrValue::mode
struct LrPart {
    LrByte arg, place, reg, extend_to, is_signed;
    unsigned stack_offset, value_offset, size;
};
struct LrValue {
    LrByte mode, callee_destroys;
    unsigned size, align;
    const LrByte* bytes;
    const LrByte* mask; // the bits that mean something: padding may change on the way
    const char* destroys; // the class whose destructor is written by hand and reports to lr_destroyed, or null
};
struct LrCase {
    const char* name;
    const LrPart* parts;
    unsigned part_count;
    const LrValue* values; // the arguments, then the result
    unsigned arg_count;
    unsigned stack_size, stack_used, stack_align, callee_pops, vector_count;
    void (*caller)();
    void* callee; // null: only the caller's side is checked
    // The same for a member function, whose address takes a call. The table stays constant with it: Clang up to 14 needs
    // gigabytes to optimize a function that fills in thousands of rows.
    void* (*method)();
    unsigned named; // how many arguments are not for `...`
    bool returns_this;
    bool may_lose_result; // the compiler can forget to put it into the register, see calls.cpp
#ifdef LR_LLVM
    void* llvm;            // a function of this type in LLVM IR, see llvm.cpp
    void (*give)(void*);   // calls the function it gets, from LLVM IR
    void (*both)();        // the same with `llvm`, in sight of the optimizer
    unsigned slot_align;   // of its sret, which LLVM relies on
    LrWord widened;        // a bit for each argument that it stores extended, too
    bool widens_result;
#endif
};

static const LrCase* lr_case;
static const char* lr_side;
static unsigned lr_calls, lr_seen;
// Read again for every call: a compiler that sees which function it is uses that declaration instead of the cast's type.
static void* volatile lr_target = reinterpret_cast<void*>(&lr_capture);
static void* lr_object; // what `this` must be
static LrWord lr_hidden[3];  // the values of LR_VTT, LR_MOST_DERIVED and LR_FLAGS
static void (*lr_instead)(LrFrame*); // gets the frame of a captured call instead of lr_on_capture

// Every run of a destructor since the call began, and where each argument passed by address was.
static struct { const void* at; const char* type; } lr_ends[256];
static unsigned lr_end_count;
static void* lr_temporaries[64];
static LR_NOINLINE void lr_destroyed(const void* at, const char* type) {
    if (lr_end_count < 256) {
        lr_ends[lr_end_count].at = at;
        lr_ends[lr_end_count].type = type;
    }
    ++lr_end_count;
}

// What was looked at, by LrPart::arg: 1, and 2 where it was wrong. LR_CALL is the call as such: how often, the stack, what is popped.
// Each is one comparison, in however many ways it is looked at; lr_settle counts them. Calls::comparisons() has to know how many.
static LrByte lr_state_now[256];
static LrByte* lr_state = lr_state_now;
static void lr_saw(int arg) { lr_state[arg] |= 1; }
static void lr_settle(LrByte* state) {
    for (int arg = 0; arg < 256; ++arg) {
        if (state[arg] & 1) lr_look(!(state[arg] & 2));
        state[arg] = 0;
    }
}
#define LR_WRONG(part, is) ((is) || LR_OFF(part)) // see prelude()

static int lr_told;
static void lr_fail(int arg, const char* what, LrWord library, LrWord compiler) {
    lr_state[arg] |= 3;
    if (++lr_told > 20) return;
    const char* name = arg == LR_THIS ? "this" : arg == LR_SLOT ? "return slot" : arg == LR_RESULT ? "result" : arg == LR_VTT ? "VTT" : arg == LR_MOST_DERIVED ? "most derived" : arg == LR_FLAGS ? "flags" : arg == LR_CALL ? "call" : "argument";
    printf("MISMATCH %s, %s: %s", lr_case->name, lr_side, name);
    if (arg < LR_CALL) printf(" %d", arg);
    printf(" %s: the library says %llx, the compiler says %llx\n", what, library, compiler);
}
static const LrValue& lr_value(int arg) { return lr_case->values[arg == LR_RESULT ? lr_case->arg_count : arg]; }

static LR_NOINLINE void lr_compare(int arg, const char* what, const LrByte* got, unsigned from, unsigned size) {
    const LrValue& v = lr_value(arg);
    int meant = 0;
    for (unsigned i = from; i < from + size; ++i) meant += v.mask[i] != 0;
    const int wrong = lr_pick(LR_ALONE == LR_value_byte, meant);
    int nth = 0;
    for (unsigned i = from; i < from + size; ++i) {
        if (!v.mask[i]) continue;
        lr_saw(arg);
        if ((got[i - from] ^ (LR_SHIFT || nth++ == wrong ? 255 : 0) ^ v.bytes[i]) & v.mask[i]) return lr_fail(arg, what, v.bytes[i], got[i - from]);
    }
    lr_unseen(wrong);
}
// For what a callee in C++ returned: whether it is wrong and one that this compiler loses. Then it is not compared.
static bool lr_is_lost(const LrByte* got, unsigned from, unsigned size) {
    const LrValue& v = lr_value(LR_RESULT);
    unsigned i = from;
    while (i < from + size && !((got[i - from] ^ v.bytes[i]) & v.mask[i])) ++i;
    if (!lr_case->may_lose_result || i == from + size) return false;
    lr_state[LR_RESULT] = 0; // the parts before it
    lr_leave("miscompiled", "cl loses the result of a __vectorcall function", 1);
    return true;
}

// The compiled side, `callee` or caller, must destroy exactly the parameters the plan leaves to it.
static const void* lr_result_slot; // before C++17 MSVC moves the result out of a temporary, which it then destroys
// Whether it lies in the temporary of an argument that travels by address.
static bool lr_in_temporary(const void* at) {
    for (unsigned i = 0; i < lr_case->arg_count; ++i) {
        const LrValue& v = lr_case->values[i];
        const LrByte* const from = static_cast<const LrByte*>(lr_temporaries[i]);
        if (v.mode == LR_POINTER && from && at >= from && at < from + v.size) return true;
    }
    return false;
}

// How many arguments share the temporary of this one: objects of size 0 may all be at one address, and their ends look the same.
static unsigned lr_sharing_temporary(unsigned arg) {
    const LrValue& v = lr_case->values[arg];
    if (v.size) return 1;
    unsigned n = 0;
    for (unsigned i = 0; i < lr_case->arg_count; ++i) {
        const LrValue& other = lr_case->values[i];
        n += other.mode == LR_POINTER && other.destroys && !strcmp(other.destroys, v.destroys) && lr_temporaries[i] == lr_temporaries[arg];
    }
    return n;
}

static void lr_check_destroyed(bool callee) {
    for (unsigned i = 0; i < lr_case->arg_count; ++i) {
        const LrValue& v = lr_case->values[i];
        if (!v.destroys) continue;
        lr_saw(i);
        const bool by_address = v.mode == LR_POINTER;
        unsigned times = 0;
        for (unsigned e = 0; e < lr_end_count && e < 256; ++e)
            if (!strcmp(lr_ends[e].type, v.destroys) &&
                (by_address ? lr_ends[e].at == lr_temporaries[i]
                            : lr_ends[e].at != lr_result_slot && !lr_in_temporary(lr_ends[e].at))) ++times;
        const unsigned expected = callee == (v.callee_destroys != 0) ? by_address ? lr_sharing_temporary(i) : 1 : 0;
        if (LR_WRONG(destroyed, by_address || !expected ? times != expected : times == 0)) lr_fail(i, "times destroyed", expected, times);
    }
}

static LrByte* lr_place(LrFrame* f, LrByte* stack, const LrPart& p) {
    switch (p.place) {
    case LR_INT: return reinterpret_cast<LrByte*>(&f->gpr[p.reg]);
    case LR_FLOAT: return f->vec[p.reg];
    case LR_X87: return f->x87[p.reg];
    default: return stack + p.stack_offset;
    }
}
static LrByte lr_sign(const LrPart& p, const LrByte* place) { return p.is_signed && (place[p.size - 1] & 128) ? 255 : 0; }

static void lr_store(LrByte* place, const LrPart& p, const LrByte* value) {
    memcpy(place, value + p.value_offset, p.size);
    for (unsigned i = p.size; i < p.extend_to; ++i) place[i] = lr_sign(p, place);
}
static void lr_check(const LrByte* place, const LrPart& p) {
    lr_compare(p.arg, "value", place, p.value_offset, p.size);
    const int wrong = lr_pick(LR_ALONE == LR_extension, p.extend_to - p.size);
    for (unsigned i = p.size; i < p.extend_to; ++i)
        if (LR_WRONG(whole, place[i] != lr_sign(p, place) || static_cast<int>(i - p.size) == wrong)) return lr_fail(p.arg, "extension", lr_sign(p, place), place[i]);
    lr_unseen(wrong);
}
static LrWord lr_word(const LrByte* place) {
    LrWord w;
    memcpy(&w, place, 8);
    return w;
}
static void lr_garbage(LrFrame* f) {
    for (int i = 0; i < 32; ++i) {
        f->gpr[i] = 0xa5a5a5a5a5a5a500ull + i;
        memset(f->vec[i], 0xa0 + i, 16);
    }
    f->x87_count = 0;
}

// What a caller made: the temporary of an argument, and the memory for the result, which gets its value. `sp`: of the caller.
static void lr_see_temporary(int arg, LrWord address, LrWord sp) {
    // Not an address at all: say so instead of crashing. Everything here lives on this thread's stack.
    const LrWord away = address > sp ? address - sp : sp - address;
    if (away > 1 << 20) return lr_fail(arg, "address of the temporary, near", sp, address);
    lr_temporaries[arg] = reinterpret_cast<void*>(address);
    lr_saw(arg);
    const unsigned align = lr_value(arg).align > 16 ? 16 : lr_value(arg).align; // see ArgPlan
    if (LR_WRONG(aligned, address % align)) lr_fail(arg, "alignment", align, address);
    lr_compare(arg, "value", reinterpret_cast<LrByte*>(address), 0, lr_value(arg).size);
}
static bool lr_fill_slot(LrWord slot, LrWord sp) {
    const LrValue& result = lr_value(LR_RESULT);
    lr_result_slot = reinterpret_cast<const void*>(slot);
    const LrWord away = slot > sp ? slot - sp : sp - slot;
    if (away > 1 << 20) return lr_fail(LR_SLOT, "address, near", sp, slot), false;
#ifdef LR_LLVM
    const unsigned align = lr_case->slot_align;
#elif defined(__GNUC__) && !defined(__clang__)
    const unsigned align = result.align > 16 ? 16 : result.align; // see ArgPlan
#else
    const unsigned align = result.align;
#endif
    lr_saw(LR_SLOT);
    if (LR_WRONG(aligned, slot % align)) lr_fail(LR_SLOT, "alignment", align, slot);
    memcpy(reinterpret_cast<void*>(slot), result.bytes, result.size);
    return true;
}

static LR_NOINLINE void lr_this(const volatile void* at) {
    lr_saw(LR_THIS);
    if (LR_WRONG(whole, at != lr_object)) lr_fail(LR_THIS, "address", reinterpret_cast<LrWord>(lr_object), reinterpret_cast<LrWord>(at));
}
static void lr_check_hidden(const LrPart& p, const void* got) {
    lr_saw(p.arg);
    LrWord said = 0;
    memcpy(&said, got, p.size);
    if (LR_WRONG(whole, memcmp(got, &lr_hidden[p.arg - LR_VTT], p.size))) lr_fail(p.arg, "value", lr_hidden[p.arg - LR_VTT], said);
}

// A real caller is calling. Find its arguments where the plan says, then answer as the plan says.
extern "C" LR_STUB void lr_on_capture(LrFrame* f) {
    if (lr_instead) return lr_instead(f);
    ++lr_calls;
    const LrCase& c = *lr_case;
    LrByte* const stack = reinterpret_cast<LrByte*>(f->sp);
    LrWord slot = 0, vectors = 0;
    lr_saw(LR_CALL);
    if (LR_WRONG(stack_aligned, f->sp % c.stack_align)) lr_fail(LR_CALL, "stack alignment", c.stack_align, f->sp);
    for (unsigned i = 0; i < c.part_count; ++i) {
        const LrPart& p = c.parts[i];
        const LrByte* place = lr_place(f, stack, p);
        if (p.place == LR_FLOAT && p.arg < LR_VTT) ++vectors;
        if (p.arg == LR_SLOT) slot = lr_word(place);
        else if (p.arg == LR_THIS) lr_this(reinterpret_cast<const void*>(lr_word(place)));
        else if (p.arg >= LR_VTT && p.arg < LR_THIS) lr_check_hidden(p, place);
        else if (p.arg < LR_VTT && lr_value(p.arg).mode == LR_POINTER) {
            lr_see_temporary(p.arg, lr_word(place), f->sp);
        } else if (p.arg < LR_VTT) lr_check(place, p);
    }
    memset(stack, 0xc5, c.stack_used); // what belongs to a callee, which may write to all of it
    // The caller's own stack: nothing here may change it, except for the result.
    LrByte before[1024];
    memcpy(before, stack, sizeof before);
    lr_end_count = 0;
    if (c.vector_count && LR_WRONG(vectors_in_al, (f->gpr[0] & 255) < vectors || (f->gpr[0] & 255) > 8))
        lr_fail(LR_CALL, "vector count in al", vectors, f->gpr[0] & 255);

    const LrValue& result = lr_value(LR_RESULT);
    lr_result_slot = nullptr;
    lr_garbage(f);
    if (result.mode == LR_POINTER && !lr_fill_slot(slot, f->sp)) return;
    for (unsigned i = 0; i < c.part_count; ++i) {
        const LrPart& p = c.parts[i];
        if (p.arg != LR_RESULT) continue;
        if (p.place == LR_X87) ++f->x87_count;
        if (result.mode == LR_POINTER) memcpy(lr_place(f, stack, p), &slot, 8);
        else lr_store(lr_place(f, stack, p), p, result.bytes);
    }
    for (size_t i = 0; i < sizeof before; ++i) {
        const LrWord at = f->sp + i;
        if (stack[i] != before[i] && !(result.mode == LR_POINTER && at >= slot && at < slot + result.size))
            return lr_fail(LR_CALL, "this check wrote to the caller's stack at", 0, i);
    }
}

static_assert(sizeof(LrFrame) <= 832, "lr_capture reserves this much");
)LR" R"LR(// Room for one value, aligned as much as the plan asks for and not more. Moves `next` behind it.
static LrByte* lr_temporary(LrByte*& next, const LrValue& v) {
    const LrWord twice = 2 * static_cast<LrWord>(v.align);
    LrByte* p = reinterpret_cast<LrByte*>((reinterpret_cast<LrWord>(next) + twice - 1) / twice * twice + v.align);
    next = p + v.size;
    return p;
}

// Call a real function by the plan alone. What came back is in lr_back.
static struct { LrFrame frame; LrByte *area, *slot; } lr_back;
struct alignas(64) LrRoom { LrByte bytes[1 << 16]; }; // for temporaries and the result: on the stack, where lr_see_temporary expects them
static void lr_send(void* function, LrRoom& room) {
    lr_result_slot = nullptr;
    const LrCase& c = *lr_case;
    alignas(64) static LrByte area[1 << 14];
    struct {
        LrByte below[64];
        LrFrame frame;
        LrByte above[64];
    } guarded;
    memset(&guarded, 0xc5, sizeof guarded);
    LrFrame& f = guarded.frame;
    lr_garbage(&f);
    // lr_invoke puts the area right below a multiple of 256: an odd multiple of the alignment gives it that and no more.
    const size_t twice = 2 * c.stack_align;
    const size_t area_size = (c.stack_size + 64 + twice - 1) / twice * twice + c.stack_align;
    if (area_size > sizeof area) return lr_fail(LR_CALL, "argument area too large for this test", 0, area_size);
    memset(area, 0xa5, c.stack_used);
    memset(area + c.stack_used, 0xc5, area_size - c.stack_used); // not ours: the callee must leave it alone
    memset(room.bytes, 0xa5, sizeof room.bytes);
    LrByte* next = room.bytes;
    const LrValue& result = lr_value(LR_RESULT);
    LrValue room_for_result = result;
#ifdef LR_LLVM
    if (result.align > 16) room_for_result.align = 16; // all that some callers give, see ArgPlan
#endif
    LrByte* const slot = result.mode == LR_POINTER ? lr_temporary(next, room_for_result) : nullptr;
    LrWord vectors = 0;
    int last = -1;
    LrByte* address = nullptr;
    for (unsigned i = 0; i < c.part_count; ++i) {
        const LrPart& p = c.parts[i];
        LrByte* place = lr_place(&f, area, p);
        if (p.place == LR_FLOAT && p.arg < LR_VTT) ++vectors;
        if (p.arg == LR_RESULT) {
            if (p.place == LR_X87) ++f.x87_count;
        } else if (p.arg == LR_SLOT) memcpy(place, &slot, 8);
        else if (p.arg == LR_THIS) memcpy(place, &lr_object, 8);
        else if (p.arg >= LR_VTT) memcpy(place, &lr_hidden[p.arg - LR_VTT], p.size);
        else if (lr_value(p.arg).mode == LR_POINTER) {
            if (last != p.arg) {
                address = lr_temporary(next, lr_value(p.arg));
                lr_temporaries[p.arg] = address;
                memcpy(address, lr_value(p.arg).bytes, lr_value(p.arg).size);
            }
            last = p.arg;
            memcpy(place, &address, 8);
        } else lr_store(place, p, lr_value(p.arg).bytes);
    }
    if (c.vector_count) f.gpr[0] = f.gpr[0] & ~255ull | vectors;
    lr_seen = lr_end_count = 0;
    lr_invoke(&f, function, area, area_size);
    for (int i = 0; i < 64; ++i)
        if (guarded.below[i] != 0xc5 || guarded.above[i] != 0xc5) return lr_fail(LR_CALL, "this check wrote around its frame at", 0, i);
    lr_saw(LR_CALL);
    if (LR_WRONG(bytes_popped, f.sp != c.callee_pops)) lr_fail(LR_CALL, "bytes popped by the callee", c.callee_pops, f.sp);
    for (size_t i = c.stack_used; i < area_size; ++i)
        if (LR_WRONG(area_size, area[i] != 0xc5)) {
            lr_fail(LR_CALL, "size of the argument area", c.stack_used, i);
            break;
        }
    lr_back.frame = f;
    lr_back.area = area;
    lr_back.slot = slot;
}
static void lr_drive(void* callee, bool in_cxx = true) {
    const LrCase& c = *lr_case;
    LrRoom room;
    lr_send(callee, room);
    LrFrame& f = lr_back.frame;
    LrByte *const area = lr_back.area, *const slot = lr_back.slot;
    const LrValue& result = lr_value(LR_RESULT);
    if (LR_WRONG(arguments_seen, lr_seen != c.arg_count)) lr_fail(LR_CALL, "arguments seen by the callee", c.arg_count, lr_seen);
    if (in_cxx) lr_check_destroyed(true);
    if (result.mode == LR_POINTER) lr_compare(LR_RESULT, "value", slot, 0, result.size);
    for (unsigned i = 0; i < c.part_count; ++i) {
        const LrPart& p = c.parts[i];
        if (p.arg != LR_RESULT) continue;
        const LrByte* place = lr_place(&f, area, p);
        if (in_cxx && lr_is_lost(place, p.value_offset, p.size)) break;
        if (result.mode != LR_POINTER) lr_check(place, p);
        else if (lr_saw(LR_SLOT), LR_WRONG(whole, lr_word(place) != reinterpret_cast<LrWord>(slot)))
            lr_fail(LR_SLOT, "address in the result register", reinterpret_cast<LrWord>(slot), lr_word(place));
    }
}

static void lr_crashed(int) {
    printf("CRASH in %s, %s\n", lr_case->name, lr_side);
    _Exit(3);
}
// From two depths of the stack, 16 bytes apart, as every round adds its own: what a compiler does not align to 32 is so by
// chance in one of them only.
static LR_NOINLINE void lr_call_from(const char* side) {
    lr_side = side;
    for (volatile unsigned deeper = 0; deeper < 2; deeper = deeper + 1) {
        volatile char* const room = static_cast<char*>(LR_ALLOCA(16));
        room[0] = 0;
        lr_calls = 0;
        lr_case->caller();
        lr_saw(LR_CALL);
        if (LR_WRONG(calls_made, lr_calls != 1)) lr_fail(LR_CALL, "number of calls", 1, lr_calls);
        lr_settle(lr_state);
    }
}
)LR" R"LR(#ifdef LR_LLVM
// What the functions in LLVM IR read and write: the value of each argument with 64 bytes for it, or where it is; of integers
// also what they get when they extend it. Behind the arguments comes the result, or the slot for it, and then `this`. Those that
// are called and those that call have their own, or a value that got lost would still be there. Then the VTT, the int for the most
// derived class and the flags, as in lr_hidden, and the address that a constructor or destructor returns.
enum { LR_LLVM_RESULT = 64, LR_LLVM_THIS = 65, LR_LLVM_VTT = 66, LR_LLVM_RETURNED = 69 };
extern "C" {
LrByte lr_taken_room[65][64], lr_given_room[65][64];
void *lr_taken_at[70], *lr_given_at[70];
LrWord lr_wides[65];
void lr_taken();
}
static const LrPart* lr_part_of(int arg) {
    for (unsigned i = 0; i < lr_case->part_count; ++i)
        if (lr_case->parts[i].arg == arg) return &lr_case->parts[i];
    return nullptr;
}
static void lr_put(LrByte* room, const LrValue& v) {
    memset(room, 0x5a, 64);
    memcpy(room, v.bytes, v.size < 64 ? v.size : 64);
}
static void lr_forget() {
    memset(lr_taken_room, 0xa5, sizeof lr_taken_room);
    memset(lr_given_room, 0xa5, sizeof lr_given_room);
    memset(lr_taken_at, 0, sizeof lr_taken_at);
    memset(lr_given_at, 0, sizeof lr_given_at);
    memset(lr_wides, 0xa5, sizeof lr_wides);
    lr_calls = 0;
}
static void lr_check_wide(int arg, int at) {
    const LrPart* const p = lr_part_of(arg);
    if (!p || p->value_offset || p->size > 8 || p->size != lr_value(arg).size) return;
    if (arg == LR_RESULT ? !lr_case->widens_result : !(lr_case->widened >> arg & 1)) return;
    const LrByte* const bytes = lr_value(arg).bytes;
    for (unsigned i = 0; i < p->size; ++i)
        if (lr_value(arg).mask[i] != 255) return; // a class with padding
    LrWord expected = p->is_signed && (bytes[p->size - 1] & 128) ? ~0ull : 0;
    memcpy(&expected, bytes, p->size);
    if (LR_WRONG(whole, lr_wides[at] != expected) || LR_ALONE == (arg == LR_RESULT ? LR_widened_result : LR_widened_argument)) lr_fail(arg, "widened value", expected, lr_wides[at]);
}

// A function in LLVM IR was called and has stored what it got.
void lr_taken() {
    ++lr_calls;
    const LrCase& c = *lr_case;
    volatile LrByte here = 0;
    const LrWord near_sp = reinterpret_cast<LrWord>(&here);
    lr_seen = c.arg_count; // those for `...` stay unread
    lr_end_count = 0;
    lr_result_slot = nullptr;
    for (unsigned i = 0; i < c.named; ++i) {
        const LrValue& v = lr_value(i);
        void* const address = lr_taken_at[i];
        if (v.mode == LR_POINTER) lr_see_temporary(i, reinterpret_cast<LrWord>(address), near_sp);
        if (v.mode != LR_DIRECT) continue;
        lr_compare(i, "value", address ? static_cast<const LrByte*>(address) : lr_taken_room[i], 0, v.size);
        lr_check_wide(i, i);
    }
    for (unsigned i = 0; i < c.part_count; ++i) {
        const LrPart& p = c.parts[i];
        if (p.arg == LR_THIS) lr_this(lr_taken_at[LR_LLVM_THIS]);
        else if (p.arg >= LR_VTT && p.arg < LR_THIS) lr_check_hidden(p, &lr_taken_at[LR_LLVM_VTT + p.arg - LR_VTT]);
    }
    const LrValue& result = lr_value(LR_RESULT);
    if (result.mode == LR_POINTER) lr_fill_slot(reinterpret_cast<LrWord>(lr_taken_at[LR_LLVM_RESULT]), near_sp);
    if (c.returns_this) memcpy(&lr_taken_at[LR_LLVM_RETURNED], result.bytes, 8);
    else if (result.mode == LR_DIRECT) lr_put(lr_taken_room[LR_LLVM_RESULT], result);
}

enum LrTo { LR_TO_CXX, LR_TO_CAPTURE, LR_TO_LLVM };
static void lr_give(LrTo to) {
    const LrCase& c = *lr_case;
    alignas(64) LrByte room[1 << 16];
    LrByte* next = room;
    lr_forget();
    for (unsigned i = 0; i < c.arg_count; ++i) {
        LrValue v = lr_value(i);
        if (v.mode == LR_DIRECT) lr_put(lr_given_room[i], v);
        if (v.mode == LR_DIRECT) v.align = 64; // in case it goes by byval
        if (v.mode == LR_IGNORE) continue;
        lr_given_at[i] = lr_temporary(next, v);
        if (v.mode == LR_POINTER) lr_temporaries[i] = lr_given_at[i];
        memcpy(lr_given_at[i], v.bytes, v.size);
    }
    const LrValue& result = lr_value(LR_RESULT);
    LrByte* const slot = result.mode == LR_POINTER ? lr_temporary(next, result) : nullptr;
    lr_given_at[LR_LLVM_RESULT] = slot;
    lr_given_at[LR_LLVM_THIS] = lr_object;
    memcpy(&lr_given_at[LR_LLVM_VTT], lr_hidden, sizeof lr_hidden);
    lr_result_slot = nullptr;
    lr_seen = lr_end_count = 0;
    if (to == LR_TO_LLVM) c.both();
    else c.give(to == LR_TO_CAPTURE ? reinterpret_cast<void*>(&lr_capture) : c.method ? c.method() : c.callee);
    lr_saw(LR_CALL);
    if (to == LR_TO_CXX) {
        if (LR_WRONG(arguments_seen, lr_seen != c.arg_count)) lr_fail(LR_CALL, "arguments seen by the callee", c.arg_count, lr_seen);
        lr_check_destroyed(true);
    } else if (LR_WRONG(calls_made, lr_calls != 1)) lr_fail(LR_CALL, "number of calls", 1, lr_calls);
    if (c.returns_this) lr_compare(LR_RESULT, "address", reinterpret_cast<LrByte*>(&lr_given_at[LR_LLVM_RETURNED]), 0, 8);
    else if (to != LR_TO_CXX || !lr_is_lost(lr_given_room[LR_LLVM_RESULT], 0, result.size)) {
        if (result.mode != LR_IGNORE) lr_compare(LR_RESULT, "value", slot ? slot : lr_given_room[LR_LLVM_RESULT], 0, result.size);
        if (result.mode == LR_DIRECT) lr_check_wide(LR_RESULT, LR_LLVM_RESULT);
    }
    lr_settle(lr_state);
}
#endif
static void lr_try(const LrCase& c) {
    lr_case = &c;
#ifdef LR_LLVM
    lr_forget();
    lr_target = c.llvm;
    // A constructor or destructor has no C++ here: the lifetime check has it on both sides of the same plans.
    lr_hidden[0] = 0x123456789abcdef0ull;
    lr_hidden[LR_MOST_DERIVED - LR_VTT] = 0x5a5a5a5a00000001ull;
    lr_hidden[LR_FLAGS - LR_VTT] = 0x5a5a5a5a00000005ull;
    if (c.caller) lr_call_from("C++ calls LLVM");
    lr_object = &lr_case;
    lr_forget();
    lr_side = "LLVM is called";
    lr_drive(c.llvm, false);
    lr_settle(lr_state);
    lr_side = "LLVM calls";
    lr_give(LR_TO_CAPTURE);
    lr_side = "LLVM calls C++";
    if (c.callee || c.method) lr_give(LR_TO_CXX);
    lr_side = "LLVM calls LLVM";
    lr_give(LR_TO_LLVM);
#else
    lr_call_from("C++ calls");
    lr_side = "C++ is called";
    lr_object = &lr_case;
    if (c.callee || c.method) lr_drive(c.method ? c.method() : c.callee);
    lr_settle(lr_state);
#endif
}

// What the generated callers and callees use. An integer smaller than a register comes from, and is widened to, a full
// register in the very function that passes or receives it: that shows who may rely on the bits above it.
// Without <type_traits>: Microsoft's refuses every Clang but the newest.
template <class T> struct LrInteger { enum { value = 0 }; };
#define LR_INTEGER(T) template <> struct LrInteger<T> { enum { value = 1 }; };
LR_INTEGER(bool) LR_INTEGER(char) LR_INTEGER(signed char) LR_INTEGER(unsigned char) LR_INTEGER(wchar_t)
LR_INTEGER(char16_t) LR_INTEGER(char32_t) LR_INTEGER(short) LR_INTEGER(unsigned short) LR_INTEGER(int)
LR_INTEGER(unsigned) LR_INTEGER(long) LR_INTEGER(unsigned long) LR_INTEGER(long long) LR_INTEGER(unsigned long long)
#ifdef __cpp_char8_t
LR_INTEGER(char8_t)
#endif
template <class T, bool = (LrInteger<T>::value || __is_enum(T)) && sizeof(T) <= 8> struct LrIo {
    static T load(const LrByte* bytes) {
        T v;
        memcpy(&v, bytes, sizeof v);
        return v;
    }
    static long long widen(const T&) { return 0; }
    static long long widened(const LrByte*) { return 0; }
};
static inline LrWord lr_register(const LrByte* bytes, size_t size) {
    LrWord w = 0x5a5a5a5a5a5a5a5aull;
    memcpy(&w, bytes, size);
    return w;
}
template <class T> struct LrIo<T, true> {
    static T load(const LrByte* bytes) {
        return static_cast<T>(lr_register(bytes, sizeof(T)));
    }
    static long long widen(T v) { return static_cast<long long>(v); }
    static long long widened(const LrByte* bytes) { return widen(load(bytes)); }
};
template <> struct LrIo<bool, true> {
    static bool load(const LrByte* bytes) { return lr_register(bytes, 1) & 1; }
    static long long widen(bool v) { return v; }
    static long long widened(const LrByte* bytes) { return load(bytes); }
};
template <class T> T lr_load(int arg) { return LrIo<T>::load(lr_value(arg).bytes); }
// A small integer below garbage, behind a pointer the optimizer cannot see through: narrowing it takes no instruction, so
// what the caller finds in the upper bits is what the ABI makes the compiler do about them.
static long long lr_wide_value(int arg) {
    LrWord word = 0x5a5a5a5a5a5a5a5a;
    memcpy(&word, lr_value(arg).bytes, lr_value(arg).size);
    return static_cast<long long>(word);
}
static long long (*volatile lr_wide)(int) = &lr_wide_value;
// For the constructor of classes that can neither be copied nor moved.
static LrOther* lr_other(int arg) { return reinterpret_cast<LrOther*>(const_cast<LrByte*>(lr_value(arg).bytes)); }
// An object made from bytes: neither constructed nor destroyed.
template <class T> union LrObject {
    T value;
    explicit LrObject(int arg) { memcpy(static_cast<void*>(this), lr_value(arg).bytes, sizeof(T)); }
    ~LrObject() {}
};
template <class M> void* lr_method(M method) { // both ABIs keep the address of a non-virtual function first
    void* p;
    memcpy(&p, &method, sizeof p);
    return p;
}
template <class M> M lr_captured_method() {
    M method;
    void* p = lr_target;
    memset(&method, 0, sizeof method);
    memcpy(&method, &p, sizeof p);
    return method;
}
static void* lr_address(int arg) {
    void* p;
    memcpy(&p, lr_value(arg).bytes, sizeof p);
    return p;
}
static bool lr_on_stack(int arg) { // MSVC copies other parameters to places that are not aligned
    for (unsigned i = 0; i < lr_case->part_count; ++i)
        if (lr_case->parts[i].arg == arg && arg < LR_VTT && lr_value(arg).mode == LR_DIRECT && lr_case->parts[i].place == LR_STACK)
            return true;
    return false;
}
template <class T> LR_NOINLINE void lr_got(int arg, const T& v, long long wide) {
    ++lr_seen;
    lr_saw(arg);
    if (lr_value(arg).mode == LR_POINTER && LR_WRONG(got_size, lr_value(arg).size != sizeof(T))) lr_fail(arg, "size", lr_value(arg).size, sizeof(T));
    lr_compare(arg, "value", reinterpret_cast<const LrByte*>(&v), 0, lr_value(arg).size);
    const long long expected = LrIo<T>::widened(lr_value(arg).bytes);
    if (LR_WRONG(widened_argument, wide != expected)) lr_fail(arg, "widened value", expected, wide);
    const LrByte* volatile address = reinterpret_cast<const LrByte*>(&v); // or the compiler would know that it is aligned
#ifdef __aarch64__
    const size_t align = alignof(T) > 16 ? 16 : alignof(T); // AAPCS64 C.14 promises no more, and GCC uses it in place
#else
    const size_t align = alignof(T);
#endif
    if (lr_on_stack(arg) && LR_WRONG(got_aligned, reinterpret_cast<LrWord>(address) % align))
        lr_fail(arg, "alignment", align, reinterpret_cast<LrWord>(address));
}
// The value of a variadic argument is the promoted one. The compiler that is being checked does the promotion.
static char lr_unscoped(long long);
static long lr_unscoped(...);
template <class T, bool = __is_enum(T)> struct LrPromotes { enum { value = LrInteger<T>::value }; };
template <class T> struct LrPromotes<T, true> { enum { value = sizeof(lr_unscoped(T())) == 1 }; };
template <class T, bool = LrPromotes<T>::value> struct LrPromote { typedef T type; };
template <class T> struct LrPromote<T, true> { typedef decltype(+T()) type; };
template <> struct LrPromote<float, false> { typedef double type; };
template <> struct LrPromote<decltype(nullptr), false> { typedef void* type; };
template <class T> LR_NOINLINE void lr_promote(LrByte* to, const LrByte* from) {
    typename LrPromote<T>::type v = LrIo<T, false>::load(from);
    memcpy(to, &v, sizeof v);
}
)LR";

} // namespace verify
