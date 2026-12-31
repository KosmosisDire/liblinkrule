// What we say about everything that the public headers of a library declare: its symbol, or a wrapper for it, or why neither. For
// headers/real.py, which looks the symbols up in the library and gives the wrappers to its compiler.
#include <fstream>
#include <iterator>
#include <set>

#include <llvm/Support/JSON.h>
#include <llvm/Support/raw_ostream.h>

#include "headers/arguments.hpp"
#include "linkrule/abi.hpp"
#include "linkrule/wrappers.hpp"

using namespace linkrule;

namespace {

// Whether every file that uses it makes it for itself, so that no library has to have it. The model does not say it: a guess.
bool made_where_used(const Function& f) {
    if (f.is_inline || f.is_template) return true;
    for (const Scope* s = f.scope; s; s = s->parent)
        if (s->kind == ScopeKind::Record && s->record && s->record->is_template) return true;
    return false;
}

std::string with_slashes(std::string s) {
    for (char& c : s)
        if (c == '\\') c = '/';
    return s;
}

} // namespace

int main(int argc, char** argv) {
    Arguments arguments;
    // --own: part of the path of the files that are the library's. --absent: a file with symbols that the library does not have, so they
    // get wrappers. --wrappers: where to write them, FILE-0.cpp and on, --part in each.
    if (const int wrong = arguments.take(argc, argv, {"--absent", "--wrappers", "--part"}, {"--own"})) return wrong > 0 ? wrong : 0;
    std::set<std::string> absent;
    std::ifstream file(arguments.texts["--absent"]);
    for (std::string line; std::getline(file, line);) absent.insert(line);

    Context context;
    const Result<Headers> read = read_headers(context, arguments.request);
    if (!read) return std::cerr << read.error().message << "\n", 1;
    const Result<Abi> abi = make_abi(arguments.request.target);
    if (!abi) return std::cerr << abi.error().message << "\n", 2;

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
        if (d.kind == Declaration::Template) say("template");
        else if (!d.model) say("declined", d.model.error().message);
        else if (d.kind == Declaration::Class) {
            const Record& r = *d.model->record;
            if (!r.complete) say("incomplete");
            else if (const auto layout = record_layout(*abi, r)) say("answered");
            else say("declined", layout.error().message);
        } else if (d.kind == Declaration::Function || d.kind == Declaration::Variable) {
            const Function* const f = d.model->function;
            const Variable* const v = d.model->variable;
            const Result<std::string> symbol = f ? symbol_name(*abi, *f, StructorVariant::Complete) : symbol_name(*abi, *v);
            const Result<CallPlan> plan = f ? call_plan(*abi, *f, StructorVariant::Complete, {}) : Result<CallPlan>(CallPlan());
            if ((f ? f->access : v->access) != Access::Public || (f && f->is_deleted)) say("private");
            else if (!symbol) say("declined", "name: " + symbol.error().message);
            else if (!plan) say("declined", "call: " + plan.error().message);
            else if (f && f->is_pure && f->kind != FunctionKind::Destructor) say("table");
            else if ((f && made_where_used(*f)) || absent.count(*symbol)) f ? wrap(f) : wrap(v);
            else say("symbol");
            if (symbol) one["symbol"] = *symbol;
        } else {
            say("answered");
        }
        all.push_back(std::move(one));
    }

    const std::string to = arguments.texts["--wrappers"];
    const size_t part = to.empty() ? 0 : std::max(1, std::atoi(arguments.texts["--part"].c_str()));
    for (size_t at = 0, number = 0; part && at < wrapped.size(); at += part, ++number) {
        const std::vector<WrapperItem> items(wrapped.begin() + at, wrapped.begin() + std::min(at + part, wrapped.size()));
        const Result<Wrappers> text = write_wrappers(*abi, context, "lr" + std::to_string(number), arguments.request.headers, items);
        for (size_t i = 0; i < items.size(); ++i) {
            llvm::json::Object& one = *all[wrapped_at[at + i]].getAsObject();
            const Error* const why = !text ? &text.error() : !text->items[i] ? &text->items[i].error() : nullptr;
            if (why) {
                one["how"] = "declined";
                one["why"] = "wrapper: " + why->message;
                continue;
            }
            const Result<std::string> symbol = symbol_name(*abi, *text->items[i]->function, StructorVariant::Complete);
            one["wrapper"] = symbol ? *symbol : text->items[i]->function->name;
            one["part"] = static_cast<int64_t>(number);
        }
        if (text) std::ofstream(to + "-" + std::to_string(number) + ".cpp", std::ios::binary) << text->source;
    }
    llvm::outs() << llvm::json::Value(llvm::json::Object{{"errors", std::move(errors)}, {"all", std::move(all)}}) << "\n";
    return 0;
}
