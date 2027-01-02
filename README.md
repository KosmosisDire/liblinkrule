# liblinkrule

The rules for linking with C and C++ code, as a library: sizes and layouts, symbol names, where each argument and
return value travels, vtables, and object lifetime. It is for compilers and runtimes that want to call C and C++, or be
called by them. It answers questions; it never makes a call or reads a binary itself.

- C++11, no dependencies.
- You describe declarations and a target (processor, system, compiler, version, C++ standard). You get the answer, or
  the reason there is none. It never guesses.
- For templates, inline functions and exceptions it writes C++ functions that anybody can call as C: see [Wrappers](docs/wrappers.md).
- Every rule is checked against the real compilers: see [How it is checked](docs/verification.md), and [Where compilers differ](docs/compilers.md) for what came out of it.

## What it is sure of
By default you only get answers of a kind that a real compiler confirmed for exactly your target: processor, system, compiler,
version and C++ standard. Anything else is `Errc::Unverified`, and the message names the nearest that was seen. To get the answer
anyway, for a compiler newer than this library for example, set `Target::accept_unverified`: then it is your risk. What is known
to be wrong stays declined. `how_seen(target, question)` tells whether programs ran or were only compiled, and `confirmed()` has
the whole table.

**Status: early.** Layouts, calls, symbol names, virtual tables and type info work; the interface may still change. [PLAN.md](PLAN.md) has the order of work.

## Use it in your project
With CMake 3.15 or later, in one of three ways:

```cmake
# installed
find_package(linkrule CONFIG REQUIRED)
```
```cmake
# a folder of your project
add_subdirectory(liblinkrule)
```
```cmake
# downloaded by CMake
include(FetchContent)
FetchContent_Declare(linkrule GIT_REPOSITORY https://github.com/KosmosisDire/liblinkrule GIT_TAG main)
FetchContent_MakeAvailable(linkrule)
```
To install it, name a folder, and give the same one to your project as `CMAKE_PREFIX_PATH`:

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
    cmake --install build --config Release --prefix $HOME/linkrule

| Link | For | Needs |
|---|---|---|
| `linkrule::linkrule` | C++11 and later | |
| `linkrule::c` | C, and a host that loads one library: `-DLINKRULE_C_LIBRARY=SHARED` | static: C++ among the languages of your `project()` |
| `linkrule::headers` | reading headers, in C++ | `-DLINKRULE_HEADERS=ON` and the libraries of Clang 18 or 20, also where you link it |

On Windows Debug and Release can be installed into one folder.

## Ask about a declaration
The core has no dependencies: you describe the declarations yourself. To have them read from headers, see [below](#from-a-header-to-a-call).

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

## From a header to a call
What can be read, and what is declined: [Reading headers](docs/headers.md).
For a whole library, `linkrule-bind` does all of this in one command, and a program without Clang and headers uses what it made: [Bindings ahead of time](docs/ahead-of-time.md).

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
        if (f->symbol == Symbol::InLibrary) ir << caller(session, f->name, *f);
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
find_package(linkrule CONFIG REQUIRED COMPONENTS headers)
add_executable(call_shop call_shop.cpp)
target_link_libraries(call_shop PRIVATE linkrule::headers)

set(header ${CMAKE_CURRENT_SOURCE_DIR}/shop.hpp)
add_custom_command(OUTPUT call.ll wrappers.cpp COMMAND call_shop ${header} ${BUILT_BY} DEPENDS ${header})
add_custom_command(OUTPUT call.o COMMAND clang -c call.ll -o call.o DEPENDS call.ll)
add_executable(shop shop.cpp wrappers.cpp call.o)
```
It needs `clang` in the `PATH`, and in `CMAKE_PREFIX_PATH` the libraries of Clang 18 or 20 and where linkrule was [installed](#use-it-in-your-project)
with `-DLINKRULE_HEADERS=ON`. `BUILT_BY` is your C++ compiler: for example `x86_64-windows-msvc;msvc;19.43` or `aarch64-macos;appleclang;21.0`. LLVM's own archives for Windows also need
`-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`.
```console
$ cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=$HOME/linkrule "-DBUILT_BY=x86_64-linux-gnu;gcc;13.3"
$ cmake --build build
$ build/shop
12
```

## From C, and from every language that can call C
The same questions are in [`linkrule.h`](include/linkrule/linkrule.h), one function and one struct for each of the C++ ones. This asks for the same
`shop.hpp`, as if GCC 13 on Linux had compiled the library:

```c
// ask_shop.c
#include <stdio.h>
#include "linkrule/linkrule.h"

int main(int argc, char** argv) {
    lr_target target = LR_TARGET_INIT; // with the version of the header, which lr_open() compares with the library's
    lr_session* session;
    if (argc != 2) return puts("ask_shop .../shop.hpp"), 1;
    target.compiler = LR_COMPILER_GCC;
    target.compiler_major = 13;
    if (lr_parse_target("x86_64-linux-gnu", &target) != LR_OK || lr_open(&target, &session) != LR_OK) return puts(lr_message(NULL)), 1;

    const char* names[] = {argv[1]};
    lr_header_request request = LR_HEADER_REQUEST_INIT;
    request.headers = names;
    request.header_count = 1;
    const lr_headers* headers;
    if (lr_read_headers(session, &request, NULL, &headers) != LR_OK) return puts(lr_message(session)), lr_close(session), 1;
    for (size_t i = 0; i < headers->message_count; ++i) puts(headers->messages[i].text);
    if (headers->has_errors) return lr_close(session), 1;

    for (size_t i = 0; i < headers->declaration_count; ++i) {
        const lr_declaration* d = &headers->declarations[i];
        const char* symbol;
        const lr_call_plan* plan;
        if (d->kind != LR_DECLARATION_FUNCTION) continue;
        if (d->status != LR_OK) printf("%s: %s\n", d->name, d->message);
        else if (lr_function(session, d->function)->symbol != LR_SYMBOL_IN_LIBRARY) printf("%s needs a wrapper\n", d->name);
        else if (lr_function_symbol(session, d->function, LR_COMPLETE, &symbol) != LR_OK ||
                 lr_function_call_plan(session, d->function, LR_COMPLETE, NULL, 0, &plan) != LR_OK)
            printf("%s: %s\n", d->name, lr_message(session));
        else {
            printf("%s is %s, called with%s", d->name, symbol, plan->arg_count ? "" : " nothing");
            for (size_t k = 0; plan->arg_count && k < plan->args[0].part_count; ++k) { // the pieces of its first argument
                const lr_part* part = &plan->args[0].parts[k];
                if (part->place == LR_PLACE_REGISTER) printf(" %s%u", part->reg_class == LR_REG_FLOAT ? "xmm" : "r", part->reg); // r7 is rdi
            }
            printf("\n");
        }
    }
    lr_close(session); // and all of the above with it
    return 0;
}
```
```console
$ ask_shop $PWD/shop.hpp
shop::total is _ZN4shop5totalENS_4ItemE, called with xmm0 r7
shop::print is _ZN4shop5printEd, called with xmm0
shop::with_tax needs a wrapper
```
Link `linkrule::c`; with `-DLINKRULE_C_LIBRARY=SHARED` it is one library to load, with everything in it. What a field means is written at the same
name in the C++ headers, and [The C interface](docs/c-api.md) who owns what and how errors come back.

## Build

    cmake -S . -B build -G Ninja
    cmake --build build
    python verify/run.py              # check the rules against every compiler on this machine
    python verify/run.py --self-test  # break rules on purpose: every check must notice
