// What linkrule-bind takes out of the words of compilers and linkers and out of object files, each with an example that once went wrong or that no row here shows:
//     linkrule-bind-check TWO-NAMES.o OTHER-NAMES.o
// The two are made by headers/real.py --self-test.
#include <filesystem>
#include <fstream>
#include <iostream>

#include "headers/bind.hpp"

using namespace linkrule;

namespace {
int wrong = 0;

void expect(const std::string& what, const std::string& found, const std::string& wanted) {
    if (found == wanted) return;
    ++wrong;
    std::cout << "NOT SO: " << what << ": '" << found << "', and it should be '" << wanted << "'\n";
}
std::string lines(const std::vector<bind::Refusal>& all) {
    std::string s;
    for (const bind::Refusal& r : all) s += std::to_string(r.line) + (r.in_source ? " own " : " theirs ") + r.error + ";";
    return s;
}
std::string names(const std::vector<std::string>& all) {
    std::string s;
    for (const std::string& n : all) s += n + ";";
    return s;
}
} // namespace

int main(int argc, char** argv) {
    // cl names the class's first user, too, and that is often another wrapper: only "the first reference" is the one.
    expect("cl, a member of a class template",
           lines(bind::refusals_of(bind::Style::NotesBehind,
                                   "C:\\lib\\array.h(20): error C2678: binary '<': no operator found\n"
                                   "C:\\lib\\array.h(20): note: while compiling class template member function 'void Array<X>::sort(void)'\n"
                                   "C:\\w\\part-3.cc(70): note: see reference to class template instantiation 'Array<X>' being compiled\n"
                                   "C:\\w\\part-3.cc(95): note: see the first reference to 'Array<X>::sort' in 'lr_sort_1'\n"
                                   "C:\\w\\part-3.cc(120): error C2440: 'static_cast': cannot convert\n",
                                   "part-3.cc")),
           "95 theirs error C2678: binary '<': no operator found;120 own error C2440: 'static_cast': cannot convert;");
    expect("Clang says behind an error for which use it is",
           lines(bind::refusals_of(bind::Style::NotesBehind,
                                   "In file included from /w/part-3.cc:1:\n/lib/array.h:20:9: error: no matching function\n"
                                   "/w/part-3.cc:95:12: note: in instantiation of member function 'Array<X>::sort' requested here\n",
                                   "part-3.cc")),
           "95 theirs error: no matching function;");
    expect("GCC says it in front",
           lines(bind::refusals_of(bind::Style::NotesInFront,
                                   "/lib/array.h: In instantiation of 'void Array<T>::sort()':\n/w/part-3.cc:95:12:   required from here\n"
                                   "/lib/array.h:20:9: error: no match for 'operator<'\n/w/part-3.cc:70:1: note: candidate\n/w/part-3.cc:120:5: error: invalid cast\n",
                                   "part-3.cc")),
           "95 theirs error: no match for 'operator<';120 own error: invalid cast;");
    expect("GCC's other word for an error",
           lines(bind::refusals_of(bind::Style::NotesInFront, "/lib/a.h: In instantiation of 'void Holder<T>::go()':\n/w/part-3.cc:95:12:   required from here\n/lib/a.h:2:61: sorry, unimplemented: mangling noexcept_expr\n", "part-3.cc")),
           "95 theirs sorry, unimplemented: mangling noexcept_expr;");

    // What says nothing of the code: no wrapper is left out for it.
    const auto at_fault = [](int code, const char* text) {
        const bind::Fault fault = bind::blame_in({code, text}).fault;
        return std::string(fault == bind::Fault::Nobody ? "nobody" : fault == bind::Fault::Code ? "the code" : fault == bind::Fault::Compiler ? "the compiler" : "the computer");
    };
    expect("what went well", at_fault(0, "C:\\lib\\a.h(3): error C2065: 'x': undeclared identifier\n"), "nobody");
    for (const char* text : {"/w/part-3.cc:95:12: fatal error: error writing to /tmp/x.s: No space left on device\n", "C:\\w\\part-3.cc(95): fatal error C1060: compiler is out of heap space\n",
                             "C:\\w\\part-3.cc(95): fatal error C1076: compiler limit: internal heap limit reached\n", "cc1plus.exe: out of memory allocating 65536 bytes\n", "c1xx: error C3859: Failed to create virtual memory for PCH\n",
                             "g++: fatal error: Killed signal terminated program cc1plus\n", "fatal error: error in backend: IO failure on output stream: no space on device\n", "part-3.cc\n", "",
                             "terminate called after throwing an instance of 'std::bad_alloc'\n  what():  std::bad_alloc\n", "g++: internal compiler error: Killed (program cc1plus)\n", "error: unable to open output file 'x.o': 'Permission denied'\n",
                             "C:\\w\\part-3.cc(95): error C2471: cannot update program database 'C:\\w\\objects.pdb'\n", "C:\\lib\\a.h(3): error C2065: 'x': undeclared identifier\nc1xx: error C3859: Failed to create virtual memory for PCH\n",
                             "/lib/a.h:7:10: fatal error: b.h: Permission denied\n",
                             "clang-20: error: unable to execute command: Killed\nclang-20: error: clang frontend command failed due to signal (use -v to see invocation)\n",
                             "clang: error: unable to execute command: Killed: 9\n", "clang: error: unable to execute command: posix_spawn failed: Resource temporarily unavailable\n", "g++: internal compiler error: Terminated (program cc1plus)\n",
                             "LLVM ERROR: out of memory\nclang++: error: clang frontend command failed with exit code 134 (use -v to see invocation)\n", "something new that nobody here has read before\n"})
        expect(text, at_fault(1, text), "the computer");
    for (const char* text : {"/w/part-3.cc:95:12: error: no matching function\n", "C:\\w\\part-3.cc(95): error C2338: static_assert failed\n", "C:\\w\\part-3.cc(900): fatal error C1003: error count exceeds 100; stopping compilation\n",
                             "/lib/a.h:3:5: fatal error: template instantiation depth exceeds maximum of 900\n", "/lib/a.h:3:5: fatal error: recursive template instantiation exceeded maximum depth of 1024\n",
                             "/lib/a.h:2:61: sorry, unimplemented: mangling noexcept_expr\n",
                             // Code has any words, and compilers quote it.
                             "C:/lib/a.h: In instantiation of 'T* Pool<T>::make() [with T = std::bad_alloc]':\nC:/w/part-3.cc:95:12:   required from here\nC:/lib/a.h:6:17: error: no matching function for call to 'NoDefault::NoDefault()'\n"
                             "    7 |     if (!p) throw std::bad_alloc(); // fatal error, out of memory\n      |             ^~~~~\nC:/lib/a.h:3:5: note: candidate: 'std::bad_alloc::bad_alloc()'\n",
                             "C:\\lib\\a.h(6): error C2440: 'return': cannot convert from 'const T' to 'std::bad_alloc'\n        with\n        [\n            T=std::bad_alloc\n        ]\n", "C:\\lib\\a.h(6,17): error C2338: static_assert failed: 'out of memory'\n",
                             "/lib/a.h:6:3: error: static assertion failed: Permission denied\n", "C:\\lib\\a.h(6): fatal error C1189: #error:  out of memory\n", "/lib/a.h:6:2: error: #error fatal error: No space left on device\n"})
        expect(text, at_fault(1, text), "the code");

    // The compiler's own error.
    for (const char* text : {"/w/part-3.cc:95:34: internal compiler error: in tsubst, at cp/pt.cc:16725\n",
                             "clang-20: error: unable to execute command: Segmentation fault (core dumped)\nclang-20: error: clang frontend command failed due to signal (use -v to see invocation)\n", "C:\\w\\part-3.cc(95): fatal error C1001: Internal compiler error.\n(compiler file 'msc1.cpp', line 1589)\n",
                             "g++: internal compiler error: Segmentation fault signal terminated program cc1plus\n", "clang++: error: clang frontend command failed with exit code 139 (use -v to see invocation)\n"})
        expect(text, at_fault(1, text), "the compiler");
    for (const char* text : {"/lib/a.h:6:3: error: static assertion failed: internal compiler error\n", "C:\\lib\\a.h(6): error C2338: static_assert failed: 'Internal compiler error'\n", "C:\\lib\\a.h(6): error C2065: 'x'\n    7 | // internal compiler error\n"})
        expect(text, at_fault(1, text), "the code");

    // The library's own files, however somebody writes their folder; and nothing old beside what is new.
    namespace fs = std::filesystem;
    const fs::path here = fs::temp_directory_path() / "linkrule-bind-check";
    fs::create_directories(here / "include" / "lib"), fs::create_directories(here / "include2");
    for (const char* file : {"include/lib/a.h", "include2/b.h", "old.dll"}) std::ofstream(here / file) << "\n";
    const std::string a = (here / "include/lib/a.h").string(), b = (here / "include2/b.h").string(), folder = (here / "include").string();
    const auto within = [](const std::string& file, const std::string& in) { return std::string(bind::is_within(file, in) ? "within" : "not within"); };
    for (const std::string& in : {folder, folder + "/", folder + "//", (here / "include2/../include/.").string(), (here / "include/lib/..").string()}) expect(in + " has a.h", within(a, in), "within");
    for (const std::string& in : {folder, folder + "/", std::string()}) expect(in + " does not have b.h", within(b, in), "not within");
#ifdef _WIN32
    std::string other = folder;
    for (char& c : other) c = c == '\\' ? '/' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    expect(other + " has a.h", within(a, other + "/"), "within");
#endif
    const std::string old = (here / "old.dll").string();
    expect("old files go", bind::take_away({old, (here / "never.lib").string()}) && !fs::exists(old) && fs::exists(a) ? "gone" : "there", "gone");

    // -Wp, hands on what changes the headers.
    const auto taken = [](const std::vector<std::string>& words, bool like_cl) {
        HeaderRequest request;
        std::vector<std::string> other;
        const Result<bool> fine = bind::read_words(words, like_cl, {}, request, other);
        return fine ? names(request.flags) + "|" + names(other) : "no: " + fine.error().message.substr(0, 50);
    };
    expect("-Wp,", taken({"g++", "-Wp,-DWIDE,-UNARROW", "-Wp,-D,MORE=2", "-Wall"}, false), "-DWIDE;-UNARROW;-DMORE=2;|-Wall;");
    expect("-Wp, with more", taken({"g++", "-Wp,-include,x.h"}, false), "no: the flag '-Wp,-include,x.h' is not taken: of what ");
    expect("clang-cl's", taken({"clang-cl", "/clang:-DWIDE", "/clang:-Wp,-UNARROW", "/W4"}, true), "-DWIDE;-UNARROW;|/W4;");
    expect("clang-cl's with more", taken({"clang-cl", "/clang:-fshort-enums"}, true), "no: the flag '/clang:-fshort-enums' is not taken: what");

    expect("cl's linker", names(bind::missing_in("a.obj : error LNK2019: unresolved external symbol \"public: void __cdecl A::f(int)\" (?f@A@@QEAAXH@Z) referenced in function lr_f_1\n"
                                                 "a.obj : error LNK2001: unresolved external symbol plain\n")),
           "?f@A@@QEAAXH@Z;plain;");
    expect("GNU's linker", names(bind::missing_in("part-0.o:part-0.cc:(.text.lr_f_1+0x5): undefined reference to `_ZN1A1fEi'\n")), "_ZN1A1fEi;");
    expect("GNU's linker about a .def file", names(bind::missing_in("ld.exe: cannot export _ZTVN10__cxxabiv121__vmi_class_type_infoE: symbol not found\n")), "_ZTVN10__cxxabiv121__vmi_class_type_infoE;");
    expect("LLVM's linker", names(bind::missing_in("ld.lld: error: undefined symbol: _ZN1A1fEi\n>>> referenced by part-0.cc\n")), "_ZN1A1fEi;");
    expect("Apple's linker", names(bind::missing_in("Undefined symbols for architecture arm64:\n  \"__ZN1A1fEi\", referenced from:\n      _lr_f_1 in part-0.o\n")), "__ZN1A1fEi;");

    // In the first object _ZN2ItC1Ev and _ZN2ItC2Ev are one function, as GCC writes constructors on Linux. It lacks a base.
    bind::Uses uses;
    for (int i = 1; i < argc; ++i)
        if (const auto read = uses.add(argv[i]); !read) expect(argv[i], read.error().message, "");
    for (const char* symbol : {"_ZN2ItC1Ev", "_ZN2ItC2Ev", "_ZN4BaseC2Ev", "gone"}) {
        std::string found;
        for (const std::string& by : uses.leading_to(symbol))
            if (by.compare(0, 3, "lr_") == 0) found += by + ";";
        expect(std::string("who leads to ") + symbol, found, symbol == std::string("gone") ? "lr_Tables;" : "lr_It;");
    }
    if (argc != 4) expect("the object files", std::to_string(argc - 1), "3");
    std::cout << (wrong ? "" : "all as it should be\n");
    return wrong ? 1 : 0;
}
