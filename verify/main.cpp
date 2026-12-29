// linkrule-gen <check> --target T --compiler C --version MAJOR.MINOR --std N [--seed S] [--count N] --out FILE
//     [--sabotage FACT]   answers from one wrong fact: the check must then fail, which shows it can
// Prints one JSON line: how many cases the program holds, how many the library declined, and for a check that is judged
// on its object file the symbols that must be in it.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>

#include "verify/check.hpp"

using namespace linkrule;

namespace {
int fail(const std::string& why) {
    std::cerr << "linkrule-gen: " << why << "\n";
    return 2;
}

bool compiler_named(const std::string& name, Compiler& out) {
    if (name == "msvc") out = Compiler::Msvc;
    else if (name == "clang") out = Compiler::Clang;
    else if (name == "gcc") out = Compiler::Gcc;
    else if (name == "appleclang") out = Compiler::AppleClang;
    else return false;
    return true;
}

bool sabotage(AbiFacts& f, const std::string& fact) {
    if (fact == "char_signed") f.char_signed = !f.char_signed;
    else if (fact == "wchar_signed") f.wchar_signed = !f.wchar_signed;
    else if (fact == "wchar_size") f.wchar_size = 6 - f.wchar_size;
    else if (fact == "long_size") f.long_size = 12 - f.long_size;
    else if (fact == "long_double") f.long_double.size += 4;
    else if (fact == "align_8byte_scalar") f.align_8byte_scalar = 12 - f.align_8byte_scalar;
    else if (fact == "pointer_size") f.pointer_size = 12 - f.pointer_size;
    else if (fact == "underscore_prefix") f.underscore_prefix = !f.underscore_prefix;
    else if (fact == "noexcept_in_names") f.noexcept_in_names = !f.noexcept_in_names;
    else if (fact == "win64_is_default_conv") f.win64_is_default_conv = !f.win64_is_default_conv;
    else if (fact == "convs_in_names") f.convs_in_names = !f.convs_in_names;
    else if (fact == "default_conv_unclear") f.default_conv_unclear = !f.default_conv_unclear;
    else if (fact == "nullptr_arg_has_zero") f.nullptr_arg_has_zero = !f.nullptr_arg_has_zero;
    else if (fact == "unified_structor_locals") f.unified_structor_locals = !f.unified_structor_locals;
    else if (fact == "array_quals_in_variables") f.array_quals_in_variables = !f.array_quals_in_variables;
    else if (fact == "c_scopes_are_plain") f.c_scopes_are_plain = !f.c_scopes_are_plain;
    else if (fact == "static_members_start_over") f.static_members_start_over = !f.static_members_start_over;
    else if (fact == "longest_name") f.longest_name = 4095 + 4096 - f.longest_name;
    else if (fact == "deduced_results")
        f.deduced_results = f.deduced_results == DeducedResults::Word ? DeducedResults::AsWritten : DeducedResults::Word;
    else if (fact == "windows_entry_points") f.windows_entry_points = !f.windows_entry_points;
    else if (fact == "null_data_member_by_class") f.null_data_member_by_class = !f.null_data_member_by_class;
    else if (fact == "null_data_member_by_template") f.null_data_member_by_template = !f.null_data_member_by_template;
    else if (fact == "auto_is_component") f.auto_is_component = !f.auto_is_component;
    else if (fact == "member_pointers_ask_offsets") f.member_pointers_ask_offsets = !f.member_pointers_ask_offsets;
    else if (fact == "converted_args_written") f.converted_args_written = !f.converted_args_written;
    else if (fact == "reference_args_differ") f.reference_args_differ = !f.reference_args_differ;
    else if (fact == "thread_locals_emulated") f.thread_locals_emulated = !f.thread_locals_emulated;
    else if (fact == "compiler_names_counted") f.compiler_names_counted = !f.compiler_names_counted;
    else if (fact == "guards_follow_linkage") f.guards_follow_linkage = !f.guards_follow_linkage;
    else if (fact == "covariant_thunks_are_public") f.covariant_thunks_are_public = !f.covariant_thunks_are_public;
    else if (fact == "type_info_keeps_array_quals") f.type_info_keeps_array_quals = !f.type_info_keeps_array_quals;
    else if (fact == "temporaries_counted_by_file") f.temporaries_counted_by_file = !f.temporaries_counted_by_file;
    else if (fact == "temporaries_guarded") f.temporaries_guarded = !f.temporaries_guarded;
    else if (fact == "c_variables_keep_scope") f.c_variables_keep_scope = !f.c_variables_keep_scope;
    else if (fact == "construction_base")
        f.construction_base = f.construction_base == ConstructionBase::InFull ? ConstructionBase::Substituted : ConstructionBase::InFull;
    else if (fact == "has_vectorcall") f.has_vectorcall = !f.has_vectorcall;
    else if (fact == "intel_vectors_in_names") f.intel_vectors_in_names = !f.intel_vectors_in_names;
    else if (fact == "restrict_tells_params") f.restrict_tells_params = !f.restrict_tells_params;
    else if (fact == "linkage_in_names") f.linkage_in_names = !f.linkage_in_names;
    else if (fact == "volatile_constants_marked") f.volatile_constants_marked = !f.volatile_constants_marked;
    else if (fact == "tags_by_declaration") f.tags_by_declaration = !f.tags_by_declaration;
    else if (fact == "member_template_args_new") f.member_template_args_new = !f.member_template_args_new;
    else if (fact == "tags_on_template_args") f.tags_on_template_args = !f.tags_on_template_args;
    else if (fact == "tags_on_unscoped_templates") f.tags_on_unscoped_templates = !f.tags_on_unscoped_templates;
    else if (fact == "anonymous_names_marked") f.anonymous_names_marked = !f.anonymous_names_marked;
    else if (fact == "long_double_is_float128") f.long_double_is_float128 = !f.long_double_is_float128;
    else return false;
    return true;
}

// Symbols never hold a quote or a backslash.
std::string json_list(const std::vector<std::string>& items) {
    std::string s;
    for (const std::string& item : items) s += (s.empty() ? "\"" : ", \"") + item + "\"";
    return "[" + s + "]";
}
} // namespace

int main(int argc, char** argv) {
    typedef verify::Program (*Check)(const verify::Request&);
    const std::map<std::string, Check> checks = {
        {"scalars", verify::check_scalars},
        {"names", verify::check_names},
        {"records", verify::check_records},
        {"special", verify::check_special},
    };
    if (argc < 2 || !checks.count(argv[1])) return fail("the first argument must name a check");

    std::map<std::string, std::string> options = {{"--seed", "1"}, {"--count", "0"}, {"--std", "17"}};
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 >= argc) return fail(std::string("no value for ") + argv[i]);
        options[argv[i]] = argv[i + 1];
    }

    Result<Target> target = parse_target(options["--target"]);
    if (!target) return fail(target.error().message);
    if (!compiler_named(options["--compiler"], target->compiler)) return fail("unknown --compiler");
    const std::string version = options["--version"];
    target->compiler_major = std::atoi(version.c_str());
    const size_t dot = version.find('.');
    if (dot != std::string::npos) target->compiler_minor = std::atoi(version.c_str() + dot + 1);
    target->cxx_std = std::atoi(options["--std"].c_str());

    Result<Abi> abi = make_abi(*target);
    if (!abi) return fail(abi.error().message);
    if (options.count("--sabotage") && !sabotage(abi->facts, options["--sabotage"])) return fail("no such fact");
    verify::Request request = {*abi, std::strtoull(options["--seed"].c_str(), nullptr, 10),
                               static_cast<unsigned>(std::atoi(options["--count"].c_str()))};
    const verify::Program program = checks.at(argv[1])(request);

    std::ofstream out(options["--out"].c_str(), std::ios::binary);
    out << program.source;
    out.close();
    if (!out) return fail("cannot write --out");
    std::printf("{\"cases\":%u,\"unsupported\":%u", program.cases, program.unsupported);
    if (!program.symbols.empty())
        std::printf(",\"symbols\":%s,\"other_symbols\":%s,\"allowed\":%s", json_list(program.symbols).c_str(),
                    json_list(program.other_symbols).c_str(), json_list(program.allowed).c_str());
    std::printf("}\n");
    return 0;
}
