# liblinkrule

The rules for linking with C and C++ code, as a library: sizes and layouts, symbol names, where each argument and
return value travels, vtables, and object lifetime. It is for compilers and runtimes that want to call C and C++, or be
called by them. It answers questions; it never makes a call or reads a binary itself.

- C++11, no dependencies.
- You describe declarations and a target (processor, system, compiler, version, C++ standard). You get the answer, or
  the reason there is none. It never guesses.
- For templates, inline functions and exceptions it writes C++ functions that anybody can call as C: see [Wrappers](docs/wrappers.md).
- Every rule is checked against the real compilers: see [How it is checked](docs/verification.md).

## What it is sure of
By default you only get answers of a kind that a real compiler confirmed for exactly your target: processor, system, compiler,
version and C++ standard. Anything else is `Errc::Unverified`, and the message names the nearest that was seen. To get the answer
anyway, for a compiler newer than this library for example, set `Target::accept_unverified`: then it is your risk. What is known
to be wrong stays declined. `how_seen(target, question)` tells whether programs ran or were only compiled, and `confirmed()` has
the whole table.

**Status: early.** Layouts, calls, symbol names, virtual tables and type info work; the interface may still change. [PLAN.md](PLAN.md) has the order of work.

## From a header to a call
A C++ library, and a program that knows nothing of it but its header: it writes LLVM IR that calls the library. These four files are a
whole project.

```cpp
// shop.hpp
#pragma once
namespace shop {
struct Item {
    double price;
    int count;
};
double total(Item item); // in the library, so it has a symbol
void print(double amount);
inline double with_tax(double amount) { return amount * 1.2; } // in no library, so it needs a wrapper
}
```
```cpp
// shop.cpp
#include "shop.hpp"
#include <cstdio>
double shop::total(Item item) { return item.price * item.count; }
void shop::print(double amount) { std::printf("%g\n", amount); }
```
```cpp
// call_shop.cpp
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include "linkrule/abi.hpp"
#include "linkrule/headers.hpp"
#include "linkrule/wrappers.hpp"
using namespace linkrule;

[[noreturn]] void stop(const std::string& why) {
    std::cerr << why << "\n";
    std::exit(1);
}
template <class T> T need(const Result<T>& answer) { // every answer can be a reason why there is none
    if (!answer) stop(answer.error().message);
    return *answer;
}

std::string type_of(const LlvmValue& v) {
    if (v.inreg || v.sret || v.byval || v.type.kind == LlvmType::Vector) stop("not needed for shop.hpp, so not written here");
    const std::string bits = std::to_string(v.type.bits);
    const std::string one = v.type.kind == LlvmType::Pointer ? "ptr" : v.type.kind == LlvmType::Integer ? "i" + bits : bits == "64" ? "double" : "float";
    std::string all = one;
    for (unsigned i = 1; i < v.count; ++i) all += ", " + one;
    return v.count ? "{ " + all + " }" : one;
}

// A function in LLVM IR that calls `f`. It gets addresses: of room for the result, and of each argument.
std::string caller(const Session& session, const std::string& name, const Function& f) {
    const std::string symbol = need(symbol_name(session, f, StructorVariant::Complete));
    const CallPlan plan = need(call_plan(session, f, StructorVariant::Complete, {})); // registers and stack: for a code generator of your own
    const LlvmCall call = need(llvm_call(session, *f.type, plan));                    // the same for LLVM
    std::string addresses = "ptr %result", types, values, loads;
    for (size_t i = 0; i < f.type->params.size(); ++i) addresses += ", ptr %arg" + std::to_string(i);
    for (const LlvmValue& v : call.params) {
        const std::string n = std::to_string(&v - call.params.data()), comma = n == "0" ? "" : ", ";
        const std::string type = type_of(v) + (v.extend == Part::Sign ? " signext" : v.extend == Part::Zero ? " zeroext" : "");
        std::string value = "%arg" + std::to_string(v.arg);
        if (v.what == LlvmValue::Value) { // a piece of the argument, or all of it
            loads += "  %at" + n + " = getelementptr i8, ptr " + value + ", i64 " + std::to_string(v.offset) + "\n";
            loads += "  %v" + n + " = load " + type_of(v) + ", ptr %at" + n + ", align 1\n";
            value = "%v" + n;
        } else if (v.what != LlvmValue::Address) {
            stop("a hidden argument, not written here");
        }
        types += comma + type;
        values += comma + type + " " + value;
    }
    if (call.result.size() > 1 || call.conv != LlvmCall::C) stop("several results or another convention, not written here");
    const std::string result = call.result.empty() ? "void" : type_of(call.result[0]);
    return "declare " + result + " @\"\\01" + symbol + "\"(" + types + ")\n" +
           "define void @" + name + "(" + addresses + ") {\n" + loads + (result == "void" ? "  " : "  %r = ") +
           "call " + result + " @\"\\01" + symbol + "\"(" + values + ")\n" +
           (result == "void" ? "" : "  store " + result + " %r, ptr %result, align 1\n") + "  ret void\n}\n";
}

int main(int argc, char** argv) {
    if (argc != 5) stop("call_shop .../shop.hpp x86_64-linux-gnu gcc 13.3");
    const std::map<std::string, Compiler> compilers = {{"gcc", Compiler::Gcc}, {"clang", Compiler::Clang}, {"appleclang", Compiler::AppleClang}, {"msvc", Compiler::Msvc}};
    HeaderRequest request;
    request.headers = {argv[1]}; // one that includes others needs request.system_include_paths, too
    request.target = need(parse_target(argv[2])); // and who compiles the library, as C++17
    if (!compilers.count(argv[3])) stop("gcc, clang, appleclang or msvc");
    request.target.compiler = compilers.at(argv[3]);
    char dot;
    std::istringstream(argv[4]) >> request.target.compiler_major >> dot >> request.target.compiler_minor;

    Context context; // owns the declarations
    const Headers headers = need(read_headers(context, request, "shop.model")); // the next run takes them from this file
    for (const Message& m : headers.messages) std::cerr << m.text << "\n";
    if (headers.has_errors()) return 1;

    const Session session(need(make_abi(request.target))); // one for all questions
    std::ofstream ir("call.ll"), cpp("wrappers.cpp");
    std::vector<WrapperItem> items;
    const Record* item = nullptr;
    for (const Declaration& d : headers.declarations) {
        if (d.kind == Declaration::Class) item = need(d.model).record;
        if (d.kind != Declaration::Function) continue;
        const Function* f = need(d.model).function;
        if (d.symbol == Declaration::InLibrary) ir << caller(session, f->name, *f);
        else items.emplace_back(f);
    }
    const Wrappers wrappers = need(write_wrappers(session, context, "shop", request.headers, items));
    cpp << wrappers.source;
    const Wrapper with_tax = need(wrappers.items.at(0)); // gets the address of a ResultLayout, then the arguments
    ir << caller(session, "with_tax", *with_tax.function);

    // print(with_tax(total({2.5, 4}))). An exception in with_tax would be another state than 0.
    const RecordLayout layout = need(record_layout(session, *item));
    ir << "define i32 @main() {\n"
          "  %item = alloca [64 x i8], align 16\n  %sum = alloca double\n  %taxed = alloca [64 x i8], align 16\n  %to = alloca ptr\n"
          "  %price = getelementptr i8, ptr %item, i64 " << layout.field_bit_offsets[0] / 8 << "\n  store double 2.5, ptr %price\n"
          "  %count = getelementptr i8, ptr %item, i64 " << layout.field_bit_offsets[1] / 8 << "\n  store i32 4, ptr %count\n"
          "  call void @total(ptr %sum, ptr %item)\n"
          "  store ptr %taxed, ptr %to\n  call void @with_tax(ptr null, ptr %to, ptr %sum)\n"
          "  %value = getelementptr i8, ptr %taxed, i64 " << with_tax.result.value_offset << "\n  call void @print(ptr null, ptr %value)\n"
          "  %state_at = getelementptr i8, ptr %taxed, i64 " << with_tax.result.state_offset << "\n  %state = load i32, ptr %state_at\n"
          "  ret i32 %state\n}\n";
}
```
```cmake
# CMakeLists.txt
cmake_minimum_required(VERSION 3.15)
project(shop CXX)
set(CMAKE_CXX_STANDARD 17)
set(LINKRULE_HEADERS ON)
add_subdirectory(${LINKRULE} linkrule)
add_executable(call_shop call_shop.cpp)
target_link_libraries(call_shop PRIVATE linkrule::headers)

set(header ${CMAKE_CURRENT_SOURCE_DIR}/shop.hpp)
add_custom_command(OUTPUT call.ll wrappers.cpp COMMAND call_shop ${header} ${BUILT_BY} DEPENDS ${header})
add_custom_command(OUTPUT call.o COMMAND clang -c call.ll -o call.o DEPENDS call.ll)
add_executable(shop shop.cpp wrappers.cpp call.o)
```
It needs the libraries of Clang 18 or 20 and `clang` in the `PATH`. `LINKRULE` is this repository, and `BUILT_BY` your C++ compiler: for
example `x86_64-windows-msvc;msvc;19.43` or `aarch64-macos;appleclang;21.0`. LLVM's own archives for Windows also need
`-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`.
```console
$ cmake -S . -B build -G Ninja -DLINKRULE=../liblinkrule "-DBUILT_BY=x86_64-linux-gnu;gcc;13.3"
$ cmake --build build
$ build/shop
12
```

## Without Clang
The core has no dependencies: you describe the declarations yourself.

```cpp
// ask.cpp
#include <iostream>
#include "linkrule/abi.hpp"
using namespace linkrule;

int main() {
    Context c; // struct Shape { virtual void draw(); int id; };
    Record* shape = c.new_record();
    shape->name = "Shape";
    shape->complete = true;
    FunctionType draws;
    draws.result = c.scalar(TypeKind::Void);
    Function* draw = c.new_function();
    draw->name = "draw";
    draw->kind = FunctionKind::Method;
    draw->scope = c.scope_of(shape);
    draw->type = c.function(draws)->function;
    draw->is_virtual = true;
    shape->methods.push_back(draw);
    Field id;
    id.name = "id";
    id.type = c.scalar(TypeKind::Int);
    shape->fields.push_back(id);

    Target target = *parse_target("x86_64-linux-gnu");
    target.compiler = Compiler::Gcc;
    target.compiler_major = 13;

    const Session session(*make_abi(target)); // keep it as long as the classes: it remembers what it worked out
    std::cout << record_layout(session, *shape)->size << " bytes\n"
              << *symbol_name(session, *draw, StructorVariant::Complete) << "\n"
              << "at " << virtual_call(session, *shape, draw)->slot << " in the virtual table\n"
              << "this in register " << call_plan(session, *draw, StructorVariant::Complete, {})->hidden[0].part.reg << "\n"; // 7 is rdi
}
```
```console
$ ask
16 bytes
_ZN5Shape4drawEv
at 0 in the virtual table
this in register 7
```

Every answer is a `Result`: check it before you use it, `error().message` says why there is none. A class may not change once a
`Session` was asked about it, and one thread at a time may ask. For a single question, pass the `Abi` itself.

## Build

    cmake -S . -B build -G Ninja
    cmake --build build
    python verify/run.py              # check the rules against every compiler on this machine
    python verify/run.py --self-test  # break rules on purpose: every check must notice
