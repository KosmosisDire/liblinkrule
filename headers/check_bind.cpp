// What linkrule-bind takes out of the words of compilers and linkers and out of object files, each with an example that once went wrong or that no row here shows:
//     linkrule-bind-check TWO-NAMES.o OTHER-NAMES.o
// The two are made by headers/real.py --self-test.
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
