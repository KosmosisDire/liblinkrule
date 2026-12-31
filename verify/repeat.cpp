// How long the questions take, asked about every class of a tree like those of Qt or Bullet: with an Abi, where every question
// starts from nothing, and with one Session, the first time and again. Not a check: nothing fails here but a question without an answer.
//     linkrule-repeat [target] [compiler major] [times]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "linkrule/abi.hpp"

using namespace linkrule;

namespace {
struct Class {
    Record* record;
    std::vector<const Function*> functions; // its own
    const Function* constructor;
    const Type* type;
};

// 300 classes: a chain of 10 as deep as a widget's, 30 such chains next to each other, all below one root. Every fifth class also
// has an interface as a virtual base, and each holds a small class, a pointer and numbers, and overrides three functions.
std::vector<Class> make_classes(Context& c) {
    const QualType nothing = c.scalar(TypeKind::Void), number = c.scalar(TypeKind::Int);
    const auto field = [](Record& r, const char* name, QualType type) {
        Field f;
        f.name = name;
        f.type = type;
        r.fields.push_back(f);
    };
    const auto base = [](Record& r, const Record* of, bool is_virtual) {
        Base b;
        b.record = of;
        b.is_virtual = is_virtual;
        r.bases.push_back(b);
    };
    Record* const point = c.new_record();
    point->name = "Point";
    point->complete = true;
    field(*point, "x", number);
    field(*point, "y", number);

    std::vector<Class> all;
    const auto declare = [&](const std::string& name) -> Record& {
        Record* const r = c.new_record();
        r->name = name;
        r->complete = true;
        all.push_back(Class{r, {}, nullptr, c.record(r)});
        return *r;
    };
    const auto method = [&](Record& r, const std::string& name, FunctionKind kind, const std::vector<QualType>& params, bool is_virtual) {
        FunctionType type;
        type.result = nothing;
        type.params = params;
        Function* const f = c.new_function();
        f->name = name;
        f->kind = kind;
        f->scope = c.scope_of(&r);
        f->type = c.function(type)->function;
        f->is_virtual = is_virtual;
        r.methods.push_back(f);
        return f;
    };
    const auto fill = [&](Record& r) {
        for (const char* name : {"event", "paint", "moved"}) all.back().functions.push_back(method(r, name, FunctionKind::Method, {QualType(c.record(point)), number}, true));
        all.back().functions.push_back(method(r, "own_" + r.name, FunctionKind::Method, {QualType(c.pointer(QualType(c.record(&r))))}, true));
        method(r, "", FunctionKind::Destructor, {}, true);
        r.dtor = Special::UserProvided;
        r.has_other_ctors = true;
        all.back().constructor = method(r, "", FunctionKind::Constructor, {number}, false);
        field(r, "at", c.record(point));
        field(r, "next", c.pointer(QualType(c.record(&r))));
        field(r, "count", number);
    };
    std::vector<const Record*> interfaces;
    for (int i = 0; i < 4; ++i) {
        Record& r = declare("Interface" + std::to_string(i));
        all.back().functions.push_back(method(r, "query" + std::to_string(i), FunctionKind::Method, {number}, true));
        method(r, "", FunctionKind::Destructor, {}, true);
        r.dtor = Special::UserProvided;
        r.has_other_ctors = true;
        all.back().constructor = method(r, "", FunctionKind::Constructor, {number}, false);
        interfaces.push_back(&r);
    }
    Record& root = declare("Object");
    fill(root);
    for (int chain = 0; chain < 30; ++chain) {
        const Record* above = &root;
        for (int depth = 0; depth < 10; ++depth) {
            Record& r = declare("Class" + std::to_string(chain) + "_" + std::to_string(depth));
            base(r, above, false);
            if ((chain + depth) % 5 == 0) base(r, interfaces[depth % interfaces.size()], true);
            fill(r);
            above = &r;
        }
    }
    return all;
}

unsigned long long refused = 0;
template <class T>
bool good(const Result<T>& r, const char* what) {
    if (!r && !refused++) std::fprintf(stderr, "%s: %s\n", what, r.error().message.c_str());
    return static_cast<bool>(r);
}

double seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace

int main(int argc, char** argv) {
    Result<Target> target = parse_target(argc > 1 ? argv[1] : "x86_64-linux-gnu");
    if (!target) return std::fprintf(stderr, "%s\n", target.error().message.c_str()), 1;
    const bool cl = target->env == Env::Msvc;
    target->compiler = cl ? Compiler::Msvc : Compiler::Gcc;
    target->compiler_major = argc > 2 ? std::atoi(argv[2]) : cl ? 19 : 13;
    target->compiler_minor = cl ? 44 : 0;
    target->accept_unverified = true;
    const int times = argc > 3 ? std::atoi(argv[3]) : 1000;
    const Result<Abi> abi = make_abi(*target);
    if (!abi) return std::fprintf(stderr, "%s\n", abi.error().message.c_str()), 1;

    Context context;
    const std::vector<Class> classes = make_classes(context);
    typedef std::function<bool(const Session&, const Class&)> Ask;
    struct Row {
        const char* name;
        Ask ask;
    };
    const auto member = [&](const Class& c) { // of its own function
        FunctionType type = *c.functions.back()->type;
        return QualType(context.member_pointer(c.record, context.function(type)));
    };
    for (const Class& c : classes) member(c); // made before anything is timed
    const std::vector<Row> rows = {
        {"layout_of", [](const Session& s, const Class& c) { return good(layout_of(s, c.type), "layout_of"); }},
        {"record_layout", [](const Session& s, const Class& c) { return good(record_layout(s, *c.record), "record_layout"); }},
        {"record_traits", [](const Session& s, const Class& c) { return good(record_traits(s, *c.record), "record_traits"); }},
        {"call_plan", [](const Session& s, const Class& c) {
             return good(call_plan(s, *c.functions[0], StructorVariant::Complete, {}), "call_plan");
         }},
        {"call_plan, constructor", [](const Session& s, const Class& c) {
             return good(call_plan(s, *c.constructor, StructorVariant::Complete, {}), "call_plan of a constructor");
         }},
        {"symbol_name", [](const Session& s, const Class& c) {
             return good(symbol_name(s, *c.functions.back(), StructorVariant::Complete), "symbol_name");
         }},
        {"symbol_name, table", [](const Session& s, const Class& c) {
             SpecialSymbol symbol;
             symbol.record = c.record;
             return good(symbol_name(s, symbol), "symbol_name of a table");
         }},
        {"virtual_call", [](const Session& s, const Class& c) { return good(virtual_call(s, *c.record, c.functions[0]), "virtual_call"); }},
        {"virtual_tables", [](const Session& s, const Class& c) { return good(virtual_tables(s, *c.record), "virtual_tables"); }},
        {"member_pointer_layout", [&](const Session& s, const Class& c) { return good(member_pointer_layout(s, member(c)), "member_pointer_layout"); }},
        {"member_pointer_use", [&](const Session& s, const Class& c) { return good(member_pointer_use(s, member(c)), "member_pointer_use"); }},
        {"member_pointer_to", [&](const Session& s, const Class& c) {
             return good(member_pointer_to(s, member(c), *c.functions.back()), "member_pointer_to");
         }},
        {"structor_call", [](const Session& s, const Class& c) {
             return good(structor_call(s, *c.record, FunctionKind::Destructor, ObjectRole::Complete), "structor_call");
         }},
        {"array_cookie", [](const Session& s, const Class& c) { return good(array_cookie(s, c.type), "array_cookie"); }},
        {"allocation", [](const Session& s, const Class& c) { return good(allocation(s, c.type, Operator::New), "allocation"); }},
        {"type_info_of", [](const Session& s, const Class& c) { return good(type_info_of(s, c.type), "type_info_of"); }},
    };

    // Milliseconds for all classes: the mean of `times` rounds, or of as many as fit into half a second.
    const auto rounds = [&](const std::function<bool(const Class&)>& one) {
        const double start = seconds();
        int n = 0;
        while (n < times && (!n || seconds() - start < 0.5)) {
            for (const Class& c : classes) one(c);
            ++n;
        }
        return (seconds() - start) * 1000 / n;
    };
    std::printf("%s, %u classes, milliseconds for one question about each\n", target_name(*target).c_str(), static_cast<unsigned>(classes.size()));
    std::printf("%-24s %12s %14s %14s\n", "", "with an Abi", "Session, first", "Session, again");
    double sum[3] = {0, 0, 0};
    const Session whole(*abi);
    double together = 0;
    for (const Row& row : rows) {
        const Session session(*abi);
        const double fresh = rounds([&](const Class& c) { return row.ask(*abi, c); });
        double start = seconds();
        for (const Class& c : classes) row.ask(session, c);
        const double first = (seconds() - start) * 1000;
        const double again = rounds([&](const Class& c) { return row.ask(session, c); });
        start = seconds();
        for (const Class& c : classes) row.ask(whole, c);
        together += (seconds() - start) * 1000;
        std::printf("%-24s %12.3f %14.3f %14.3f\n", row.name, fresh, first, again);
        sum[0] += fresh, sum[1] += first, sum[2] += again;
    }
    std::printf("%-24s %12.3f %14.3f %14.3f\n", "sum", sum[0], sum[1], sum[2]);
    std::printf("all of them, once, with one Session: %.3f\n", together);
    return refused ? 1 : 0;
}
