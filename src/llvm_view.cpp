// How to write a call plan in LLVM IR. LLVM gives each parameter the next free place, so this keeps count of which that is
// (Places), and picks types and attributes that lead to the plan's. It never asks what the C++ types are. Where nothing leads
// there it declines: an answer is never a guess about where LLVM will put something.
#include <algorithm>

#include "evidence.hpp"
#include "records.hpp" // round_up

namespace linkrule {

namespace {
struct Place {
    Part::Place where;
    RegClass reg_class;
    uint64_t at; // which of the registers of its class in their order, or the offset on the stack
};

bool is_int(const LlvmType& t) { return t.kind == LlvmType::Integer || t.kind == LlvmType::Pointer; }

// Where LLVM puts the next parameter: its lib/Target/X86/X86CallingConv.td and AArch64/AArch64CallingConvention.td, for the few
// types used here. It does this one scalar at a time and knows nothing of the class that they are parts of.
class Places {
public:
    Places(const AbiFacts& f, CallRules rules, bool vectorcall)
        : by_position(rules == CallRules::Win64), has_byval(rules == CallRules::SysV64), f_(f) {
        if (rules == CallRules::Win64) ints_ = {1, 2, 8, 9};
        else if (rules == CallRules::SysV64) ints_ = {7, 6, 2, 1, 8, 9};
        else ints_ = {0, 1, 2, 3, 4, 5, 6, 7};
        floats_ = by_position ? (vectorcall ? 6 : 4) : 8;
        if (by_position) stack_ = 32;
    }

    const bool by_position; // the n-th parameter has the n-th register or stack slot
    const bool has_byval;   // that puts a value on the stack while registers are free
    bool variadic = false;  // from here on they are for `...`

    Place next(const LlvmType& t) const {
        const RegClass c = is_int(t) ? RegClass::Int : RegClass::Float;
        const size_t used = by_position ? position_ : is_int(t) ? used_ints_ : used_floats_;
        const bool registers = !(variadic && f_.variadic_args_on_stack);
        if (registers && used < (is_int(t) ? ints_.size() : floats_)) return Place{Part::Register, c, used};
        return Place{Part::Stack, c, by_position ? position_ * 8 : round_up(stack_, stack_unit(t))};
    }
    void take(const LlvmType& t) {
        const Place p = next(t);
        if (by_position) ++position_;
        else if (p.where == Part::Stack) stack_ = p.at + stack_unit(t);
        else ++(is_int(t) ? used_ints_ : used_floats_);
    }

    uint64_t next_byval(uint64_t align) const { return round_up(stack_, align); }
    void take_byval(uint64_t align, uint64_t size) { stack_ = round_up(next_byval(align) + size, 8); }

    // What LLVM reserves for the arguments, before it rounds that up.
    uint64_t stack_used() const { return by_position ? std::max<uint64_t>(stack_, position_ * 8) : stack_; }
    size_t position() const { return position_; }
    void take_position() { ++position_; }

    // LLVM makes a double of a float there, as C++ does with an argument but not with a piece of a class.
    bool converts_floats() const { return variadic && f_.variadic_args_on_stack; }

    // The place of a plan in the same terms; past the end for a register that no argument has.
    Place planned(const Part& p) const {
        if (p.place == Part::Stack) return Place{p.place, p.reg_class, p.stack_offset};
        if (p.reg_class == RegClass::Float) return Place{p.place, p.reg_class, p.reg};
        return Place{p.place, p.reg_class, static_cast<uint64_t>(std::find(ints_.begin(), ints_.end(), p.reg) - ints_.begin())};
    }

private:
    // Its size and alignment on the stack. An integer of 3 bytes is widened to 4 first.
    uint64_t stack_unit(const LlvmType& t) const {
        if (t.bits == 128) return 16;
        if (!f_.stack_args_packed || variadic) return 8;
        uint64_t size = 1;
        while (size * 8 < t.bits) size *= 2;
        return size;
    }

    const AbiFacts& f_;
    std::vector<unsigned> ints_;
    size_t floats_;
    size_t used_ints_ = 0, used_floats_ = 0, position_ = 0;
    uint64_t stack_ = 0;
};

LlvmType type_for(RegClass c, uint64_t size) {
    if (c == RegClass::Int) return LlvmType{LlvmType::Integer, static_cast<unsigned>(size * 8)};
    if (c == RegClass::X87) return LlvmType{LlvmType::Float, 80};
    if (size > 8) return LlvmType{LlvmType::Vector, 128};
    return LlvmType{LlvmType::Float, size > 4 ? 64u : 32u};
}

LlvmValue value_of(LlvmValue::What what, size_t arg, const LlvmType& type, uint64_t offset, uint64_t size) {
    LlvmValue v = LlvmValue();
    v.what = what;
    v.arg = arg;
    v.type = type;
    v.offset = offset;
    v.size = size;
    return v;
}

class Writer {
public:
    Writer(const AbiFacts& f, CallRules rules, bool vectorcall, uint64_t stack_align, LlvmCall& out)
        : places_(f, rules, vectorcall), vectorcall_(vectorcall), aarch64_(rules == CallRules::Aapcs64),
          stack_align_(stack_align), out_(out) {}

    bool hidden(const CallPlan::HiddenArg& h, const ArgPlan& result) {
        const auto passed = [&](LlvmValue::What what, const LlvmType& type) {
            LlvmValue v = value_of(what, 0, type, 0, h.part.size);
            v.extend = h.part.extend;
            return add(v, h.part);
        };
        switch (h.what) {
        case CallPlan::ReturnSlot: return slot(h, result);
        case CallPlan::This: return passed(LlvmValue::This, pointer(h.part));
        case CallPlan::Vtt: return passed(LlvmValue::Vtt, pointer(h.part));
        case CallPlan::MostDerived: return passed(LlvmValue::MostDerived, type_for(RegClass::Int, h.part.size));
        case CallPlan::DeletingFlags: return passed(LlvmValue::DeletingFlags, type_for(RegClass::Int, h.part.size));
        }
        return false;
    }

    bool slot(const CallPlan::HiddenArg& h, const ArgPlan& result) {
        LlvmValue v = value_of(LlvmValue::ReturnSlot, 0, pointer(h.part), 0, h.part.size);
        v.sret = true;
        v.size = result.temporary_size;
        v.align = std::min<uint64_t>(result.temporary_align, 16); // LLVM relies on it, and that is all every caller gives
        if (out_.params.size() > 1) return false; // LLVM takes sret for the first two parameters only
        if (!aarch64_) return add(v, h.part);
        out_.params.push_back(v); // in x8, which nothing else uses
        return h.part.place == Part::Register && h.part.reg == 8;
    }

    void start_variadic() {
        places_.variadic = true;
        out_.fixed = out_.params.size();
    }

    bool argument(size_t arg, const ArgPlan& plan) {
        if (plan.mode == ArgPlan::Ignore) return true;
        if (plan.mode == ArgPlan::Pointer)
            return add(value_of(LlvmValue::Address, arg, pointer(plan.parts[0]), 0, plan.parts[0].size), plan.parts[0]);
        if (vectorcall_ && plan.parts[0].place == Part::Register && plan.parts[0].reg_class == RegClass::Float &&
            (plan.parts.size() > 1 || plan.parts[0].reg != places_.position()))
            return homogeneous(arg, plan.parts);
        for (size_t i = 0; i < plan.parts.size(); ++i) {
            const Part& p = plan.parts[i];
            // A copy for `...` in the integer register: LLVM makes it by itself.
            if (i && p.value_offset == plan.parts[i - 1].value_offset) {
                if (!out_.variadic || !places_.by_position) return false;
                continue;
            }
            if (p.place == Part::Stack && !places_.by_position ? !stack_part(arg, p) : !scalar(arg, p, p.value_offset, p.size, planned(p)))
                return false;
        }
        return true;
    }

    // `stack_used`: of the plan. If LLVM reserved less, the other side would write over something else, and if it took more,
    // LLVM itself might. LLVM looks for registers for homogeneous classes when all others have theirs.
    bool finish(uint64_t stack_used) {
        // Microsoft's compiler keeps a slot also for those behind the sixth position, and LLVM does not.
        while (!late_.empty() && places_.stack_used() < stack_used) add_unused(type_for(RegClass::Int, 8));
        // Of less than 8 bytes nobody makes use, and in the packed stack of arm64 LLVM and a plan differ behind a small class.
        if (round_up(places_.stack_used(), 8) != round_up(stack_used, 8)) return false;
        std::sort(vector_positions_.begin(), vector_positions_.end());
        std::vector<unsigned> free;
        for (unsigned i = 0; i < 6; ++i)
            if (!std::binary_search(vector_positions_.begin(), vector_positions_.end(), i)) free.push_back(i);
        return late_.size() <= free.size() && std::equal(late_.begin(), late_.end(), free.begin());
    }

private:
    static LlvmType pointer(const Part& p) { return LlvmType{LlvmType::Pointer, static_cast<unsigned>(p.size * 8)}; }
    Place planned(const Part& p) const { return places_.planned(p); }

    bool add(const LlvmValue& v, const Part& p) { return add(v, planned(p)); }
    bool add(const LlvmValue& v, const Place& to) {
        if (!lead_to(v.type, to)) return false;
        if (vectorcall_ && !is_int(v.type)) vector_positions_.push_back(static_cast<unsigned>(places_.position()));
        places_.take(v.type);
        out_.params.push_back(v);
        return true;
    }

    bool scalar(size_t arg, const Part& p, uint64_t offset, uint64_t size, const Place& to) {
        LlvmValue v = value_of(LlvmValue::Value, arg, type_for(p.reg_class, size), offset, size);
        v.extend = p.extend;
        if (v.type.kind == LlvmType::Float && v.type.bits == 32 && places_.converts_floats()) {
            v.type = type_for(RegClass::Int, size); // the same bits, in the same place
            return add(v, Place{to.where, RegClass::Int, to.at});
        }
        return add(v, to);
    }

    // Uses up what comes before the place `to`, until it is the next for `type`.
    bool lead_to(const LlvmType& type, const Place& to) {
        for (;;) {
            const Place next = places_.next(type);
            if (next.reg_class != to.reg_class) return false;
            if (next.where == to.where && next.at == to.at) return true;
            LlvmType filler = type_for(to.reg_class, 8);
            if (next.where == Part::Stack) {
                if (to.where != Part::Stack || next.at > to.at) return false;
                // The largest that is not more than is missing.
                uint64_t size = 8;
                while (places_.next(filler).at + size > to.at) {
                    if (size == (is_int(type) ? 1 : 4)) return false;
                    size /= 2;
                    filler = type_for(to.reg_class, size);
                }
            } else if (to.where == Part::Register && next.at > to.at) {
                return false;
            }
            add_unused(filler);
        }
    }

    void add_unused(const LlvmType& type) {
        out_.params.push_back(value_of(LlvmValue::Unused, 0, type, 0, 0));
        places_.take(type);
    }

    bool stack_part(size_t arg, const Part& p) {
        if (places_.has_byval) {
            const LlvmType type = type_for(p.reg_class, p.size);
            const Place next = places_.next(type);
            if (p.size <= 8 && next.where == Part::Stack && next.at == p.stack_offset)
                return scalar(arg, p, 0, p.size, planned(p));
            // As much as the place has. If the value wants it, LLVM leaves the same room before it, and else there is none.
            uint64_t align = stack_align_;
            while (p.stack_offset % align) align /= 2;
            if (align < 8 || p.extend != Part::None || places_.next_byval(align) != p.stack_offset) return false;
            LlvmValue v = value_of(LlvmValue::Value, arg, LlvmType{LlvmType::Pointer, 64}, 0, p.size);
            v.byval = true;
            v.align = align;
            places_.take_byval(align, p.size);
            out_.params.push_back(v);
            return true;
        }
        // Piece by piece, each as large as its offset allows: that is where LLVM puts it.
        for (uint64_t done = 0; done < p.size;) {
            Place to = planned(p);
            to.at += done;
            uint64_t size = p.reg_class == RegClass::Float ? 16 : 8;
            while (to.at % size) size /= 2;
            if (size > p.size - done) {
                size = p.size - done;
                if (p.reg_class == RegClass::Float) size = size >= 8 ? 8 : 4;
            }
            if (size > p.size - done || !scalar(arg, p, done, size, to)) return false;
            done += size;
        }
        return true;
    }

    bool homogeneous(size_t arg, const std::vector<Part>& parts) {
        LlvmValue v = value_of(LlvmValue::Value, arg, type_for(RegClass::Float, parts[0].size), 0, 0);
        v.inreg = true;
        for (const Part& p : parts) {
            if (p.place != Part::Register || p.reg_class != RegClass::Float || p.size != parts[0].size || p.value_offset != v.size)
                return false;
            late_.push_back(p.reg);
            v.size += p.size;
            ++v.count;
        }
        // Behind the sixth position LLVM leaves no room for it on the stack.
        if (places_.position() < 6) places_.take_position();
        out_.params.push_back(v);
        return true;
    }

    Places places_;
    const bool vectorcall_, aarch64_;
    const uint64_t stack_align_;
    LlvmCall& out_;
    std::vector<unsigned> vector_positions_, late_; // Vectorcall: registers of ordinary parameters, and of homogeneous classes
};

// LLVM hands out the registers of a result in the same order as every ABI here.
bool add_result(const ArgPlan& plan, CallRules rules, std::vector<LlvmValue>& out) {
    unsigned ints = 0, floats = 0, x87 = 0;
    for (const Part& p : plan.parts) {
        const unsigned second = rules == CallRules::Aapcs64 ? 1 : 2; // x1 or rdx
        const unsigned next = p.reg_class == RegClass::Int ? second * ints++ : p.reg_class == RegClass::Float ? floats++ : x87++;
        if (p.place != Part::Register || p.reg != next || ints > 2) return false;
        LlvmValue v = value_of(LlvmValue::Value, 0, type_for(p.reg_class, p.size), p.value_offset, p.size);
        v.extend = p.extend;
        out.push_back(v);
    }
    return true;
}
} // namespace

Result<LlvmCall> llvm_call(const Session& session, const FunctionType& type, const CallPlan& plan) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::LlvmViews)) return unverified(abi.target, Question::LlvmViews);
    const AbiFacts& f = abi.facts;
    CallRules rules = f.call_rules;
    if (type.conv == CallConv::SysV64) rules = CallRules::SysV64;
    if (type.conv == CallConv::Win64) rules = CallRules::Win64;
    if (rules == CallRules::Unknown) return unsupported("the calling convention of this target is not implemented yet");
    const bool vectorcall = type.conv == CallConv::Vectorcall;
    if (plan.args.size() < type.params.size() || (!type.variadic && plan.args.size() > type.params.size()))
        return invalid("the plan is not one of this function type");

    LlvmCall call;
    call.conv = vectorcall ? LlvmCall::Vectorcall
                : rules == f.call_rules ? LlvmCall::C
                : rules == CallRules::SysV64 ? LlvmCall::SysV64
                                             : LlvmCall::Win64;
    call.variadic = type.variadic;
    const Error no_way = unsupported("nothing written in LLVM IR leads to the places of this call");
    Writer writer(f, rules, vectorcall, plan.stack_align, call);
    const auto is_last = [&](const CallPlan::HiddenArg& h) { return h.what == CallPlan::MostDerived && !type.variadic; };
    for (const CallPlan::HiddenArg& h : plan.hidden)
        if (!is_last(h) && !writer.hidden(h, plan.result)) return no_way;
    for (size_t i = 0; i < plan.args.size(); ++i) {
        if (i == type.params.size()) writer.start_variadic();
        if (!writer.argument(i, plan.args[i])) return no_way;
    }
    for (const CallPlan::HiddenArg& h : plan.hidden)
        if (is_last(h) && !writer.hidden(h, plan.result)) return no_way;
    if (!writer.finish(plan.stack_used)) return no_way;
    if (plan.args.size() == type.params.size()) writer.start_variadic();
    if (plan.result.mode == ArgPlan::Direct && !add_result(plan.result, rules, call.result)) return no_way;
    if (plan.returns_this) {
        if (call.result.size() != 1 || call.result[0].type.kind != LlvmType::Integer || call.result[0].size != f.pointer_size) return no_way;
        call.result[0].what = LlvmValue::This;
        call.result[0].type.kind = LlvmType::Pointer;
    }
    return call;
}

} // namespace linkrule
