// A program that has only the core opens a model that the headers module wrote. headers/check.py runs it, for every row and in the self-test:
//   linkrule-open-model MODEL              prints everything that the library answers about it
//   linkrule-open-model MODEL ANSWERS      compares that with a file, which whoever read the headers has written
//   linkrule-open-model MODEL --damage     cuts it at every length and changes every byte. Nothing may crash, and no answer may take for ever
// Behind it a mistake, for the self-test: lost_field, unchecked, deeper, or whole (nothing is missing where it should be).
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <pthread.h>
#endif

#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <random>

#include "src/saved_model.hpp"
#include "verify/answers.hpp"

using namespace linkrule;

namespace {

bool read(const std::string& file, std::string& to) {
    std::ifstream from(file, std::ios::binary);
    to.assign(std::istreambuf_iterator<char>(from), std::istreambuf_iterator<char>());
    return static_cast<bool>(from);
}

std::vector<std::string> ask(const Target& target, Context& context, const Headers& headers) {
    const Session session(*make_abi(target));
    return verify::answers_about(session, context, headers);
}

unsigned wrong = 0;
void expect(bool right, const std::string& what) {
    if (!right && ++wrong <= 10) std::cout << what << "\n";
}

// Ways to nest, and how deep each can be before a model is refused (saved_model.hpp): the limits count types, scopes and packs as well as classes.
struct Nested {
    enum Way { Pointer, Parameter, Field, Base, VirtualBase, Argument, Pack, InClass, Namespace, BaseOfArguments } way;
    const char* name;
    unsigned deepest;
};
const Nested kNested[] = {{Nested::Pointer, "pointers", 99}, {Nested::Parameter, "parameters", 49}, {Nested::Field, "fields", 200}, {Nested::Base, "bases", 200},
                          {Nested::VirtualBase, "virtual bases", 200}, {Nested::Argument, "template arguments", 49}, {Nested::Pack, "packs", 33}, {Nested::InClass, "classes in classes", 50},
                          {Nested::Namespace, "namespaces", 98}, {Nested::BaseOfArguments, "bases, the last with template arguments", 200}};

Headers nest(Nested::Way way, unsigned depth, Context& context) {
    QualType type(context.scalar(TypeKind::Int));
    const Scope* scope = nullptr;
    const Record* last = nullptr;
    for (unsigned i = 0; i < depth; ++i) {
        const bool named = way == Nested::Argument || way == Nested::Pack || (way == Nested::BaseOfArguments && i < 49);
        if (way == Nested::Pointer) {
            type = QualType(context.pointer(type));
            continue;
        }
        if (way == Nested::Parameter) {
            FunctionType f;
            f.result = QualType(context.scalar(TypeKind::Int));
            f.params.push_back(type);
            type = QualType(context.pointer(QualType(context.function(f))));
            continue;
        }
        if (way == Nested::Namespace) {
            Scope* one = context.new_scope();
            one->name = "n" + std::to_string(i);
            one->parent = scope;
            scope = one;
            if (i + 1 < depth) continue;
        }
        Record* r = context.new_record();
        r->name = "R" + std::to_string(i);
        r->complete = true;
        r->scope = scope;
        if (way == Nested::Field) {
            r->fields.push_back(Field());
            r->fields[0].name = "f";
            r->fields[0].type = type;
        }
        if (last && (way == Nested::Base || way == Nested::VirtualBase || way == Nested::BaseOfArguments)) {
            r->bases.push_back(Base());
            r->bases[0].record = last;
            r->bases[0].is_virtual = way == Nested::VirtualBase;
        }
        if (named) {
            TemplateArg a;
            a.kind = TemplateArg::TypeArg;
            a.type = type;
            r->is_template = true;
            r->template_args.push_back(a);
            if (way == Nested::Pack) {
                r->template_args[0] = TemplateArg();
                r->template_args[0].kind = TemplateArg::Pack;
                r->template_args[0].pack.push_back(a);
            }
        }
        if (way == Nested::InClass) scope = context.scope_of(r);
        last = r;
        type = QualType(context.record(r));
    }
    Headers headers;
    headers.declarations.push_back(Declaration{last ? Declaration::Class : Declaration::Typedef, "deep", "", 1, false, true, false, Declaration::InNobody, {}, Value(), {}, Declaration::Model()});
    headers.declarations[0].model->type = type;
    headers.declarations[0].model->record = last;
    return headers;
}

// The deepest that opens answers every question on the small stack that all of this runs on. One more is refused by who opens and by who writes.
void nested(const Nested& one, const Target& target, bool deeper) {
    for (const bool more : {false, true}) {
        Context context, other;
        const Headers headers = nest(one.way, one.deepest + more + deeper, context);
        const std::string what = std::to_string(one.deepest + more + deeper) + " " + one.name + " in each other";
        const Result<std::string> saved = save_model(headers, target);
        const Result<Headers> opened = open_model(other, target, unchecked_model(headers, target));
        expect(static_cast<bool>(saved) != more, what + (saved ? " are written" : ": " + saved.error().message));
        expect(static_cast<bool>(opened) != more, what + (opened ? " are opened" : ": " + opened.error().message));
        if (!saved) expect(saved.error().code == Errc::Unsupported && saved.error().message.find(" deep") != std::string::npos, what + " are refused for another reason");
        if (!opened) expect(opened.error().code == Errc::Unsupported && opened.error().message.find(" deep") != std::string::npos, what + " are refused for another reason");
        if (opened) ask(target, other, *opened);
    }
}

// A long text that everybody mentions: messages, and scopes, which the reader goes through twice. Who writes and who opens have the same limit.
void long_text(unsigned times, const Target& target) {
    for (const bool scopes : {false, true}) {
        Context context, other;
        Headers headers;
        if (scopes) headers = nest(Nested::Namespace, times, context);
        for (const Scope* s = scopes ? headers.declarations[0].model->record->scope : nullptr; s; s = s->parent) const_cast<Scope*>(s)->name.assign(100000, 'x');
        for (unsigned i = 0; i < times && !scopes; ++i) headers.messages.push_back(Message{false, std::string(100000, 'x')});
        const std::string what = "a text that " + std::to_string(times) + (scopes ? " scopes" : " messages") + " have";
        const Result<std::string> saved = save_model(headers, target);
        const Result<Headers> opened = open_model(other, target, unchecked_model(headers, target));
        expect(static_cast<bool>(saved) == (times < 50), what + (saved ? " is written" : ": " + saved.error().message));
        expect(static_cast<bool>(opened) == (times < 50), what + (opened ? " is opened" : ": " + opened.error().message));
        if (!saved) expect(saved.error().code == Errc::Unsupported && saved.error().message.find("texts") != std::string::npos, what + " is refused for another reason");
        if (!opened) expect(opened.error().code == Errc::Unsupported && opened.error().message.find("texts") != std::string::npos, what + " is refused for another reason");
    }
}

// Made by hand, and something is null that the rules follow.
void missing(const std::string& what, const Target& target, bool whole) {
    Context context, other;
    const Headers headers = nest(Nested::Field, 1, context);
    Record& r = const_cast<Record&>(*headers.declarations[0].model->record);
    Type atomic = *context.scalar(TypeKind::Int);
    atomic.kind = TypeKind::Atomic;
    if (whole) {} // the mistake
    else if (what == "a field without a type") r.fields[0].type = QualType();
    else if (what == "a field that is _Atomic of nothing") r.fields[0].type = QualType(&atomic);
    else {
        Function* f = context.new_function();
        f->name = "f";
        f->scope = context.scope_of(&r);
        r.methods.push_back(f);
    }
    const Result<std::string> saved = save_model(headers, target);
    const Result<Headers> opened = open_model(other, target, unchecked_model(headers, target));
    expect(!saved && saved.error().code == Errc::InvalidInput && saved.error().message.find("not whole") != std::string::npos, what + (saved ? " is written" : ": " + saved.error().message));
    expect(!opened && opened.error().code == Errc::InvalidInput, what + (opened ? " is opened" : ": " + opened.error().message));
}

int damage(const std::string& whole, const Target& target, const std::string& mistake) {
    const std::string body = whole.substr(kHead);
    const auto refused = [&](const std::string& bytes, Errc code, const std::string& what) {
        Context context;
        const Result<Headers> opened = open_model(context, target, bytes);
        expect(!opened && opened.error().code == code && !opened.error().message.empty() && (!model_target(bytes) || what == "another target"), "opened, or another reason: " + what);
    };
    for (size_t i = 0; i < whole.size(); ++i) {
        refused(whole.substr(0, i), Errc::InvalidInput, "it ends at byte " + std::to_string(i));
        if (i >= 15 && i < 19) continue; // the format, below
        for (const int bits : {1, 128, 255}) {
            std::string other = whole;
            other[i] = static_cast<char>(other[i] ^ bits);
            if (mistake == "unchecked" && i >= kHead) other = head_of(other.substr(kHead), kFormat) + other.substr(kHead);
            refused(other, Errc::InvalidInput, "byte " + std::to_string(i) + " is another");
        }
    }
    refused(whole + '\0', Errc::InvalidInput, "one byte more");
    refused(head_of(body, kFormat + 1) + body, Errc::Unsupported, "another format");
    Target others[4] = {target, target, target, target};
    others[0].cxx_std = target.cxx_std == 20 ? 17 : 20;
    ++others[1].compiler_major;
    others[2].arch = target.arch == Arch::X86_64 ? Arch::AArch64 : Arch::X86_64;
    others[3].flags.permissive = target.flags.permissive == Flag::On ? Flag::Off : Flag::On;
    for (const Target& other : others) {
        Context context;
        const Result<Headers> opened = open_model(context, other, whole);
        expect(!opened && opened.error().code == Errc::InvalidInput && opened.error().message.find("the model is for ") == 0, "opened for another target");
    }

    for (const Nested& one : kNested) nested(one, target, mistake == "deeper");
    for (const Nested::Way way : {Nested::Pointer, Nested::Argument, Nested::Pack}) { // writing ends by itself, before the stack does
        Context context;
        const Result<std::string> saved = save_model(nest(way, 3000, context), target);
        expect(!saved && saved.error().code == Errc::Unsupported, "3000 in each other are written");
    }

    for (const unsigned times : {45u, 55u}) long_text(times, target);
    for (const char* const what : {"a field without a type", "a method without a type", "a field that is _Atomic of nothing"}) missing(what, target, mistake == "whole");

    // Somebody who means it makes the head right. Then it can open, and every question has to come to an end.
    std::mt19937 random(1);
    size_t tried = 0, opened = 0;
    const auto forged = [&](const std::string& other) {
        ++tried;
        Context context;
        const Result<Headers> headers = open_model(context, target, head_of(other, kFormat) + other);
        if (!headers) return;
        ++opened;
        ask(target, context, *headers);
    };
    for (size_t i = 0; i < body.size(); ++i) {
        if (i % 1000 == 0) std::cerr << "{\"done\":" << i << ",\"total\":" << body.size() << "}" << std::endl;
        forged(body.substr(0, i));
        for (const unsigned bits : {1u, 2u, 128u, 255u, static_cast<unsigned>(random() % 255 + 1)}) {
            std::string other = body;
            other[i] = static_cast<char>(other[i] ^ bits);
            forged(other);
            other[random() % other.size()] = static_cast<char>(random());
            forged(other);
        }
    }
    std::cout << wrong << " wrong; " << whole.size() << " lengths, each byte changed; with the head made right " << opened << " of " << tried << " still open, and were asked everything\n";
    return wrong || !opened || opened == tried;
}

// On a thread with little stack: 512 KB is what macOS gives a thread, and some of it is the caller's. With optimization GCC 13 needs some 220.
#ifdef NDEBUG
const size_t kStack = 256 * 1024;
#else
const size_t kStack = 448 * 1024;
#endif
struct Work {
    std::function<int()> what;
    int result;
};
#ifdef _WIN32
DWORD WINAPI start(void* work) {
    static_cast<Work*>(work)->result = static_cast<Work*>(work)->what();
    return 0;
}
bool run(Work& work) {
    const HANDLE thread = CreateThread(nullptr, kStack, start, &work, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    return thread && WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0 && CloseHandle(thread);
}
#else
void* start(void* work) {
    static_cast<Work*>(work)->result = static_cast<Work*>(work)->what();
    return nullptr;
}
bool run(Work& work) {
    pthread_attr_t attributes;
    pthread_t thread;
    return !pthread_attr_init(&attributes) && !pthread_attr_setstacksize(&attributes, kStack) && !pthread_create(&thread, &attributes, start, &work) && !pthread_join(thread, nullptr);
}
#endif

} // namespace

int main(int argc, char** argv) {
    const std::string mistake = argc > 3 ? argv[3] : "";
    std::string bytes;
    if (argc < 2 || !read(argv[1], bytes)) return std::cerr << "no model given\n", 2;
    const Result<Target> target = model_target(bytes);
    if (!target) return std::cerr << target.error().message << "\n", 1;
    Context context;
    const Result<Headers> headers = open_model(context, *target, bytes);
    if (!headers) return std::cerr << headers.error().message << "\n", 1;
    if (argc > 2 && std::string(argv[2]) == "--damage") {
        Work work = {[&] { return damage(bytes, *target, mistake); }, 1};
        return run(work) ? work.result : (std::cerr << "no thread\n", 2);
    }

    const Result<std::string> again = save_model(*headers, *target);
    expect(again && *again == bytes, "opened and saved again it is another model");
    if (mistake == "lost_field")
        for (const Declaration& d : headers->declarations)
            if (d.model && d.model->record && d.model->record->fields.size() > 1) const_cast<Record*>(d.model->record)->fields.pop_back();
    const std::vector<std::string> ours = ask(*target, context, *headers);
    if (argc < 3) {
        for (const std::string& line : ours) std::cout << line << "\n";
        return wrong != 0;
    }
    std::ifstream file(argv[2], std::ios::binary);
    size_t count = 0;
    for (std::string line; std::getline(file, line); ++count) expect(count < ours.size() && line == ours[count], "from the headers: " + line.substr(0, 400) + "\n  from the model: " + (count < ours.size() ? ours[count].substr(0, 400) : "nothing"));
    expect(count == ours.size() && count, std::to_string(count) + " answers from the headers, and " + std::to_string(ours.size()) + " from the model");
    return wrong != 0;
}
