// Reads headers and compares everything in them, as the core has it from the reader, with what Clang itself says for the same target. Run
// by check.py, which knows where the headers are and asks the real compilers.
#include <cstdlib>
#include <functional>
#include <iostream>
#include <set>

#include <clang/Basic/Version.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/FormatVariadic.h>
#include <llvm/Support/Signals.h>
#include <llvm/Support/raw_ostream.h>

#include "headers/arguments.hpp"
#include "headers/check.hpp"
#include "verify/answers.hpp"

using namespace linkrule;

namespace {

// Mistakes in what only one ABI or system asks for: no mistake with the others, and not made there. check.py reads which. Any other mistake
// has to be possible in the small headers of every place.
const std::set<std::string> only_microsoft = {"lost_earlier_names", "lost_vtordisps", "lost_empty_bases", "other_member_pointers"};
const std::set<std::string> only_itanium = {"lost_record_tags", "lost_asm_label", "lost_unlike_param"};
const std::set<std::string> only_windows = {"lost_dll_import"}; // with either ABI

// What was there is gone: whether it was.
template <class T> bool lose(T& it, T none = T()) {
    const bool any = it != none;
    it = none;
    return any;
}

// Both, not only the first that there is.
bool either(bool first, bool second) { return first || second; }

bool plant(const std::string& mistake, Context& context, const Parsed& parsed, const Abi& abi) {
    std::set<Record*> records;
    std::set<Function*> functions;
    for (const Declaration& d : parsed.declarations) {
        if (!d.model) continue;
        if (d.model->record) records.insert(const_cast<Record*>(d.model->record));
        if (d.model->function) functions.insert(const_cast<Function*>(d.model->function));
    }
    // A function type is shared by all that have it: change a copy.
    const auto retyped = [&](Function& f, const std::function<bool(FunctionType&)>& change) {
        FunctionType type = *f.type;
        return change(type) && (f.type = context.function(type)->function, true);
    };
    const auto each = [](auto& all, const auto& change) {
        bool any = false;
        for (auto& one : all) any |= change(one);
        return any;
    };
    const auto each_field = [&](Record& r, const std::function<bool(Field&)>& change) { return each(r.fields, change); };
    typedef std::function<bool(Record&)> InRecord;
    typedef std::function<bool(Function&)> InFunction;
    const std::map<std::string, InRecord> in_records = {
        {"lost_field", [](Record& r) { return r.fields.size() > 1 && (r.fields.pop_back(), true); }},
        {"lost_base", [](Record& r) { return !r.bases.empty() && (r.bases.pop_back(), true); }},
        {"lost_virtual_base", [&](Record& r) { return each(r.bases, [](auto& one) { return lose(one.is_virtual); }); }},
        {"lost_virtual", [&](Record& r) { return each(r.methods, [](const Function* m) { return lose(const_cast<Function*>(m)->is_virtual); }); }},
        {"lost_alignment", [&](Record& r) { return either(lose(r.align), each_field(r, [](Field& f) { return lose(f.align); })); }},
        {"lost_packing", [](Record& r) { return either(lose(r.pack), lose(r.packed)); }},
        {"lost_alignment_that_is_natural", [&](Record& r) {
             return (r.pack || r.packed) && each_field(r, [](Field& f) { return f.align == 4 && f.type.type->kind == TypeKind::Int && (f.align = 0, true); });
         }},
        {"lost_bit_width", [&](Record& r) { return each(r.fields, [](auto& one) { return lose(one.is_bitfield); }); }},
        {"lost_no_unique_address", [&](Record& r) { return each(r.fields, [](auto& one) { return lose(one.no_unique_address); }); }},
        {"lost_special_members", [](Record& r) {
             const bool any = r.dtor == Special::UserProvided || r.copy_ctor == Special::UserProvided;
             r.dtor = r.copy_ctor = Special::Implicit;
             return any;
         }},
        {"lost_other_copies", [](Record& r) {
             const bool any = !r.more_copy_ctors.empty() || !r.more_assigns.empty();
             r.more_copy_ctors.clear();
             r.more_assigns.clear();
             return any;
         }},
        {"lost_access_of_copies", [](Record& r) { return either(lose(r.copy_ctor_access, Access::Public), lose(r.copy_assign_access, Access::Public)); }},
        {"lost_access_of_a_class", [](Record& r) { return lose(r.access, Access::Public); }},
        {"lost_friends", [](Record& r) { return !r.friends.empty() && (r.friends.clear(), true); }},
        {"lost_earlier_names", [&](Record& r) { return !r.earlier_names.empty() && (r.earlier_names.clear(), true); }},
        {"lost_vtordisps", [&](Record& r) { return lose(r.vtordisps, Vtordisps::Default); }},
        {"lost_empty_bases", [&](Record& r) { return lose(r.empty_bases); }},
        {"lost_final_of_a_class", [](Record& r) { return lose(r.is_final); }},
        {"lost_initializer", [&](Record& r) { return each_field(r, [](Field& f) { return lose(f.has_initializer); }); }},
        {"lost_default_constructor", [](Record& r) { return lose(r.default_ctor, Special::Implicit); }},
        {"lost_move_constructor", [](Record& r) { return lose(r.move_ctor, Special::Implicit); }},
        {"other_sign_of_a_template_value", [&](Record& r) {
             return each(r.template_args, [](TemplateArg& a) { return a.kind == TemplateArg::Integral && a.value && (a.value = -a.value, true); });
         }},
        {"other_count_of_an_inner_array", [&](Record& r) { // [2][3] as [3][2], which is as large
             return each_field(r, [&](Field& f) {
                 const Type& outer = *f.type.type;
                 if (outer.kind != TypeKind::Array || outer.element.type->kind != TypeKind::Array) return false;
                 const Type& inner = *outer.element.type;
                 return inner.count != outer.count && (f.type.type = context.array(QualType(context.array(inner.element, outer.count)), inner.count), true);
             });
         }},
        {"lost_explicit_copy", [](Record& r) { return either(lose(r.copy_ctor_explicit), lose(r.move_ctor_explicit)); }},
        {"lost_qualified_assign", [](Record& r) { return lose(r.has_qualified_assign); }},
        {"lost_explicit", [](Record& r) { return lose(r.has_explicit_ctor); }},
        {"lost_template_argument", [](Record& r) { return r.template_args.size() > 1 && (r.template_args.pop_back(), true); }},
        {"other_order_of_virtual_functions", [](Record& r) {
             std::vector<size_t> at;
             for (size_t i = 0; i < r.methods.size(); ++i)
                 if (r.methods[i]->is_virtual) at.push_back(i);
             return at.size() > 1 && (std::swap(r.methods[at.front()], r.methods[at.back()]), true);
         }},
        {"other_member_pointers", [&](Record& r) { // see member_pointer_fields()
             const bool before = r.member_pointers_needed == MemberPointersNeeded::BeforeClass;
             r.member_pointers_needed = before ? MemberPointersNeeded::AfterClass : MemberPointersNeeded::BeforeClass;
             return true;
         }},
        {"other_tag", [](Record& r) { return r.tag != Tag::Union && (r.tag = r.tag == Tag::Class ? Tag::Struct : Tag::Class, true); }},
        {"float_for_int_fields", [&](Record& r) {
             return each_field(r, [&](Field& f) { return !f.is_bitfield && f.type.type->kind == TypeKind::Int && (f.type.type = context.scalar(TypeKind::Float), true); });
         }},
        {"other_size_of_float_fields", [&](Record& r) {
             return each_field(r, [&](Field& f) {
                 const TypeKind kind = f.type.type->kind;
                 if (kind != TypeKind::Float && kind != TypeKind::Double) return false;
                 f.type.type = context.scalar(kind == TypeKind::Float ? TypeKind::Double : TypeKind::Float);
                 return true;
             });
         }},
        {"lost_field_access", [&](Record& r) { return each_field(r, [](Field& f) { return lose(f.access, Access::Public); }); }},
        {"unmarked_destructor", [&](Record& r) { // the virtual one that nobody wrote, as the core would make it without Function::symbol
             const std::function<bool(const Record&)> has = [&](const Record& of) {
                 return llvm::any_of(of.methods, [](const Function* f) { return f->kind == FunctionKind::Destructor && f->is_virtual; }) ||
                        llvm::any_of(of.bases, [&](const Base& b) { return has(*b.record); });
             };
             if (r.dtor != Special::Implicit || !has(r) || llvm::any_of(r.methods, [](const Function* f) { return f->kind == FunctionKind::Destructor; })) return false;
             FunctionType type;
             type.result = context.scalar(TypeKind::Void);
             Function& f = *context.new_function();
             f.kind = FunctionKind::Destructor;
             f.scope = context.scope_of(&r);
             f.type = context.function(type)->function;
             f.is_virtual = f.is_inline = true;
             r.methods.push_back(&f);
             return true;
         }},
        {"lost_record_tags", [](Record& r) { return !r.abi_tags.empty() && (r.abi_tags.clear(), true); }},
    };
    const std::map<std::string, InFunction> in_functions = {
        {"lost_const", [](Function& f) {
             if (!f.type->this_quals) return false;
             const_cast<FunctionType*>(f.type)->this_quals = 0;
             return true;
         }},
        {"lost_restrict", [&](Function& f) {
             if (!(f.type->this_quals & QualRestrict)) return false;
             const_cast<FunctionType*>(f.type)->this_quals &= ~unsigned(QualRestrict);
             return true;
         }},
        {"lost_unlike_param", [&](Function& f) { return each(f.template_args, [](auto& one) { return lose(one.unlike_param); }); }},
        {"lost_deduced_type", [&](Function& f) { return each(f.template_args, [](auto& one) { return lose(one.deduced_type); }); }},
        {"lost_ref_qualifier", [&](Function& f) { return retyped(f, [](FunctionType& t) { return lose(t.ref_qual, RefQual::None); }); }},
        {"lost_dots", [&](Function& f) { return retyped(f, [](FunctionType& t) { return lose(t.variadic); }); }},
        {"lost_final_of_a_function", [](Function& f) { return lose(f.is_final); }},
        {"lost_asm_label", [](Function& f) { return !f.link_name.empty() && (f.link_name.clear(), true); }},
        {"lost_inline_of_a_namespace", [](Function& f) {
             return f.scope && f.scope->kind == ScopeKind::InlineNamespace && (const_cast<Scope*>(f.scope)->kind = ScopeKind::Namespace, true);
         }},
        {"lost_scope", [](Function& f) { return f.scope && !f.extern_c && (f.scope = nullptr, true); }},
        {"lost_extern_c", [](Function& f) { return lose(f.extern_c); }},
        {"other_result", [&](Function& f) {
             return retyped(f, [&](FunctionType& t) { return t.result.type->kind == TypeKind::Int && (t.result.type = context.scalar(TypeKind::UInt), true); });
         }},
        {"lost_parameter", [&](Function& f) { return retyped(f, [](FunctionType& t) { return !t.params.empty() && (t.params.pop_back(), true); }); }},
        {"lost_parameter_of_extern_c", [&](Function& f) {
             return f.extern_c && retyped(f, [](FunctionType& t) { return !t.params.empty() && (t.params.pop_back(), true); });
         }},
        {"other_convention", [&](Function& f) {
             return retyped(f, [](FunctionType& t) { return t.conv = t.conv == CallConv::Default ? CallConv::Vectorcall : CallConv::Default, true; });
         }},
        {"lost_noexcept", [&](Function& f) { return retyped(f, [](FunctionType& t) { return lose(t.is_noexcept); }); }},
        {"lost_delete", [](Function& f) { return lose(f.is_deleted); }},
        {"lost_friend", [](Function& f) { return lose(f.friend_of); }},
        {"lost_pure", [](Function& f) { return lose(f.is_pure); }},
        {"lost_inline", [](Function& f) { return lose(f.is_inline); }},
        {"lost_access", [](Function& f) { return lose(f.access, Access::Public); }},
    };
    const auto change_enumeration = [&](Declaration& d, bool size) {
        if (d.kind != Declaration::Enumeration || !d.model) return false;
        QualType& t = const_cast<Enum&>(*d.model->enumeration).underlying;
        if (t.type->kind != TypeKind::Int && t.type->kind != TypeKind::UInt) return false;
        t = QualType(context.scalar(size ? TypeKind::UShort : t.type->kind == TypeKind::Int ? TypeKind::UInt : TypeKind::Int));
        return true;
    };
    typedef std::function<bool(Declaration&)> InDeclaration;
    const std::map<std::string, InDeclaration> in_declarations = {
        {"lost_dll_import", [](Declaration& d) { return lose(d.dll_import); }},
        {"members_called_left_out", [](Declaration& d) { return d.kind == Declaration::Class && d.model && !d.members_left_out && (d.members_left_out = true); }},
        {"other_symbol", [](Declaration& d) { // a wrapper where there is a symbol, and the other way round
             if (!d.model || (!d.model->function && !d.model->variable)) return false;
             Symbol& s = d.model->function ? const_cast<Function&>(*d.model->function).symbol : const_cast<Variable&>(*d.model->variable).symbol;
             if (s != Symbol::InLibrary && s != Symbol::InUsers) return false;
             s = s == Symbol::InLibrary ? Symbol::InUsers : Symbol::InLibrary;
             return true;
         }},
        {"lost_access_of_an_enumeration", [](Declaration& d) {
             return d.kind == Declaration::Enumeration && d.model && d.model->enumeration->access != Access::Public && (const_cast<Enum&>(*d.model->enumeration).access = Access::Public, true);
         }},
        {"other_value_of_an_enumerator", [](Declaration& d) { return !d.constants.empty() && (++d.constants.back().value, true); }},
        {"other_sign_of_enumerations", [&](Declaration& d) { return change_enumeration(d, false); }},
        {"other_size_of_enumerations", [&](Declaration& d) { return change_enumeration(d, true); }},
        {"char_for_typedefs", [&](Declaration& d) {
             return d.kind == Declaration::Typedef && d.model && d.model->type.type->kind != TypeKind::Char && (d.model->type = QualType(context.scalar(TypeKind::Char)), true);
         }},
        {"other_thread_local", [](Declaration& d) {
             if (d.kind != Declaration::Variable || !d.model) return false;
             Variable& v = const_cast<Variable&>(*d.model->variable);
             v.is_thread_local = !v.is_thread_local;
             return true;
         }},
        {"thread_local_for___thread", [](Declaration& d) {
             if (d.kind != Declaration::Variable || !d.model || !d.model->variable->no_thread_wrapper) return false;
             return const_cast<Variable&>(*d.model->variable).no_thread_wrapper = false, true;
         }},
    };
    if ((abi.facts.cxx_abi == CxxAbi::Microsoft ? only_itanium : only_microsoft).count(mistake) || (abi.target.os != OS::Windows && only_windows.count(mistake))) {
        std::cerr << "not for this target: " << mistake << "\n";
        return true;
    }
    unsigned made = 0;
    if (in_declarations.count(mistake))
        for (const Declaration& d : parsed.declarations) made += in_declarations.at(mistake)(const_cast<Declaration&>(d));
    else if (in_records.count(mistake))
        for (Record* r : records) made += in_records.at(mistake)(*r);
    else if (in_functions.count(mistake))
        for (Function* f : functions) made += in_functions.at(mistake)(*f);
    else return false;
    std::cerr << made << " times " << mistake << "\n";
    return true;
}

// Every value that was read, and what is not public, as a text: a row can say what they have to be.
std::string text_of(const Value& v) {
    const std::string size = std::to_string(v.size * 8);
    switch (v.kind) {
    case Value::Integer: return (v.is_signed ? "int" + size + " " + std::to_string(int64_t(v.integer)) : "uint" + size + " " + std::to_string(v.integer));
    case Value::Floating: return "float" + size + " " + llvm::formatv("{0:e}", v.floating).str();
    case Value::String: return "string" + size + " " + (llvm::all_of(v.text, llvm::isPrint) ? v.text : llvm::toHex(v.text, true));
    case Value::Address: return "address " + llvm::utohexstr(v.integer, true);
    case Value::Unknown: break;
    }
    return "unknown";
}

llvm::json::Object values_of(const Headers& read) {
    llvm::json::Object all;
    for (const Declaration& d : read.declarations) {
        if (!d.is_public) all["not public: " + d.name] = "yes";
        if (d.value.kind != Value::Unknown) all[d.name] = text_of(d.value);
        for (const Declaration::Default& one : d.defaults) all[d.name + " " + std::to_string(one.parameter)] = text_of(one.value) + " from " + one.written;
    }
    for (const Macro& m : read.macros) all["#" + m.name] = text_of(m.value) + " from " + m.written;
    return all;
}

} // namespace

int main(int argc, char** argv) {
    llvm::sys::PrintStackTraceOnErrorSignal(argv[0]); // a crash has to say where
    Arguments arguments;
    if (const int wrong = arguments.take(argc, argv, {"--mistake", "--sample", "--files-change", "--reader", "--model"})) return wrong > 0 ? wrong : 0;
    HeaderRequest& request = arguments.request;
    const std::string mistake = arguments.texts["--mistake"], sample = arguments.texts["--sample"], changing = arguments.texts["--files-change"];
    if (!changing.empty()) {
        const std::vector<std::string> problems = when_files_change(changing, arguments.texts["--reader"], mistake);
        for (const std::string& p : problems) std::cout << p << "\n";
        return problems.empty() ? 0 : 1;
    }

    // The other side of this comparison is the Clang in this program, whatever compiler the headers are read for.
    Target ourselves = request.target;
    ourselves.compiler = Compiler::Clang;
    ourselves.compiler_major = CLANG_VERSION_MAJOR;
    ourselves.compiler_minor = CLANG_VERSION_MINOR;
    const Result<Abi> abi = make_abi(ourselves);
    if (!abi) return std::cerr << abi.error().message << "\n", 2;

    const Result<Abi> theirs = make_abi(request.target);
    if (!theirs) return std::cerr << theirs.error().message << "\n", 2;

    Context context;
    llvm::json::Object out;
    bool known = true;
    const Result<Headers> read = read_headers(context, request, [&](const Parsed& parsed) {
        if (!mistake.empty() && !(known = plant(mistake, context, parsed, *abi))) return;
        out = compare_with_clang(*abi, parsed);
        if (!sample.empty()) {
            std::error_code failed;
            llvm::raw_fd_ostream file(sample, failed);
            file << llvm::json::Value(ask_the_compiler(*theirs, parsed, request.headers.empty()));
        }
    });
    if (!read) return std::cerr << read.error().message << "\n", 1;
    if (!known) return std::cerr << "no such mistake: " << mistake << "\n", 2;
    llvm::json::Array errors;
    for (const Message& m : read->messages)
        if (m.is_error) errors.push_back(m.text);
    std::map<std::string, unsigned> kinds;
    static const char* const names[] = {"classes", "enumerations", "typedefs", "functions", "variables", "templates", "others"};
    for (const Declaration& d : read->declarations) ++kinds[std::string(names[d.kind]) + (d.model ? "" : ", with a reason")];
    if (request.headers.empty() || request.macros) out["values"] = values_of(*read);
    out["errors"] = std::move(errors);
    if (const std::string& model = arguments.texts["--model"]; !model.empty()) verify::write_with_answers(model, *theirs, context, *read);
    out["core"] = "Clang " + std::to_string(CLANG_VERSION_MAJOR) + "." + std::to_string(CLANG_VERSION_MINOR) + " for " + target_name(ourselves);
    out["read"] = by_name(kinds);
    llvm::outs() << llvm::formatv("{0:2}", llvm::json::Value(std::move(out))) << "\n";
    return 0;
}
