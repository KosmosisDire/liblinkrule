// linkrule-gen <check> --target T --compiler C --version MAJOR.MINOR --std N [--seed S] [--count N] --out FILE
//     [--sabotage FACT]   answers from one wrong fact: the check must then fail, which shows it can
//     [--mistake NAME]    the same for a wrong answer that no fact leads to
// linkrule-gen evidence   what the library says was confirmed, for run.py to compare, after asking every public question
// Prints one JSON line: how many cases the program holds, how many the library declined and why, and for a check that is
// judged on its object file the symbols that must be in it; with --sabotage also "same" when the wrong fact changed no
// answer, because no rule for this target reads it.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>

#include "verify/check.hpp"

using namespace linkrule;

namespace {
int fail(const std::string& why) {
    std::cerr << "linkrule-gen: " << why << "\n";
    return 2;
}

bool compiler_named(const std::string& name, Compiler& out) { // as compiler_text() in evidence.cpp writes them
    if (name == "msvc") out = Compiler::Msvc;
    else if (name == "clang") out = Compiler::Clang;
    else if (name == "gcc") out = Compiler::Gcc;
    else if (name == "appleclang") out = Compiler::AppleClang;
    else return false;
    return true;
}

bool flag_named(const std::string& name, Flags& out) { // as flag_of() in evidence.cpp writes them
    out.permissive = name == "/permissive" ? Flag::On : Flag::Off;
    return name == "/permissive" || name == "/permissive-";
}

// Another answer to a question that has several.
template <class Enum> void change(Enum& value, int answers) {
    value = static_cast<Enum>((static_cast<int>(value) + 1) % answers);
}

bool sabotage(AbiFacts& f, const std::string& fact) {
    static const std::map<std::string, bool AbiFacts::*> flags = {
#define FLAG(name) {#name, &AbiFacts::name}
        FLAG(char_signed), FLAG(wchar_signed), FLAG(anonymous_bitfields_align), FLAG(wide_bitfields_use_int128),
        FLAG(packs_every_field), FLAG(packs_every_array), FLAG(packs_bases), FLAG(empty_arrays_fill_unions), FLAG(pod_is_cxx11), FLAG(pod_allows_atomics),
        FLAG(pod_forbids_alignas_with_members),
        FLAG(pod_allows_defaulted_ctors), FLAG(pod_allows_defaulted_members),
        FLAG(pod_allows_user_move_assign), FLAG(pod_allows_field_initializers), FLAG(pod_allows_overlapping_fields),
        FLAG(copyable_ignores_deleted), FLAG(calls_ignore_moves), FLAG(const_members_move_by_code), FLAG(deleted_copies_by_address),
        FLAG(unwritten_copies_count_as_usable), FLAG(one_initializer_fills_union), FLAG(unnamed_bitfields_need_initializer),
        FLAG(unusable_copies_count), FLAG(template_copies_seen_late), FLAG(unusual_copies_need_code), FLAG(other_copies_need_code), FLAG(anonymous_members_are_own), FLAG(last_copy_decides_calls), FLAG(assigned_values_ask_ctors), FLAG(assigned_values_are_destroyed), FLAG(deleted_templates_are_ctors), FLAG(explicit_ctors_end_pod), FLAG(zero_bitfields_are_fields),
        FLAG(unnamed_bitfields_are_nothing), FLAG(unnamed_bitfields_leave_empty), FLAG(overlapping_fields_end_at_bits),
        FLAG(repeated_bases_are_standard), FLAG(bitfields_align_empty_bases), FLAG(nearly_empty_by_parts),
        FLAG(empty_base_stays_inside), FLAG(declared_empty_bases_hide_edges), FLAG(declared_empty_bases_start_at_zero), FLAG(declared_empty_bases_move_vbptr), FLAG(own_unnamed_bitfields_are_fields),
        FLAG(alignas_ends_empty), FLAG(bitfield_padding_aligns), FLAG(has_int128), FLAG(gnu_vectors),
        FLAG(overlapping_fields_are_unknown),
        FLAG(vtordisp_ignores_defaulted), FLAG(unnamed_bitfields_have_access), FLAG(pod_asks_access_of_unnamed_bitfields),
        FLAG(packs_wide_bitfields), FLAG(overlapping_fields_keep_padding), FLAG(empty_fields_stand_aside), FLAG(moved_parts_ignore_packing),
        FLAG(unpackable_field_ends_packed),
        FLAG(overriders_compare_classes), FLAG(unusable_destructors_are_zero), FLAG(vtordisp_thunks_are_partial), FLAG(covariant_ways_are_mixed_up), FLAG(constructions_keep_own_slots), FLAG(converting_slots_follow_their_class), FLAG(constructions_have_vcall_offsets), FLAG(restrict_splits_vcall_offsets), FLAG(covariant_slots_repeat), FLAG(mentioned_classes_move_slots), FLAG(used_names_hide_functions), FLAG(implicit_equality_is_first), FLAG(tables_have_scalar_destructors),
        FLAG(hidden_bases_by_class), FLAG(type_info_hashes_names), FLAG(type_info_has_unmoved_bases), FLAG(type_info_marks_internal), FLAG(type_info_marks_shared), FLAG(type_info_forgets_method_quals),
        FLAG(type_info_sees_shared_once), FLAG(incomplete_like_the_language), FLAG(incomplete_names_are_shared),
        FLAG(incomplete_specializations_unclear),
        FLAG(vector_arrays_lose_alignment), FLAG(vector_alignment_is_unknown),
        FLAG(has_overlapping_fields), FLAG(overlapping_class_fields_have_size),
        FLAG(overlapping_arrays_are_nothing),
        FLAG(constant_conversions_lose_levels), FLAG(constant_conversions_lose_fields), FLAG(member_pointers_ask_offsets), FLAG(member_pointers_fixed_in_class), FLAG(converted_pointers_have_vbptr), FLAG(virtual_bit_in_offset), FLAG(operators_name_their_thunks), FLAG(msvc_overlapping_fields),
        FLAG(overlapping_fields_take_room), FLAG(overlapping_fields_see_inside),
        FLAG(args_extended_to_int), FLAG(results_extended_to_int), FLAG(win64_float128_in_memory),
        FLAG(win64_named_floats_twice), FLAG(win64_unnamed_floats_once), FLAG(win64_empty_args_skip_stack),
        FLAG(vectorcall_returns_any_class), FLAG(homogeneous_counts_empty), FLAG(sysv_int128_stays_whole),
        FLAG(has_trivial_abi), FLAG(vectorcall_heeds_copies),
        FLAG(vectorcall_keeps_late_slots), FLAG(vectorcall_counts_written),
        FLAG(vectorcall_loses_sixth_vector), FLAG(win64_small_vectors_by_address),
        FLAG(win64_float_pairs_by_address), FLAG(unnamed_bitfields_are_integers), FLAG(homogeneous_counts_unnamed),
        FLAG(homogeneous_counts_empty_bases), FLAG(homogeneous_counts_empty_fields),
        FLAG(homogeneous_lone_vectors),
        FLAG(zero_bitfields_fill_unions), FLAG(win64_int128_by_address),
        FLAG(win64_lone_floats_in_xmm), FLAG(float_pairs_in_classes_are_memory),
        FLAG(win64_int_vectors_widened), FLAG(float128_is_memory), FLAG(va_arg_skips_empty), FLAG(half_empty_floats_uncounted),
        FLAG(va_arg_misreads_half_empty), FLAG(vectors_are_classes),
        FLAG(results_need_trivial_copy), FLAG(win64_long_double_in_memory), FLAG(lone_x87up_is_sse),
        FLAG(atomics_are_memory), FLAG(nullptr_is_memory), FLAG(nullptr_stays_unnamed), FLAG(vector_bases_in_registers), FLAG(va_arg_aligns_above_16),
        FLAG(va_start_misses_padding),
        FLAG(wide_args_start_even), FLAG(stack_args_packed), FLAG(bases_align_args), FLAG(empty_args_ignored),
        FLAG(lone_element_aligns_twice), FLAG(empty_bases_align_args), FLAG(empty_fields_align_args),
        FLAG(empty_args_are_a_byte), FLAG(empty_results_ignored),
        FLAG(structors_return_this), FLAG(cookies_ignore_aligned_delete), FLAG(has_sized_delete),
        FLAG(scoped_enums_extended), FLAG(variadic_args_on_stack), FLAG(sysv_x87_results_moved),
#undef FLAG
    };
    const auto flag = flags.find(fact);
    if (flag != flags.end()) f.*flag->second = !(f.*flag->second);
    else if (fact == "virtual_bases_of_abstract")
        f.virtual_bases_of_abstract =
            f.virtual_bases_of_abstract == AbstractRule::Count ? AbstractRule::Ignore : AbstractRule::Count;
    else if (fact == "array_cookies") change(f.array_cookies, 3);
    else if (fact == "max_array_cookie") f.max_array_cookie = 16 - f.max_array_cookie;
    else if (fact == "aligned_new_above") f.aligned_new_above = 16 - f.aligned_new_above;
    else if (fact == "inherited_pure") change(f.inherited_pure, 2);
    else if (fact == "const_union") change(f.const_union, 4);
    else if (fact == "homogeneous_align") change(f.homogeneous_align, 3);
    else if (fact == "const_class") change(f.const_class, 3);
    else if (fact == "overlapping_fields_span_virtual_bases") change(f.overlapping_fields_span_virtual_bases, 3);
    else if (fact == "base_in_field") change(f.base_in_field, 3);
    else if (fact == "empty_bases_with_fields") change(f.empty_bases_with_fields, 3);
    else if (fact == "bitfields")
        f.bitfields = f.bitfields == BitFields::SystemV ? BitFields::MicrosoftByGcc : BitFields::SystemV;
    else if (fact == "wchar_size") f.wchar_size = 6 - f.wchar_size;
    else if (fact == "long_size") f.long_size = 12 - f.long_size;
    else if (fact == "long_double") f.long_double.size += 4;
    else if (fact == "align_8byte_scalar") f.align_8byte_scalar = 12 - f.align_8byte_scalar;
    else if (fact == "max_vector_align") f.max_vector_align = 16 - f.max_vector_align;
    else if (fact == "max_padded_atomic") f.max_padded_atomic /= 2;
    else if (fact == "max_alignas") f.max_alignas = 128 - f.max_alignas;
    else if (fact == "pointer_size") f.pointer_size = 12 - f.pointer_size;
    else if (fact == "call_rules") f.call_rules = f.call_rules == CallRules::SysV64 ? CallRules::Win64 : CallRules::SysV64;
    else if (fact == "max_register_class") f.max_register_class /= 2;
    else if (fact == "max_register_class_doubled") f.max_register_class *= 2; // the other side of the limit
    else if (fact == "empty_args_on_stack_above") f.empty_args_on_stack_above = f.empty_args_on_stack_above == 16 ? ~0u : 16;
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
    else if (fact == "restrict_in_function_types") f.restrict_in_function_types = !f.restrict_in_function_types;
    else if (fact == "unaligned_follows_spelling") f.unaligned_follows_spelling = !f.unaligned_follows_spelling;
    else if (fact == "restrict_tells_params") f.restrict_tells_params = !f.restrict_tells_params;
    else if (fact == "linkage_in_names") f.linkage_in_names = !f.linkage_in_names;
    else if (fact == "volatile_constants_marked") f.volatile_constants_marked = !f.volatile_constants_marked;
    else if (fact == "functions_named_early") f.functions_named_early = !f.functions_named_early;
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
        {"scalars", verify::check_scalars}, {"lifetime", verify::check_lifetime},
        {"calls", verify::check_calls},
        {"llvm", verify::check_llvm},
        {"names", verify::check_names},
        {"records", verify::check_records},
        {"special", verify::check_special},
        {"vtables", verify::check_vtables},
        {"tables", verify::check_tables},
        {"member_constants", verify::check_member_constants},
        {"member_pointers", verify::check_member_pointers},
        {"typeinfo", verify::check_typeinfo},
        {"casts", verify::check_casts},
    };
    if (argc == 2 && argv[1] == std::string("evidence")) return verify::check_evidence();
    if (argc < 2 || !checks.count(argv[1])) return fail("the first argument must name a check");

    std::map<std::string, std::string> options = {{"--seed", "1"}, {"--count", "0"}, {"--std", "17"}, {"--part", "0"}, {"--parts", "1"}};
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
    const size_t flag = version.find('/'); // "19.50/permissive-"
    if (flag != std::string::npos && !flag_named(version.substr(flag), target->flags)) return fail("unknown flag in --version");

    target->accept_unverified = true; // a check is what confirms

    Result<Abi> abi = make_abi(*target);
    if (!abi) return fail(abi.error().message);
    const Abi real = *abi;
    static const std::set<std::string> mistakes = {"no_arrays", "no_aligned_arrays", "element_size_unsaid", "arrays_freed_by_size",
                                                   "hidden_as_this", "returned_this_left_out", "last_result_piece", "later_result_pieces", "eight_byte_integers",
                                                   "member_offset", "member_slot", "member_null", "member_conversion", "member_vbtable", "lost_slot",
                                                   "own_empty_arrays_declined", "moved_table_answered", "part_copies_unsaid", "volatile_unsaid", "scope_unsaid", "explicit_copies_unsaid", "beaten_template_said", "vtordisp_pragma_unsaid", "flags_unsaid", "earlier_names_unsaid", "unaligned_unsaid"};
    const std::string mistake = options.count("--mistake") ? options["--mistake"] : "";
    if (!mistake.empty() && !mistakes.count(mistake)) return fail("no such mistake");
    if (options.count("--sabotage") && !sabotage(abi->facts, options["--sabotage"])) return fail("no such fact");
    if (mistake == "flags_unsaid") {
        target->flags = Flags();
        abi = make_abi(*target);
        if (!abi) return fail(abi.error().message);
    }
    verify::Request request = {*abi, std::strtoull(options["--seed"].c_str(), nullptr, 10),
                               static_cast<unsigned>(std::atoi(options["--count"].c_str())), real,
                               static_cast<unsigned>(std::atoi(options["--part"].c_str())),
                               static_cast<unsigned>(std::atoi(options["--parts"].c_str())), mistake};
    if (request.part >= request.parts) return fail("--part must be below --parts");
    const verify::Program program = checks.at(argv[1])(request);
    verify::Request honest = request;
    honest.abi = real;
    honest.mistake.clear();
    const verify::Program right = options.count("--sabotage") || !mistake.empty() ? checks.at(argv[1])(honest) : verify::Program();
    const bool same = right.source == program.source && right.llvm == program.llvm;

    if (!program.wrong.empty()) return fail("the library is wrong about " + program.wrong);

    const auto write = [](const std::string& path, const std::string& text) {
        std::ofstream out(path.c_str(), std::ios::binary);
        out << text;
        out.close();
        return static_cast<bool>(out);
    };
    if (!write(options["--out"], program.source)) return fail("cannot write --out");
    for (size_t i = 0; i < program.refused.size(); ++i) {
        const std::string stem = options["--out"] + "." + std::to_string(i);
        if (!write(stem + ".refused.cpp", program.refused[i].first) || !write(stem + ".parts.cpp", program.refused[i].second))
            return fail("cannot write beside --out");
    }
    if (!program.assembly.empty() && !write(options["--out"] + ".asm", program.assembly)) return fail("cannot write beside --out");
    if (!program.llvm.empty() && !(write(options["--out"] + ".ll", program.llvm) && write(options["--out"] + ".places", program.places)))
        return fail("cannot write beside --out");
    std::string declined;
    for (const auto& reason : program.declined)
        declined += (declined.empty() ? "\"" : ",\"") + reason.first + "\":" + std::to_string(reason.second);
    std::printf("{\"cases\":%u,\"unsupported\":%u,\"refused\":%u,\"miscompiled\":%u,\"unasked\":%u,\"declined\":{%s}%s", program.cases,
                program.unsupported, static_cast<unsigned>(program.refused.size()), program.miscompiled, program.unasked, declined.c_str(),
                same ? ",\"same\":true" : "");
    if (program.planned)
        std::printf(",\"planned\":%llu,\"uncompared\":%llu", static_cast<unsigned long long>(program.planned),
                    static_cast<unsigned long long>(program.uncompared));
    if (!program.symbols.empty())
        std::printf(",\"symbols\":%s,\"other_symbols\":%s,\"allowed\":%s", json_list(program.symbols).c_str(),
                    json_list(program.other_symbols).c_str(), json_list(program.allowed).c_str());
    if (!program.tables.empty())
        std::printf(",\"tables\":%s,\"unused_tables\":%s,\"allowed\":%s", json_list(program.tables).c_str(),
                    json_list(program.unused_tables).c_str(), json_list(program.allowed).c_str());
    std::printf("}\n");
    return 0;
}
