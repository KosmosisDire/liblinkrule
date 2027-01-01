// Calls that only a running program decides on, made from an lr_call_plan alone: what the runtime of a language does. lr_invoke and lr_capture, the
// only assembly, are those of the checks (verify/stubs.cpp): they know registers and nothing else. An example for hosts, and no part of the library.
#pragma once
#include <cstring>
#include <functional>
#include <stdexcept>
#include <vector>

#include "linkrule/linkrule.h"

#include "by_plan_stubs.inc" // LrFrame, lr_invoke, lr_capture and the entries in lr_symbols, made by headers/by_plan_stubs.cpp

namespace by_plan {

using Byte = unsigned char;
using Word = unsigned long long;

template <class T> struct List {
    const T *first, *last;
    const T* begin() const { return first; }
    const T* end() const { return last; }
};
template <class T> List<T> list(const T* first, size_t count) { return {first, first + count}; }

// What a plan gives places to. A value that travels in parts is its bytes, one that travels by address is that address.
struct Values {
    std::vector<Byte*> args; // where the bytes of each are, or the address that is passed
    Byte* result = nullptr;  // where its bytes are to be, or the address that is passed for them
    Word self = 0, vtt = 0, most_derived = 0, flags = 0;
};

inline Byte* place(LrFrame& frame, Byte* stack, const lr_part& p) {
    if (p.place == LR_PLACE_STACK) return stack + p.stack_offset;
    if (p.reg_class == LR_REG_INT) return reinterpret_cast<Byte*>(&frame.gpr[p.reg]);
    return p.reg_class == LR_REG_X87 ? frame.x87[p.reg] : frame.vec[p.reg];
}
// Whoever sends a value also fills what the plan says above it.
inline void send(Byte* to, const lr_part& p, const Byte* value) {
    std::memcpy(to, value + p.value_offset, p.size);
    if (p.extend == LR_EXTEND_NONE) return;
    std::memset(to + p.size, p.extend == LR_EXTEND_SIGN && (to[p.size - 1] & 128) ? 255 : 0, p.extend_to - p.size);
}
inline Word* hidden(Values& v, lr_hidden what) {
    switch (what) {
    case LR_HIDDEN_RETURN_SLOT: return reinterpret_cast<Word*>(&v.result);
    case LR_HIDDEN_THIS: return &v.self;
    case LR_HIDDEN_VTT: return &v.vtt;
    case LR_HIDDEN_MOST_DERIVED: return &v.most_derived;
    case LR_HIDDEN_DELETING_FLAGS: return &v.flags;
    }
    throw std::runtime_error("a hidden argument that this does not know");
}

inline void call(const lr_call_plan& plan, void* function, Values v) {
    LrFrame frame;
    std::memset(&frame, 0, sizeof frame);
    const size_t unit = plan.stack_align > 16 ? plan.stack_align : 16; // lr_invoke puts the area at the end of a multiple of 256
    std::vector<Byte> area((plan.stack_size + unit - 1) / unit * unit + 8);
    Byte* const stack = area.data();
    for (const lr_hidden_arg& h : list(plan.hidden, plan.hidden_count)) std::memcpy(place(frame, stack, h.part), hidden(v, h.what), h.part.size);
    Word vectors = 0;
    for (size_t i = 0; i < plan.arg_count; ++i) {
        const lr_arg_plan& a = plan.args[i];
        for (const lr_part& p : list(a.parts, a.part_count)) {
            if (a.mode == LR_MODE_POINTER) std::memcpy(place(frame, stack, p), &v.args[i], 8);
            else send(place(frame, stack, p), p, v.args[i]);
            vectors += p.place == LR_PLACE_REGISTER && p.reg_class == LR_REG_FLOAT;
        }
    }
    if (plan.set_vector_count) frame.gpr[0] = vectors;
    if (plan.result.mode == LR_MODE_DIRECT)
        for (const lr_part& p : list(plan.result.parts, plan.result.part_count)) frame.x87_count += p.reg_class == LR_REG_X87;
    lr_invoke(&frame, function, stack, (plan.stack_size + unit - 1) / unit * unit);
    if (plan.result.mode == LR_MODE_DIRECT && v.result && !plan.returns_this)
        for (const lr_part& p : list(plan.result.parts, plan.result.part_count)) std::memcpy(v.result + p.value_offset, place(frame, stack, p), p.size);
}

// The way back: a function of the host that C++ calls. `body` gets the values as they came and writes the result to Values::result.
struct Entry {
    const lr_call_plan* plan;
    std::vector<size_t> sizes; // of each argument's value, and of the result behind them
    std::function<void(Values&)> body;
};
inline std::vector<Entry>& entries() {
    static std::vector<Entry> all;
    return all;
}
inline void* entry(Entry e) {
    if (entries().size() == kEntries) throw std::runtime_error("more functions for C++ than there are entries");
    entries().push_back(std::move(e));
    return lr_symbols[entries().size()];
}

inline void answer(LrFrame& frame) {
    const Entry e = entries()[frame.gpr[LR_WHICH] & 0xffffffff]; // a copy: the body may add others
    Byte* const stack = reinterpret_cast<Byte*>(frame.sp);
    Values v;
    for (const lr_hidden_arg& h : list(e.plan->hidden, e.plan->hidden_count)) std::memcpy(hidden(v, h.what), place(frame, stack, h.part), h.part.size);
    std::vector<std::vector<Word>> rooms;
    for (size_t size : e.sizes) rooms.emplace_back(size / 8 + 2);
    for (size_t i = 0; i < e.plan->arg_count; ++i) {
        const lr_arg_plan& a = e.plan->args[i];
        v.args.push_back(reinterpret_cast<Byte*>(rooms[i].data()));
        for (const lr_part& p : list(a.parts, a.part_count))
            if (a.mode == LR_MODE_POINTER) std::memcpy(&v.args[i], place(frame, stack, p), 8);
            else std::memcpy(v.args[i] + p.value_offset, place(frame, stack, p), p.size);
    }
    Byte* const slot = v.result;
    if (e.plan->result.mode != LR_MODE_POINTER) v.result = reinterpret_cast<Byte*>(rooms.back().data());
    e.body(v);
    frame.x87_count = 0;
    for (const lr_part& p : list(e.plan->result.parts, e.plan->result.part_count)) {
        Byte* const to = place(frame, stack, p);
        if (e.plan->returns_this) std::memcpy(to, &v.self, 8);
        else if (e.plan->result.mode == LR_MODE_POINTER) std::memcpy(to, &slot, 8);
        else send(to, p, v.result);
        frame.x87_count += p.place == LR_PLACE_REGISTER && p.reg_class == LR_REG_X87;
    }
}

} // namespace by_plan

extern "C" LR_STUB void lr_on_capture(LrFrame* frame) { by_plan::answer(*frame); }
