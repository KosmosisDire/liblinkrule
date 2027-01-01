// Real calls in both directions, compared with call_plan() at exactly the places it names. For every signature the
// program holds a C++ caller that calls lr_capture, and a C++ callee that lr_invoke calls (see stubs.cpp). The llvm check is
// about the same signatures and values: there functions in LLVM IR, written as llvm_call() says, take part as well (llvm.cpp).
#include <algorithm>
#include <map>
#include <set>

#include "src/records.hpp" // is_reference
#include "verify/calls_runtime.hpp"
#include "verify/check.hpp"
#include "verify/generate.hpp"

using namespace linkrule;

namespace verify {

static bool is_record(QualType t) { return t.type->kind == TypeKind::Record; }

std::string value_row(const ArgPlan& a, size_t size, const std::string& bytes, const std::string& mask, QualType t) {
    const char* const mode = a.mode == ArgPlan::Ignore ? "LR_IGNORE" : a.mode == ArgPlan::Direct ? "LR_DIRECT" : "LR_POINTER";
    const bool reports = is_record(t) && t.type->record->dtor == Special::UserProvided;
    if (a.mode == ArgPlan::Pointer) size = static_cast<size_t>(a.temporary_size); // lr_got compares it with sizeof
    return std::string("{") + mode + ", " + (a.callee_destroys ? "1" : "0") + ", " + std::to_string(size) + ", " +
           std::to_string(a.temporary_align) + ", " + bytes + ", " + mask + ", " +
           (reports ? "\"" + t.type->record->name + "\"" : "nullptr") + "}, ";
}

static std::string part_row(const std::string& arg, const Part& p) {
    const char* const place = p.place == Part::Stack               ? "LR_STACK"
                              : p.reg_class == RegClass::Int   ? "LR_INT"
                              : p.reg_class == RegClass::Float ? "LR_FLOAT"
                                                               : "LR_X87";
    return "{" + arg + ", " + place + ", " + std::to_string(p.reg) + ", " + std::to_string(p.extend_to) + ", " +
           (p.extend == Part::Sign ? "1" : "0") + ", " + std::to_string(p.stack_offset) + ", " +
           std::to_string(p.value_offset) + ", " + std::to_string(p.size) + "}, ";
}

std::string part_rows(const CallPlan& plan, unsigned& count) {
    std::string rows;
    count = 0;
    const auto add = [&](const std::string& arg, const std::vector<Part>& from) {
        for (const Part& p : from) rows += part_row(arg, p);
        count += static_cast<unsigned>(from.size());
    };
    const char* const hidden[] = {"LR_SLOT", "LR_THIS", "LR_VTT", "LR_MOST_DERIVED", "LR_FLAGS"};
    for (const CallPlan::HiddenArg& h : plan.hidden) add(hidden[h.what], std::vector<Part>(1, h.part));
    for (size_t i = 0; i < plan.args.size(); ++i) add(std::to_string(i), plan.args[i].parts);
    add("LR_RESULT", plan.result.parts);
    return rows;
}

namespace {
struct Value {
    std::string bytes, mask; // the mask has the bits that must arrive: padding need not
};

struct Signature {
    FunctionType type;
    std::vector<QualType> extra; // what is passed for `...`
    bool member = false;         // a member function of a class made for it
    const Function* structor = nullptr; // a constructor or destructor instead, whose type this is; only for functions in LLVM IR
    StructorVariant variant = StructorVariant::Complete;
    bool discarded = false;      // the caller makes no use of the result: then nothing else asks for room for it
};

typedef RecordTraits::Member Member;

// An integer that fits one register, or an enumeration; bool included.
bool is_integer(QualType t) {
    const TypeKind k = t.type->kind;
    return (k >= TypeKind::Bool && k <= TypeKind::ULongLong) || k == TypeKind::Enum;
}

// The classes directly inside a class.
std::vector<const Record*> parts_of(const Record& r) {
    std::vector<const Record*> parts;
    for (const Base& b : r.bases) parts.push_back(b.record);
    for (const Field& f : r.fields) {
        QualType t = f.type;
        while (t.type->kind == TypeKind::Array) t = t.type->element;
        if (is_record(t)) parts.push_back(t.type->record);
    }
    return parts;
}

// The answer with one mistake, each of which the llvm check once let pass where no program runs.
LlvmCall mistaken(LlvmCall call, const std::string& mistake) {
    std::vector<LlvmValue>& r = call.result;
    if (mistake == "last_result_piece" && r.size() > 1) r.pop_back();
    if (mistake == "later_result_pieces" && r.size() > 1 && r[r.size() - 1].size == r[r.size() - 2].size) {
        // The last two swapped. The second of two is read from where the first is, so that the first is right.
        if (r.size() > 2) std::swap(r[r.size() - 1].offset, r[r.size() - 2].offset);
        else r[1].offset = r[0].offset;
    }
    if (mistake == "eight_byte_integers")
        for (std::vector<LlvmValue>* values : {&call.params, &r})
            for (LlvmValue& v : *values)
                if (v.what == LlvmValue::Value && v.type.kind == LlvmType::Integer && v.size == 8) v.type.bits = 32, v.size = 4;
    if (mistake == "hidden_as_this") // each hidden argument taken for `this`
        for (LlvmValue& v : call.params)
            if (v.what == LlvmValue::Vtt || v.what == LlvmValue::MostDerived || v.what == LlvmValue::DeletingFlags) v.what = LlvmValue::This, v.type = {LlvmType::Pointer, 64};
    if (mistake == "returned_this_left_out" && r.size() == 1 && r[0].what == LlvmValue::This) r.clear();
    return call;
}

class Calls {
public:
    Calls(const Request& request, bool llvm)
        : request_(request), llvm_(llvm), mistake_(request.mistake), session_(request.session), abi_(request.abi), real_(request.real), random_(request.seed), generator_(context_, request.real, request.seed) {}

    Context& context() { return context_; }
    Random& random() { return random_; }
    Generator& generator() { return generator_; }

    // Whether the program can make, pass and destroy a value of the type.
    bool passable(QualType t) const {
        if (!is_record(t)) return true;
        const Record& r = *t.type->record;
        const Result<RecordTraits> traits = record_traits(real_, r);
        if (!traits || traits->abstract || traits->dtor.state != Member::Usable) return false;
        for (Access access : {r.default_ctor_access, r.copy_ctor_access, r.move_ctor_access, r.dtor_access})
            if (access != Access::Public) return false; // a class around it may do what this program may not
        // An explicit copy or move passes nothing by value, and what is left of the class may not either.
        bool is_explicit = r.copy_ctor_explicit || r.move_ctor_explicit;
        for (const CopyFunction& f : r.more_copy_ctors) is_explicit |= f.is_explicit;
        if (is_explicit) return false;
        return (can_be_copied(r) || (r.has_other_ctors && r.other_ctors == OtherCtors::Written && abi_.target.cxx_std >= 17)) && writable(r) && copied_from_bytes(r) && destroyed_from_bytes(r);
    }
    // Before C++17 a call's result is moved into its variable, at least on paper.
    bool returnable(QualType t) const {
        if (!passable(t)) return false;
        if (!is_record(t) || abi_.target.cxx_std >= 17) return true;
        const Record& r = *t.type->record;
        return !copied_only(r) && !crashes_when_moved(r) && moved_from_bytes(r);
    }

    // Whether the compilers let it through `...`. Clang and C++03 only allow plain data. That the library declines it does not
    // matter here: add() counts that.
    bool variadic(QualType t) const {
        if (is_reference(t) || t.type->kind == TypeKind::Atomic) return false; // reading an _Atomic gives its value
        if (!is_record(t)) return true;
        const Result<RecordTraits> traits = record_traits(real_, *t.type->record);
        return traits->trivially_copyable && traits->standard_layout && traits->default_ctor.state == Member::Usable &&
               traits->default_ctor.trivial && traits->trivial_for_calls;
    }

    // Whether what is asked now is only there for the seed's count.
    void of_seed(bool is) { program_.of_seed = is; }
    // Once, whatever the part: see Request::asks.
    void skip(const std::string& why) {
        if (request_.asks(question_++)) Asking(program_, "a type").skipped(why);
    }

    void add(const Signature& s) {
        if (request_.drops_group() && s.member) return; // a mistake
        const bool asked = request_.asks(question_++);
        const Record* self = nullptr;
        const std::string id = std::to_string(program_.cases);
        Function* f = nullptr;
        if (s.member) {
            f = context_.new_function();
            f->name = "f";
            f->kind = FunctionKind::Method;
            f->type = context_.function(s.type)->function;
            Record* r = context_.new_record();
            r->name = "M" + id;
            r->complete = true;
            r->methods.push_back(f);
            f->scope = context_.scope_of(r);
            self = r;
        }
        const Result<CallPlan> plan = s.structor ? call_plan(session_, *s.structor, s.variant, s.extra) : f ? call_plan(session_, *f, StructorVariant::Complete, s.extra) : call_plan(session_, s.type, nullptr, s.extra);
        const Result<LlvmCall> written = plan && llvm_ ? llvm_call(session_, s.type, *plan) : Result<LlvmCall>(LlvmCall());
        if (!plan || !written) {
            if (!asked) return;
            Asking asking(program_, "a call of " + spell(context_.function(s.type)) + extra_text(s));
            if (llvm_ && !plan) return asking.skipped("the calls check counts what the library has no plan for");
            return asking.declined(plan ? written.error() : plan.error());
        }
        std::vector<QualType> args = s.type.params;
        args.insert(args.end(), s.extra.begin(), s.extra.end());
        const bool has_result = s.type.result.type->kind != TypeKind::Void;
        if (!asked) { // another part asks it: only draws the same random numbers, so that all parts go on with the same questions
            for (QualType t : args) value_of(t);
            if (has_result) value_of(s.type.result);
            return;
        }
        if (llvm_) add_llvm(id, *plan, s.type.params.size(), mistaken(*written, mistake_), program_);
        ++program_.cases;
        for (QualType t : args) need(t);
        need(s.type.result);
        if (self) body_ += define(*self);

        std::string setup;
        raw_.clear();
        shown_.clear();
        std::string values = "static const LrValue lr_values_" + id + "[] = {";
        for (size_t i = 0; i < args.size(); ++i) {
            const Value v = value_of(args[i]);
            std::string bytes = text(v.bytes), mask = text(v.mask);
            size_t size = v.bytes.size();
            if (i >= s.type.params.size() && (is_integer(args[i]) || args[i].type->kind == TypeKind::Float)) {
                const std::string buffer = "lr_promoted_" + id + "_" + std::to_string(i);
                body_ += "static LrByte " + buffer + "[16];\n";
                setup += "    lr_promote<" + spell(args[i]) + ">(" + buffer + ", " + bytes + ");\n";
                raw_[i] = bytes;
                size = 0;
                for (const Part& p : plan->args[i].parts) size = static_cast<size_t>(p.value_offset + p.size);
                bytes = buffer;
                mask = text(std::string(size, '\xff'));
            }
            shown_.push_back(raw_.count(i) || shows(v));
            values += value_row(plan->args[i], size, bytes, mask, args[i]);
        }
        const Value result = has_result ? value_of(s.type.result) : Value();
        shown_.push_back(plan->returns_this || shows(result));
        if (plan->returns_this) values += value_row(plan->result, 8, text("\x11\x22\x33\x44\x55\x66\x77\x08"), text(std::string(8, '\xff')), s.type.result) + "};\n";
        else values += value_row(plan->result, result.bytes.size(), text(result.bytes), text(result.mask), s.type.result) + "};\n";

        unsigned part_count = 0;
        const std::string parts = "static const LrPart lr_parts_" + id + "[] = {" + part_rows(*plan, part_count);
        body_ += values + parts + (part_count ? "" : "{}") + "};\n";

        if (!s.structor) body_ += caller(s, args, id, setup);
        else if (!setup.empty()) promotions_ += setup; // no caller does it
        // va_start needs a named parameter, and only reads the platform's own convention.
        const bool callable = !s.structor && (!s.type.variadic || (!s.type.params.empty() && s.type.conv == CallConv::Default));
        std::string address = "nullptr", method = "nullptr";
        if (callable) {
            body_ += callee(s, args, id);
            if (self) {
                method = "lr_method_" + id;
                body_ += "static void* " + method + "() { return lr_method(&M" + id + "::f); }\n";
            } else {
                address = "reinterpret_cast<void*>(&lr_callee_" + id + ")";
            }
        }
        Asking(program_, "a call").compare("", comparisons(s, *plan, args, callable));
        runs_.push_back("    lr_try(lr_cases[" + std::to_string(runs_.size()) + "]);\n");
        const char* const kinds[] = {" complete", " base", " deleting", " vector deleting"};
        const std::string kind = !s.structor ? self ? " member " : " "
                                             : std::string(kinds[static_cast<int>(s.variant)]) + (s.structor->kind == FunctionKind::Constructor ? " constructor " : " destructor ");
        table_ += "    {\"" + id + kind + spell(context_.function(s.type)) + extra_text(s) +
                  "\", lr_parts_" + id + ", " + std::to_string(part_count) + ", lr_values_" + id + ", " +
                  std::to_string(args.size()) + ", " + std::to_string(plan->stack_size) + ", " + std::to_string(plan->stack_used) + ", " +
                  std::to_string(plan->stack_align) + ", " + std::to_string(plan->callee_pops) + ", " +
                  (plan->set_vector_count ? "1" : "0") + ", " + (s.structor ? "nullptr" : "lr_caller_" + id) + ", " + address + ", " + method + ", " +
                  std::to_string(s.type.params.size()) + (plan->returns_this ? ", true" : ", false") +
                  (may_lose(s.type.result, plan->result) ? ", true" : ", false") +
                  (llvm_ ? ", reinterpret_cast<void*>(&lr_take_" + id + "), &lr_give_" + id + ", &lr_both_" + id + ", " +
                           std::to_string(slot_align(*written)) + ", " + std::to_string(widened(*written)) + "ull, " +
                           (written->result.size() == 1 && is_widened(written->result[0]) ? "true" : "false") : "") + "},\n";
    }

    Program finish() {
        const std::string declared = program_.source; // by add_llvm
        program_.source = prelude();
        if (llvm_) program_.source += "#define LR_LLVM\n";
        add_stubs(abi_, program_);
        program_.source += kCallsRuntime + declared;
        if (llvm_) program_.llvm = llvm_prelude() + program_.llvm;
        for (const Enum* e : generator_.enums()) program_.source += define(*e);
        std::string late;
        for (const Record* r : generator_.records()) {
            if (!needed_.count(r)) continue;
            program_.source += define(*r, [&](const Function& f) {
                return f.kind == FunctionKind::Destructor ? "{ lr_destroyed(this, \"" + r->name + "\"); }" : std::string();
            });
            if (!r->complete) continue;
            (r->copies_defined_early ? program_.source : late) += writable(*r) ? copies(*r) : "";
        }
        program_.source += late;
        program_.source += body_ + "\nstatic const LrCase lr_cases[] = {\n" + table_ +
                           "};\n" + run_all(request_, runs_, "    volatile char deep[65536];\n    deep[0] = 0;\n    lr_catch_crashes(lr_crashed);\n" + promotions_);
        return program_;
    }

private:
    static bool shows(const Value& v) { return v.mask.find_first_not_of('\0') != std::string::npos; }

    // How many comparisons lr_try() makes of a call: in each direction one of the call as such, and one of each argument, of what is
    // hidden and of the result, if anything of it can be seen there. An argument without data is only seen by C++, which counts them.
    unsigned comparisons(const Signature& s, const CallPlan& plan, const std::vector<QualType>& args, bool callable) const {
        const auto ends = [&](size_t i) { return is_record(args[i]) && args[i].type->record->dtor == Special::UserProvided; }; // and says so
        // Of all arguments, those among the first `named` that arrive as data or as an address, and those that C++ destroys.
        const auto arrive = [&](size_t named, bool destroys) {
            unsigned n = 0;
            for (size_t i = 0; i < args.size(); ++i)
                n += (i < named && (plan.args[i].mode == ArgPlan::Pointer || (plan.args[i].mode == ArgPlan::Direct && shown_[i]))) || (destroys && ends(i));
            return n;
        };
        const size_t all = args.size(), named = s.type.params.size();
        const bool slot = plan.result.mode == ArgPlan::Pointer, back = plan.result.mode != ArgPlan::Ignore && shown_[all];
        const unsigned hidden = 1 + static_cast<unsigned>(plan.hidden.size()); // the call, `this`, the slot and the others
        const unsigned used = s.type.result.type->kind != TypeKind::Void && !s.discarded;
        const unsigned called = callable ? 1 + static_cast<unsigned>(all) + s.member + back : 0; // a C++ function
        if (!llvm_) return 2 * (hidden + arrive(all, true) + used) + (callable ? called + (slot && !plan.result.parts.empty()) : 0);
        return (s.structor ? 0 : 2 * (hidden + arrive(named, true) + used)) + called + 2 * (hidden + arrive(named, false) + back) + hidden + arrive(all, false) + back;
    }

    bool can_be_copied(const Record& r) const {
        const Result<RecordTraits> t = record_traits(real_, r);
        return t->move_ctor.state == Member::Usable || t->copy_ctor.state == Member::Usable;
    }
    // Without a copy or a move C++17 still passes and returns a value made on the spot: by the class's other constructor.
    bool has_own_copy(const Record& r) const {
        for (const CopyFunction& f : r.more_copy_ctors)
            if (f.written == Special::UserProvided) return true;
        return r.copy_ctor == Special::UserProvided || r.move_ctor == Special::UserProvided || !can_be_copied(r);
    }

    // Whether the copies the class writes itself can get a body here: one that starts by default constructing every part.
    bool writable(const Record& r) const {
        for (const Record* part : parts_of(r))
            if (!writable(*part)) return false;
        if (!r.complete || !has_own_copy(r) || r.tag == Tag::Union) return true;
        Record plain = r;
        plain.default_ctor = plain.copy_ctor = plain.move_ctor = Special::Implicit;
        plain.has_other_ctors = false;
        plain.more_copy_ctors.clear();
        const Result<RecordTraits> t = record_traits(real_, plain);
        return t && t->default_ctor.state == Member::Usable;
    }

    // The values here are made from bytes, without vtable pointers. A copy that the compiler wrote looks for a virtual base
    // through one; those of copies() do not.
    bool copied_from_bytes(const Record& r) const {
        if (!can_be_copied(r)) return true;
        bool written = false; // the one that source() asks for: a template does not keep the compiler from writing its own, which is then chosen
        if (record_traits(real_, r)->copy_ctor.state == Member::Usable) {
            for (const CopyFunction& f : r.more_copy_ctors)
                written |= r.copy_ctor == Special::Implicit && !f.is_template && f.takes != CopyFunction::MovedRef && f.takes != CopyFunction::ConstMovedRef;
            written |= r.copy_ctor == Special::UserProvided;
        } else {
            written = r.move_ctor == Special::UserProvided || (r.move_ctor == Special::Implicit && r.copy_ctor != Special::Implicit);
        }
        return written || parts_from_bytes(r, false);
    }
    // The same of its move, which the compiler may write although the class has a copy of its own. Without a move it is the copy again.
    bool moved_from_bytes(const Record& r) const {
        return r.move_ctor == Special::UserProvided || record_traits(real_, r)->move_ctor.state != Member::Usable || parts_from_bytes(r, true);
    }
    bool parts_from_bytes(const Record& r, bool moved) const {
        for (const Base& b : r.bases)
            if (b.is_virtual) return false;
        for (const Record* part : parts_of(r))
            if (!copied_from_bytes(*part) || (moved && !moved_from_bytes(*part))) return false;
        return true;
    }

    // GCC destroys the elements of an array through their vtables; every other part is destroyed by name.
    bool destroyed_from_bytes(const Record& r) const {
        if (abi_.target.compiler != Compiler::Gcc) return true;
        for (const Field& f : r.fields) {
            const Record* const element = f.type.type->kind == TypeKind::Array ? record_of(f.type) : nullptr;
            if (element && has_virtual_dtor(*element)) return false;
        }
        for (const Record* part : parts_of(r))
            if (!destroyed_from_bytes(*part)) return false;
        return true;
    }

    // A deleted move is still chosen for a value that is about to end.
    bool copied_only(const Record& r) const { return record_traits(real_, r)->move_ctor.state == Member::Deleted; }

    // MSVC 19.43 and 19.50 crash on the implicit move of a class with an array of classes that have a copy and no move.
    bool crashes_when_moved(const Record& r) const {
        if (abi_.target.compiler != Compiler::Msvc) return false;
        for (const Record* part : parts_of(r))
            if (record_traits(real_, *part)->move_ctor.state == Member::Absent || crashes_when_moved(*part)) return true;
        return false;
    }

    void need(QualType t) {
        if (t.type->member_of) need(context_.record(t.type->member_of));
        if (t.type->kind == TypeKind::Array || t.type->kind == TypeKind::Atomic) need(t.type->element);
        if (!is_record(t) || !needed_.insert(t.type->record).second) return;
        for (const Field& f : t.type->record->fields) need(f.type);
        const Scope* const scope = t.type->record->scope;
        if (scope && scope->kind == ScopeKind::Record) need(context_.record(scope->record)); // which has to name it first
        for (const Base& b : t.type->record->bases) need(context_.record(b.record));
    }

    std::string copies(const Record& r) const {
        const std::string& n = r.name;
        std::string s;
        const std::string body = " { memcpy(static_cast<void*>(this), &from, sizeof *this); }\n";
        if (r.copy_ctor == Special::UserProvided) s += "inline " + n + "::" + n + "(const " + n + "& from)" + body;
        if (r.move_ctor == Special::UserProvided) s += "inline " + n + "::" + n + "(" + n + "&& from)" + body;
        for (const CopyFunction& f : r.more_copy_ctors)
            if (f.written == Special::UserProvided)
                s += (f.is_template ? "template <class T, class> inline " : "inline ") + n + "::" + n + "(" + spell_taken(f.takes, n) +
                     " from) { memcpy(static_cast<void*>(this), const_cast<" + n + "*>(&from), sizeof *this); }\n";
        if (r.has_other_ctors && r.other_ctors == OtherCtors::Written && !can_be_copied(r))
            s += "inline " + n + "::" + n + "(LrOther* from) { memcpy(static_cast<void*>(this), from, sizeof *this); }\n";
        return s;
    }

    static std::string extra_text(const Signature& s) {
        std::string out;
        for (QualType t : s.extra) out += (out.empty() ? " with " : ", ") + spell(t);
        return out + (s.discarded ? ", its result discarded" : "");
    }

    static std::string text(const std::string& bytes) {
        const char* const digits = "0123456789abcdef";
        std::string s = "(const LrByte*)\"";
        for (char c : bytes) {
            s += "\\x";
            s += digits[(c >> 4) & 15];
            s += digits[c & 15];
        }
        return s + "\"";
    }

    // With /O2 a __vectorcall function of cl 19.30 can lose such a result: its listing says `mov xmm0, DWORD PTR [rcx]`, which no
    // processor has, and xmm0 keeps what was in it. 19.34 writes `movss xmm0, ...` there, and 19.31 to
    // 19.33 are right, too. The caller does read xmm0 with both. Seen for classes of 4 and 8 bytes with a copy constructor and a destructor written by the user.
    bool may_lose(QualType t, const ArgPlan& result) const {
        const Target& target = abi_.target;
        return target.compiler == Compiler::Msvc && target.compiler_major == 19 && target.compiler_minor == 30 && is_record(t) &&
               result.mode == ArgPlan::Direct && result.parts[0].reg_class == RegClass::Float && result.parts.back().value_offset + result.parts.back().size <= 8 &&
               t.type->record->copy_ctor == Special::UserProvided && t.type->record->dtor == Special::UserProvided;
    }
    static uint64_t widened(const LlvmCall& call) {
        uint64_t bits = 0;
        for (size_t i = 0; i < call.fixed; ++i)
            if (is_widened(call.params[i]) && call.params[i].arg < 64) bits |= uint64_t{1} << call.params[i].arg;
        return bits;
    }
    // What LLVM may rely on of the slot that a caller hands to it.
    static uint64_t slot_align(const LlvmCall& call) {
        for (const LlvmValue& v : call.params)
            if (v.sret) return v.align;
        return 1;
    }

    Value value_of(QualType type) {
        Value v;
        const size_t size = static_cast<size_t>(layout_of(session_, type)->size);
        v.bytes.assign(size, '\0');
        v.mask.assign(size, '\0');
        fill(type, 0, v);
        if (type.type->kind == TypeKind::NullPtr) v.mask.assign(size, '\xff'); // as an argument it is a null pointer
        return v;
    }

    // Random bytes that are a valid value of the type: no signalling NaN, no bool other than 0 and 1.
    void fill(QualType type, size_t at, Value& v) {
        const Type& t = *type.type;
        if (t.kind == TypeKind::Atomic) return fill(t.element, at, v);
        const size_t size = static_cast<size_t>(layout_of(session_, type)->size);
        if (t.kind == TypeKind::Array || t.kind == TypeKind::Complex) {
            const size_t count = t.kind == TypeKind::Complex ? 2 : static_cast<size_t>(t.count);
            for (size_t i = 0; i < count; ++i) fill(t.element, at + i * (size / count), v);
            return;
        }
        if (t.kind == TypeKind::Record) {
            const Result<RecordLayout> l = record_layout(session_, *t.record);
            for (size_t i = 0; i < t.record->bases.size(); ++i)
                fill(context_.record(t.record->bases[i].record), at + static_cast<size_t>(l->base_offsets[i]), v);
            for (size_t i = 0; i < t.record->fields.size(); ++i) {
                const Field& f = t.record->fields[i];
                const size_t bit = at * 8 + static_cast<size_t>(l->field_bit_offsets[i]);
                if (!f.is_bitfield) fill(f.type, bit / 8, v);
                for (size_t b = bit; f.is_bitfield && !f.name.empty() && b < bit + f.bit_width; ++b) {
                    v.mask[b / 8] = static_cast<char>(v.mask[b / 8] | 1 << b % 8);
                    v.bytes[b / 8] = static_cast<char>(v.bytes[b / 8] ^ random_.below(2) << b % 8);
                }
            }
            return;
        }
        if (t.kind == TypeKind::NullPtr) return; // inside a class nobody copies it: it has no value to keep
        for (size_t i = at; i < at + size; ++i) {
            v.bytes[i] = static_cast<char>(random_.next());
            v.mask[i] = '\xff';
        }
        const auto exponent = [&](size_t top) { // away from the values that mean infinity or NaN
            v.bytes[at + top] = static_cast<char>((v.bytes[at + top] & 0x80) | 0x41);
        };
        const bool x87 = t.kind == TypeKind::LongDouble && abi_.facts.long_double_format == FloatFormat::X87;
        if (t.kind == TypeKind::Bool) {
            v.bytes[at] = static_cast<char>(v.bytes[at] & 1);
        } else if (x87) {
            v.bytes[at + 7] = static_cast<char>(v.bytes[at + 7] | 0x80); // the integer bit is explicit
            exponent(9);
            for (size_t i = at + 10; i < at + size; ++i) v.mask[i] = '\0';
        } else if (t.kind == TypeKind::Float || t.kind == TypeKind::Double || t.kind == TypeKind::LongDouble ||
                   t.kind == TypeKind::Float128) {
            exponent(size - 1);
        } else if (t.kind == TypeKind::MemberPointer && abi_.facts.cxx_abi == CxxAbi::Microsoft) {
            for (size_t i = at; i < at + size; ++i) v.bytes[i] = '\0'; // only null: any other may need an adjustment
            // With several bases it is a pointer and one int. The rest is padding, unless a virtual base adds another int.
            // Of a class that is not complete it has all three.
            const std::vector<Base>& bases = t.member_of->bases;
            const bool shared = std::any_of(bases.begin(), bases.end(), [](const Base& b) { return b.is_virtual; });
            for (size_t i = at + (size == 24 ? 20 : 12); size >= 16 && !shared && i < at + size; ++i) v.mask[i] = '\0';
        }
    }

    // An expression for the value of argument `arg` (a number, or LR_RESULT), as something to pass or return. Adds to
    // `setup` what has to come before it.
    std::string source(QualType t, const std::string& arg, const std::string& raw, std::string& setup) const {
        const std::string type = spell(t);
        if (is_reference(t)) return "static_cast<" + type + ">(*static_cast<" + spell(t.type->element) + "*>(lr_address(" + arg + ")))";
        if (!is_record(t)) return raw.empty() ? "lr_load<" + type + ">(" + arg + ")" : "LrIo<" + type + ">::load(" + raw + ")";
        if (!can_be_copied(*t.type->record)) return type + "(lr_other(" + arg + "))";
        setup += "    LrObject<" + type + "> o" + arg + "(" + arg + ");\n";
        // Copied rather than moved where possible: see crashes_when_moved.
        const bool copy = record_traits(real_, *t.type->record)->copy_ctor.state == Member::Usable;
        return "static_cast<" + type + (copy ? " const&" : "&&") + ">(o" + arg + ".value)";
    }

    std::string caller(const Signature& s, const std::vector<QualType>& args, const std::string& id, std::string setup) const {
        std::string passed, tail;
        for (size_t i = 0; i < args.size(); ++i) {
            const auto raw = raw_.find(i);
            const std::string n = std::to_string(i);
            const std::string from = source(args[i], n, raw == raw_.end() ? "" : raw->second, setup);
            if (is_reference(args[i]) || is_record(args[i])) {
                passed += (i ? ", " : "") + from;
            } else {
                setup += "    " + spell(args[i]) + " a" + n + " = " + from + ";\n";
                passed += (i ? ", a" : "a") + n;
            }
        }
        std::string call;
        if (s.member) {
            setup += "    M" + id + " object;\n    lr_object = &object;\n    typedef " + spell(context_.function(s.type)) +
                     " M" + id + "::*Method;\n";
            call = "(object.*lr_captured_method<Method>())(" + passed + ")";
        } else {
            call = "reinterpret_cast<" + spell(context_.pointer(context_.function(s.type))) + ">(lr_target)(" + passed + ")";
        }
        const std::string done = "    lr_check_destroyed(false);\n";
        if (s.discarded || s.type.result.type->kind == TypeKind::Void) call = "    " + call + ";\n" + done;
        else call = "    " + spell(s.type.result) + " r = " + call + ";\n" + done + report(s.type.result, "r", "LR_RESULT");
        return "static void lr_caller_" + id + "() {\n" + setup + call + "}\n";
    }

    // Hands a received value to lr_got.
    static std::string report(QualType t, const std::string& name, const std::string& arg) {
        if (is_reference(t)) return "    { const void* p = &" + name + "; lr_got(" + arg + ", p, 0); }\n";
        if (is_record(t)) return "    lr_got(" + arg + ", " + name + ", 0);\n";
        // The copy is what gets an address, so that the value itself can stay in its register.
        return "    { long long wide = " + (is_integer(t) ? "static_cast<long long>(" + name + ")" : "0") + "; " + spell(t) +
               " copy = " + name + "; lr_got(" + arg + ", copy, wide); }\n";
    }

    std::string callee(const Signature& s, const std::vector<QualType>& args, const std::string& id) const {
        std::string out = s.member ? "    lr_this(this);\n" : "";
        const size_t named = s.type.params.size();
        if (s.type.variadic) out += "    va_list list;\n    va_start(list, p" + std::to_string(named - 1) + ");\n";
        for (size_t i = 0; i < args.size(); ++i) {
            const std::string n = std::to_string(i);
            if (i < named) {
                out += report(args[i], "p" + n, n);
            } else {
                out += "    { typedef LrPromote<" + spell(args[i]) + ">::type T; T v = va_arg(list, T); lr_got(" + n +
                       ", v, LrIo<T>::widen(v)); }\n";
            }
        }
        if (s.type.variadic) out += "    va_end(list);\n";
        if (s.type.result.type->kind != TypeKind::Void) {
            const QualType r = s.type.result;
            const bool narrowed = is_integer(r) && r.type->kind != TypeKind::Bool;
            const std::string from = narrowed ? "static_cast<" + spell(r) + ">(lr_wide(LR_RESULT))"
                                              : source(r, "LR_RESULT", "", out);
            out += "    return " + from + ";\n";
        }
        return "LR_CALLEE " + (s.member ? spell_head(s.type, "M" + id + "::f") : "static " + spell_head(s.type, "lr_callee_" + id)) + " {\n" +
               out + "}\n";
    }

    const Request& request_;
    size_t question_ = 0;
    const bool llvm_;
    const std::string mistake_;
    const Session& session_;
    const Abi& abi_;  // asked for the answers under test
    const Abi& real_; // asked for what the compiler accepts
    Random random_;
    mutable Context context_; // spelling a type may intern it
    Generator generator_;
    Program program_;
    std::string body_, table_;
    std::string promotions_;
    std::vector<std::string> runs_;
    std::vector<bool> shown_; // of the arguments, then of the result: whether any bit of it means something
    std::map<size_t, std::string> raw_; // variadic arguments: the value before promotion
    std::set<const Record*> needed_;
};

template <size_t Count, TypeKind kind = TypeKind::Double> bool doubles(const Record& r, const ArgPlan&) {
    return r.tag != Tag::Union && r.bases.empty() && r.fields.size() == Count &&
           std::all_of(r.fields.begin(), r.fields.end(),
                       [](const Field& f) { return f.type.type->kind == kind && !f.is_bitfield; });
}

bool two_integers(const Record&, const ArgPlan& p) {
    return p.parts.size() == 2 && p.parts[0].reg_class == RegClass::Int && p.parts[1].reg_class == RegClass::Int;
}

// Data only in the second 8 bytes, in one register of that kind.
template <RegClass kind>
bool half_empty(const Record&, const ArgPlan& p) {
    return p.parts.size() == 1 && p.parts[0].reg_class == kind && p.parts[0].value_offset == 8;
}

// Every scalar type, and the types that are neither scalar nor class.
std::vector<QualType> plain_types(const Abi& abi, Calls& calls, const std::vector<const Record*>& inheritance) {
    Context& c = calls.context();
    std::vector<QualType> types;
    for (int k = static_cast<int>(TypeKind::Bool); k <= static_cast<int>(TypeKind::LastScalar); ++k)
        if (has_scalar(abi.target, static_cast<TypeKind>(k))) types.push_back(c.scalar(static_cast<TypeKind>(k)));
    types.push_back(c.pointer(c.scalar(TypeKind::Void)));
    types.push_back(c.lvalue_ref(c.scalar(TypeKind::Int)));
    types.push_back(c.rvalue_ref(c.scalar(TypeKind::Double)));
    for (const Enum* e : calls.generator().enums()) types.push_back(c.enumeration(e));
    FunctionType method;
    method.result = c.scalar(TypeKind::Int);
    for (const Record* of : inheritance) {
        types.push_back(c.member_pointer(of, c.scalar(TypeKind::Int)));
        types.push_back(c.member_pointer(of, c.function(method)));
    }
    const auto vector = [&](TypeKind k, uint64_t n) { types.push_back(c.vector(c.scalar(k), n)); };
    vector(TypeKind::Float, 4);
    vector(TypeKind::Double, 2);
    vector(TypeKind::LongLong, 2);
    if (abi.facts.gnu_vectors) {
        vector(TypeKind::SChar, 16);
        vector(TypeKind::Float, 2);
        vector(TypeKind::Int, 2);
        for (TypeKind k : {TypeKind::Int, TypeKind::Float, TypeKind::Double, TypeKind::LongDouble}) types.push_back(c.complex(c.scalar(k)));
    }
    if (abi.facts.max_padded_atomic) {
        for (int k = static_cast<int>(TypeKind::Bool); k <= static_cast<int>(TypeKind::LastScalar); ++k)
            if (has_scalar(abi.target, static_cast<TypeKind>(k)) && k != static_cast<int>(TypeKind::Float16) && layout_of(abi, c.scalar(static_cast<TypeKind>(k)))->size <= 8) types.push_back(c.atomic(c.scalar(static_cast<TypeKind>(k))));
        types.push_back(c.atomic(c.pointer(c.scalar(TypeKind::Void))));
        for (const Enum* e : calls.generator().enums()) types.push_back(c.atomic(c.enumeration(e)));
    }
    return types;
}

// The classes to pass: all that have at most two fields or are homogeneous, and samples of the rest. `few` are those that
// go through every convention. What the seed and its count add is `sampled`: apart, so that all others stay the same cases.
std::vector<QualType> class_types(const Request& request, Calls& calls, std::vector<QualType>& few, std::vector<QualType>& sampled,
                                  std::vector<const Record*>& inheritance) {
    Generator& g = calls.generator();
    std::vector<QualType> chosen;
    size_t from = 0;
    bool random = false;
    const auto take = [&](unsigned samples, size_t max_fields) {
        const size_t to = g.records().size();
        for (size_t i = from; i < to; ++i) {
            const QualType t = calls.context().record(g.records()[i]);
            const bool always = !random && g.records()[i]->fields.size() <= max_fields;
            if (!always && !random && calls.random().below(static_cast<unsigned>(to - from)) >= samples) continue;
            calls.of_seed(!always);
            if (calls.passable(t)) (always ? chosen : sampled).push_back(t);
            else calls.skip("no program can make, pass and destroy a value of this class");
        }
        calls.of_seed(false);
        from = to;
    };
    g.every_small_record();
    take(request.count / 5, 2);
    g.every_empty();
    g.every_copied();
    g.every_unnamed();
    g.every_almost_plain();
    g.every_null();
    g.every_long_double();
    g.every_with_base();
    inheritance = g.every_inheritance();
    g.every_odd_size();
    const size_t before = chosen.size();
    g.every_own_empty_array();
    take(0, 9);
    few.assign(chosen.begin() + before, chosen.end());
    g.every_homogeneous();
    g.every_atomic(true);
    g.every_destroyed();
    g.every_aligned();
    g.every_trivial_abi();
    g.every_overlapping_type(true);
    g.every_copy_function(false);
    g.every_class_inside(); // whose copies only some may use
    take(0, 9);
    g.every_special_member();
    take(request.count / 2, 0);
    random = true;
    g.random_records(request.count / 2, Features());
    take(0, 99);
    return chosen;
}

// The constructors and destructors of a class, with a virtual base and without, for each list of arguments: what is hidden
// comes before the arguments, behind them, or on the stack.
void structors(Calls& calls, const Request& request, const std::vector<QualType>& known, const std::vector<QualType>& classes, bool of_seed = false) {
    Context& c = calls.context();
    const bool microsoft = request.real.facts.cxx_abi == CxxAbi::Microsoft;
    const QualType none = c.scalar(TypeKind::Void), integer = c.scalar(TypeKind::Int), real = c.scalar(TypeKind::Double);
    std::vector<Signature> lists;
    for (size_t many = 0; many < (of_seed ? 0u : 11u); ++many)
        for (QualType t : {integer, real}) {
            Signature s;
            s.type.params.assign(many, t);
            lists.push_back(s);
            s.type.params.insert(s.type.params.begin(), t);
            s.type.variadic = true;
            s.extra = {integer, real};
            lists.push_back(s);
        }
    const size_t numbers_only = lists.size();
    std::vector<QualType> types = known;
    for (size_t i = 0; i < classes.size(); i += 1 + classes.size() / 50) types.push_back(classes[i]);
    for (size_t i = 0; i < types.size(); ++i) {
        Signature s;
        s.type.params.assign(i % 8, integer);
        s.type.params.push_back(types[i]);
        s.type.params.push_back(real);
        lists.push_back(s);
    }
    for (bool virtual_base : {false, true}) {
        if (of_seed && !virtual_base) continue; // that class has only the lists of numbers
        Record* const base = c.new_record();
        base->name = of_seed ? "LrSeedBase" : virtual_base ? "LrVirtualBase" : "LrPlainBase";
        base->complete = true;
        Record* const r = c.new_record();
        r->name = of_seed ? "LrBelowSeed" : virtual_base ? "LrBelowVirtual" : "LrBelowPlain";
        r->complete = r->has_other_ctors = true;
        r->dtor = Special::UserProvided;
        Base b;
        b.record = base;
        b.is_virtual = virtual_base;
        r->bases.push_back(b);
        const auto each = [&](FunctionKind kind, Signature s, std::initializer_list<StructorVariant> variants) {
            Function* const f = c.new_function();
            s.type.result = none;
            f->kind = kind;
            f->is_virtual = kind == FunctionKind::Destructor;
            f->type = c.function(s.type)->function;
            f->scope = c.scope_of(r);
            r->methods.push_back(f);
            s.structor = f;
            for (StructorVariant v : variants) {
                s.variant = v;
                calls.add(s);
            }
        };
        const StructorVariant all = StructorVariant::Complete, part = StructorVariant::Base;
        if (microsoft) each(FunctionKind::Destructor, Signature(), {all, part, StructorVariant::Deleting, StructorVariant::VectorDeleting});
        else each(FunctionKind::Destructor, Signature(), {all, part, StructorVariant::Deleting});
        for (size_t i = 0; i < (virtual_base ? lists.size() : numbers_only); ++i) { // without one nothing is hidden but `this`
            const Signature& s = lists[i];
            if (microsoft) each(FunctionKind::Constructor, s, {all});
            else each(FunctionKind::Constructor, s, {all, part});
        }
    }
}

// Classes with an array without elements: declined where the class itself travels, and answered where only its address does: for one
// with a copy or a destructor of its own, for a result in a hidden slot, as `this` and for a pointer. Returns what is wrong. Asked
// with the real facts, so that a wrong one cannot show itself here. That the answers are right is seen in calls.
std::string refusals(const Request& request, Calls& calls, Program& program) {
    if (request.real.facts.call_rules == CallRules::Unknown) return ""; // everything is declined
    Context& c = calls.context();
    const QualType none = c.scalar(TypeKind::Void), integer = c.scalar(TypeKind::Int);
    const size_t from = calls.generator().records().size();
    calls.generator().every_empty_array();
    calls.generator().every_own_empty_array();
    unsigned travel = 0, by_address = 0;
    for (size_t i = from; i < calls.generator().records().size(); ++i) {
        const Record* const r = calls.generator().records()[i];
        if (!holds_empty_array(*r)) continue; // the elements of the others
        const QualType t = c.record(r);
        const Result<RecordTraits> traits = record_traits(request.real, *r);
        if (!traits) {
            if (request.part == 0) program.decline(traits.error().message);
            continue;
        }
        const bool travels = traits->trivial_for_calls;
        ++(travels ? travel : by_address);
        for (int way = 0; way < 5; ++way) { // an argument, a result, for `...`; by address, of a member function
            FunctionType type;
            type.result = way == 1 ? t : none;
            type.variadic = way == 2;
            type.params.push_back(way == 0 ? t : way == 3 ? c.pointer(t) : integer);
            const Result<CallPlan> plan = call_plan(request.real, type, way == 4 ? r : nullptr,
                                                    way == 2 ? std::vector<QualType>(1, t) : std::vector<QualType>());
            const bool declined = !plan || (request.mistake == "own_empty_arrays_declined" && way < 2);
            // What Microsoft's compiler returns through the slot it may still pass in registers.
            const bool in_slot = way == 1 && plan && plan->result.mode == ArgPlan::Pointer;
            if (way < 3 && (way == 2 || travels) && plan && !in_slot) return r->name + ", whose array without elements it passes by value";
            if (way < 2 && !travels && declined) return r->name + ", which it declines, though only its address is passed";
            if (way < 2 && !travels && !in_slot && plan->args[0].mode != ArgPlan::Pointer) return r->name + ", which it does not pass by address";
            if (!plan && plan.error().code != Errc::Unsupported) return r->name + ": " + plan.error().message;
            if (way < 3 && !plan && request.part == 0) program.decline(plan.error().message);
            if (way >= 3 && !plan) return r->name + " by address: " + plan.error().message;
        }
        Function constructor;
        constructor.kind = FunctionKind::Constructor;
        constructor.scope = c.scope_of(r);
        FunctionType type;
        type.result = none;
        constructor.type = c.function(type)->function;
        const Result<CallPlan> plan = call_plan(request.real, constructor, StructorVariant::Complete, std::vector<QualType>());
        if (!plan) return "a constructor of " + r->name + ": " + plan.error().message;
    }
    return travel && by_address ? "" : "classes with an array without elements: none that travels, or none that goes by address, was asked for";
}

Program check(const Request& request, bool llvm) {
    Calls calls(request, llvm);
    Context& c = calls.context();
    Random& random = calls.random();
    const AbiFacts& f = request.abi.facts;
    const QualType integer = c.scalar(TypeKind::Int), real = c.scalar(TypeKind::Double), none = c.scalar(TypeKind::Void);
    std::vector<QualType> few, sampled;
    std::vector<const Record*> inheritance;
    std::vector<QualType> classes = class_types(request, calls, few, sampled, inheritance);

    // Only signatures the library answers are worth combining; each type it declines is counted once, here.
    std::vector<QualType> known;
    for (QualType t : plain_types(request.abi, calls, inheritance)) {
        Signature s;
        s.type.result = t;
        s.type.params.push_back(t);
        if (call_plan(request.session, s.type, nullptr, s.extra)) known.push_back(t);
        calls.add(s);
    }

    // The convention that is not the platform's own, reached with an attribute.
    const bool on_windows = f.call_rules == CallRules::Win64;
    const CallConv foreign = on_windows ? CallConv::SysV64 : CallConv::Win64;
    const bool has_foreign = on_windows ? f.has_sysv_abi : f.has_ms_abi;
    std::vector<CallConv> convs(3, CallConv::Default);
    if (f.has_sysv_abi) convs.push_back(CallConv::SysV64);
    if (f.has_ms_abi) convs.push_back(CallConv::Win64);
    if (f.has_vectorcall) convs.insert(convs.end(), 2, CallConv::Vectorcall);

    // Every type in and out of every convention, so that no fact depends on what the seed draws.
    std::vector<QualType> each = known;
    each.insert(each.end(), few.begin(), few.end());
    for (CallConv conv : std::set<CallConv>(convs.begin(), convs.end()))
        for (QualType t : each)
            for (bool member : {false, true}) {
                Signature s;
                s.type.conv = conv;
                s.type.result = calls.returnable(t) ? t : none;
                s.type.params.push_back(t);
                s.type.params.push_back(integer); // shows whether the others took a place
                s.member = member;
                calls.add(s);
            }

    // Room for a result that nobody wants. Compilers align it less than a variable, if the class asks for more than the stack has.
    const auto discarded = [&](const std::vector<QualType>& of) {
        for (CallConv conv : std::set<CallConv>(convs.begin(), convs.end()))
            for (QualType t : of) {
                Signature s;
                s.type.conv = conv;
                s.type.result = t;
                s.type.params.push_back(integer);
                s.discarded = true;
                const Result<CallPlan> plan = call_plan(request.session, s.type, nullptr, s.extra);
                if (plan && plan->result.temporary_align > 16 && calls.returnable(t)) calls.add(s);
            }
    };
    discarded(classes);

    // Each of them for `...`, too, with an integer behind it.
    const auto for_ellipsis = [&](QualType t) {
        Signature s;
        s.type.result = none;
        s.type.params.push_back(integer);
        s.type.variadic = true;
        s.extra = {t, integer};
        return s;
    };
    for (QualType t : each)
        if (calls.variadic(t)) calls.add(for_ellipsis(t));
        else calls.skip("C++ has only plain data for `...`");
    // Many arguments, and different classes side by side.
    for (CallConv conv : std::set<CallConv>(convs.begin(), convs.end())) {
        Signature s;
        s.type.result = none;
        s.type.conv = conv;
        for (unsigned i = 0; i < 16; ++i) s.type.params.push_back(i % 3 == 2 ? classes[i] : i % 3 ? real : integer);
        calls.add(s);
    }

    // The first class that travels in a certain way.
    const auto first = [&](CallConv conv, bool (*fits)(const Record&, const ArgPlan&)) {
        for (QualType t : classes) {
            FunctionType type;
            type.result = none;
            type.conv = conv;
            type.params.push_back(t);
            const Result<CallPlan> plan = call_plan(request.real, type, nullptr, std::vector<QualType>());
            if (plan && fits(*t.type->record, plan->args[0])) return t;
        }
        return integer;
    };
    // An _Atomic in one of the registers, and one register too few for what follows: Clang does not count it for System V.
    if (f.max_padded_atomic)
        for (CallConv conv : std::set<CallConv>(convs.begin(), convs.end()))
            for (bool is_float : {false, true}) {
                const QualType plain = is_float ? real : integer;
                for (QualType last : {is_float ? first(CallConv::Default, doubles<2>) : first(CallConv::Default, two_integers), QualType(c.scalar(TypeKind::Int128))}) {
                    Signature s;
                    s.type.result = none;
                    s.type.conv = conv;
                    s.type.params.assign(is_float ? 7 : 5, plain);
                    s.type.params[2] = c.atomic(plain);
                    s.type.params.insert(s.type.params.end(), {last, plain});
                    if (has_scalar(request.abi.target, TypeKind::Int128) || last.type->kind != TypeKind::Int128) calls.add(s);
                }
            }
    // Classes for which too few registers are left, and small values behind them, with a return slot, `this` and `...`.
    {
        const QualType large = first(CallConv::Default, [](const Record&, const ArgPlan& p) { return p.mode == ArgPlan::Pointer; });
        const QualType floats = first(CallConv::Default, doubles<3, TypeKind::Float>);
        const QualType bytes = first(CallConv::Default, [](const Record& r, const ArgPlan&) {
            return r.fields.size() == 1 && r.fields[0].type.type->kind == TypeKind::Array && r.fields[0].type.type->count == 3;
        });
        for (unsigned way = 0; way < 16; ++way) {
            Signature s;
            s.type.result = way % 2 && calls.returnable(large) ? large : none;
            s.member = way / 2 % 2;
            s.type.variadic = way / 4 % 2;
            s.type.params.assign(6, real);
            s.type.params.insert(s.type.params.end(), {floats, c.scalar(TypeKind::Float), c.scalar(TypeKind::Float)});
            s.type.params.insert(s.type.params.end(), way / 8 ? 7 : 5, integer);
            s.type.params.insert(s.type.params.end(), {first(CallConv::Default, two_integers), c.scalar(TypeKind::Char), bytes,
                                                       c.scalar(TypeKind::Short), floats, integer});
            if (s.type.variadic) s.extra = {real, integer};
            if (s.type.variadic && calls.variadic(floats)) s.extra.push_back(floats);
            calls.add(s);
        }
    }
    // Must it start at an even register?
    const auto aligned = [&](const std::vector<QualType>& of) {
        if (f.call_rules != CallRules::Aapcs64) return;
        for (QualType t : of) {
            const Result<RecordLayout> l = record_layout(request.real, *t.type->record);
            if (l->align < 16) continue;
            // Behind nine doubles, so that a homogeneous one is on the stack, and behind eleven: one of the two places is
            // no multiple of 32, wherever the stack starts. As the last but one, before a double for `...`, and for it.
            for (unsigned before : {9, 11})
                for (unsigned way = 0; way < 3; ++way) {
                    Signature full;
                    full.type.result = none;
                    full.type.params.assign(before, real);
                    full.type.variadic = way > 0;
                    (way == 2 ? full.extra : full.type.params).push_back(t);
                    (way == 0 ? full.type.params : full.extra).push_back(real);
                    if (l->size <= 64 && (way < 2 || calls.variadic(t)) && (before == 9 || l->align > 16)) calls.add(full);
                }
            if (l->size != 16) continue;
            Signature s;
            s.type.result = none;
            s.type.params = {integer, t, integer};
            calls.add(s);
        }
    };
    // Values for which the registers run out in the middle, where compilers have rules, and bugs, of their own.
    for (CallConv conv : std::set<CallConv>(convs.begin(), convs.end())) {
        if (conv == CallConv::Default) aligned(classes);
        if (conv != CallConv::Vectorcall) // does va_start count a class without data as the caller does?
            for (unsigned after : {1, 4}) {
                Signature s;
                s.type.result = none;
                s.type.conv = conv;
                s.type.variadic = true;
                s.type.params.push_back(first(conv, [](const Record& r, const ArgPlan&) {
                    return r.fields.empty() && r.bases.empty();
                }));
                s.type.params.insert(s.type.params.end(), after, integer);
                s.extra = {integer, real};
                calls.add(s);
            }
        const bool sysv = conv == CallConv::SysV64 || (conv == CallConv::Default && f.call_rules == CallRules::SysV64);
        if (!sysv && conv != CallConv::Vectorcall) continue;
        Signature s;
        s.type.result = none;
        s.type.conv = conv;
        s.type.params.assign(5, integer);
        if (sysv) {
            Signature wide = s;
            if (f.has_int128) wide.type.params.push_back(c.scalar(TypeKind::Int128));
            wide.type.params.insert(wide.type.params.end(), 2, integer);
            calls.add(wide);
            for (unsigned before = 1; before < 4 && f.has_int128; ++before) { // at an odd one GCC 7's va_arg can crash
                Signature unnamed = s;
                unnamed.type.params.assign(1, integer);
                unnamed.type.variadic = true;
                unnamed.extra.assign(before - 1, integer);
                unnamed.extra.push_back(c.scalar(TypeKind::UInt128));
                calls.add(unnamed);
            }
            const auto half = [&](RegClass where) {
                return first(conv, where == RegClass::Int ? half_empty<RegClass::Int> : half_empty<RegClass::Float>);
            };
            Signature twice = s;
            twice.type.params.assign(7, real);
            twice.type.params.insert(twice.type.params.end(), 2, half(RegClass::Float));
            calls.add(twice);
            twice.type.params.assign(8, real);
            twice.type.params.push_back(half(RegClass::Float));
            calls.add(twice);
            // A pair of floats without a register, after something that some compilers do not count.
            for (QualType uncounted : {QualType(c.scalar(TypeKind::Float128)), half(RegClass::Float)}) {
                if (uncounted.type->kind == TypeKind::Float128 && !f.has_float128) continue;
                Signature pair = s;
                pair.type.params.assign(8, real);
                pair.type.params[0] = uncounted;
                pair.type.params.push_back(c.complex(c.scalar(TypeKind::Float)));
                pair.type.params.push_back(real);
                calls.add(pair);
            }
            for (RegClass where : {RegClass::Int, RegClass::Float}) {
                Signature unnamed = s;
                unnamed.type.params.assign(1, integer);
                unnamed.type.variadic = true;
                unnamed.extra = {half(where), integer, real};
                if (calls.variadic(unnamed.extra[0])) calls.add(unnamed);
            }
            Signature padded = s; // room is left on the stack before a named class, and va_start has to know about it
            padded.type.params.assign(7, integer);
            padded.type.variadic = true;
            padded.type.params.push_back(first(conv, [](const Record& r, const ArgPlan& p) {
                return r.align > 16 && p.parts.size() == 1 && p.parts[0].place == Part::Stack;
            }));
            padded.extra = {integer, real};
            calls.add(padded);
            Signature null = s; // one register is left for a class that needs two
            null.type.params.assign(3, integer);
            null.type.variadic = true;
            null.extra = {c.scalar(TypeKind::NullPtr), integer, first(conv, two_integers)};
            calls.add(null);
            s.type.params[0] = c.scalar(TypeKind::NullPtr);
            s.type.params.push_back(first(conv, two_integers));
        } else {
            if (f.gnu_vectors) { // two and four doubles, then an 8-byte vector: Clang puts two of them in one register
                Signature crowded = s;
                crowded.type.params = {first(conv, doubles<2>), first(conv, doubles<4>),
                                       c.vector(c.scalar(TypeKind::Float), 2)};
                calls.add(crowded);
            }
            // Homogeneous classes that just find enough registers, or just do not, before and behind a double as sixth
            // argument, which is on the stack if there is a return slot.
            const QualType large = first(conv, [](const Record&, const ArgPlan& p) { return p.mode == ArgPlan::Pointer; });
            const QualType rows[] = {first(conv, doubles<1>), first(conv, doubles<2>), first(conv, doubles<4>)};
            for (unsigned way = 0; way < 24; ++way) {
                const unsigned row = way / 8, before = way % 2, left = way / 4 % 2 ? 4 : 5; // `this` is an argument, too
                const unsigned reals = std::min(left - before, 6 - (1u << row));
                Signature just;
                just.type.conv = conv;
                just.type.result = way / 2 % 2 ? large : none;
                just.member = left == 4;
                if (before) just.type.params.push_back(rows[row]);
                just.type.params.insert(just.type.params.end(), left - before - reals, integer);
                just.type.params.insert(just.type.params.end(), reals + 1, real);
                if (!before) just.type.params.push_back(rows[row]);
                just.type.params.push_back(integer);
                calls.add(just);
            }
            // As the last ones, behind the sixth, where cl keeps room for them on the stack and writes to it.
            for (unsigned late = 1; late < 4; ++late) {
                Signature behind_all;
                behind_all.type.conv = conv;
                behind_all.type.result = none;
                behind_all.type.params.assign(6, integer);
                behind_all.type.params.insert(behind_all.type.params.end(), late, rows[0]);
                calls.add(behind_all);
            }
            // One of them as sixth argument, which may then have no position, and a double or a vector as seventh.
            for (QualType behind : {real, QualType(c.vector(real, 2))})
                for (QualType result : {large, none})
                    for (bool member : {false, true}) {
                        Signature seventh;
                        seventh.type.conv = conv;
                        seventh.type.result = result;
                        seventh.member = member;
                        seventh.type.params.assign(member ? 4 : 5, integer);
                        seventh.type.params.insert(seventh.type.params.end(), {rows[1], behind, rows[2], integer});
                        calls.add(seventh);
                    }
            s.type.params.push_back(c.vector(real, 2));
            s.type.params.push_back(first(conv, [](const Record&, const ArgPlan& p) {
                return p.mode == ArgPlan::Pointer && p.callee_destroys;
            }));
        }
        calls.add(s);
    }

    // Behind enough others to be the last in registers, the first on the stack, or in between.
    const auto behind = [&](QualType t, size_t before, QualType filler) {
        Signature s;
        s.type.result = none;
        if (has_foreign && before % 2 == 0) s.type.conv = foreign;
        if (f.has_vectorcall && before % 4 == 1) s.type.conv = CallConv::Vectorcall;
        s.type.params.assign(before, filler);
        s.type.params.push_back(t);
        s.type.params.push_back(t);
        s.type.params.push_back(filler);
        return s;
    };
    for (QualType t : known)
        for (size_t before = 0; before < 10; ++before) calls.add(behind(t, before, is_integer(t) || t.type->element.type ? integer : real));

    const auto alone = [&](QualType t) {
        const unsigned before = random.below(10); // drawn first: see Generator::random_type
        Signature s = behind(t, before, random.chance(60) ? integer : real);
        s.member = random.chance(20);
        calls.add(s);
        Signature back;
        back.type.result = calls.returnable(t) ? t : none;
        back.type.params.push_back(t);
        back.member = random.chance(50);
        if (random.chance(50)) back.type.conv = random.pick(convs);
        calls.add(back);
    };
    for (QualType t : classes) alone(t);

    // Floating-point values before and after `...`: a convention may pass them twice, and differently without a named one.
    const QualType single = c.scalar(TypeKind::Float);
    const std::vector<std::vector<QualType>> named = {{}, {real}, {integer, real}, {single, integer}, {real, real, real}};
    const std::vector<std::vector<QualType>> extra = {{}, {real}, {integer, single}, {real, real, real, real, real, real, real, real, real}};
    for (const std::vector<QualType>& before : named)
        for (const std::vector<QualType>& after : extra)
            for (unsigned way = 0; way < (has_foreign ? 4u : 2u); ++way) {
                Signature s;
                s.type.result = integer;
                s.type.params = before;
                s.type.variadic = true;
                s.extra = after;
                s.member = way % 2;
                if (way > 1) s.type.conv = foreign;
                calls.add(s);
            }

    // What competes for the six vector registers of __vectorcall, and the results that come with and without a slot.
    std::vector<QualType> crowd, crowd_results;
    if (f.has_vectorcall) {
        const CallConv conv = CallConv::Vectorcall;
        const QualType one = first(conv, doubles<1>), two = first(conv, doubles<2>), four = first(conv, doubles<4>);
        const QualType large = first(conv, [](const Record&, const ArgPlan& p) { return p.mode == ArgPlan::Pointer; });
        crowd = {integer, integer, real, real, single, c.vector(real, 2), c.vector(single, 4), one, two, two, four, four};
        if (f.gnu_vectors) crowd.push_back(c.vector(single, 2));
        crowd_results = {none, two, large, large, large};
    }

    if (llvm) structors(calls, request, known, classes);

    // From here on only what the seed's count adds.
    calls.of_seed(true);
    if (llvm && !sampled.empty()) structors(calls, request, {}, sampled, true);
    discarded(sampled);
    aligned(sampled);
    for (QualType t : sampled) alone(t);
    classes.insert(classes.end(), sampled.begin(), sampled.end());
    // For a target whose convention the library does not know nothing is worth combining.
    for (unsigned n = 0; n < (known.empty() ? 0 : request.count); ++n) {
        const auto any = [&] { return random.chance(25) ? random.pick(classes) : random.pick(known); };
        Signature s;
        const QualType result = any();
        s.type.result = calls.returnable(result) && random.chance(88) ? result : none;
        s.type.conv = random.pick(convs);
        s.member = random.chance(25);
        if (s.type.conv == CallConv::Vectorcall && random.chance(75)) {
            s.type.result = random.pick(crowd_results);
            for (unsigned i = 5 + random.below(5); i; --i) s.type.params.push_back(random.pick(crowd));
            calls.add(s);
            continue;
        }
        for (unsigned i = random.below(16); i; --i) s.type.params.push_back(any());
        if (random.chance(33)) {
            s.type.variadic = true;
            if (s.type.conv == CallConv::Vectorcall) s.type.conv = CallConv::Default;
            // va_start is not defined after a reference or a type that promotion changes.
            if (random.chance(88)) s.type.params.push_back(random.chance(50) ? integer : real);
            else s.type.params.clear();
            for (unsigned i = random.below(8); i; --i) {
                const QualType t = any();
                if (calls.variadic(t) && call_plan(request.session, for_ellipsis(t).type, nullptr, for_ellipsis(t).extra)) s.extra.push_back(t);
            }
        }
        calls.add(s);
    }
    calls.of_seed(false);
    Program program = calls.finish();
    const std::string wrong = refusals(request, calls, program);
    if (!wrong.empty()) program.is_wrong(wrong);
    return program;
}
} // namespace

Program check_calls(const Request& request) { return check(request, false); }
Program check_llvm(const Request& request) { return check(request, true); }

} // namespace verify
