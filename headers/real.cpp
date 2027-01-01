// What we say about everything that the public headers of a library declare: its symbol, or a wrapper for it, or why neither. For
// headers/real.py, which looks the symbols up in the library and gives the wrappers to its compiler.
#include <fstream>
#include <iterator>
#include <map>
#include <set>

#include <llvm/Support/JSON.h>
#include <llvm/Support/raw_ostream.h>

#include "headers/arguments.hpp"
#include "linkrule/abi.hpp"
#include "linkrule/wrappers.hpp"

using namespace linkrule;

namespace {

std::string with_slashes(std::string s) {
    for (char& c : s)
        if (c == '\\') c = '/';
    return s;
}

// Which classes C++ can name from outside: not one that is private, or inside of such a one, or has one among its arguments. Unless a
// typedef names it that can be named itself.
class Names {
public:
    explicit Names(const std::vector<Declaration>& all) {
        std::map<std::string, const Record*> classes;
        for (const Declaration& d : all) {
            if (d.model && d.kind == Declaration::Class) classes[d.name] = d.model->record;
            if (d.model && !d.is_public && d.kind == Declaration::Class) closed.insert(d.model->record);
            if (d.model && !d.is_public && d.kind == Declaration::Enumeration) closed.insert(d.model->enumeration);
        }
        for (bool more = true; more;) { // one typedef can open the way to the next
            more = false;
            for (const Declaration& d : all) {
                if (d.kind != Declaration::Typedef || !d.is_public || !d.model || d.model->type.type->kind != TypeKind::Record) continue;
                const size_t end = d.name.rfind("::");
                const auto around = end == std::string::npos ? classes.end() : classes.find(d.name.substr(0, end));
                if (around == classes.end() || has(around->second)) more |= named.insert(d.model->type.type->record).second;
            }
        }
    }
    bool has(const Record* r) const {
        if (named.count(r)) return true;
        return !closed.count(r) && has(r->scope) && has(r->template_args);
    }

private:
    bool has(const Scope* scope) const {
        while (scope && !scope->record) scope = scope->parent;
        return !scope || has(scope->record);
    }
    bool has(const std::vector<TemplateArg>& args) const {
        for (const TemplateArg& a : args)
            if (!has(a.type) || !has(a.pack)) return false;
        return true;
    }
    bool has(QualType type) const {
        const Type* const t = type.type;
        if (!t) return true;
        if (t->record) return has(t->record);
        if (t->enumeration) return !closed.count(t->enumeration) && has(t->enumeration->scope);
        if (t->function) {
            for (const QualType& p : t->function->params)
                if (!has(p)) return false;
            return has(t->function->result);
        }
        return (!t->member_of || has(t->member_of)) && has(t->element);
    }
    std::set<const void*> closed;
    std::set<const Record*> named;
};

} // namespace

int main(int argc, char** argv) {
    Arguments arguments;
    // --own: part of the path of the files that are the library's. --absent: a file with symbols that the library does not have, so they
    // get wrappers. --wrappers: where to write them, FILE-0.cpp and on, --part in each.
    // --first: what the wrappers include, a file with all the headers. --saved: the file that read_headers() keeps the model in.
    if (const int wrong = arguments.take(argc, argv, {"--absent", "--wrappers", "--part", "--first", "--saved"}, {"--own"})) return wrong > 0 ? wrong : 0;
    std::set<std::string> absent;
    std::ifstream file(arguments.texts["--absent"]);
    for (std::string line; std::getline(file, line);) absent.insert(line);

    Context context;
    const Result<Headers> read = read_headers(context, arguments.request, arguments.texts["--saved"]);
    if (!read) return std::cerr << read.error().message << "\n", 1;
    const Result<Abi> abi = make_abi(arguments.request.target);
    if (!abi) return std::cerr << abi.error().message << "\n", 2;
    const Session session(*abi);

    const Names names(read->declarations);

    llvm::json::Array all, errors;
    std::vector<WrapperItem> wrapped;
    std::vector<size_t> wrapped_at; // in `all`
    for (const Message& m : read->messages)
        if (m.is_error) errors.push_back(m.text);
    for (const Declaration& d : read->declarations) {
        const std::string from = with_slashes(d.file);
        bool own = false;
        for (const std::string& part : arguments.lists["--own"]) own |= from.find(part) != std::string::npos;
        if (!own) continue;
        static const char* const kinds[] = {"class", "enumeration", "typedef", "function", "variable", "template", "other"};
        llvm::json::Object one{{"kind", kinds[d.kind]}, {"name", d.name}, {"at", from + ":" + std::to_string(d.line)}};
        const auto say = [&](const char* how, const std::string& why = "") {
            one["how"] = how;
            if (!why.empty()) one["why"] = why;
        };
        const auto wrap = [&](const WrapperItem& item) {
            say("wrapper");
            wrapped.push_back(item);
            wrapped_at.push_back(all.size());
        };
        if (!d.is_public) say("private");
        else if (d.kind == Declaration::Template) say("template");
        else if (d.kind == Declaration::Variable && d.symbol == Declaration::InUsers && d.value.kind != Value::Unknown) say("value"); // needs no address
        else if (!d.model) say("declined", d.model.error().message);
        else if (d.kind == Declaration::Class) {
            const Record& r = *d.model->record;
            if (!r.complete) say("incomplete");
            else if (const auto layout = record_layout(session, r)) say("answered");
            else say("declined", layout.error().message);
        } else if (d.kind == Declaration::Function || d.kind == Declaration::Variable) {
            const Function* const f = d.model->function;
            const Variable* const v = d.model->variable;
            const Result<std::string> symbol = f ? symbol_name(session, *f, StructorVariant::Complete) : symbol_name(session, *v);
            const bool is_in_users = d.symbol == Declaration::InUsers || d.symbol == Declaration::InEverybody;
            const Result<CallPlan> plan = f ? call_plan(session, *f, StructorVariant::Complete, {}) : Result<CallPlan>(CallPlan());
            if (f && f->is_deleted) say("private");
            else if (f && f->is_pure && f->kind != FunctionKind::Destructor) plan ? say("table") : say("declined", "call: " + plan.error().message);
            else if (is_in_users || !symbol || !plan || absent.count(*symbol)) f ? wrap(f) : wrap(v); // C++ calls it, whatever its name is
            else say("symbol");
            if (symbol) one["symbol"] = *symbol;
            const Scope* const scope = f ? f->scope : v->scope;
            if (scope && scope->record && names.has(scope->record)) one["has_name"] = true;
        } else {
            say("answered");
        }
        all.push_back(std::move(one));
    }

    const std::string to = arguments.texts["--wrappers"];
    const size_t part = to.empty() ? 0 : std::max(1, std::atoi(arguments.texts["--part"].c_str()));
    for (size_t at = 0, number = 0; part && at < wrapped.size(); at += part, ++number) {
        const std::vector<WrapperItem> items(wrapped.begin() + at, wrapped.begin() + std::min(at + part, wrapped.size()));
        const Result<Wrappers> text = write_wrappers(session, context, "lr" + std::to_string(number), {arguments.texts["--first"]}, items);
        for (size_t i = 0; i < items.size(); ++i) {
            llvm::json::Object& one = *all[wrapped_at[at + i]].getAsObject();
            const Error* const why = !text ? &text.error() : !text->items[i] ? &text->items[i].error() : nullptr;
            if (why) {
                one["how"] = "declined";
                one["why"] = "wrapper: " + why->message;
                continue;
            }
            one["wrapper"] = text->items[i]->function->name; // as its source says it: a Mac's symbol has one more '_'
            one["part"] = static_cast<int64_t>(number);
        }
        if (text) std::ofstream(to + "-" + std::to_string(number) + ".cpp", std::ios::binary) << text->source;
    }
    llvm::outs() << llvm::json::Value(llvm::json::Object{{"errors", std::move(errors)}, {"all", std::move(all)}}) << "\n";
    return 0;
}
