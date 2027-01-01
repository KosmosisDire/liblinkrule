// The one check that asks no compiler: whether the library refuses what its table does not name, for every public question.
#include <cstdio>
#include <functional>
#include <iostream>
#include <set>

#include "src/evidence.hpp"
#include "verify/check.hpp"

using namespace linkrule;

namespace verify {

namespace {
const char* option_of(Compiler c) { // for --compiler, see compiler_named() in main.cpp
    return c == Compiler::Msvc ? "msvc" : c == Compiler::Clang ? "clang" : c == Compiler::Gcc ? "gcc" : "appleclang";
}

const char* flag_of(const Flags& f) { // behind the version, see flag_named() in main.cpp
    return f.permissive == Flag::Default ? "" : f.permissive == Flag::On ? "/permissive" : "/permissive-";
}

struct Asked {
    Question question;
    const char* function;
    std::function<Error(const Abi&)> ask; // the error, or an empty message
};

template <class T> Error error_of(const Result<T>& answer) { return answer ? Error{Errc::InvalidInput, ""} : answer.error(); }

// One call of every public function that answers.
struct Questions {
    Context c;
    Record record;
    Scope scope;
    Function method, function, constructor, destructor;
    FunctionType signature, no_result;
    Variable variable;
    SpecialSymbol table;
    VtableEntry of_method, of_table;
    std::vector<Asked> all;

    Questions() {
        signature.result = c.scalar(TypeKind::Int);
        scope.kind = ScopeKind::Record;
        scope.record = &record;
        method.name = "m";
        method.scope = &scope;
        method.is_virtual = true;
        method.kind = FunctionKind::Method;
        method.type = &signature;
        no_result.result = c.scalar(TypeKind::Void);
        constructor.kind = FunctionKind::Constructor;
        destructor.kind = FunctionKind::Destructor;
        for (Function* f : {&constructor, &destructor}) f->scope = &scope, f->type = &no_result;
        record.name = "R";
        record.complete = true;
        record.methods.push_back(&method);
        function.name = "f";
        function.type = &signature;
        variable.name = "v";
        variable.type = c.scalar(TypeKind::Int);
        table.record = &record;
        of_method.kind = of_table.kind = VtableEntry::Function;
        of_method.function = &method;
        of_table.kind = VtableEntry::TypeInfo;
        of_table.symbol.kind = SpecialKind::TypeInfo;
        of_table.symbol.type = c.record(&record);

        const auto add = [&](Question q, const char* name, std::function<Error(const Abi&)> ask) { all.push_back(Asked{q, name, ask}); };
        add(Question::Scalars, "layout_of(int)", [&](const Abi& a) { return error_of(layout_of(a, c.scalar(TypeKind::Int))); });
        add(Question::Scalars, "layout_of(R*[2])", [&](const Abi& a) { return error_of(layout_of(a, c.array(c.pointer(c.record(&record)), 2))); });
        add(Question::Layout, "layout_of(R)", [&](const Abi& a) { return error_of(layout_of(a, c.record(&record))); });
        add(Question::Layout, "record_layout", [&](const Abi& a) { return error_of(record_layout(a, record)); });
        add(Question::Layout, "record_traits", [&](const Abi& a) { return error_of(record_traits(a, record)); });
        add(Question::Calls, "call_plan", [&](const Abi& a) { return error_of(call_plan(a, signature, &record, {})); });
        add(Question::Lifetime, "structor_call", [&](const Abi& a) { return error_of(structor_call(a, record, FunctionKind::Constructor, ObjectRole::Complete)); });
        add(Question::Lifetime, "array_cookie", [&](const Abi& a) { return error_of(array_cookie(a, c.record(&record))); });
        add(Question::Lifetime, "allocation", [&](const Abi& a) { return error_of(allocation(a, c.record(&record), Operator::New)); });
        for (Function* f : {&constructor, &destructor})
            add(Question::Lifetime, "call_plan(constructor or destructor)", [f](Abi a) {
                a.seen[static_cast<int>(Question::Calls)] = Seen::Ran; // that it needs plans of calls, too, is asked below
                return error_of(call_plan(a, *f, StructorVariant::Complete, {}));
            });
        add(Question::Calls, "call_plan(constructor), with its Lifetime seen", [&](Abi a) {
            a.seen[static_cast<int>(Question::Lifetime)] = Seen::Ran;
            return error_of(call_plan(a, constructor, StructorVariant::Complete, {}));
        });
        add(Question::LlvmViews, "llvm_call", [&](Abi a) {
            a.seen[static_cast<int>(Question::Calls)] = Seen::Ran; // whether there is a plan is the question above
            const Result<CallPlan> plan = call_plan(a, signature, nullptr, {});
            return error_of(llvm_call(a, signature, plan ? *plan : CallPlan())); // refusing needs no plan
        });
        add(Question::Names, "symbol_name(function)", [&](const Abi& a) { return error_of(symbol_name(a, function, StructorVariant::Complete)); });
        add(Question::Names, "symbol_name(variable)", [&](const Abi& a) { return error_of(symbol_name(a, variable)); });
        add(Question::Names, "symbol_name(entry of a function)", [&](const Abi& a) { return error_of(symbol_name(a, of_method)); });
        add(Question::SpecialNames, "symbol_name(entry of type info)", [&](const Abi& a) { return error_of(symbol_name(a, of_table)); });
        add(Question::SpecialNames, "symbol_name(special)", [&](const Abi& a) { return error_of(symbol_name(a, table)); });
        add(Question::VirtualTables, "virtual_tables", [&](const Abi& a) { return error_of(virtual_tables(a, record)); });
        add(Question::VirtualCalls, "virtual_call", [&](const Abi& a) { return error_of(virtual_call(a, record, &method)); });
        add(Question::TypeInfo, "type_info_of", [&](const Abi& a) { return error_of(type_info_of(a, c.record(&record))); });
        const Type* const pointer = c.member_pointer(&record, c.function(signature));
        const Type* const data = c.member_pointer(&record, c.scalar(TypeKind::Int));
        add(Question::MemberPointers, "member_pointer_layout", [pointer](const Abi& a) { return error_of(member_pointer_layout(a, pointer)); });
        add(Question::MemberPointers, "member_pointer_to(function)", [&, pointer](const Abi& a) { return error_of(member_pointer_to(a, pointer, method)); });
        add(Question::MemberPointers, "member_pointer_to(field)", [&, data](const Abi& a) { return error_of(member_pointer_to(a, data, record, 0)); });
        add(Question::MemberPointers, "member_pointer_conversion", [pointer](const Abi& a) { return error_of(member_pointer_conversion(a, pointer, pointer)); });
        add(Question::MemberPointerUse, "member_pointer_use", [pointer](const Abi& a) { return error_of(member_pointer_use(a, pointer)); });
    }
};

std::string words(const std::vector<Question>& questions) {
    std::string s;
    for (Question q : questions) s += std::string(s.empty() ? "\"" : ", \"") + question_name(q) + "\"";
    return "[" + s + "]";
}
} // namespace

int check_evidence() {
    int wrong = 0;
    const auto fail = [&](const std::string& what) { ++wrong, std::cerr << "evidence: " << what << "\n"; };
    Questions questions;
    std::set<Question> with_function;
    for (const Asked& a : questions.all) with_function.insert(a.question);
    if (with_function.size() != kQuestions) fail("not every Question has a function here");

    // `abi` answers exactly what `seen` says, and refuses the rest under the right name.
    const auto expect = [&](Abi abi, const std::string& where) {
        for (const Asked& a : questions.all) {
            const bool answered = abi.seen[static_cast<int>(a.question)] != Seen::Never;
            const Error error = a.ask(abi);
            const bool refused = error.code == Errc::Unverified && error.message.find(question_name(a.question)) == 0;
            if (answered ? !error.message.empty() : !refused)
                fail(where + ": " + a.function + (answered ? " should answer: " : " should be refused: ") + error.message);
        }
    };
    const std::vector<Confirmed>& table = confirmed();
    for (size_t i = 0; i < table.size(); ++i) {
        const Confirmed& row = table[i];
        std::vector<Confirmed> others = table;
        others.erase(others.begin() + static_cast<std::ptrdiff_t>(i));
        Result<Target> target = parse_target(row.target);
        if (!target) {
            fail(std::string("no such target: ") + row.target);
            continue;
        }
        target->compiler = row.compiler;
        target->flags = row.flags;
        const bool msvc = row.compiler == Compiler::Msvc;
        for (int release = row.first; release <= row.last; ++release)
            for (int std : row.standards) {
                target->compiler_major = msvc ? release / 100 : release;
                target->compiler_minor = msvc ? release % 100 : 3; // any
                target->cxx_std = std;
                Target other_mode = *target; // was not seen just because this one was
                other_mode.flags.permissive = is_permissive(target->flags, std) ? Flag::Off : Flag::On;
                for (int q = 0; msvc && q < kQuestions; ++q)
                    if (how_seen({row}, other_mode, static_cast<Question>(q)) != Seen::Never) fail("a row counts for the other setting of /permissive, too");
                const std::string where = std::string(row.target) + " " + option_of(row.compiler) + " " + std::to_string(release) + flag_of(row.flags) + " C++" + std::to_string(std);
                Result<Abi> abi = make_abi(*target);
                if (!abi) {
                    fail(where + ": " + abi.error().message);
                    continue;
                }
                expect(*abi, where);
                for (int q = 0; q < kQuestions; ++q) {
                    const Question question = static_cast<Question>(q);
                    bool claimed = false;
                    for (const std::vector<Question>* list : {&row.ran, &row.compiled})
                        for (Question in : *list) claimed |= in == question;
                    if (claimed && abi->seen[q] == Seen::Never) fail(where + ": the row does not count");
                    abi->seen[q] = how_seen(others, *target, question);
                    if (claimed && abi->seen[q] != Seen::Never) fail(where + ": two rows about " + question_name(question));
                }
                expect(*abi, where + " without its row");
            }
    }

    // Nothing of a version that does not exist yet, unless the caller accepts it. What is known to be wrong stays declined.
    Target future;
    future.compiler_major = 99;
    Result<Abi> abi = make_abi(future);
    for (Seen seen : abi->seen)
        if (seen != Seen::Never) fail("GCC 99 was seen");
    expect(*abi, "GCC 99");
    future.accept_unverified = true;
    abi = make_abi(future);
    for (const Asked& a : questions.all) {
        const Error error = a.ask(*abi);
        if (!error.message.empty()) fail(std::string("accepted, but refused: ") + a.function + ": " + error.message);
    }
    FunctionType half;
    half.result = questions.c.scalar(TypeKind::Float16);
    const Result<CallPlan> declined = call_plan(*abi, half, nullptr, {});
    if (declined || declined.error().code != Errc::Unsupported) fail("accepting what is unverified must not answer what is declined");

    for (const Confirmed& row : table) {
        std::string standards;
        for (int std : row.standards) standards += (standards.empty() ? "" : ", ") + std::to_string(std);
        std::printf("{\"target\": \"%s\", \"compiler\": \"%s\", \"first\": %d, \"last\": %d, \"flag\": \"%s\", \"standards\": [%s], \"ran\": %s, \"compiled\": %s}\n",
                    row.target, option_of(row.compiler), row.first, row.last, flag_of(row.flags), standards.c_str(), words(row.ran).c_str(), words(row.compiled).c_str());
    }
    return wrong != 0;
}

} // namespace verify
