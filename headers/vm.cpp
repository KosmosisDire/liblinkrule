// The steps of a file (steps.hpp) done at once, as the runtime of a language does them: it loads the library and its wrappers, looks for the symbols, and
// makes each call from its plan alone (by_plan.hpp). What it knows of the library is a model: no compiler, no headers, and nothing of LLVM.
#include <cstdio>
#include <deque>

#include "headers/by_plan.hpp"
#include "headers/steps.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX // MinGW's headers have it already
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

using by_plan::Byte;

class Vm {
public:
    // Addresses, numbers, and floating point by its bits.
    typedef uint64_t Value;

    std::string mistake; // planted, for the self-test

    void load_library(const std::string& path) {
#ifdef _WIN32
        void* const library = reinterpret_cast<void*>(LoadLibraryExA(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH));
        const std::string why = "error " + std::to_string(GetLastError());
#else
        void* const library = dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL);
        const std::string why = library ? "" : dlerror();
#endif
        if (!library) throw steps::Wrong(path + ": " + why);
        libraries_.push_back(library);
    }

    Value null() { return 0; }
    Value number(int64_t n) { return static_cast<Value>(n); }
    Value real(double d) { return bits(d); }
    Value literal(const std::string& text) {
        const Value at = memory(text.size() + 1, 1);
        std::memcpy(pointer(at), text.data(), text.size());
        return at;
    }
    Value memory(uint64_t size, uint64_t align) {
        align = std::max<uint64_t>(align, 16);
        rooms_.emplace_back(size + align);
        return (address(rooms_.back().data()) + align - 1) / align * align;
    }
    Value moved(Value at, uint64_t offset) { return at + offset; }
    Value step(Value at, const lr_pointer_step& s) {
        if (s.kind == LR_STEP_ADD) return at + static_cast<Value>(s.offset);
        const Value from = s.kind == LR_STEP_ADD_LOADED ? load_pointer(at) : at;
        const Value n = widened(load(from + static_cast<Value>(s.offset), s.size), s.size, true);
        return s.kind == LR_STEP_SUB_STORED ? at - n : at + n;
    }
    Value load(Value at, uint64_t size) {
        Value n = 0;
        std::memcpy(&n, pointer(at), size);
        return n;
    }
    Value load_pointer(Value at) { return load(at, 8); }
    Value load_real(Value at, bool is_double) { return load(at, is_double ? 8 : 4); }
    Value widened(Value n, uint64_t size, bool sign) { return sign && size < 8 && n >> (size * 8 - 1) & 1 ? n | ~static_cast<Value>(0) << size * 8 : n; }
    Value converted(Value n, bool to_double) {
        float f;
        double d;
        std::memcpy(&f, &n, sizeof f);
        std::memcpy(&d, &n, sizeof d);
        return to_double ? bits(static_cast<double>(f)) : bits(static_cast<float>(d));
    }
    Value bits_of(Value real) { return real; }
    Value to_number(Value address) { return address; }
    Value to_pointer(Value n) { return n; }
    Value add(Value a, Value b) { return a + b; }
    Value subtract(Value a, Value b) { return a - b; }
    Value min(Value a, Value b) { return std::min(a, b); }
    void store(Value n, uint64_t size, Value to) { std::memcpy(pointer(to), &n, size); }
    void store_pointer(Value at, Value to) { store(at, 8, to); }
    void store_real(Value n, bool is_double, Value to) { store(n, is_double ? 8 : 4, to); }
    void copy(Value to, Value from, Value size) { std::memcpy(pointer(to), pointer(from), size); }
    void print_number(Value n) { print("%lld\n", static_cast<long long>(n)); }
    void print_bits(Value n) { print("%016llx\n", static_cast<unsigned long long>(n)); }
    void print_text(Value at, bool whole, Value length) { print("%.*s\n", whole ? -1 : static_cast<int>(length), reinterpret_cast<const char*>(pointer(at))); }

    Value symbol(const std::string& name, bool) { // what a DLL gives is the address itself
        if (const Value at = found(name)) return at;
        throw steps::Wrong("no library has the symbol " + name);
    }
    Value found(const std::string& name) const {
        const auto by_name = [](void* library, const char* n) {
#ifdef _WIN32
            return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), n));
#else
            return dlsym(library, n);
#endif
        };
        struct Entry {
            const char* name;
            void* address;
        };
        for (void* library : libraries_) {
            // What a static library hides, dlsym() does not find, and a DLL gives out 65535 names and no more. linkrule-bind links a table with the others.
            if (auto entry = static_cast<const Entry*>(by_name(library, "lr_addresses")))
                for (; entry->name; ++entry)
                    if (name == entry->name) return address(entry->address);
#ifdef __APPLE__
            if (void* const at = by_name(library, name.c_str() + 1)) return address(at); // it adds the '_' itself
#else
            if (void* const at = by_name(library, name.c_str())) return address(at);
#endif
        }
        return 0;
    }

    struct Call {
        Vm& vm;
        const lr_call_plan& plan;
        by_plan::Values values;
        Value place(size_t i) { return plan.args[i].mode == LR_MODE_POINTER ? address(&values.args[i]) : address(values.args[i]); }
        bool takes_address(size_t i) const { return plan.args[i].mode == LR_MODE_POINTER; }
        void self(Value at) { values.self = at; }
        void most_derived(int n) { values.most_derived = static_cast<by_plan::Word>(n); }
        void result(Value at) { values.result = pointer(at); }
        void make(Value target) {
            if (plan.result.mode == LR_MODE_DIRECT) values.result = pointer(vm.memory(room_for(plan.result), 16));
            if (vm.mistake != "registers_swapped") return by_plan::call(plan, pointer(target), values);
            // The first two arguments in registers of one kind, each in that of the other.
            std::vector<lr_part> parts;
            std::vector<lr_arg_plan> args(plan.args, plan.args + plan.arg_count);
            for (const lr_arg_plan& a : args)
                if (a.part_count == 1 && a.mode == LR_MODE_DIRECT && a.parts->place == LR_PLACE_REGISTER && a.parts->reg_class == LR_REG_FLOAT) parts.push_back(*a.parts);
            if (parts.size() > 1) std::swap(parts[0].reg, parts[1].reg);
            size_t next = 0;
            for (lr_arg_plan& a : args)
                if (a.part_count == 1 && a.mode == LR_MODE_DIRECT && a.parts->place == LR_PLACE_REGISTER && a.parts->reg_class == LR_REG_FLOAT) a.parts = &parts[next++];
            lr_call_plan wrong = plan;
            wrong.args = args.data();
            by_plan::call(wrong, pointer(target), values);
        }
        void take_result(Value to, uint64_t size) { std::memcpy(pointer(to), values.result, size); }
    };
    Call begin(const lr_function_view&, const lr_call_plan& plan) {
        Call one = {*this, plan, {}};
        for (const lr_arg_plan& a : steps::list(plan.args, plan.arg_count)) one.values.args.push_back(a.mode == LR_MODE_POINTER ? nullptr : pointer(memory(room_for(a), 16)));
        return one;
    }
    void expect(Value out, const lr_result_layout& room, bool fails, size_t step) {
        const int state = static_cast<int>(load(out + room.state_offset, 4)), length = static_cast<int>(load(out + room.length_offset, 4));
        const char* const text = reinterpret_cast<const char*>(pointer(load_pointer(out + room.text_offset)));
        const bool right = fails ? state == room.exception_state : state == room.value_state;
        if (right && fails) print("%.*s\n", length, text);
        if (right) return;
        if (fails) print_number(static_cast<Value>(-1));
        else print("threw in step %d: %.*s\n", static_cast<int>(step), length, text);
        std::exit(3);
    }

    Value offset_entry(int64_t n) { return static_cast<Value>(n); }
    // The object is still one of the base.
    Value inherited(const std::string&, Value object, uint64_t vptr, int64_t offset) { return load_pointer(load_pointer(object + vptr) + static_cast<Value>(offset)); }
    void set_table(const std::vector<Value>& entries, uint64_t start, Value object, uint64_t vptr) {
        const Value table = memory(entries.size() * 8, 16);
        for (size_t i = 0; i < entries.size(); ++i) store_pointer(entries[i], table + i * 8);
        store_pointer(table + start, object + vptr);
    }
    // Microsoft's runtime counts addresses in type info from the start of a DLL, in 32 bits: all of ours are in one block, which stands for one.
    Value info_room(const std::string& name, uint64_t size, bool in_image, bool& there) {
        if (!in_image)
            if (const Value at = found(name)) return there = true, at;
        if (infos_.empty()) infos_.resize(size_t(1) << 20);
        const Value at = address(infos_.data()) + infos_used_;
        infos_used_ += (size + 15) / 16 * 16;
        if (infos_used_ > infos_.size()) throw steps::Wrong("too much type info");
        return at;
    }
    void write_info(Value at, const std::string&, bool, const std::vector<steps::InfoField<Value>>& fields, const std::string& text) {
        uint64_t end = 0;
        for (const steps::InfoField<Value>& f : fields) {
            const Value n = static_cast<Value>(f.is.value) + f.to;
            store(f.is.form == LR_FORM_IMAGE_RELATIVE ? n - address(infos_.data()) : n, f.is.size, at + f.is.offset);
            end = f.is.offset + f.is.size;
        }
        std::memcpy(pointer(at + end), text.data(), text.size());
    }
    struct Taken {
        by_plan::Values& values;
        Value parameter(size_t i, uint64_t) { return address(values.args[i]); }
        Value result() { return address(values.result); }
    };
    Value handler(const lr_function_view&, const lr_call_plan& plan, const std::function<void(Taken&)>& body) {
        by_plan::Entry e;
        e.plan = &plan;
        for (const lr_arg_plan& a : steps::list(plan.args, plan.arg_count)) e.sizes.push_back(room_for(a));
        e.sizes.push_back(room_for(plan.result));
        e.body = [body](by_plan::Values& values) {
            Taken taken = {values};
            try { // no exception goes through C++ that called us
                body(taken);
            } catch (const std::exception& wrong) {
                std::fprintf(stderr, "%s\n", wrong.what());
                std::exit(4);
            }
        };
        return address(by_plan::entry(std::move(e)));
    }

private:
    static Byte* pointer(Value at) { return reinterpret_cast<Byte*>(at); }
    static Value address(const void* at) { return reinterpret_cast<Value>(at); }
    template <class T> static Value bits(T real) {
        Value n = 0;
        std::memcpy(&n, &real, sizeof real);
        return n;
    }
    static uint64_t room_for(const lr_arg_plan& a) {
        uint64_t size = 8;
        for (const lr_part& p : steps::list(a.parts, a.part_count)) size = std::max(size, p.value_offset + p.size);
        return size;
    }
    template <class... Args> static void print(const char* format, Args... args) {
        std::printf(format, args...);
        std::fflush(stdout); // the library has a stdout of its own, and a crash later loses no line
    }

    std::vector<void*> libraries_;
    std::deque<std::vector<Byte>> rooms_; // zeros, until the end
    std::vector<Byte> infos_;
    uint64_t infos_used_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    linkrule::Arguments arguments;
    if (const int wrong = arguments.take_own(argc, argv, {"--model", "--steps", "--mistake"}, {"--library"})) return wrong > 0 ? wrong : 0;
    steps::Opened opened;
    try {
        if (const int wrong = opened.open(arguments.texts["--model"])) return wrong;
        opened.prepare(arguments.texts["--steps"]);
        Vm vm;
        vm.mistake = arguments.texts["--mistake"];
        for (const std::string& path : arguments.lists["--library"]) vm.load_library(path);
        steps::Steps<Vm> host(opened.session, *opened.headers, opened.made, vm);
        host.mistake = vm.mistake;
        host.wrappers = &opened.wrappers;
        host.read(opened.text);
    } catch (const std::exception& e) {
        return std::cerr << e.what() << "\n", 1;
    }
    return 0;
}
