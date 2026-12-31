// The functions in LLVM IR of the llvm check, written from the library's answer and nothing else. For each case:
//   lr_take_N   what C++ or lr_invoke calls. Stores its parameters in lr_taken_room and _at, lets lr_taken look at them,
//               and returns what that left there
//   lr_give_N   calls the function it is given with what is in lr_given_room and _at, and stores the result there
//   lr_both_N   lets lr_give_N call lr_take_N, which the optimizer can see through
#include <algorithm>

#include "verify/check.hpp"

using namespace linkrule;

namespace verify {

namespace {
const unsigned kRoom = 64, kResult = 64, kThis = 65, kVtt = 66, kMostDerived = 67, kFlags = 68, kReturned = 69; // see calls_runtime.hpp

std::string text(const LlvmType& t) {
    switch (t.kind) {
    case LlvmType::Integer: return "i" + std::to_string(t.bits);
    case LlvmType::Float: return t.bits == 32 ? "float" : t.bits == 64 ? "double" : "x86_fp80";
    case LlvmType::Vector: return "<2 x double>";
    case LlvmType::Pointer: break;
    }
    return "ptr";
}

std::string bytes(uint64_t n) { return "[" + std::to_string(n) + " x i8]"; }

std::string struct_of(const std::vector<std::string>& types) {
    std::string s;
    for (const std::string& t : types) s += (s.empty() ? "{ " : ", ") + t;
    return s + " }";
}

std::string whole_type(const LlvmValue& v) {
    return v.count ? struct_of(std::vector<std::string>(v.count, text(v.type))) : text(v.type);
}

std::string extension(const LlvmValue& v) {
    return v.extend == Part::Sign ? "signext " : v.extend == Part::Zero ? "zeroext " : "";
}

std::string parameter(const LlvmValue& v) {
    std::string s = whole_type(v) + " " + extension(v);
    if (v.inreg) s += "inreg ";
    if (v.sret || v.byval) s += std::string(v.sret ? "sret(" : "byval(") + bytes(v.size) + ") align " + std::to_string(v.align) + " ";
    return s;
}

std::string result_type(const LlvmCall& c) {
    if (c.result.empty()) return "void";
    if (c.result.size() == 1) return text(c.result[0].type);
    std::vector<std::string> types;
    for (const LlvmValue& v : c.result) types.push_back(text(v.type));
    return struct_of(types);
}

const char* convention(LlvmCall::Conv conv) {
    switch (conv) {
    case LlvmCall::SysV64: return "x86_64_sysvcc ";
    case LlvmCall::Win64: return "win64cc ";
    case LlvmCall::Vectorcall: return "x86_vectorcallcc ";
    case LlvmCall::C: break;
    }
    return "";
}

std::string at(const std::string& global, uint64_t offset) {
    return "getelementptr (i8, ptr @" + global + ", i64 " + std::to_string(offset) + ")";
}

// Which entry of lr_taken_at and the others.
uint64_t entry(const LlvmValue& v) {
    switch (v.what) {
    case LlvmValue::ReturnSlot: return kResult;
    case LlvmValue::This: return kThis;
    case LlvmValue::Vtt: return kVtt;
    case LlvmValue::MostDerived: return kMostDerived;
    case LlvmValue::DeletingFlags: return kFlags;
    case LlvmValue::Value: case LlvmValue::Address: case LlvmValue::Unused: break;
    }
    return v.arg;
}
uint64_t entry(CallPlan::Hidden what) {
    const uint64_t entries[] = {kResult, kThis, kVtt, kMostDerived, kFlags};
    return entries[what];
}
bool is_hidden_int(const LlvmValue& v) { return v.what == LlvmValue::MostDerived || v.what == LlvmValue::DeletingFlags; }

// The body of one function.
class Body {
public:
    explicit Body(const std::string& side) : side_(side) {}
    std::string text_;

    std::string line(const std::string& code) {
        const std::string name = "%v" + std::to_string(count_++);
        text_ += "  " + name + " = " + code + "\n";
        return name;
    }
    void plain(const std::string& code) { text_ += "  " + code + "\n"; }

    // A value from the room for `slot`. An integer has garbage above it in its register.
    std::string load(const LlvmValue& v, uint64_t slot) {
        if (v.what == LlvmValue::Unused) return "poison";
        if (v.type.kind == LlvmType::Pointer) return line("load ptr, ptr " + at(side_ + "_at", (slot == kReturned ? kReturned : entry(v)) * 8));
        if (is_hidden_int(v)) return line("trunc i64 " + line("load i64, ptr " + at(side_ + "_at", entry(v) * 8)) + " to " + text(v.type));
        if (!v.count) return load_one(v.type, slot * kRoom + v.offset);
        const std::string type = whole_type(v);
        std::string all = "poison";
        for (unsigned i = 0; i < v.count; ++i)
            all = line("insertvalue " + type + " " + all + ", " + text(v.type) + " " +
                       load_one(v.type, slot * kRoom + v.offset + i * v.type.bits / 8) + ", " + std::to_string(i));
        return all;
    }

    void store(const LlvmValue& v, uint64_t slot, const std::string& name) {
        if (v.what == LlvmValue::Unused) return;
        if (v.type.kind == LlvmType::Pointer) return plain("store volatile ptr " + name + ", ptr " + at(side_ + "_at", (slot == kReturned ? kReturned : entry(v)) * 8));
        if (is_hidden_int(v)) return plain("store volatile " + text(v.type) + " " + name + ", ptr " + at(side_ + "_at", entry(v) * 8));
        if (!v.count) return store_one(v, v.size, slot * kRoom + v.offset, name);
        for (unsigned i = 0; i < v.count; ++i)
            store_one(v, v.type.bits / 8, slot * kRoom + v.offset + i * v.type.bits / 8,
                      line("extractvalue " + whole_type(v) + " " + name + ", " + std::to_string(i)));
    }

    // Every integer is also stored extended: that shows who may rely on the bits above it.
    void widen(const LlvmValue& v, uint64_t slot, const std::string& name) {
        if (!is_widened(v)) return;
        const std::string wide = v.type.bits == 64 ? name
                                 : line((v.extend == Part::Sign ? "sext " : "zext ") + text(v.type) + " " + name + " to i64");
        plain("store volatile i64 " + wide + ", ptr " + at("lr_wides", slot * 8));
    }

private:
    std::string load_one(const LlvmType& t, uint64_t offset) {
        const bool narrow = t.kind == LlvmType::Integer && t.bits < 64;
        const std::string name = line("load " + (narrow ? "i64" : text(t)) + ", ptr " + at(side_ + "_room", offset) + ", align 1");
        return narrow ? line("trunc i64 " + name + " to " + text(t)) : name;
    }

    void store_one(const LlvmValue& v, uint64_t size, uint64_t offset, const std::string& name) {
        const std::string to = "ptr " + at(side_ + "_room", offset);
        if (size * 8 == v.type.bits) return plain("store volatile " + text(v.type) + " " + name + ", " + to + ", align 1");
        const std::string whole = line("bitcast " + text(v.type) + " " + name + " to i" + std::to_string(v.type.bits));
        const std::string part = line("trunc i" + std::to_string(v.type.bits) + " " + whole + " to i" + std::to_string(size * 8));
        plain("store volatile i" + std::to_string(size * 8) + " " + part + ", " + to + ", align 1");
    }

    const std::string side_; // whose room it uses
    unsigned count_ = 0;
};

// The plan's places of all that a function in LLVM IR gets, or gives: one line for each piece, for judge_places in run.py. They
// come from the plan, so that nothing the answer leaves out is missed: a byte that no `values` have is asked for like any other,
// and then LLVM's code does not show it.
class Places {
public:
    // `side`: whose room the function uses.
    Places(const std::string& function, bool gets, const std::string& side, std::string& out)
        : gets_(gets), start_(function + (gets ? " gets " : " gives ") + side), out_(out) {}

    // The hidden arguments and the first `args` others.
    void parameters(const CallPlan& plan, size_t args, const std::vector<LlvmValue>& values) {
        for (const CallPlan::HiddenArg& h : plan.hidden) address(entry(h.what), h.part);
        for (size_t i = 0; i < args; ++i) {
            if (plan.args[i].mode == ArgPlan::Pointer) address(i, plan.args[i].parts[0]);
            else value(plan.args[i].parts, values, i, i);
        }
    }
    // `arg`: of the values. `slot`: where the room has it.
    void value(const std::vector<Part>& parts, const std::vector<LlvmValue>& values, size_t arg, uint64_t slot) {
        for (size_t i = 0; i < parts.size(); ++i) {
            const Part& p = parts[i];
            if (gets_ && i && p.value_offset == parts[i - 1].value_offset) continue; // a copy for `...`: one of them is read
            const uint64_t end = p.value_offset + p.size;
            for (uint64_t at = p.value_offset, next = end; at < end; at = next, next = end) {
                const LlvmValue* found = nullptr;
                for (const LlvmValue& v : values) {
                    if (v.what != LlvmValue::Value || v.arg != arg) continue;
                    if (v.offset <= at && at < v.offset + v.size) found = &v;
                    else if (v.offset > at) next = std::min(next, v.offset);
                }
                if (found) next = std::min(end, found->offset + found->size);
                if (!found || !found->byval) add("_room", slot * kRoom + at, p, at - p.value_offset, next - at);
                else if (gets_) add("_at", slot * 8, p, at - p.value_offset, next - at);
                // The copy LLVM makes for a call has many shapes: count_places() has it in Program::compiled_left.
            }
        }
    }
    void address(uint64_t slot, const Part& p) { add("_at", slot * 8, p, 0, p.size); }

private:
    void add(const char* variable, uint64_t offset, const Part& p, uint64_t from, uint64_t size) {
        const char* const kind = p.reg_class == RegClass::Int ? "int " : p.reg_class == RegClass::Float ? "float " : "x87 ";
        out_ += start_ + variable + " " + std::to_string(offset) + " " +
                (p.place == Part::Stack ? "stack " + std::to_string(p.stack_offset + from) : kind + std::to_string(p.reg)) + " " + std::to_string(size) + "\n";
    }

    const bool gets_;
    const std::string start_;
    std::string& out_;
};

// How many bytes the parts have. Says what Places has to ask for, so it must not be worked out there: a mistake in it would
// be in both. A function that is called reads one of two copies.
uint64_t planned(const std::vector<Part>& parts, bool with_copies) {
    uint64_t sum = 0;
    for (size_t i = 0; i < parts.size(); ++i)
        if (with_copies || !i || parts[i].value_offset != parts[i - 1].value_offset) sum += parts[i].size;
    return sum;
}

void count_places(const CallPlan& plan, size_t fixed_args, const LlvmCall& call, Program& program) {
    for (const CallPlan::HiddenArg& h : plan.hidden) program.compiled_planned += 2 * h.part.size;
    for (size_t i = 0; i < plan.args.size(); ++i)
        program.compiled_planned += planned(plan.args[i].parts, true) + (i < fixed_args ? planned(plan.args[i].parts, false) : 0);
    program.compiled_planned += planned(plan.result.parts, true) * (plan.result.mode == ArgPlan::Direct ? 2 : 1); // an address: only given
    for (const LlvmValue& v : call.params)
        if (v.byval && v.size) program.compiled_left["the copy that LLVM makes of a class for a call has many shapes"] += static_cast<unsigned>(v.size);
}
} // namespace

std::string llvm_prelude() {
    // All as bytes: LLVM up to 18 rewrites an offset as an index into the type, which judge_places in run.py would have to undo.
    return "@lr_taken_room = external global [4160 x i8]\n@lr_given_room = external global [4160 x i8]\n"
           "@lr_taken_at = external global [560 x i8], align 8\n@lr_given_at = external global [560 x i8], align 8\n"
           "@lr_wides = external global [520 x i8], align 8\ndeclare void @lr_taken()\n";
}

bool is_widened(const LlvmValue& v) { return v.what == LlvmValue::Value && v.type.kind == LlvmType::Integer && !v.offset; }

void add_llvm(const std::string& id, const CallPlan& plan, size_t fixed_args, const LlvmCall& call, Program& program) {
    program.source += "extern \"C\" { void lr_take_" + id + "(); void lr_give_" + id + "(void*); void lr_both_" + id + "(); }\n";
    // LLVM would change the name of a __vectorcall function; only Windows has that, where nothing comes before a name.
    const std::string take = call.conv == LlvmCall::Vectorcall ? "@\"\\01lr_take_" + id + "\"" : "@lr_take_" + id;
    const std::string result = result_type(call), conv = convention(call.conv);

    Body taker("lr_taken"), giver("lr_given");
    count_places(plan, fixed_args, call, program);
    const std::vector<LlvmValue> fixed(call.params.begin(), call.params.begin() + static_cast<std::ptrdiff_t>(call.fixed));
    Places("lr_take_" + id, true, "lr_taken", program.places).parameters(plan, fixed_args, fixed);
    Places("lr_give_" + id, false, "lr_given", program.places).parameters(plan, plan.args.size(), call.params);
    std::string declared, types, passed;
    for (size_t i = 0; i < call.params.size(); ++i) {
        const LlvmValue& v = call.params[i];
        const std::string comma = i ? ", " : "", name = "%p" + std::to_string(i);
        passed += comma + parameter(v) + giver.load(v, v.arg);
        if (i >= call.fixed) continue;
        declared += comma + parameter(v) + name;
        types += comma + whole_type(v);
        taker.store(v, v.arg, name);
        taker.widen(v, v.arg, name);
    }
    if (call.variadic) {
        declared += declared.empty() ? "..." : ", ...";
        types += types.empty() ? "..." : ", ...";
    }

    taker.plain("call void @lr_taken()");
    const uint64_t back = plan.returns_this ? kReturned : kResult; // that address has a place of its own: it need not be the `this` that came
    std::string value;
    if (call.result.size() == 1) value = taker.load(call.result[0], back);
    for (size_t i = 0; call.result.size() > 1 && i < call.result.size(); ++i)
        value = taker.line("insertvalue " + result + " " + (i ? value : "poison") + ", " + text(call.result[i].type) + " " +
                           taker.load(call.result[i], kResult) + ", " + std::to_string(i));
    taker.plain("ret " + result + (value.empty() ? "" : " " + value));

    Places returned("lr_take_" + id, false, "lr_taken", program.places);
    if (plan.returns_this) {
        returned.address(kReturned, plan.result.parts[0]);
        Places("lr_give_" + id, true, "lr_given", program.places).address(kReturned, plan.result.parts[0]);
    } else if (plan.result.mode == ArgPlan::Direct) {
        returned.value(plan.result.parts, call.result, 0, kResult);
        Places("lr_give_" + id, true, "lr_given", program.places).value(plan.result.parts, call.result, 0, kResult);
    } else {
        for (const Part& p : plan.result.parts) returned.address(kResult, p); // of the slot, which LLVM returns by itself
    }

    const std::string extended = call.result.size() == 1 ? extension(call.result[0]) : "";
    const std::string made = "call " + conv + extended + result + " (" + types + ") %to(" + passed + ")";
    if (call.result.empty()) giver.plain(made);
    else {
        const std::string all = giver.line(made);
        for (size_t i = 0; i < call.result.size(); ++i) {
            const std::string one = call.result.size() == 1 ? all : giver.line("extractvalue " + result + " " + all + ", " + std::to_string(i));
            giver.store(call.result[i], back, one);
            if (call.result.size() == 1) giver.widen(call.result[i], kResult, one);
        }
    }
    giver.plain("ret void");

    program.llvm += "define " + conv + extended + result + " " + take + "(" + declared + ") {\n" + taker.text_ + "}\ndefine void @lr_give_" +
                    id + "(ptr %to) {\n" + giver.text_ + "}\ndefine void @lr_both_" + id + "() {\n  call void @lr_give_" + id +
                    "(ptr " + take + ")\n  ret void\n}\n";
}

} // namespace verify
