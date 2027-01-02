// A check turns the library's own answers into a C++ program for one target. The real compiler for that target then
// compiles it: facts known at compile time are static_asserts, the rest is checked when the program runs. The program
// is self-contained, so it also runs under an emulator or on another machine.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "linkrule/abi.hpp"

namespace verify {

struct Request {
    linkrule::Abi abi;
    // Of `abi`, for this check alone: it asks this one for every answer that is compared, so that a remembered answer has to be as right as
    // a fresh one. `abi` itself, or `real`, is for classes that still change, and those that are made for one question.
    const linkrule::Session& session;
    uint64_t seed;
    unsigned count; // how many random cases to add to those that are always made
    linkrule::Abi real; // the same as abi, but never sabotaged: what decides which code the compiler accepts
    // One program can be split into several, for a compiler that would take too long: each of them has the same classes and
    // asks its own share of the questions.
    unsigned part, parts;
    std::string mistake; // a wrong answer on purpose that no fact leads to: see Lifetime::mistaken, and mistaken() in calls.cpp

    bool asks(size_t question) const { return question % parts == part; }
    // A mistake that every check can make: a group of questions is neither asked nor missed.
    bool drops_group() const { return mistake == "group_dropped"; }
};

// The tables, and where the library does not know a thunk of cl the one that does all, as Clang's: right in a finished object.
linkrule::Result<linkrule::VirtualTables> whole_tables(const linkrule::Session& session, const linkrule::Record& record);

struct Program {
    std::string source;
    std::string assembly;     // for a compiler without inline assembly: a second file, for its assembler
    std::string llvm;         // a second file in LLVM IR, see llvm.cpp
    std::string places;       // and where LLVM has to find each parameter of its functions, one per line
    // How many comparisons were written down, by whoever writes them. What was really compared has to add up to it, with what is
    // left out for a reason (settle() in run.py).
    uint64_t planned = 0;
    // The same for a row that is only compiled, where that looks at something else: for LLVM's places bytes of values, counted from
    // the plans alone, and for `lifetime` the comparisons that Clang's optimizer works out. With those that only a program can make.
    uint64_t compiled_planned = 0;
    std::map<std::string, unsigned> compiled_left;
    unsigned cases = 0;       // things compared with the real compiler
    unsigned unsupported = 0; // things the library declined to answer: reported, never hidden
    std::map<std::string, unsigned> declined; // how many of them for which reason, where the check knows it
    std::map<std::string, unsigned> skipped;  // things that the check itself does not ask, and why
    // True while a check asks what only the seed's count adds. That is counted apart: the rest has to be exactly what is always asked,
    // whatever the seed and the count are, so that nothing the seed adds can hide that some of it is lost (asks_for_others() in run.py).
    bool of_seed = false;
    struct {
        uint64_t planned = 0, compiled_planned = 0;
        std::map<std::string, unsigned> declined, skipped;
    } seeds;
    // Of the planned comparisons, those that only the compiler can say whether they can be made, and why not. How many it then did not
    // allow is counted where it is seen.
    std::map<std::string, unsigned> may_leave;
    std::map<std::string, unsigned> known_broken; // of the planned comparisons, those left out as `miscompiled`, and why
    // What the library says is no C++: a program that the compiler has to refuse, and the same without the last class,
    // which it has to accept.
    std::vector<std::pair<std::string, std::string>> refused;
    // What the compiler has to accept without a warning, with exceptions and without.
    std::string strict;
    std::string wrong;        // set when the library called something invalid that is meant to be C++: the check fails

    // A check whose answers are in the object file fills these in, and the program is then only compiled. The object
    // must define exactly `symbols`, each once, apart from those in `allowed` and names that start with one of
    // `other_symbols`: what the compiler adds and no rule here describes yet.
    std::vector<std::string> symbols;
    std::vector<std::string> other_symbols;
    // The library's names of what some compilers define here and others do not, by what it is. A compiler has to write some of each kind, or nobody knows whether they are right.
    std::map<std::string, std::vector<std::string>> allowed;

    // A check of tables in the assembly: "symbol offset value" for each entry, where the value is a number or another
    // symbol with or without "+offset". Those of `unused_tables` may be missing: this compiler sees that nothing needs them.
    std::vector<std::string> tables, unused_tables;

    // What the library must not answer, because its answer would be wrong.
    void refuse(const std::string& what, const linkrule::Result<std::string>& name) {
        if (name) symbols.push_back("<answered for " + what + ": " + *name + ">");
    }
    // What nothing can have: the library must say that the question is wrong, not that it does not know.
    void reject(const std::string& what, const linkrule::Result<std::string>& name) {
        refuse(what, name);
        if (!name && name.error().code != linkrule::Errc::InvalidInput) symbols.push_back("<not called invalid: " + what + ">");
    }
    // The library calls a question wrong that is meant to be right: an error of one of the two. The first is reported.
    void is_wrong(const std::string& what) {
        if (wrong.empty()) wrong = what;
    }
    void decline(const std::string& reason, unsigned times = 1) {
        unsupported += times;
        declined[reason] += times;
        if (of_seed) seeds.declined[reason] += times;
    }
    // Every comparison is planned here.
    void plan(uint64_t comparisons, bool seeds_own) {
        planned += comparisons;
        if (seeds_own) seeds.planned += comparisons;
    }
    void plan(uint64_t comparisons) { plan(comparisons, of_seed); }
    void plan_compiled(uint64_t comparisons, bool seeds_own) {
        compiled_planned += comparisons;
        if (seeds_own) seeds.compiled_planned += comparisons;
    }
    void plan_compiled(uint64_t comparisons) { plan_compiled(comparisons, of_seed); }
};

// One thing that a check sets out to ask. It has to end in comparisons, in an answer that the library declines, or in a reason why
// the check does not ask: one that ends without any was passed over silently, and then there is no program at all.
class Asking {
public:
    Asking(Program& program, const std::string& what) : program_(program), what_(what) {}
    Asking(const Asking&) = delete;
    Asking& operator=(const Asking&) = delete;
    ~Asking() {
        if (!ended_) program_.is_wrong(what_ + ", which the check passes over silently");
    }
    // `text` holds this many comparisons.
    std::string compare(const std::string& text, unsigned comparisons = 1) {
        ended_ = ended_ || comparisons;
        program_.plan(comparisons);
        return text;
    }
    std::string equal(const std::string& what, uint64_t library, const std::string& compiler) {
        return compare("    lr_equal(\"" + what + "\", " + std::to_string(library) + ", " + compiler + ");\n");
    }
    void declined(const linkrule::Error& error) {
        ended_ = true;
        if (error.code == linkrule::Errc::Unsupported) program_.decline(error.message);
        else program_.is_wrong(what_ + ": " + error.message);
    }
    void skipped(const std::string& reason, unsigned times = 1) {
        ended_ = ended_ || times;
        if (times) program_.skipped[reason] += times;
        if (times && program_.of_seed) program_.seeds.skipped[reason] += times;
    }
    // Its comparisons are those of something that others ask for, too, and were counted there.
    void shared() { ended_ = true; }
    // The compiler is known to emit broken code for so many comparisons.
    void miscompiled(const std::string& reason, unsigned comparisons = 1) {
        compare("", comparisons);
        program_.known_broken[reason] += comparisons;
    }

private:
    Program& program_;
    const std::string what_;
    bool ended_ = false;
};

// Whether the target's compiler has this built-in type. Not asked from the facts: a wrong one would hide itself.
bool has_scalar(const linkrule::Target& target, linkrule::TypeKind kind);
inline bool is_apple(const linkrule::Target& t) { return t.os == linkrule::OS::MacOS || t.os == linkrule::OS::IOS; }
// How C++ spells a type. Every use can put a name straight after it, because wrapped types go through the alias
// template Id: Id<int(char)>* is a pointer to function. Aliases are transparent, so they change no symbol.
std::string spell(linkrule::QualType type);
const char* access_text(linkrule::Access access); // `public`
std::string text_of(const linkrule::Result<std::string>& name); // or in < > the reason why there is none
std::string spell_taken(linkrule::CopyFunction::Takes takes, const std::string& type); // a parameter that takes a class, whose name it gets
// The head of a function definition, "int name(char p0, long p1)".
std::string spell_head(const linkrule::FunctionType& type, const std::string& name);
// How C++ declares a function, up to its body or semicolon. Definition and Instantiation go inside in_namespaces().
enum class Spelling { InClass, Definition, Instantiation };
std::string declare(const linkrule::Function& function, Spelling how);
std::string called(const linkrule::Function& function); // its name in a call: `f`, `operator+`, `~C`
// `template <class T0, int T1> ` for a template with such arguments. A template parameter that is a template itself is
// taken to have one type parameter.
std::string template_header(const std::vector<linkrule::TemplateArg>& args);
std::string attributes(const std::vector<std::string>& abi_tags);
// The text inside the namespaces around `scope`; the classes around it are left out.
std::string in_namespaces(const linkrule::Scope* scope, const std::string& text);
// The definition of a class or enum, as C++ text. Everything it uses must be defined before it. Constructors and
// destructors written by the user get an empty body, copies and moves are only declared, and an inline function gets a body
// that never returns, or what `body` says for it and for a destructor. Any class lets LrProbe<N> look at its private members.
// `body` answers with the braces, or with nothing for the usual one. A destructor that is not among the methods has no scope.
typedef std::function<std::string(const linkrule::Function&)> BodyOf;
std::string define(const linkrule::Record& record, const BodyOf& body = BodyOf());
std::string define(const linkrule::Enum& enumeration);
// What every generated program starts with: Id and the reporting helpers. A program that is only compiled uses the
// second, which needs no headers, so that it compiles for systems whose headers are not here.
std::string prelude();
// The parts of what the compiler answers. Each is a mistake for the self-test: that part is wrong alone, and all others are right.
const std::vector<std::string>& answer_parts();
std::string declaration_prelude();
// The end of a program: it runs all of these, each with its own comparisons, and says how much it compared.
// `first` comes before them.
std::string run_all(const Request& request, const std::vector<std::string>& runs, const std::string& first = "");
// Only these runs, for a program that has its own end: without those that a mistake on purpose loses.
std::string all_runs(const Request& request, const std::vector<std::string>& runs);
// What a class has in the source that Record does not say, because its comments ask a front end to leave it out or it is said elsewhere.
struct Beside {
    std::vector<linkrule::CopyFunction> beaten; // templates that lose to one of more_copy_ctors or more_assigns, which is more constrained
    std::vector<const linkrule::Record*> inside; // classes in its scope that are defined behind it
};
Beside& beside(const linkrule::Record& record); // by its name, which no two classes of a program share
// Enough of std::type_info for a typeid in a program that has no headers.
std::string declare_type_info(const linkrule::Abi& abi);
// Whether a class can be made, or if it is abstract, a class below it; only one with virtual functions or bases counts.
bool can_be_built(const linkrule::Abi& abi, const linkrule::Record& record);
// Whether it can only copy one.
bool can_be_copied(const linkrule::Abi& abi, const linkrule::Record& record);
// Whether that would be the only way to make one, and GCC cannot do it.
bool gcc_refuses_copy(const linkrule::Abi& abi, const linkrule::Record& record);
// Why a program cannot make an object of just this class, or null.
const char* why_no_object(const linkrule::Abi& abi, const linkrule::Record& record);
// Why a check skips a base.
const char* const kTwice = "C++ cannot name a base that is there twice";
const char* const kNoBase = "the compiler allows no class below an abstract one with an array without elements";
const char* const kNoCopy = "GCC cannot copy a class with an array without a size";
const char* const kBrokenTables = "Clang makes broken tables for Windows for a class with a deleted function";
// Whether the compiler allows a class below this one. Clang does not below one with `T x[]`, and cl neither below one with `T x[0]`;
// GCC (13 to 15) allows both. An abstract class can only be made as part of another, so a check skips such a one.
bool can_be_base(const linkrule::Abi& abi, const linkrule::Record& record);
// C++ that needs all tables of the class: a function that makes one, or copies one if it can only be copied, or for an abstract class
// a class below it.
std::string making(const linkrule::Record& record, bool abstract, bool only_copied);
// Clang for Windows makes broken virtual tables for a class with a deleted function, or a base with one.
bool has_broken_tables(const linkrule::Abi& abi, const linkrule::Record& record);
// Clang for Windows can crash when it makes an object of such a class, or of one with it inside: a base with a virtual table is moved by
// `__declspec(empty_bases)`, and the class puts a new function into that table (docs/compilers.md). Whether it does is luck, in every version.
bool has_new_function_in_moved_table(const linkrule::Abi& abi, const linkrule::Record& record);

// Adds lr_capture and lr_invoke for the target's processor (see stubs.cpp) to the program.
// `symbols`: the program gets their addresses as lr_symbols[]. `ours`: these functions exist nowhere else; a call of one goes to
// lr_capture, with its place in the list in gpr[LR_WHICH] of the frame.
void add_stubs(const linkrule::Abi& abi, Program& program, const std::vector<std::string>& symbols = std::vector<std::string>(),
               const std::vector<std::string>& ours = std::vector<std::string>());

// Asks every public question where it was seen, where it was not, and with rows of the table left out. What is wrong with that
// on the standard error, and the table as JSON for run.py on the standard output.
int check_evidence();

// Adds the functions in LLVM IR for case `id` to the program, and what C++ has to know about them. All but the first
// `fixed_args` of the plan are for `...`.
// Whether its function in LLVM IR stores this value extended as well, for the program to look at the bits above it.
bool is_widened(const linkrule::LlvmValue& v);
void add_llvm(const std::string& id, const linkrule::CallPlan& plan, size_t fixed_args, const linkrule::LlvmCall& call,
              Program& program);
std::string llvm_prelude();

Program check_scalars(const Request& request);
Program check_calls(const Request& request);
Program check_llvm(const Request& request);
Program check_names(const Request& request);
Program check_records(const Request& request);
Program check_tables(const Request& request);  // what is in the virtual tables, read from the assembly
Program check_vtables(const Request& request); // what a program does with them
Program check_member_constants(const Request& request); // the bytes of pointers to members, read from the assembly
Program check_member_pointers(const Request& request);  // what a program does with them
Program check_special(const Request& request);
Program check_typeinfo(const Request& request); // what is in type info, read from the assembly
Program check_casts(const Request& request);    // what dynamic_cast, typeid and catch make of it
Program check_wrappers(const Request& request); // functions behind generated extern "C" ones
Program check_lifetime(const Request& request); // constructors, destructors, new and delete, in both directions

} // namespace verify
