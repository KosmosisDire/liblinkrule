// A client that knows no C++: LLVM IR that does the steps of a file (steps.hpp) with a real library. headers/real.py compiles it, links it with the
// library and compares what it prints.
#include "headers/steps.hpp"
#include "verify/check.hpp"

namespace {

using steps::list;

// ---- add_llvm() of the llvm check takes the C++ structs. They are filled from those of C and nothing else, field by field.

linkrule::Part cxx(const lr_part& p) {
    return {static_cast<linkrule::Part::Place>(p.place), static_cast<linkrule::RegClass>(p.reg_class), p.reg, p.stack_offset, p.value_offset, p.size,
            static_cast<linkrule::Part::Extend>(p.extend), p.extend_to};
}
linkrule::ArgPlan cxx(const lr_arg_plan& a) {
    linkrule::ArgPlan to;
    to.mode = static_cast<linkrule::ArgPlan::Mode>(a.mode);
    for (const lr_part& p : list(a.parts, a.part_count)) to.parts.push_back(cxx(p));
    to.temporary_align = a.temporary_align;
    to.temporary_size = a.temporary_size;
    to.callee_destroys = a.callee_destroys;
    return to;
}
linkrule::CallPlan cxx(const lr_call_plan& p) {
    linkrule::CallPlan to;
    for (const lr_hidden_arg& h : list(p.hidden, p.hidden_count)) to.hidden.push_back({static_cast<linkrule::CallPlan::Hidden>(h.what), cxx(h.part)});
    for (const lr_arg_plan& a : list(p.args, p.arg_count)) to.args.push_back(cxx(a));
    to.result = cxx(p.result);
    to.returns_this = p.returns_this;
    to.stack_size = p.stack_size;
    to.stack_used = p.stack_used;
    to.stack_align = p.stack_align;
    to.callee_pops = p.callee_pops;
    to.set_vector_count = p.set_vector_count;
    return to;
}
linkrule::LlvmValue cxx(const lr_llvm_value& v) {
    return {static_cast<linkrule::LlvmValue::What>(v.what), v.arg, {static_cast<linkrule::LlvmType::Kind>(v.type.kind), v.type.bits}, v.count, v.offset,
            v.size, v.align, static_cast<linkrule::Part::Extend>(v.extend), v.inreg, v.sret, v.byval};
}
linkrule::LlvmCall cxx(const lr_llvm_call& c) {
    linkrule::LlvmCall to;
    to.conv = static_cast<linkrule::LlvmCall::Conv>(c.conv);
    for (const lr_llvm_value& v : list(c.params, c.param_count)) to.params.push_back(cxx(v));
    to.variadic = c.variadic;
    to.fixed = c.fixed;
    for (const lr_llvm_value& v : list(c.result, c.result_count)) to.result.push_back(cxx(v));
    return to;
}

std::string quoted(const std::string& s) {
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : s) {
        if (c < 32 || c > 126 || c == '"' || c == '\\') out += std::string("\\") + digits[c >> 4] + digits[c & 15];
        else out += static_cast<char>(c);
    }
    return "\"" + out + "\"";
}

// Writes what the steps do. A value is an operand, of type ptr or i64, or a floating point number.
class Ir {
public:
    typedef std::string Value;

    explicit Ir(lr_session* session) : s_(session) {}

    std::string ir() const {
        std::string prelude = verify::llvm_prelude();
        for (size_t at; (at = prelude.find("external global")) != std::string::npos;) {
            prelude.replace(at, 15, "global");
            const size_t end = prelude.find(']', at);
            prelude.insert(end + 1, " zeroinitializer");
        }
        const std::string taken = "declare void @lr_taken()";
        prelude.replace(prelude.find(taken), taken.size(), "define void @lr_taken() {\n  ret void\n}");
        return prelude + "declare i32 @printf(ptr, ...)\ndeclare i32 @fflush(ptr)\ndeclare void @exit(i32)\n@.int = private constant [6 x i8] c\"%lld\\0A\\00\"\n@.bits = private constant [9 x i8] c\"%016llx\\0A\\00\"\n"
               "@.text = private constant [6 x i8] c\"%.*s\\0A\\00\"\n@.threw = private constant [27 x i8] c\"threw in step %d: %.*s\\0A\\00\\00\\00\\00\"\n" +
               globals_ + calls_.llvm + handlers_ + "define i32 @main() {\n" + body_ + "  ret i32 0\n}\n";
    }

    Value null() { return "null"; }
    Value number(int64_t n) { return std::to_string(n); }
    Value real(double d) {
        std::ostringstream bits;
        uint64_t n;
        std::memcpy(&n, &d, sizeof n);
        bits << "0x" << std::hex << std::uppercase;
        bits.width(16);
        bits.fill('0');
        bits << n;
        return bits.str();
    }
    Value literal(const std::string& text) {
        const std::string name = "@t" + std::to_string(count_++);
        globals_ += name + " = private constant [" + std::to_string(text.size() + 1) + " x i8] c" + quoted(text + std::string(1, '\0')) + "\n";
        return name;
    }
    Value memory(uint64_t size, uint64_t align) {
        const std::string name = "@m" + std::to_string(count_++);
        globals_ += name + " = internal global [" + std::to_string(std::max<uint64_t>(size, 1)) + " x i8] zeroinitializer, align " + std::to_string(std::max<uint64_t>(align, 16)) + "\n";
        return name;
    }
    Value moved(const Value& address, uint64_t offset) { return offset ? line("getelementptr i8, ptr " + address + ", i64 " + std::to_string(offset)) : address; }
    Value step(const Value& at, const lr_pointer_step& s) {
        if (s.kind == LR_STEP_ADD) return line("getelementptr i8, ptr " + at + ", i64 " + std::to_string(s.offset));
        const std::string from = s.kind == LR_STEP_ADD_LOADED ? load_pointer(at) : at, type = "i" + std::to_string(s.size * 8);
        std::string n = line("load " + type + ", ptr " + line("getelementptr i8, ptr " + from + ", i64 " + std::to_string(s.offset)));
        if (s.size != 8) n = line("sext " + type + " " + n + " to i64");
        if (s.kind == LR_STEP_SUB_STORED) n = line("sub i64 0, " + n);
        return line("getelementptr i8, ptr " + at + ", i64 " + n);
    }
    Value load(const Value& at, uint64_t size) { return line("load i" + std::to_string(size * 8) + ", ptr " + at + ", align 1"); }
    Value load_pointer(const Value& at) { return line("load ptr, ptr " + at); }
    Value load_real(const Value& at, bool is_double) { return line(std::string("load ") + name(is_double) + ", ptr " + at + ", align 1"); }
    Value widened(const Value& n, uint64_t size, bool sign) { return size == 8 ? n : line((sign ? "sext i" : "zext i") + std::to_string(size * 8) + " " + n + " to i64"); }
    Value converted(const Value& n, bool to_double) { return line(std::string(to_double ? "fpext float " : "fptrunc double ") + n + " to " + name(to_double)); }
    Value bits_of(const Value& real) { return line("bitcast double " + real + " to i64"); }
    Value to_number(const Value& address) { return line("ptrtoint ptr " + address + " to i64"); }
    Value to_pointer(const Value& n) { return line("inttoptr i64 " + n + " to ptr"); }
    Value add(const Value& a, const Value& b) { return line("add i64 " + a + ", " + b); }
    Value subtract(const Value& a, const Value& b) { return line("sub i64 " + a + ", " + b); }
    Value min(const Value& a, const Value& b) { return line("call i64 @llvm.umin.i64(i64 " + a + ", i64 " + b + ")"); }
    void store(const Value& n, uint64_t size, const Value& to) {
        const std::string type = "i" + std::to_string(size * 8);
        say("store " + type + " " + (size == 8 ? n : line("trunc i64 " + n + " to " + type)) + ", ptr " + to + ", align 1");
    }
    void store_pointer(const Value& address, const Value& to) { say("store ptr " + address + ", ptr " + to); }
    void store_real(const Value& n, bool is_double, const Value& to) { say(std::string("store ") + name(is_double) + " " + n + ", ptr " + to + ", align 1"); }
    void copy(const Value& to, const Value& from, const Value& bytes) { say("call void @llvm.memcpy.p0.p0.i64(ptr " + to + ", ptr " + from + ", i64 " + bytes + ", i1 false)"); }
    void print_number(const Value& n) { say("call i32 (ptr, ...) @printf(ptr @.int, i64 " + n + ")"); }
    void print_bits(const Value& n) { say("call i32 (ptr, ...) @printf(ptr @.bits, i64 " + n + ")"); }
    void print_text(const Value& at, bool whole, const Value& length) {
        const std::string n = whole ? "-1" : line("trunc i64 " + length + " to i32");
        say("call i32 (ptr, ...) @printf(ptr @.text, i32 " + n + ", ptr " + at + ")");
    }
    Value symbol(const std::string& name, bool imported) { return imported ? load_pointer(external(name, "__imp_")) : external(name); }

    // Calls go through the trampolines of the llvm check, which take everything from two rooms and put the result there.
    struct Call {
        Ir& ir;
        const lr_function_view& function;
        const lr_call_plan& plan;
        const lr_llvm_call& how;
        Value place(size_t i) const { return in_addresses(how, i) ? slot("lr_given_at", i * 8) : slot("lr_given_room", i * 64); }
        bool takes_address(size_t i) const { return by_address(how, i); }
        void self(const Value& address) { ir.store_pointer(address, slot("lr_given_at", 65 * 8)); }
        void most_derived(int n) { ir.say("store i64 " + std::to_string(n) + ", ptr " + slot("lr_given_at", 67 * 8)); }
        void result(const Value& address) { ir.store_pointer(address, slot("lr_given_at", 64 * 8)); }
        void make(const Value& target) { ir.say("call void " + ir.trampoline(function, plan, how) + "(ptr " + target + ")"); }
        void take_result(const Value& to, uint64_t size) {
            const bool pointer = how.result_count == 1 && how.result[0].type.kind == LR_LLVM_POINTER;
            ir.copy(to, pointer ? slot("lr_given_at", how.result[0].arg * 8) : slot("lr_given_room", 64 * 64), std::to_string(size));
        }
    };
    Call begin(const lr_function_view& f, const lr_call_plan& plan) { return {*this, f, plan, llvm_of(f, plan)}; }
    void expect(const Value& out, const lr_result_layout& room, bool fails, size_t step) {
        const std::string state = line("load i32, ptr " + moved(out, room.state_offset));
        const std::string wrong = line("icmp " + std::string(fails ? "ne" : "eq") + " i32 " + state + ", " + std::to_string(fails ? room.exception_state : room.value_state));
        const std::string n = std::to_string(count_++);
        say("br i1 " + wrong + (fails ? ", label %other" : ", label %fine") + n + (fails ? ", label %fine" : ", label %other") + n);
        const auto thrown = [&](const std::string& format) {
            const std::string text = load_pointer(moved(out, room.text_offset)), length = line("load i32, ptr " + moved(out, room.length_offset));
            say("call i32 (ptr, ...) @printf(ptr " + format + "i32 " + length + ", ptr " + text + ")");
        };
        body_ += "other" + n + ":\n";
        if (fails) say("call i32 (ptr, ...) @printf(ptr @.int, i64 -1)");
        else thrown("@.threw, i32 " + std::to_string(step) + ", ");
        say("call void @exit(i32 3)");
        say("unreachable");
        body_ += "fine" + n + ":\n";
        if (fails) thrown("@.text, ");
    }

    Value offset_entry(int64_t n) { return "inttoptr (i64 " + std::to_string(n) + " to ptr)"; }
    Value inherited(const std::string& name, const Value&, uint64_t, int64_t) { return external(name); } // of a DLL the stub, and of an inline function what the constructor's wrapper brings
    void set_table(const std::vector<Value>& entries, uint64_t start, const Value& object, uint64_t vptr) {
        const std::string table = "@table" + std::to_string(count_++);
        std::string all;
        for (const Value& e : entries) all += (all.empty() ? "ptr " : ", ptr ") + e;
        globals_ += table + " = internal constant [" + std::to_string(entries.size()) + " x ptr] [" + all + "]\n";
        store_pointer("getelementptr (i8, ptr " + table + ", i64 " + std::to_string(start) + ")", moved(object, vptr));
    }
    // The linker keeps one of each name, the library's if that is no weak one.
    Value info_room(const std::string& name, uint64_t, bool, bool&) {
        const std::string spelled = "@\"\\01" + name + "\"";
        declared_.insert(spelled);
        return spelled;
    }
    void write_info(const Value& at, const std::string&, bool internal, const std::vector<steps::InfoField<Value>>& fields, const std::string& text) {
        std::string types, values;
        const auto add = [&](const std::string& type, const std::string& value) {
            types += (types.empty() ? "" : ", ") + type;
            values += (values.empty() ? "" : ", ") + type + " " + value;
        };
        uint64_t end = 0;
        for (const steps::InfoField<Value>& f : fields) {
            if (f.is.offset > end) add("[" + std::to_string(f.is.offset - end) + " x i8]", "zeroinitializer");
            end = f.is.offset + f.is.size;
            const std::string n = std::to_string(f.is.value), to = "ptrtoint (ptr " + f.to + " to i64)";
            if (f.is.form == LR_FORM_NUMBER) add("i" + std::to_string(f.is.size * 8), n);
            else if (f.is.form == LR_FORM_ADDRESS) add("i64", "add (i64 " + to + ", i64 " + n + ")");
            else add("i32", "trunc (i64 sub (i64 " + to + ", i64 ptrtoint (ptr @__ImageBase to i64)) to i32)");
            if (f.is.form == LR_FORM_IMAGE_RELATIVE && declared_.insert("@__ImageBase").second) globals_ += "@__ImageBase = external global i8\n";
        }
        if (!text.empty()) add("[" + std::to_string(text.size() + 1) + " x i8]", "c" + quoted(text + std::string(1, '\0')));
        globals_ += at + " = " + (internal ? "internal" : "linkonce_odr") + " global <{ " + types + " }> <{ " + values + " }>, align 8\n";
    }
    struct Taken {
        Ir& ir;
        const lr_call_plan& plan;
        const lr_llvm_call& how;
        Value parameter(size_t i, uint64_t size) {
            const std::string room = in_addresses(how, i) ? slot("lr_taken_at", i * 8) : slot("lr_taken_room", i * 64);
            if (by_address(how, i)) return ir.load_pointer(room);
            const std::string here = ir.memory(size, 16); // a later call of the client would use the room again
            ir.copy(here, room, std::to_string(size));
            return here;
        }
        Value result() {
            if (plan.result.mode == LR_MODE_POINTER) return ir.load_pointer(slot("lr_taken_at", 64 * 8));
            if (!how.result_count) throw steps::Wrong("the method returns nothing");
            return how.result[0].type.kind == LR_LLVM_POINTER ? slot("lr_taken_at", how.result[0].arg * 8) : slot("lr_taken_room", 64 * 64);
        }
    };
    // The one of the llvm check that is called, with the steps in the middle.
    Value handler(const lr_function_view& f, const lr_call_plan& plan, const std::function<void(Taken&)>& body) {
        const lr_llvm_call& how = llvm_of(f, plan);
        const size_t before = calls_.llvm.size();
        const std::string give = trampoline(f, plan, how), id = give.substr(give.find("_give_") + 6), own = "@client_" + id;
        const std::string asked = "call void @lr_taken()";
        calls_.llvm.replace(calls_.llvm.find(asked, before), asked.size(), "call void " + own + "()");
        std::string outside;
        outside.swap(body_);
        const std::string self = load_pointer(slot("lr_taken_at", 65 * 8));
        if (plan.returns_this) store_pointer(self, slot("lr_taken_at", 69 * 8));
        Taken taken = {*this, plan, how};
        body(taken);
        handlers_ += "define void " + own + "() {\n" + body_ + "  ret void\n}\n";
        body_.swap(outside);
        return "@lr_take_" + id;
    }

private:
    std::string line(const std::string& code) {
        const std::string name = "%v" + std::to_string(count_++);
        body_ += "  " + name + " = " + code + "\n";
        return name;
    }
    void say(const std::string& code) {
        body_ += "  " + code + "\n";
        if (code.find("@printf(") != std::string::npos) body_ += "  call i32 @fflush(ptr null)\n"; // so that a crash later loses no line
    }
    static const char* name(bool is_double) { return is_double ? "double" : "float"; }
    static std::string slot(const char* room, uint64_t offset) { return "getelementptr (i8, ptr @" + std::string(room) + ", i64 " + std::to_string(offset) + ")"; }
    static bool any_of(const lr_llvm_call& how, size_t i, bool (*is)(const lr_llvm_value&)) {
        for (const lr_llvm_value& p : list(how.params, how.param_count))
            if (p.arg == i && (p.what == LR_LLVM_ADDRESS || p.what == LR_LLVM_VALUE) && is(p)) return true;
        return false;
    }
    static bool by_address(const lr_llvm_call& how, size_t i) { return any_of(how, i, [](const lr_llvm_value& p) { return p.what == LR_LLVM_ADDRESS || p.byval; }); }
    static bool in_addresses(const lr_llvm_call& how, size_t i) { return any_of(how, i, [](const lr_llvm_value& p) { return p.type.kind == LR_LLVM_POINTER; }); } // which room the trampoline has it in
    const lr_llvm_call& llvm_of(const lr_function_view& f, const lr_call_plan& plan) const {
        const lr_llvm_call* how;
        if (lr_llvm_call_of(s_, f.type.id, &plan, &how) != LR_OK) throw steps::Wrong(std::string(f.name) + ": " + lr_message(s_));
        return *how;
    }
    std::string trampoline(const lr_function_view& f, const lr_call_plan& plan, const lr_llvm_call& how) {
        const std::string id = "s" + std::to_string(trampolines_++);
        verify::add_llvm(id, cxx(plan), f.type.param_count, cxx(how), calls_);
        return "@lr_give_" + id;
    }
    std::string external(const std::string& symbol, const char* prefix = "") {
        const std::string name = "@\"\\01" + std::string(prefix) + symbol + "\"";
        if (declared_.insert(name).second) globals_ += *prefix ? name + " = external global ptr\n" : "declare void " + name + "()\n";
        return name;
    }

    lr_session* const s_;
    std::set<std::string> declared_;
    std::string handlers_;
    verify::Program calls_;
    std::string globals_ = "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\ndeclare i64 @llvm.umin.i64(i64, i64)\n", body_;
    unsigned count_ = 0, trampolines_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    linkrule::Arguments arguments;
    if (const int wrong = arguments.take(argc, argv, {"--steps", "--out", "--mistake", "--saved"})) return wrong > 0 ? wrong : 0;
    steps::Opened opened;
    try {
        if (const int wrong = opened.read(arguments)) return wrong;
        opened.prepare(arguments.texts["--steps"], arguments.request.headers);
        const std::string out = arguments.texts["--out"];
        const void* model; // for linkrule-vm, which has nothing else
        size_t size;
        if (lr_save_model(opened.session, opened.headers, &model, &size) != LR_OK) throw steps::Wrong(lr_message(opened.session));
        std::ofstream(out + ".model", std::ios::binary).write(static_cast<const char*>(model), static_cast<std::streamsize>(size));
        if (opened.wrappers.source) std::ofstream(out + ".cpp", std::ios::binary).write(opened.wrappers.source, static_cast<std::streamsize>(opened.wrappers.source_length));
        Ir ir(opened.session);
        steps::Steps<Ir> client(opened.session, *opened.headers, opened.made, ir);
        client.mistake = arguments.texts["--mistake"];
        client.wrappers = &opened.wrappers;
        client.read(opened.text);
        std::ofstream(out + ".ll", std::ios::binary) << ir.ir();
        // `symbols`: what a library has to export for a program that only looks for them when it runs.
        std::cout << "{\"lines\": " << (client.in_methods ? "null" : std::to_string(client.printed)) << ", \"wrappers\": " << opened.made.wrapped.size() << ", \"symbols\": [";
        const char* comma = "";
        std::set<std::string> symbols = opened.first.symbols;
        for (size_t i = 0; i < opened.wrappers.item_count; ++i) {
            const char* name;
            if (opened.wrappers.items[i].status == LR_OK && lr_function_symbol(opened.session, opened.wrappers.items[i].function, LR_COMPLETE, &name) == LR_OK) symbols.insert(name);
        }
        for (const std::string& s : symbols) std::cout << comma << "\"" << s << "\"", comma = ", ";
        std::cout << "], \"perhaps\": [", comma = "";
        for (const std::string& s : opened.first.perhaps) std::cout << comma << "\"" << s << "\"", comma = ", ";
        std::cout << "]}\n";
    } catch (const std::exception& e) {
        return std::cerr << e.what() << "\n", 1;
    }
    return 0;
}
