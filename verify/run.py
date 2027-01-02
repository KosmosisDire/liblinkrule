"""Checks the rules against every real compiler this machine can reach.

    python verify/run.py                         every check, every toolchain found, every standard (Docker: one)
    python verify/run.py --only linux --check scalars --std 17
    python verify/run.py --self-test             breaks one fact at a time: every check must notice
    python verify/run.py --share 1/3             a third of it; 1/3, 2/3 and 3/3 on three computers are the whole run
    python verify/run.py --list                  the toolchains found here, and the ones that are missing
    python verify/run.py --record SHA LOG...     keeps what these runs of that commit covered in verify/covered.txt: files
                                                 with their output, or folders of them
    python verify/run.py --all-versions          also every Linux compiler of verify/images.json, in Docker; downloads them

Each case: linkrule-gen writes a C++ program holding the library's answers, the real compiler compiles it, and it runs.
A check of symbols is judged on the object file instead: linkrule-gen lists what it must define, and nothing runs. Such a
check also uses compilers for systems that are not here. So does the records check: there Clang's optimizer works out the
comparisons ("compiled" in the name of the row), and the row fails if there is one that it cannot work out. The llvm check
compares places in LLVM's own code there instead, by the same rule.
The program and, after a failure, everything it printed stay in out/.
Before all that, what the library says was confirmed (src/evidence.cpp) is compared with verify/covered.txt.
A toolchain that is missing is listed as missing, never counted as passed. Prints JSON lines for `atrium run --live`.
"""
import argparse
import collections
import concurrent.futures
import contextlib
import ctypes
import functools
import glob
import itertools
import json
import os
import pathlib
import re
import shlex
import shutil
import statistics
import subprocess
import sys
import threading
import time
import traceback
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "out"
# Linux compilers in Docker images, each pinned by the digest of one processor: a tag, or the digest of a whole tag, gives
# whichever processor was downloaded last.
IMAGES = json.loads((ROOT / "verify" / "images.json").read_text())
# The ones a run uses without --all-versions: the oldest and the newest, and GCC for arm64. Clang under emulation takes
# minutes for one program, and CI has a real arm64 machine.
FEW_IMAGES = {("gcc:5", "amd64"), ("gcc:16", "amd64"), ("silkeh/clang:7", "amd64"), ("silkeh/clang:22", "amd64"),
              ("gcc:16", "arm64"), ("frolvlad/alpine-gxx:14", "amd64")}
# Every check: the facts it must notice being wrong (--self-test), each with the targets and compilers it matters to as
# a pattern for "x86_64-linux-gnu gcc 12.5", with " compiled" behind it where the programs cannot run; whether an object file
# is enough to judge the check, or the virtual tables in the assembly (tables), or Clang's optimizer (static); whether to compile its programs with optimization, too, because
# only then a compiler uses what the ABI lets it assume (optimized); and whether a fact may change nothing for a target, which
# linkrule-gen finds out (some_unused); which targets it is for, if not for all (targets), and where C++11 is not enough (headers_need_14).
# A check with functions in LLVM IR (ir) has a second file for Clang, whatever compiler the C++ is for. Where programs cannot run,
# the places in which LLVM finds the parameters are compared with those the library expects.
ITANIUM, MICROSOFT = "^(?!.*-msvc )", "-msvc "
RUN = "^(?!.*compiled)"
MSVC, GCC, CLANG, APPLE = " msvc", " gcc", "^(?!.*compiled).* clang", "^(?!.*compiled).* appleclang"
OLD_CL = " msvc 19[.](29|3[0-9]|4[0-2])"  # where [[msvc::no_unique_address]] is declined: before 19.43
NOT_OLD_CL = f"^(?!.*{OLD_CL})"
NEW_CL = "-msvc msvc 19[.](5[1-9]|[6-9])"  # what differs from 19.51 on
# No facts, but mistakes in the answers, which linkrule-gen makes. Of llvm_call(): the last piece of a result left out, its later
# pieces swapped, half of every integer of 8 bytes left out, every hidden argument taken for `this`, and no word about a `this` that
# comes back. About arrays and memory: all arrays declined, those of classes
# aligned to more than 8 declined, no word about the size in front of an array, and a size for one without a cookie.
LLVM_MISTAKES = ["last_result_piece", "later_result_pieces", "eight_byte_integers", "hidden_as_this", "returned_this_left_out"]
ARRAY_MISTAKES = ["no_arrays", "no_aligned_arrays", "element_size_unsaid", "arrays_freed_by_size"]
# Of the pointers to members: a number in one, the slot of a virtual function, a null value or a conversion.
MEMBER_MISTAKES = ["member_offset", "member_slot", "member_null"]
MISTAKES = [*LLVM_MISTAKES, *ARRAY_MISTAKES, *MEMBER_MISTAKES, "member_conversion", "member_vbtable",
            "lost_slot",  # only where cl calls a wrong slot itself
            "own_empty_arrays_declined",  # those of which only the address is passed
            "moved_table_answered",  # tables that Clang for Windows can crash at
            "bases_not_public",  # no base in type info is, so that no cast finds one
            "part_copies_unsaid", "volatile_unsaid", "scope_unsaid", "explicit_copies_unsaid", "beaten_template_said", "vtordisp_pragma_unsaid", "flags_unsaid", "earlier_names_unsaid", "unaligned_unsaid",
            *(WRAPPER_MISTAKES := ["no_catch_all", "text_not_copied", "neighbour_wrapped", "states_swapped",  # in the text of the wrappers,
                                   # and each part of the result that is told about them, alone
                                   "other_state", "result_state", "result_value", "result_text", "result_length", "result_size"])]
# Mistakes of a check: what it planned to compare and then did not. Every check has to notice the first three; with
# `always_wrong` every single comparison has to fail, and `only_a_comment` is no mistake, so nothing may notice it; the others belong to one.
LOSSES = ["nothing_compared", "half_dropped", "group_dropped", "always_wrong", "only_a_comment", "objects_never_made", "templates_dropped", "allowed_misnamed", "virtual_bases_declined",
          "tables_too_small", "vtt_not_compared", "base_places_moved", "value_never_ended"]
# The parts of an answer that one comparison looks at together, by check: each is wrong alone once, with all others right (LR_ALONE in the
# programs). Of bytes, notes and fields it is another one in every comparison, and each has to notice. Those `beside_slip` are wrong only
# where cl calls a wrong slot itself, which excuses no more than that call.
PARTS_OF_CALLS = dict.fromkeys(["value_byte", "destroyed", "aligned", "stack_aligned", "bytes_popped", "calls_made", "arguments_seen", "widened_argument",
                                "area_size", "got_size", "got_aligned"], RUN)
PARTS_OF_CALLS.update(extension="^(?!aarch64-(linux|android)|.*( msvc |windows-gnu gcc|compiled))",  # who extends a small argument or result
                      vectors_in_al="^x86_64-(?!.*( msvc |windows-gnu gcc|compiled))")  # who has a System V function for `...`
ANSWER_PARTS = {
    "calls": PARTS_OF_CALLS,
    "llvm": {**PARTS_OF_CALLS, "widened_result": RUN},
    "lifetime": dict.fromkeys(["note_count", "note_kind", "note_class", "note_place", "note_first", "note_second", "object_byte", "value_byte",
                               "stack_aligned", "bytes_popped"], RUN),
    "records": {"bit_count": RUN},
    "vtables": {**dict.fromkeys(["note_count", "note_kind", "note_place", "call_result", "entered_slot"], ""), "tables_beside_slip": MSVC},
    "member_pointers": {**dict.fromkeys(["note_count", "note_kind", "note_place", "call_result", "pointer_field", "base_size"], ""), "size_beside_slip": MSVC},
}
AT_START = "GCC before 8 stores some converted pointers when the program starts"  # as the generator says it
# Without the targets whose calling convention the library does not know yet: it declines every call there, so nothing is left to compare.
WITH_CALLS = "^(?!aarch64-windows)"
CHECKS = {
    "scalars": {"static": True, "facts": dict.fromkeys(["char_signed", "wchar_signed", "wchar_size", "long_size", "long_double",
                                        "align_8byte_scalar", "pointer_size"], "")},
    "calls": {"targets": WITH_CALLS, "optimized": True, "some_unused": True, "facts": dict.fromkeys([
        "char_signed", "wchar_signed", "wchar_size", "long_size", "long_double", "call_rules", "args_extended_to_int",
        "scoped_enums_extended", "results_extended_to_int", "wide_args_start_even", "bases_align_args",
        "empty_bases_align_args", "empty_fields_align_args", "homogeneous_align",
        "lone_element_aligns_twice", "va_arg_aligns_above_16", "va_start_misses_padding", "stack_args_packed", "empty_args_ignored",
        "empty_args_are_a_byte", "empty_results_ignored", "variadic_args_on_stack", "win64_float128_in_memory",
        "win64_long_double_in_memory", "lone_x87up_is_sse", "sysv_x87_results_moved", "win64_named_floats_twice", "win64_unnamed_floats_once",
        "empty_args_on_stack_above", "win64_empty_args_skip_stack", "win64_small_vectors_by_address",
        "win64_float_pairs_by_address", "unnamed_bitfields_are_integers", "homogeneous_counts_unnamed",
        "homogeneous_counts_empty_bases", "homogeneous_counts_empty_fields", "homogeneous_lone_vectors",
        "max_register_class", "max_register_class_doubled",
        "pod_asks_access_of_unnamed_bitfields", "deleted_templates_are_ctors", "explicit_ctors_end_pod", "zero_bitfields_fill_unions", "win64_lone_floats_in_xmm",
        "float_pairs_in_classes_are_memory", "win64_int_vectors_widened", "float128_is_memory", "va_arg_skips_empty",
        "half_empty_floats_uncounted", "va_arg_misreads_half_empty", "win64_int128_by_address", "vectors_are_classes",
        "results_need_trivial_copy", "atomics_are_memory", "nullptr_is_memory", "nullptr_stays_unnamed", "vector_bases_in_registers",
        "sysv_int128_stays_whole", "vectorcall_returns_any_class",
        "homogeneous_counts_empty", "calls_ignore_moves", "has_trivial_abi", "vectorcall_heeds_copies",
        "vectorcall_keeps_late_slots", "vectorcall_counts_written", "vectorcall_loses_sixth_vector", "own_empty_arrays_declined"], "")},
    # Of the plan only what llvm_call() reads as well: the rest is the calls check's to notice.
    # It has real C++ headers in it: Microsoft's need C++14, which only Clang can be told not to use.
    "wrappers": {"optimized": True, "static": True, "headers_need_14": "^(?!.*compiled).*-msvc clang", "facts": {"long_double": "", **dict.fromkeys([*WRAPPER_MISTAKES, "value_never_ended"], RUN)}},
    "llvm": {"targets": WITH_CALLS, "optimized": True, "some_unused": True, "static": True, "ir": True, "facts": {**dict.fromkeys([
        "call_rules", "stack_args_packed", "variadic_args_on_stack"], ""),
        # What is above a small integer only shows in a program.
        **dict.fromkeys(["args_extended_to_int", "results_extended_to_int"], RUN),
        "sysv_x87_results_moved": "^x86_64-windows-gnu clang", **dict.fromkeys(LLVM_MISTAKES, "")}},
    "records": {"static": True, "facts": {
        **dict.fromkeys(["part_copies_unsaid", "volatile_unsaid", "explicit_copies_unsaid"], ""), "scope_unsaid": "^(?!.* gcc 15[.])", "beaten_template_said": "^(?!.*(gcc|clang) [5-9][.])", "vtordisp_pragma_unsaid": MICROSOFT, "flags_unsaid": "/permissive", **dict.fromkeys(["deleted_templates_are_ctors", "explicit_ctors_end_pod"], GCC + "|^x86_64-linux-gnu clang"), "unusual_copies_need_code": CLANG, "other_copies_need_code": CLANG, "anonymous_members_are_own": CLANG + "|" + GCC, "last_copy_decides_calls": MSVC, "assigned_values_ask_ctors": "", "assigned_values_are_destroyed": "",
        "empty_arrays_fill_unions": MSVC + "|^x86_64-windows-msvc clang",
        **dict.fromkeys(["long_size", "long_double", "pointer_size", "align_8byte_scalar",
                         "copyable_ignores_deleted", "unnamed_bitfields_leave_empty",
                         "unnamed_bitfields_have_access", "base_in_field", "repeated_bases_are_standard",
                         "virtual_bases_of_abstract", "const_union", "const_class",
                         "own_unnamed_bitfields_are_fields", "alignas_ends_empty"], RUN),
        "every_answer": " compiled", "objects_never_made": "", "moved_table_answered": "-msvc clang ",
        **dict.fromkeys(["member_pointers_ask_offsets", "vtordisp_ignores_defaulted",
                         "declared_empty_bases_hide_edges", "declared_empty_bases_start_at_zero", "max_register_class", "gnu_vectors"], MSVC + "|^x86_64-windows-msvc clang"),
        **dict.fromkeys(["overriders_compare_classes", "empty_base_stays_inside", "member_pointers_fixed_in_class",
                         "declared_empty_bases_move_vbptr"], MSVC),
        "overlapping_class_fields_have_size": "^x86_64-windows-msvc clang",
        "packs_bases": "^x86_64-linux-gnu clang|^x86_64-macos|" + GCC,
        "inherited_pure": CLANG + "| gcc ([7-9]|[1-9][0-9])[.]",  # GCC 5 and 6 count all virtual bases
        **dict.fromkeys(["unusable_copies_count", "zero_bitfields_are_fields"], CLANG + "|" + GCC),
        "bitfields": GCC + "|^x86_64-windows-gnu clang",
        "wide_bitfields_use_int128": GCC + "|^aarch64-linux-gnu|^x86_64-linux-gnu clang",
        "packs_every_field": GCC + "|^x86_64-linux-gnu clang|^x86_64-macos",
        **dict.fromkeys(["packs_every_array", "pod_allows_defaulted_ctors", "pod_allows_defaulted_members",
                         "pod_allows_user_move_assign", "pod_allows_field_initializers",
                         "pod_allows_overlapping_fields", "nearly_empty_by_parts",
                         "pod_asks_access_of_unnamed_bitfields"], GCC + "|^x86_64-linux-gnu clang"),
        "pod_is_cxx11": GCC + "|^aarch64-macos",
        "packs_wide_bitfields": "linux-gnu gcc",
        "const_members_move_by_code": GCC + "|" + CLANG,
        **dict.fromkeys(["deleted_copies_by_address", "unwritten_copies_count_as_usable",
                         "unnamed_bitfields_need_initializer", "empty_fields_stand_aside", "moved_parts_ignore_packing",
                         "max_alignas", "unpackable_field_ends_packed", "overlapping_fields_span_virtual_bases",
                         "overlapping_fields_end_at_bits"], GCC),
        # On Windows it could only show in packed classes that are declined there.
        "bitfield_padding_aligns": "linux-gnu gcc",
        "overlapping_arrays_are_nothing": " gcc (9|[1-9][0-9])[.]",
        "one_initializer_fills_union": CLANG,
        "max_padded_atomic": " (apple)?clang ",
        "pod_allows_atomics": "^x86_64-(?!.*-msvc).* (apple)?clang |^aarch64-linux-gnu clang ",
        **dict.fromkeys(["anonymous_bitfields_align", "bitfields_align_empty_bases"], "^aarch64-linux-gnu"),
        "pod_forbids_alignas_with_members": "^aarch64-macos",
        "overlapping_fields_keep_padding": "^x86_64-linux-gnu clang|" + GCC,
        "max_vector_align": GCC + "|^aarch64-macos|^x86_64-linux-gnu clang",
        "calls_ignore_moves": GCC + "|" + APPLE + "|^(?!.*-msvc).* clang .*compiled",  # there by LR_BY_ADDRESS alone
        # These are about classes that are declined before 19.43, so nothing can show them to be wrong there. Without the
        # last one 19.29 agrees with the answers for all always-made classes; from 19.30 to 19.42 that is not known yet.
        **dict.fromkeys(["unnamed_bitfields_are_nothing", "empty_bases_with_fields", "has_overlapping_fields",
                         "overlapping_fields_are_unknown"], RUN + NOT_OLD_CL),
        **dict.fromkeys(["vector_arrays_lose_alignment", "vector_alignment_is_unknown"], "^x86_64-windows-msvc clang"),
        "msvc_overlapping_fields": NOT_OLD_CL + ".*" + MSVC + "|^x86_64-windows-msvc clang",
        **dict.fromkeys(["overlapping_fields_take_room", "overlapping_fields_see_inside"], NOT_OLD_CL + ".*" + MSVC),
    }},
    # Clang 7 to 12 for Windows can crash while they compile the program: docs/verification.md, "Names that crash old Clangs".
    "names": {"targets": "^(?!x86_64-windows-msvc clang ([789]|1[012])\\b)", "object": True, "facts": {
        "templates_dropped": "", "allowed_misnamed": MICROSOFT,
        **dict.fromkeys(["underscore_prefix", "noexcept_in_names"], ""),
        **dict.fromkeys(["restrict_tells_params", "array_quals_in_variables", "c_scopes_are_plain",
                         "static_members_start_over", "deduced_results", "null_data_member_by_class",
                         "null_data_member_by_template",
                         "reference_args_differ", "longest_name", "intel_vectors_in_names"], MICROSOFT),
        "auto_args": "^x86_64-windows-msvc (msvc (19[.](29|[3-9])|[2-9][0-9])|clang [2-9][0-9])",  # breaking it for those before only makes the library answer
        **dict.fromkeys(["nullptr_arg_has_zero", "unified_structor_locals",
                         "long_double_is_float128", "linkage_in_names", "tags_by_declaration",
                         "member_template_args_new", "tags_on_template_args", "tags_on_unscoped_templates",
                         "anonymous_names_marked", "declares_empty_packs"], ITANIUM),
        "declares_dependent_types": "^(?!.*-msvc).* clang (1[89]|2[0-9])[.]",  # so here
        "declares_params_in_nested_names": "^(?!.*-msvc).* (clang (1[89]|2[0-9])|gcc 1[4-9])[.]",
        "declares_unlike_params": "^(?!.*-msvc).* (clang (1[89]|2[0-9])|gcc 1[4-9])[.]",  # breaking it for the others only makes the library refuse more
        **dict.fromkeys(["converted_args_written", "auto_is_component"], ITANIUM),
        "unaligned_follows_spelling": MICROSOFT,
        "windows_entry_points": "",
        "restrict_in_function_types": " (apple)?clang ",
        "operators_name_their_thunks": MICROSOFT,
        "member_pointers_fixed_in_class": "msvc msvc ",
        "member_pointers_ask_offsets": "msvc msvc ", # breaking it for Clang only makes the library refuse more
        "volatile_constants_marked": " gcc",
        "functions_named_early": ITANIUM,
        "convs_in_names": "^x86_64-(?!windows-msvc)",
        "win64_is_default_conv": "^x86_64-(?!windows-msvc).*clang (?!7[.])",  # Clang 7 writes no convention
        "default_conv_unclear": "^x86_64-.* gcc",
        "has_vectorcall": "^aarch64-windows-msvc ", # on x64 breaking it only makes the library refuse more
    }},
    "vtables": {"optimized": True, "facts": {
        "covariant_slots_repeat": MICROSOFT, "tables_have_scalar_destructors": "^x86_64-windows-msvc clang", "lost_slot": MSVC, "earlier_names_unsaid": MICROSOFT, "unaligned_unsaid": MICROSOFT,
        "mentioned_classes_move_slots": MICROSOFT,
        "virtual_bases_declined": "", "tables_too_small": "", "vtt_not_compared": ITANIUM, "base_places_moved": "",
    }},
    # The constants: of every target but cl, which makes most of them when the program starts. The programs: made, converted, compared and used, by C++ and as the library says.
    "member_constants": {"tables": True, "others": r"_?lr_mp", "targets": "^(?!.* msvc )",
                         "at_start": "^(x86_64-linux-gnu gcc [67]|aarch64-linux-gnu gcc 7)[.]", "facts": {  # they make these when the program starts, too: some converted there and back
        **dict.fromkeys(MEMBER_MISTAKES, ""), "virtual_bit_in_offset": ITANIUM, "null_data_member_by_class": MICROSOFT,
        "constant_conversions_lose_levels": "-windows-msvc clang ",
        "constant_conversions_lose_fields": "-windows-msvc clang (?![78][.])"}},  # those stop at the constants and show nothing
    "member_pointers": {"optimized": True, "facts": {
        **dict.fromkeys(MEMBER_MISTAKES, ""), "member_conversion": "", "member_vbtable": MICROSOFT, "lost_slot": MSVC,
        "virtual_bit_in_offset": ITANIUM, "null_data_member_by_class": MICROSOFT,
        **dict.fromkeys(["member_pointers_ask_offsets", "member_pointers_fixed_in_class", "converted_pointers_have_vbptr", "overriders_compare_classes"], "msvc msvc ")}},
    "tables": {"tables": True, "others": r"_?_ZT[VTC]|\?\?_[78]", "facts": {
        **dict.fromkeys(["unusable_destructors_are_zero", "constructions_keep_own_slots", "converting_slots_follow_their_class",
                         "constructions_have_vcall_offsets", "restrict_splits_vcall_offsets"], ITANIUM),
        **dict.fromkeys(["vtordisp_thunks_are_partial", "covariant_slots_repeat", "tables_have_scalar_destructors",
                         "earlier_names_unsaid", "unaligned_unsaid", "mentioned_classes_move_slots"], MICROSOFT),
        "used_names_hide_functions": MSVC,
        "implicit_equality_is_first": ITANIUM,
        "covariant_ways_are_mixed_up": "^x86_64-windows-msvc clang",  # for cl no class is made that is declined because of it
        "virtual_bases_declined": "",
        # Asked where the versions that differ are: elsewhere records tells.
        "vector_arrays_lose_alignment": MICROSOFT,
    }},
    # What only one compiler has in type info is `others`: the start of the names of the tables that must all be expected.
    "typeinfo": {"tables": True, "others": r"_?_ZT[IS]|\?\?_R[0-4]", "facts": {
        "bases_not_public": "",
        **dict.fromkeys(["hidden_bases_by_class", "type_info_hashes_names"], MICROSOFT),
        "type_info_has_unmoved_bases": NEW_CL,
        "type_info_marks_shared": ITANIUM, "type_info_keeps_array_quals": "",
        **dict.fromkeys(["type_info_marks_internal", "type_info_forgets_method_quals", "type_info_sees_shared_once",
                         "incomplete_like_the_language", "incomplete_names_are_shared"], ITANIUM),
        "incomplete_specializations_unclear": " gcc ([5-9]|1[01])[.]", # GCC 16 is as the answer would be
    }},
    "casts": {"optimized": True, "facts": {
        "bases_not_public": "",
        "hidden_bases_by_class": MICROSOFT, "type_info_has_unmoved_bases": NEW_CL,
        "type_info_marks_shared": "^aarch64-macos",  # Linux on arm64 ignores the bit in an address
    }},
    # Programs; where none can run, memory and arrays alone, by what the optimizer finds.
    "lifetime": {"optimized": True, "static": True, "facts": {
        "structors_return_this": "^aarch64-macos(?!.* compiled)", "max_array_cookie": "", "aligned_new_above": "",
        "has_sized_delete": "", "array_cookies": "", "cookies_ignore_aligned_delete": GCC,
        **dict.fromkeys(ARRAY_MISTAKES, ""), "element_size_unsaid": "^aarch64-macos", "every_answer": " compiled",
    }},
    "special": {"object": True, "facts": {
        "allowed_misnamed": "",
        "underscore_prefix": "", "thread_locals_emulated": "",
        **dict.fromkeys(["compiler_names_counted", "guards_follow_linkage", "covariant_thunks_are_public", "type_info_keeps_array_quals"], MICROSOFT),
        "temporaries_counted_by_file": "",
        **dict.fromkeys(["temporaries_guarded", "c_variables_keep_scope", "construction_base"], ITANIUM),
    }},
}
# What a check may leave out, so that it cannot leave out more unnoticed: `declined` by the library, which is never wrong then,
# `skipped` by the check, or planned and then `uncompared` or `miscompiled`. For each the reason, the targets and compilers as in
# CHECKS (the first line that fits counts), and how much at most a seed may add to the numbers of counts.txt, as a part of all
# that it adds, whatever --count is, and 3 more: twice what any of the seeds 1 to 20 adds. What has no line here no seed may add.
# `only_ran` is what is miscompiled and only shows when the program runs, also in the cases that are always made, so that
# counts.txt does not have it: a part of everything that is asked.
LIMITS = {
    "member_constants": [
        ("declined", "a class with a vector, by Clang for Windows before 8: its alignment depends on how the type is written", "-msvc clang [5-7][.]", 0.0079),
        ("declined", "a conversion between pointers to data members with several fields, which this compiler gets wrong in a constant", "-msvc clang", 0.059),
        ("declined", "a conversion between pointers to members over several levels of bases, which this compiler gets wrong in a constant", "-msvc "
         "clang", 0.056),
        ("declined", "a covariant function in a virtual base that is reached in several ways", "-msvc clang", 0.00024),
        ("declined", "a thunk to a function in a base of a virtual base: Clang's passes a wrong `this`, and what cl leaves out of its own is not "
         "known", "-msvc clang", 0.00066),
        ("declined", "a virtual base that another base inherits privately", "", 0.0033),
        ("may_leave", "Clang for Windows converts a pointer to a function in a virtual base wrongly", "-msvc clang", 0.0059),
        ("may_leave", "GCC before 8 stores some converted pointers when the program starts", GCC, 0.24),
        ("may_leave", "the other numbers of a null pointer to a function mean nothing", "-msvc clang", 0.13),
        ("skipped", "C++ cannot name a base that is there twice", "", 0.012),
        ("skipped", "C++ has no pointer to a bit-field, a reference or a field without a size or name", "", 0.0018),
        ("skipped", "C++ has no pointer to a member of a virtual base", "", 0.33),
        ("skipped", "Clang makes broken tables for Windows for a class with a deleted function", "-msvc clang", 0.0011),
        ("skipped", "nothing can point to a deleted function", ITANIUM, 0.0022),
        ("skipped", "only a friend can point to a field that is not public", "", 0.028),
    ],
    "member_pointers": [
        ("declined", "a class with a vector, by Clang for Windows before 8: its alignment depends on how the type is written", "-msvc clang [5-7][.]", 0.0071),
        ("declined", "a conversion between pointers to data members with several fields, which this compiler gets wrong in a constant", "-msvc clang", 0.040),
        ("declined", "a conversion between pointers to members over several levels of bases, which this compiler gets wrong in a constant", "-msvc "
         "clang", 0.035),
        ("declined", "a conversion between pointers to members that have no room for the way between the classes", MSVC, 0.00065),
        ("declined", "a covariant function in a virtual base that is reached in several ways", MICROSOFT, 0.00023),
        ("declined", "a pointer to a member of an empty base that the compiler moved inside its class", MSVC, 0.00078),
        ("declined", "a pointer to a virtual function that is in several tables, of which cl's choice is not known", MSVC, 0.0025),
        ("declined", "a pointer to this member: the form has no room for its place", MSVC, 0.00034),
        ("declined", "a thunk to a function in a base of a virtual base: Clang's passes a wrong `this`, and what cl leaves out of its own is not "
         "known", "-msvc clang", 0.00064),
        ("declined", "a virtual base that another base inherits privately", "", 0.0027),
        ("miscompiled", "cl stops with an internal error at this conversion", MSVC, 0.026),
        ("only_ran", "cl calls the slot of another result", MSVC, 0.00027),
        ("only_ran", "the compiler converts this pointer so that it does not lead to the member", MSVC, 0.0075),
        ("only_ran", "the compiler converts this pointer so that it does not lead to the member", "-msvc clang", 0.00013),
        ("skipped", "C++ cannot name a base that is there twice", "", 0.0054),
        ("skipped", "C++ has no pointer to a bit-field, a reference or a field without a size or name", "", 0.00079),
        ("skipped", "C++ has no pointer to a member of a virtual base", MICROSOFT, 0.21),
        ("skipped", "C++ has no pointer to a member of a virtual base", ITANIUM, 0.15),
        ("skipped", "Clang makes broken tables for Windows for a class with a deleted function", "-msvc clang", 0.00096),
        ("skipped", "no object can be made of this class", "", 0.025),
        ("skipped", "nothing can point to a deleted function", MSVC, 0.00048),
        ("skipped", "nothing can point to a deleted function", ITANIUM, 0.0012),
    ],
    "scalars": [],
    "wrappers": [
        ("skipped", "C++ before 17 has no function that returns such a class", "", 0.00067),
    ],
    "records": [
        ("declined", "[[msvc::no_unique_address]] before MSVC 19.43", OLD_CL, 0.032),
        ("declined", "a base with only unnamed bit-fields, by Apple's Clang", " appleclang", 0.0020),
        ("declined", "a class around an anonymous member that cannot be assigned, by Clang before 8", " clang [5-7][.]", 0.001),
        ("declined", "an empty [[no_unique_address]] field with alignas, by GCC 9", " gcc 9[.]", 0.001),
        ("declined", "a defaulted copy or move beside another, by cl before 19.40: it refuses some of them", OLD_CL, 0.0006),
        ("declined", "a destructor of a class that ends in an array without a size, which GCC refuses", GCC, 0.0006),
        ("declined", "a bit-field wider than its type in a packed class, by GCC for Windows", "windows-gnu gcc", 0.0025),
        ("declined", "a class with a vector, by Clang for Windows before 8: its alignment depends on how the type is written", "-msvc clang [5-7][.]", 0.021),
        ("declined", "a field with alignas after a bit-field in a packed class, by GCC for Windows", "windows-gnu gcc", 0.0022),
        ("declined", "a member pointer into a class whose layout is not known", MSVC, 0.00068),
        ("declined", "a virtual base that another base inherits privately", "", 0.0057),
        ("declined", "an empty [[msvc::no_unique_address]] field of a class made of several empty ones", MSVC, 0.00098),
        ("declined", "an empty class with [[msvc::no_unique_address]] fields or int : 0, in one with virtual functions, virtual bases or #pragma "
         "pack, by cl from 19.50 on", " msvc 19[.](5|[6-9])", 0.0065),
        ("declined", "fields that the compiler puts in unusual places after empty [[msvc::no_unique_address]] ones", MSVC, 0.00047),
        ("may_leave", "no object can be made of this class", "", 0.099),
        ("miscompiled", "Clang before 19 stores nothing in a bit-field that reaches over a virtual base", " clang 1[0-8]?[.]| clang [5-9][.]", 0.00016),
        ("miscompiled", "Clang for Windows can crash when it makes an object with a new function in a table that an empty base moved", "-msvc clang", 0.00066),
        ("declined", "this compiler's answers about a class whose parts are copied by a template change once something copies it", GCC, 0.0008),
        ("miscompiled", "GCC before 7 fails to compile the question for some special members", " gcc [56][.]", 0.038),
        ("miscompiled", "GCC 15 fails to compile the question for some classes with a special member that is not public", " gcc 15[.]", 0.011),
        ("skipped", "C++ cannot name a base that is there twice", "", 0.0047),
        ("skipped", "Clang passes a class with an array without elements by address or in memory, however trivial it is", "", 0.0063),
        ("skipped", "Microsoft's callee destroys its parameter, which needs an object with its tables", MICROSOFT, 0.072),
        ("skipped", "a class of this size goes by address for its size alone, if it is not of a few floats", MICROSOFT, 0.092),
        ("skipped", "a class of this size goes by address for its size alone, if it is not of a few floats", ITANIUM, 0.16),
        ("skipped", "a class that cannot be destroyed is no parameter", MICROSOFT, 0.0013),
        ("skipped", "a class that cannot be destroyed is no parameter", ITANIUM, 0.0020),
        ("skipped", "an abstract class can be no field, which would show its data size", "", 0.019),
        ("skipped", "an abstract class is no parameter", "", 0.019),
        ("skipped", "an unnamed bit-field cannot be looked at: what follows it shows its size", "", 0.039),
        ("skipped", "no field can follow a class with an array without elements, which would show its data size", MICROSOFT, 0.013),
        ("skipped", "no field can follow a class with an array without elements, which would show its data size", ITANIUM, 0.0064),
    ],
    "vtables": [
        ("declined", "a class with a vector, by Clang for Windows before 8: its alignment depends on how the type is written", "-msvc clang [5-7][.]", 0.0069),
        ("declined", "a covariant function in a virtual base that is reached in several ways", MICROSOFT, 0.00066),
        ("declined", "a thunk to a function in a base of a virtual base: Clang's passes a wrong `this`, and what cl leaves out of its own is not "
         "known", MICROSOFT, 0.0011),
        ("declined", "a virtual base that another base inherits privately", "", 0.0043),
        ("may_leave", "an optimized program may do without the VTT", ITANIUM, 0.044),
        ("only_ran", "cl calls the slot of another result", MSVC, 0.0012),
        ("skipped", "C++ cannot name a base that is there twice", MICROSOFT, 0.062),
        ("skipped", "C++ cannot name a base that is there twice", ITANIUM, 0.094),
        ("skipped", "Clang makes broken tables for Windows for a class with a deleted function", "-msvc clang", 0.00072),
        ("skipped", "a base without a virtual function that can be called", "", 0.019),
        ("skipped", "an abstract class has no object of its own", "", 0.014),
        ("skipped", "no function to call through the tables", "", 0.0016),
        ("skipped", "no object can be made of this class", MICROSOFT, 0.014),
        ("skipped", "no object can be made of this class", ITANIUM, 0.021),
        ("skipped", "nobody can look into a constructor that the compiler writes", ITANIUM, 0.22),
        ("skipped", "nothing can call a deleted function", MSVC, 0.0065),
        ("skipped", "nothing can call a deleted function", ITANIUM, 0.0027),
    ],
    "tables": [
        ("declined", "a class with a vector, by Clang for Windows before 8: its alignment depends on how the type is written", "-msvc clang [5-7][.]", 0.022),
        ("declined", "a covariant function in a virtual base that is reached in several ways", MICROSOFT, 0.0024),
        ("declined", "a thunk to a function in a base of a virtual base: Clang's passes a wrong `this`, and what cl leaves out of its own is not "
         "known", "-msvc clang", 0.0035),
        ("declined", "a virtual base that another base inherits privately", MICROSOFT, 0.011),
        ("declined", "a virtual base that another base inherits privately", ITANIUM, 0.0038),
        ("declined", "this thunk: cl can leave out a part of the way to a function in a base, and when it does is not known", MSVC, 0.047),
        ("may_leave", "Clang forgets the thunks behind a pure or deleted function", "-msvc clang", 0.0056),
        ("may_leave", "the compiler leaves out a table that nothing needs", MICROSOFT, 0.54),
        ("may_leave", "the compiler leaves out a table that nothing needs", ITANIUM, 0.99),
        ("skipped", "GCC cannot copy a class with an array without a size", GCC, 0.00013),
        ("skipped", "the compiler allows no class below an abstract one with an array without elements", MICROSOFT, 0.00088),
        ("skipped", "the compiler allows no class below an abstract one with an array without elements", " clang", 0.00013),
    ],
    "typeinfo": [
        ("declined", "a class with a vector, by Clang for Windows before 8: its alignment depends on how the type is written", "-msvc clang [5-7][.]", 0.0011),
        ("declined", "a new function in the table of a base that an empty one has moved", "-msvc clang", 0.000050),
        ("declined", "a thunk to a function in a base of a virtual base: Clang's passes a wrong `this`, and what cl leaves out of its own is not "
         "known", "-msvc clang", 0.00011),
        ("declined", "a virtual base that another base inherits privately", MICROSOFT, 0.0027),
        ("declined", "a virtual base that another base inherits privately", ITANIUM, 0.015),
        ("may_leave", "the compiler leaves out a table that nothing needs", MICROSOFT, 0.19),
        ("skipped", "GCC cannot copy a class with an array without a size", GCC, 0.00027),
        ("skipped", "the compiler allows no class below an abstract one with an array without elements", MICROSOFT, 0.000056),
        ("skipped", "the compiler allows no class below an abstract one with an array without elements", " clang", 0.00027),
    ],
    "casts": [
        ("declined", "a virtual base that another base inherits privately", MICROSOFT, 0.0017),
        ("declined", "a virtual base that another base inherits privately", ITANIUM, 0.0024),
        ("only_ran", "libstdc++ crashes in this cast in any program", "linux|windows-gnu", 0.00015),
        ("skipped", "a cast to a base does not look at the object", MICROSOFT, 0.14),
        ("skipped", "a cast to a base does not look at the object", "^x86_64-macos", 0.38),
        ("skipped", "a cast to a base does not look at the object", ITANIUM, 0.17),
        ("skipped", "a class that C++ cannot copy cannot be thrown or caught by value", MSVC, 0.028),
        ("skipped", "dynamic_cast needs a class with virtual functions", MICROSOFT, 0.014),
        ("skipped", "dynamic_cast needs a class with virtual functions", "^x86_64-macos", 0.027),
        ("skipped", "dynamic_cast needs a class with virtual functions", ITANIUM, 0.016),
    ],
    "names": [
        ("declined", "a deduced result with ABI tags: whether they are in this name depends on what the body does before its return; write the result "
         "type; for a function or variable a link_name helps, too", ITANIUM, 0.017),
        ("declined", "the ABI tags that this type implies, which GCC before 7 writes in some places and not in others", " gcc [56][.]", 0.065),
        ("declined", "the default convention written out: GCC names it or not depending on the rest of the file", GCC, 0.0096),
        ("skipped", "Clang ignores an instantiation that no other file could use", "(?<!-msvc) (apple)?clang", 0.13),
        ("skipped", "a reference to something of a type that only this file knows needs a definition", ITANIUM, 0.0079),
        ("skipped", "the name of an extern \"C\" function with __vectorcall has the size of its parameters", MICROSOFT, 0.0025),
    ],
    "special": [],
    "calls": [
        ("declined", "Clang cannot compile larger member pointers in sysv_abi functions with the Microsoft C++ ABI, or tears them apart", "-msvc "
         "clang", 0.0051),
        ("declined", "a base with only unnamed bit-fields, by Apple's Clang", " appleclang", 0.00054),
        ("declined", "a class with a vector, by Clang for Windows before 8: its alignment depends on how the type is written", "-msvc clang [5-7][.]", 0.015),
        ("declined", "after a nullptr_t, an _Atomic, a __float128 or a half empty class this compiler tears or misplaces a value that no longer fits the "
         "registers", "-msvc clang", 0.00023),
        ("declined", "after a nullptr_t, an _Atomic, a __float128 or a half empty class this compiler tears or misplaces a value that no longer fits the "
         "registers", "(?<!-msvc) (apple)?clang", 0.0051),
        ("declined", "passing a class with an array without elements by value: how it travels differs between compilers, and in GCC between C and "
         "C++", MICROSOFT, 0.0036),
        ("declined", "passing a class with an array without elements by value: how it travels differs between compilers, and in GCC between C and "
         "C++", ITANIUM, 0.0056),
        ("declined", "passing vectors other than those of 8 and 16 bytes", MICROSOFT, 0.0052),
        ("declined", "passing vectors other than those of 8 and 16 bytes", ITANIUM, 0.0098),
        ("declined", "this compiler aligns a homogeneous class for `...` in another way than its va_arg", " clang", 0.00016),
        ("declined", "this compiler aligns a homogeneous class of one element differently when it optimizes", " clang", 0.00064),
        ("declined", "this compiler copies the bytes of a homogeneous class, whatever its copy constructor", "-msvc clang", 0.0020),
        ("declined", "this compiler passes __float128 to an ms_abi function in a way of its own", " clang", 0.0025),
        ("declined", "this compiler passes __int128 to an ms_abi function in a way of its own", " clang", 0.0031),
        ("declined", "this compiler passes a class above 16 bytes in registers if its data are vectors in its bases", "-msvc clang", 0.00091),
        ("declined", "this compiler passes a class above 16 bytes in registers if its data are vectors in its bases", "(?<!-msvc) (apple)?clang", 0.0025),
        ("declined", "this compiler passes a class without data for `...` in a register, but va_arg does not skip it", GCC, 0.00057),
        ("declined", "this compiler passes a homogeneous class for `...` at 8 bytes, but va_arg looks for it at 16", "(?<!-msvc) (apple)?clang", 0.0013),
        ("declined", "this compiler passes an 8-byte vector for `...` by address but reads it as a value", ITANIUM, 0.00082),
        ("declined", "this compiler passes nothing for a class without data, but va_arg skips room for it", "-msvc clang", 0.00022),
        ("declined", "this compiler passes nothing for a class without data, but va_arg skips room for it", " clang", 0.00037),
        ("declined", "this compiler puts only half of a half empty class on the stack", "-msvc clang", 0.00022),
        ("declined", "this compiler puts only half of a half empty class on the stack", " clang", 0.00034),
        ("declined", "this compiler returns a long double from a sysv_abi function through a hidden slot on Windows", " clang", 0.0011),
        ("declined", "this compiler runs out of registers for a homogeneous class next to 8-byte vectors", "-msvc clang", 0.0024),
        ("declined", "this compiler splits or misplaces an __int128 for which two registers are not left", "-msvc clang", 0.00058),
        ("declined", "this compiler splits or misplaces an __int128 for which two registers are not left", "(?<!-msvc) (apple)?clang", 0.0055),
        ("declined", "this compiler widens the elements of an 8-byte integer vector for an ms_abi function", " clang", 0.0022),
        ("declined", "this compiler's callers and callees disagree about a vector as sixth argument next to a temporary with a destructor", MSVC, 0.00038),
        ("declined", "this compiler's va_start miscounts a named class without data in a register", GCC, 0.00037),
        ("declined", "this compiler's va_start miscounts a named class without data of this size", GCC, 0.0015),
        ("declined", "this compiler's va_start miscounts a named class without data when the registers are full", GCC, 0.00036),
        ("only_ran", "cl loses the result of a __vectorcall function", " msvc 19[.]30", 0.0002),
        ("skipped", "no program can make, pass and destroy a value of this class", "", 0.013),
    ],
    "llvm": [
        ("may_leave", "the copy that LLVM makes of a class for a call has many shapes", "-msvc clang", 0.14),
        ("may_leave", "the copy that LLVM makes of a class for a call has many shapes", "windows-gnu clang", 0.22),
        ("may_leave", "the copy that LLVM makes of a class for a call has many shapes", ITANIUM, 0.40),
        ("only_ran", "cl loses the result of a __vectorcall function", " msvc 19[.]30", 0.0001),
        ("skipped", "no program can make, pass and destroy a value of this class", "", 0.0065),
        ("skipped", "the calls check counts what the library has no plan for", "", 0.011),
    ],
    "lifetime": [
        ("skipped", "a delete through a base needs a virtual destructor there", "", 0.11),
    ],
}
# What Clang calls the targets here.
TRIPLES = {"x86_64-windows-msvc": "x86_64-pc-windows-msvc", "x86_64-windows-gnu": "x86_64-w64-mingw32",
           "x86_64-linux-gnu": "x86_64-linux-gnu", "aarch64-linux-gnu": "aarch64-linux-gnu",
           "x86_64-linux-musl": "x86_64-linux-musl", "aarch64-linux-musl": "aarch64-linux-musl",
           "x86_64-macos": "x86_64-apple-macos12", "aarch64-macos": "arm64-apple-macos12",
           "aarch64-windows-msvc": "aarch64-pc-windows-msvc", "x86_64-android": "x86_64-linux-android24",
           "aarch64-android": "aarch64-linux-android24", "aarch64-ios": "arm64-apple-ios15"}
OLDEST_LLVM = 15  # pointers without a type
# Facts that these compilers cannot show to be wrong, or not in this standard, and why. Another one has to. The pattern sees " C++14" at the end.
SILENT = {
    "args_extended_to_int": (GCC, "GCC extends small arguments but its callees never rely on it"),
    **dict.fromkeys(["win64_named_floats_twice", "win64_unnamed_floats_once"],
                    (" (msvc|clang|appleclang) ", "without it the plan only leaves out a copy")),
    "results_extended_to_int": ("^x86_64-macos appleclang ", "Clang extends char and short results for Intel Macs, but its callers never rely on it"),
    "sysv_int128_stays_whole": (GCC, "without it the library declines to answer, which MinGW has no case for"),
    **dict.fromkeys(["win64_int128_by_address", "win64_int_vectors_widened", "float128_is_memory", "va_arg_skips_empty",
                     "half_empty_floats_uncounted", "va_arg_misreads_half_empty"],
                    (" (gcc|clang|appleclang) ", "breaking it only makes the library decline; older Clangs show it")),
    "empty_results_ignored": (GCC, "nobody writes to the slot of a class without data; Clang shows it"),
    **dict.fromkeys(["empty_bases_with_fields", "empty_fields_stand_aside", "nearly_empty_by_parts", "overlapping_fields_end_at_bits",
                     "overlapping_fields_keep_padding", "overlapping_fields_span_virtual_bases", "pod_allows_overlapping_fields"],
                    (" gcc [5-8][.]", "it only matters with [[no_unique_address]], which GCC has from version 9 on")),
    "unwritten_copies_count_as_usable": (" gcc [5-7][.]", "it only matters where a class with only deleted copies goes by address, in GCC from version 8 on"),
    **dict.fromkeys(["const_class", "const_members_move_by_code", "unnamed_bitfields_need_initializer"],
                    (" gcc [56][.]", "GCC before 7 fails to compile the question for the classes that would show it")),
    "cookies_ignore_aligned_delete": (r" gcc .* C\+\+1[14]$", "a delete that takes the alignment came with C++17"),
}
# Facts that only programs without optimization show to be wrong with these compilers: --self-test builds them that way.
# The self-test runs in C++17 (self_test_standard()). What only later standards have shows there, and so does what only classes show that
# cl before 19.40 refuses before C++20 (docs/verification.md, C2580).
SELF_TEST_STANDARD = {"beaten_template_said": 20, "last_copy_decides_calls": 20, "implicit_equality_is_first": 20}
UNOPTIMIZED = {"vtt_not_compared": "", "lone_element_aligns_twice": "^aarch64-.* clang (18|19|20)[.]"}
# No fact of the library, but of the judge of programs that are only compiled: that a comparison which the optimizer cannot
# work out, or which leaves no answer, is never taken for one that holds. --self-test puts one of each into the program.
EVERY_ANSWER = """    extern volatile int lr_nobody_knows;
    lr_equal("open", 1, lr_nobody_knows);
#if 0
    lr_equal("lost", 1, 1);
#endif
"""
# What the parts of a check are added up in.
COUNTS = ["cases", "unsupported", "refused", "miscompiled", "undecided", "planned", "compared", "uncompared", "tolerated", "failed", "program_asks"]
LEFT_OUT = ["declined", "skipped", "may_leave", "uncompared", "miscompiled"]  # each by reason, in the checks that count
# What counts.txt has of the cases that are always made. `compiled`: what a row that is only compiled has to compare, where that is something else.
ALWAYS = ["planned", "declined", "skipped"]  # what asks_for_others() holds against the cases that are always made
DRAWN = ["calls", "llvm"]  # here the seed also draws how a case that is always made passes its values, so each seed has its own numbers
FIXED = ["planned", "declined", "skipped", "may_leave", "miscompiled", "may_write", "compiled"]
# Which checks an answer needs before the library may say it was confirmed, by the name question_name() has for it: those that
# look at what the compiler wrote, and those of which at least one has to run a program as well.
ANSWERS = {
    "built-in types": {"compiled": ["scalars"], "ran": ["scalars"]},
    "class layout": {"compiled": ["records"], "ran": ["records"]},
    "function calls": {"ran": ["calls"]},
    "constructors, destructors and arrays": {"ran": ["lifetime"]},
    "LLVM views": {"compiled": ["llvm"], "ran": ["llvm"]},
    "symbol names": {"compiled": ["names"]},
    "names of compiler-made symbols": {"compiled": ["special"]},
    "virtual tables": {"compiled": ["tables"], "ran": ["tables", "vtables"]},
    "calls of virtual functions": {"ran": ["tables", "vtables"]},
    "type info": {"compiled": ["typeinfo"], "ran": ["typeinfo", "casts"]},
    "pointers to members": {"compiled": ["member_constants"], "ran": ["member_pointers"]},
    "uses of pointers to members": {"ran": ["member_pointers"]},
}
COVERED = ROOT / "verify" / "covered.txt"
COUNTED = ROOT / "verify" / "counts.txt"
WINDOWS = os.name == "nt"
# How many cases at once. No more than ten: a compiler can take 1 GB for the thousands of classes of one program. On GitHub
# nobody else needs the processors.
CORES = os.cpu_count() or 4
JOBS = CORES if os.environ.get("CI") else min(10, max(2, CORES // 2))
# GB for one container, so that a compiler that wants everything is one failed row and not the end of the machine.
MEMORY = max(5, JOBS * 3 // 2)
# Programs that share the questions of a check with thousands of classes. In one GCC would take several times the memory, and
# emulated compilers, Intel Macs and Clang's optimizer more than the time below; the sum of the parts takes no longer.
# For llvm it is much shorter: what LLVM needs to print its code (-stop-after) grows with the square of the number of functions.
# 4684, 9368 and 18735 of them took Clang 20 18, 57 and 221 s, and Clang 15 19, 60 and 236 s (one processor, -O2), where an
# object file of the first two took 3 and 6 s. In parts it is 28 s for all.
PARTS = 8
IN_PARTS = ("records", "vtables", "casts", "llvm", "member_pointers")
TIMEOUT = 400  # seconds for one command; an emulated compiler is slow
FIRST = 30  # for the first question to a place, so that a WSL that hangs costs a run no more than that
GRACE = 30  # seconds more until a container that does not say so itself is given up


def output_of(command, timeout=TIMEOUT, **kw):
    try:
        done = subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=timeout,
                              errors="replace", **kw)
        return done.returncode, done.stdout + done.stderr
    except (OSError, subprocess.TimeoutExpired) as error:
        return -1, str(error)


def delete(files):
    """Windows holds a program that crashed for a moment longer. A file that stays is only mentioned: it decides no row, and a
    compiler that cannot write it again fails."""
    until = time.monotonic() + 5
    for file in files:
        while True:
            try:
                file.unlink(missing_ok=True)
                break
            except OSError as why:
                if time.monotonic() > until:
                    print(f"left behind: {why}", file=sys.stderr)
                    break
                time.sleep(0.1)


class Here:
    """A place where compilers and programs run: this system itself. The others differ in how a command gets there and in
    what a file in out/ is called there."""

    def execute(self, command, **kw):
        return output_of(command, **kw)

    def path(self, file):
        return str(file)

    def program(self, file):
        """Where a program is written, which need not be seen from here."""
        return self.path(file)

    def run(self, exe):
        return self.execute([self.program(exe)])


class Elsewhere(Here):
    """A Linux system with paths of its own. Programs stay inside it: writing a large one to out/ is slow from there."""

    def program(self, file):
        folder = zlib.crc32(str(pathlib.Path(file).resolve().parent).encode())  # other clones run the same case in the same WSL
        return f"/tmp/linkrule-{folder:08x}-{pathlib.Path(file).name}"

    def run(self, exe):
        return self.execute(["sh", "-c", '"$0"; code=$?; rm -f "$0"; exit $code', self.program(exe)])


class Wsl(Elsewhere):
    def __init__(self, distro):
        self.prefix = ["wsl.exe", "-d", distro, "-e"]

    def execute(self, command, **kw):
        return output_of([*self.prefix, *command], **kw)

    def path(self, file):
        file = pathlib.Path(file).resolve()
        return f"/mnt/{file.drive[0].lower()}{file.as_posix()[2:]}"


class Unreachable(Exception):
    """A command got no answer from its place. Never to be taken for a compiler that refuses something."""


class Container(Elsewhere):
    """One Docker container for the whole run. Its only process is a shell that reads commands from us, because starting
    a process with `docker exec` takes longer than most compilations. When we end, however that happens, the shell reads
    the end of its input, and the container stops and is removed. If it ends before, or its connection stops answering,
    the rows that wait for it fail, and the next command starts a new one."""

    names = itertools.count(1)

    def __init__(self, image, arch):
        self.image, self.arch = image, arch
        self.lock, self.count, self.docker = threading.Lock(), 0, None
        with self.lock:
            self.start()

    def start(self):
        user = [] if WINDOWS else ["--user", f"{os.getuid()}:{os.getgid()}"]
        self.name = f"linkrule-{os.getpid()}-{next(self.names)}"
        self.docker = subprocess.Popen(
            ["docker", "run", "--rm", "--interactive", "--pull", "never", "--platform", f"linux/{self.arch}", "--network", "none",
             "--memory", f"{MEMORY}g", "--memory-swap", f"{MEMORY}g", "--name", self.name,
             "--label", "linkrule-verify", "--volume", f"{OUT}:/out", "--workdir", "/tmp", *user, self.image, "sh"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
        self.docker.stdin.reconfigure(newline="\n")  # on Windows the shell would take the rest of a \r\n for a command
        # Writing has a lock of its own: it can block when nobody reads, and giving up must still be possible then.
        self.waiting, self.writing = {}, threading.Lock()
        threading.Thread(target=self.listen, args=(self.docker, self.waiting), daemon=True).start()

    def listen(self, docker, waiting):
        """Reads everything the shell and docker say: with a full pipe that nobody reads, docker would stop without a word."""
        said = ""
        for line in docker.stdout:
            if done := re.fullmatch(r"(\d+) (\d+)", line.strip()):
                if answer := waiting.pop(int(done[1]), None):
                    answer.set_result(int(done[2]))
            else:
                said = (said + line)[-300:]
        self.lose(docker, waiting, "the container ended: " + said.strip())

    def lose(self, docker, waiting, why):
        """Everything that waits for this container fails. Whether it was still the one in use."""
        with self.lock:
            used = self.docker is docker
            if used:
                self.docker = None
            while waiting:
                waiting.popitem()[1].set_exception(Unreachable(why))
        return used

    def execute(self, command, **kw):
        answer = concurrent.futures.Future()
        with self.lock:
            if not self.docker:
                self.start()
            self.count += 1
            docker, name, waiting, writing, number = self.docker, self.name, self.waiting, self.writing, self.count
            waiting[number] = answer
        log = f".docker-{name}-{number}"
        with writing, contextlib.suppress(OSError):  # then listen() is about to find out, too
            docker.stdin.write(f"{{ timeout {TIMEOUT} {shlex.join(command)} </dev/null >/out/{log} 2>&1; echo {number} $?; }} &\n")
        limit = TIMEOUT + GRACE
        try:
            code = answer.result(limit)
        except concurrent.futures.TimeoutError:
            if self.lose(docker, waiting, f"no answer from the container after {limit} s: the connection to Docker may be broken"):
                self.remove(docker, name)
            code = answer.result()
        text = (OUT / log).read_text(errors="replace")
        delete([OUT / log])
        return code, text

    def path(self, file):
        return "/out/" + pathlib.Path(file).resolve().relative_to(OUT).as_posix()

    @staticmethod
    def remove(docker, name):
        docker.kill()
        output_of(["docker", "rm", "--force", name], timeout=GRACE)

    def close(self):
        with self.lock:
            docker, name, self.docker = self.docker, self.name, None
        if not docker:
            return
        with contextlib.suppress(OSError):
            docker.stdin.close()
        try:
            docker.wait(GRACE)
        except subprocess.TimeoutExpired:
            self.remove(docker, name)


class Toolchain:
    """One real compiler for one target, and the place where it and its programs run."""

    def __init__(self, name, target, compiler, version, stds, command, place, env=None, object_only=False, driver=()):
        self.driver = driver  # of a GCC or Clang
        self.name, self.target, self.compiler, self.version = name, target, compiler, version
        self.stds, self.command, self.place, self.env, self.object_only = stds, command, place, env, object_only

    def __str__(self):
        """What the patterns in CHECKS, LIMITS, SILENT and UNOPTIMIZED are for."""
        return f"{self.target} {self.compiler} {self.version}"

    def compile(self, src, out, std, kind="program", flags=()):
        """To a program, to an "object" file, or to the assembly that shows what the optimizer made of the comparisons
        ("static"); cl also has "assembly" files to turn into objects. Only a program is not always written to `out` itself."""
        env = self.env and {**self.env, "PATH": self.env.get("PATH", self.env.get("Path", "")) + os.pathsep + os.environ["PATH"]}
        out = self.place.program(out) if kind == "program" else self.place.path(out)
        command = [*self.command(self.place.path(src), out, std, kind), *flags]
        for again in range(3):
            done = self.place.execute(command, env=env, cwd=OUT)
            # Clang 10 to 12 crash at random on the largest programs, and take the same file the next time.
            if not (done[0] and self.compiler == "clang" and re.search("failed with exit code 139|failed due to signal", done[1])):
                break
            print(f"{self.name} crashed on {pathlib.Path(src).name}, try {again + 1} of 3", file=sys.stderr)
        return done

    def compile_ir(self, src, out, optimize, places=False):
        """A file in LLVM IR to an object, or with `places` to LLVM's own code before it has registers. By this compiler itself
        if it can, else by the Clang of this system. Also says with which LLVM."""
        place, driver, version = self.place, self.driver, self.version
        if self.compiler not in ("clang", "appleclang") or int(version.split(".")[0]) < OLDEST_LLVM:
            place, driver, version = Here(), ["clang++", f"--target={TRIPLES[self.target]}"], host_clang()
            if not version or int(version.split(".")[0]) < OLDEST_LLVM:
                return -1, f"no Clang {OLDEST_LLVM} or later on this system for LLVM IR", ""
        command = [*driver, *instructions(self.target), "-Wno-override-module", "-O2" if optimize else "-O0",
                   *([] if "windows" in self.target else ["-fPIC"]),
                   *(["-S", "-mllvm", "-stop-after=finalize-isel"] if places else ["-c"])]
        if self.target.startswith("x86_64-linux") and not places:
            # Or it writes R_X86_64_REX_GOTPCRELX for a global variable, which the linker beside GCC 5 and 6 does not know.
            command.append("-Wa,-mrelax-relocations=no")
        return *place.execute([*command, place.path(src), "-o", place.path(out)], cwd=OUT), version

    def run(self, exe):
        return self.place.run(exe)


@functools.lru_cache(None)
def host_clang():
    return gnu_version(["clang++"], Here())


def instructions(target):
    """Named, because distributions build their compilers with other defaults, and AVX changes the code of a call."""
    return ["-march=x86-64"] if target.startswith("x86_64") else []


def gnu_compile(target, driver, *extra):
    kinds = {"program": ["-w", *extra], "object": ["-w", "-c"],
             "strict": ["-Wall", "-Wextra", "-Wconversion", "-Wold-style-cast", "-Wshadow", "-Werror", "-c"],
             "tables": ["-w", "-S", "-DLR_STATIC"],
             # Without the limit a constructor with several callers is called, and then what it writes is not known.
             "static": ["-Wno-everything", "-DLR_STATIC", "-O2", "-mllvm", "-inline-threshold=100000", "-fno-exceptions", "-S"]}
    return lambda src, out, std, kind: [*driver, *instructions(target), f"-std=gnu++{'2b' if std == 23 else std}", *kinds[kind], src, "-o", out]


def cl_compile(cl, *flags):  # behind the standard, which sets /permissive- itself from C++20 on
    # cl has no switch below C++14: that mode is what C++11 code gets built with.
    def command(src, out, std, kind):
        if kind == "assembly":
            return [cl.replace("cl.exe", "ml64.exe"), "/nologo", "/c", f"/Fo{out}", src]
        kinds = {"object": ["/c", f"/Fo{out}"], "tables": ["/c", "/FA", f"/Fa{out}", f"/Fo{out}.obj"],
                 "program": [f"/Fe{out}", f"/Fo{out}.obj"]}
        if kind == "strict":
            return [cl, "/nologo", "/W4", "/WX", "/permissive-", "/bigobj", f"/std:c++{max(std, 14)}" if std != 23 else "/std:c++latest", src, "/c", f"/Fo{out}"]
        return [cl, "/nologo", "/w", "/EHsc", "/bigobj", "/std:c++latest" if std == 23 else f"/std:c++{max(std, 14)}", *flags, src, *kinds[kind]]
    return command


def msvc_toolchains():
    """Every installed MSVC for x64: (cl.exe, version, environment)."""
    installs = {}
    for root in glob.glob(r"C:\Program Files*\Microsoft Visual Studio\*\*\VC"):
        vcvars = os.path.join(root, "Auxiliary", "Build", "vcvarsall.bat")
        for tools in glob.glob(os.path.join(root, "Tools", "MSVC", "*")):
            cl = os.path.join(tools, "bin", "Hostx64", "x64", "cl.exe")
            if os.path.exists(cl) and os.path.exists(vcvars):
                installs.setdefault(".".join(os.path.basename(tools).split(".")[:2]), (cl, vcvars))

    # vcvarsall takes up to a minute, so what it sets is kept in out/ until that installation changes. Only the variables
    # the compiler reads are kept, not the user's whole environment.
    kept_in = OUT / "msvc.json"
    try:
        kept = json.loads(kept_in.read_text())
    except (OSError, ValueError):
        kept = {}

    def load(item):
        toolset, (cl, vcvars) = item
        key = f"{cl}|{os.path.getmtime(cl)}|{os.path.getmtime(vcvars)}"
        if key not in kept:
            code, text = output_of(f'"{vcvars}" x64 -vcvars_ver={toolset} >nul && set', shell=True)
            env = dict(line.split("=", 1) for line in text.splitlines() if "=" in line)
            if code == 0 and "INCLUDE" in env:
                kept[key] = {name.upper(): value for name, value in env.items()
                             if name.upper() in ("INCLUDE", "LIB", "LIBPATH", "PATH")}
        major, minor = toolset.split(".")
        # Toolset 14.44 is _MSC_VER 19.44. An install that cannot set itself up is reported, not skipped quietly.
        env = {name: value for name, value in os.environ.items() if name.upper() not in kept[key]} | kept[key] \
            if key in kept else None
        return (cl, f"{int(major) + 5}.{minor}", env)

    with concurrent.futures.ThreadPoolExecutor() as pool:
        loaded = list(pool.map(load, sorted(installs.items())))
    if kept:
        kept_in.write_text(json.dumps(kept))
    return loaded


def gnu_version(driver, place, processor=None):
    """What the compiler says about itself: `clang -dumpversion` was 4.2.1 for years. None when it does not start, or
    compiles for another processor than expected. A container has more time: Docker has answered by then, and it can be emulated."""
    code, text = place.execute([*driver, "-dM", "-E", "-x", "c++", "-"], timeout=FIRST)
    if code == -1 and "timed out" in text:
        raise Unreachable(f"no answer in {FIRST} s")
    macros = dict(re.findall(r"^#define (\w+) (\w+)", text, re.M))
    if code != 0 or (processor and f"__{processor}__" not in macros):
        return None
    names = ("__clang_major__", "__clang_minor__") if "__clang__" in macros else ("__GNUC__", "__GNUC_MINOR__")
    return ".".join(macros[n] for n in names)


def find_nm():
    """llvm-nm reads the objects of every system; the system's own nm reads those of the system."""
    versioned = sorted(glob.glob("/usr/lib/llvm-*/bin/llvm-nm") + glob.glob("/usr/bin/llvm-nm-*"))
    return shutil.which("llvm-nm") or (versioned[-1] if versioned else None) or shutil.which("nm")


NM = find_nm()


def tell_written(allowed, found):
    """The names in `allowed`, and changes it to how many of each kind the compiler has written."""
    names = set(itertools.chain(*allowed.values()))
    for what in allowed:
        allowed[what] = sum(name in found for name in set(allowed[what]))
    return names


def judge_object(obj, symbols, others, allowed):
    """What is wrong with the symbols an object file defines, as lines; none when they are exactly `symbols`, with or without
    those in `allowed`, which has lists of names by what they are. How many of `symbols` are there, and how many not."""
    if not NM:
        return ["cannot read object files: no llvm-nm or nm"], 0, 0
    # -a: llvm-nm takes the static functions of MinGW GCC 15 for sections and leaves them out otherwise.
    code, text = output_of([NM, "-a", "-P", obj])
    if code != 0:
        return [f"{NM}: {text.strip()[:300]}"], 0, 0
    found = collections.Counter()
    for line in text.splitlines():
        name, kind = (line.split() + ["", ""])[:2]
        # U and w are only used here; a, n and N hold no code or data, and what has no name is a section. Names no C++ compiler gives to a declaration:
        # sections, marks of the assembler, calls at start-up and first values (.text, @feat.00, $LN3, ltmp0, _volmd, x$initializer$, x$tlv$init).
        if line.startswith(" ") or kind in "UwanN" or re.match(r"[.@$]|ltmp\d+$|GCC_except_table|_volmd$|.*\$(initializer\$|tlv\$init$)|DW\.ref\.", name) or name.startswith(tuple(others)):
            continue
        found[name] += 1
    expected = collections.Counter(symbols)
    compared = sum((expected & found).values())
    allowed = tell_written(allowed, found)
    missing = sorted((expected - found).elements())
    extra = sorted(n for n in (found - expected).elements() if n not in allowed)
    if not missing and not extra:
        return [], compared, 0
    # Two names of one declaration contain the same generated names, such as f1148.
    of_same = collections.defaultdict(list)
    for n in extra:
        of_same[frozenset(re.findall(r"[a-zA-Z]\d{3,}", n))].append(n)
    pairs, alone = [], []
    for n in missing:
        same = of_same[frozenset(re.findall(r"[a-zA-Z]\d{3,}", n))]
        if same:
            pairs.append([f"  the library says  {n}", f"  the compiler says {same.pop(0)}"])
        else:
            alone.append(f"  only the library  {n}")
    others = [f"  only the compiler {n}" for left in of_same.values() for n in left]
    # The start of it is all that a report shows, so it has some of each.
    lines = sum(pairs[:3], []) + alone[:2] + others[:2] + sum(pairs[3:], []) + alone[2:] + others[2:]
    return [f"MISMATCH {len(missing)} missing, {len(extra)} extra of {len(symbols)}", *lines], compared, len(missing)


# x86-64 registers that are no numbers, by their hardware number, without the letters around them that tell the size.
NAMED_REGISTERS = {"a": 0, "c": 1, "d": 2, "b": 3, "sp": 4, "bp": 5, "si": 6, "di": 7}


def place_named(register):
    """("int", 7) for rdi, edi and dil, ("float", 3) for xmm3, d3 and q3."""
    if number := re.fullmatch(r"([a-z]+?)(\d+)([dwb]?)", register):
        return "int" if number[1] in ("x", "w", "r") else "x87" if number[1] == "fp" else "float", int(number[2])
    named = re.fullmatch(r"[er]?([abcd])[xl]|[er]?(sp|bp|si|di)l?", register)
    return ("int", NAMED_REGISTERS[named[1] or named[2]]) if named else (register, 0)


def judge_places(code, expected):
    """What is wrong with the places where LLVM's functions find what they get and leave what they give, how many bytes were compared,
    how many places could not be found, which fails a row as well, and how many bytes are elsewhere. Every value they get is stored at an offset of its own in a variable, and every one they give is loaded from one:
    from there back, or on, to a register or to the stack at the call. Nothing may convert it on the way."""
    wanted = collections.defaultdict(list)
    for line in expected.splitlines():
        name, way, variable, offset, kind, number, size = line.split()
        wanted[name].append((way, (variable, int(offset)), (kind, int(number)), int(size)))
    variable_at = r" \((?:\w+ )*{} \([^()]+\) {} (?:@(\w+)|`[^`]*@(\w+), (?:i64 0, )?i64 (\d+)\)`)(?: \+ (\d+))?"
    stored_to, loaded_from = (re.compile(variable_at.format(*words)) for words in [("store", "into"), ("load", "from")])
    # `MOV32mr %sp, 1, $noreg, offset, $noreg, %value` or `STRXui %value, %sp, offset`
    on_stack = re.compile(r"(?:\w+ (%\d+|\$rsp), 1, \$noreg, (\d+), \$noreg, |ST(U?R)\w+ (?:killed )?%\S+ (?:killed )?(%\d+), (\d+) ).*store \((?:<(\d+) x )?[sp](\d+)>?\)")
    wrong, compared, failed, unknown = [], 0, 0, collections.Counter()
    for function in code.split("\nname: ")[1:]:
        name = function.split("\n", 1)[0].strip().strip("'\"").replace("\\01", "").replace("\\x01", "").replace("\x01", "")
        if name not in wanted:
            continue
        stack = dict(re.findall(r"- \{ id: (\d+), type: \w+, offset: (-?\d+)", function.split("fixedStack:")[1].split("\nstack:")[0]))
        comes_from, got, given, stack_pointers = {}, {}, {}, {"$rsp"}

        def sources(text):
            """The places and variables that an instruction's operands come from, and "converted" behind a conversion."""
            converted = {"converted"} if re.search(r"\b[A-Z]*CVT", text) else set()
            if loaded := loaded_from.search(text):
                return {(loaded[1] or loaded[2], int(loaded[3] or 0) + int(loaded[4] or 0))} | converted
            places = {("stack", int(stack[n]) + int(more or 0)) for n, more in re.findall(r"%fixed-stack\.(\d+)(?: \+ (\d+))?", text.split(" :: ")[-1])}
            for register in re.findall(r"%(\d+)", text.split(" :: ")[0]):
                places |= comes_from.get(register, set())
            return places and places | converted

        for line in function.split("\nbody:")[1].splitlines():
            line = line.strip()
            if copied := re.fullmatch(r"%(\d+):\S+ = COPY (?:killed )?\$(\w+)", line):
                if copied[2] in ("sp", "rsp"):
                    stack_pointers.add("%" + copied[1])
                else:
                    comes_from[copied[1]] = {place_named(copied[2])}
            elif passed := re.match(r"\$(\w+) = (.*)", line):
                kind, number = place_named(passed[1])
                given[kind, number, 16] = sources(passed[2])
            elif defined := re.match(r"(?:early-clobber |dead |renamable )*%(\d+):\S+ = (.*)", line):
                comes_from[defined[1]] = sources(defined[2])
            elif stored := stored_to.search(line):
                got[stored[1] or stored[2], int(stored[3] or 0) + int(stored[4] or 0)] = sources(line)
            elif (stored := on_stack.match(line)) and (stored[1] or stored[4]) in stack_pointers:
                size = int(stored[6] or 1) * (int(stored[7]) or 64) // 8  # p0 is a pointer. AArch64 counts in it, except in STUR
                given["stack", int(stored[2] or stored[5]) * (size if stored[3] == "R" else 1), size] = sources(line)
            elif returned := re.match(r"RET \d+((?:, (?:killed )?%\d+)+)", line):  # x87
                for i, register in enumerate(re.findall(r"%\d+", returned[1])):
                    given["x87", i, 10] = sources(register)
        for way, variable, place, bytes_there in wanted.pop(name):
            if way == "gets":
                found, right = got.get(variable), {place}
            else:  # an integer can be put together from smaller loads, and one store can be about several pieces
                kind, number = place
                at, found = next(((start, from_) for (k, start, size), from_ in given.items()
                                  if k == kind and (start == number or k == "stack" and start < number < start + size)), (0, None))
                right = {(variable[0], variable[1] - (number - at))}
                loads = sorted(f for f in found or () if f != "converted")
                if loads and all(v == loads[0][0] and o - loads[0][1] < 16 for v, o in loads):
                    found = {loads[0]} | (found & {"converted"})
            if not found:
                unknown[f"{way} {variable[0]}, {place[0]}"] += 1
                continue
            compared += bytes_there
            if way == "gives" and found == got.get(variable):  # the address of the result, straight from where it came in
                continue
            if found != right:
                failed += bytes_there
                other = ", ".join(sorted(f if isinstance(f, str) else f"{f[0]} {f[1]}" for f in found))
                wrong.append(f"MISMATCH {name} {way} {variable[0]} + {variable[1]}: the library says {place[0]} {place[1]}, LLVM has {other}")
    unknown.update({"functions that LLVM's code does not have": sum(map(len, wanted.values()))} if wanted else {})
    return wrong + [f"UNDECIDED {many} like {kind}" for kind, many in unknown.most_common()], compared, sum(unknown.values()), failed


COMPARISON = re.compile(r'    (LR_BY_ADDRESS|lr_equal|lr_pointer_at|lr_same_traits|LR_BITS)\("')


def judge_comparisons(lines, made):
    """Whether Clang's optimizer agrees with every comparison in the lines of a program, by the answers in its assembly: what is
    wrong, how many were compared, how many could not be because there is no object of the class, how many it could not work out,
    and how many are wrong.
    A comparison without an answer is a mistake of the check, so that nothing can count as compared because nobody looked."""
    answers = collections.defaultdict(set)
    for line, answer in re.findall(r"LR_ANSWER [$#]?(\d+) (\S+) [.]", made):
        is_table = "lr_pointer_at(" in lines[int(line) - 1] and re.match(r'"?([?][?]_[78]|_?_ZTV)', answer.lstrip("$#"))
        answers[int(line)].add("1" if is_table else answer.lstrip("$#"))
    if made.count("LR_ANSWER") != sum(map(len, re.findall(r"LR_ANSWER [$#]?\d+ \S+ ([.])", made))):
        return ["LOST: an answer that cannot be read"], 0, 0, 0, 0
    # Where the first argument comes in, when a class goes by its address: see LR_BY_ADDRESS in records.cpp.
    travels = re.findall(r"LR_BY_ADDRESS [$#]?(\d+) [$#]?(\d+) %?(\w+) [.]", made)
    if made.count("LR_BY_ADDRESS") != len(travels) or len(travels) != sum(line.startswith("    LR_BY_ADDRESS(") for line in lines):
        return ["LOST: how a class travels"], 0, 0, 0, 0
    for line, library, register in travels:
        answers[int(line)].add(str(int(int(library) == (register in ("rdi", "rcx", "x0")))))
    wanted, block, not_built, wrongly = set(), 0, 0, []
    for n, line in enumerate(lines, 1):
        if line.startswith("    if ("):
            block = n
        elif line.startswith("    } else LR_NOT_BUILT("):
            if answer := answers.pop(n, None):  # no object of this class, so nothing in the block has an answer
                not_built += len(wanted & set(range(block, n)))
                wanted -= set(range(block, n))
                if answer != {"2"}:
                    wrongly.append(f"MISMATCH the library says that an object can be made: {line.strip()}")
        elif COMPARISON.match(line):
            wanted.add(n)
    text = [f"LOST: no answer, or one that nobody asked for: {lines[n - 1].strip()}" for n in sorted(wanted ^ answers.keys())]
    text += ["MISMATCH " + lines[n - 1].strip() for n in sorted(answers) if answers[n] == {"0"}]
    unknown = [n for n in sorted(answers) if answers[n] not in ({"0"}, {"1"})]
    kinds = collections.Counter(re.sub(r"\bR\d+|\bf\d+|\d+", "#", lines[n - 1].strip())[:60] for n in unknown)
    text += wrongly + [f"UNDECIDED {many} like {kind}" for kind, many in kinds.most_common()]
    return text, len(wanted & answers.keys()) - len(unknown), not_built, len(unknown), sum(answer == {"0"} for answer in answers.values())


def read_tables(text):
    """The tables of a compiler's assembly: {symbol: {offset: number or symbol+offset}}, and the names that stand for a place
    in one, as {name: (symbol, offset)}. In a table, "linking" says whether other files share it."""
    tables, names, here, at = {}, {}, None, 0
    shared, section = set(), None
    sizes = {".quad": 8, ".xword": 8, ".8byte": 8, ".long": 4, ".word": 4, ".4byte": 4, "DQ": 8, "DD": 4}
    for line in text.splitlines():
        # Names with quotes hold ? and @. A comment starts with a sign that is in no name without them.
        words = re.findall(r'"[^"]*"(?:[+]\d+|:)?|[^\s"#;,]+|[#;]', re.split(r"\s//", line)[0])
        words = [w.replace('"', "") for w in words[:words.index("#") if "#" in words else None]]
        words = [w for w in words[:words.index(";") if ";" in words else None] if w not in ("@IMGREL", "imagerel")]
        if not words:
            continue
        if words[0] in (".weak", ".weak_definition", ".weak_def_can_be_hidden", "PUBLIC"):
            shared.add(words[1])
        elif words[0] == ".section" and "discard" in words:  # COFF, by Clang; GCC says .linkonce on the next line
            shared.add(words[-1])
        elif words[0] == ".section":
            section = words[1].partition("$")[2]
        elif words[0] == ".linkonce" and section:
            shared.add(section)
        if words[0] in (".set", ".equ") or (len(words) > 2 and words[1] == "="):
            symbol, _, offset = words[2].partition("+")
            names[words[0] if words[1] == "=" else words[1]] = (symbol, int(offset or 0))
            continue
        if words[0].endswith(":") and len(words) == 1:
            name = words[0][:-1]
            here, at = tables.setdefault(name, {}), 0
            continue
        if len(words) > 2 and words[1] in ("DQ", "DD"):  # cl; the name of a vtable is that of its first function
            here, at = tables.setdefault(words[0], {}), -8 if words[0].startswith("??_7") else 0
            words = words[1:]
        size = sizes.get(words[0])
        if words[0] in (".zero", ".space", ".skip") and here is not None:
            step = 4 if re.match(r"\?\?_(8|R[1-4])|_?lr_mp", name) else 8
            for _ in range(int(words[1]) // step):
                here[at], at = "0", at + step
            at += int(words[1]) % step
        elif words[0] in (".asciz", ".string", ".ascii", "DB") and here is not None:  # the last thing in a table
            piece = words[1].strip("'")
            # A long one has several lines. The zero that ends it is a 00H of cl, which may have a line of its own, or a \0 of MinGW.
            alone = words[1] == "00H"
            ends = words[0] in (".asciz", ".string") or alone or len(words) > 2 or piece.endswith("\\0")
            here[at] = here.get(at, "=") + ("" if alone else piece.removesuffix("\\0"))
            if ends:
                here = None
        elif size and here is not None:
            for value in words[1:]:
                value = value.removeprefix("FLAT:")
                if re.fullmatch(r"[0-9a-fA-F]+H", value):  # -8 is 0fffffff8H
                    half = 2 ** (size * 8 - 1)
                    value = str((int(value[:-1], 16) + half) % (2 * half) - half)
                if size == 4 and value.isdigit() and int(value) >= 2**31:
                    value = str(int(value) - 2**32)
                here[at], at = value, at + size
        elif words[0] not in ("ORG",):
            here = None
    for symbol, table in tables.items():
        table["linking"] = "shared" if symbol in shared else "internal"
    return tables, names


def stored_at_start(text):
    """{"symbol offset"} for each word of a variable that GCC leaves empty and stores when the program starts, by the
    stores in the function that does it, which .init_array has to name."""
    start = re.search(r"^_Z41__static_initialization_and_destruction_0ii:\n(.*?)^\s*[.]size\s", text, re.M | re.S)
    if not start or not re.search(r"[.]init_array\b.*\n(\s*[.]align.*\n)?\s*[.](xword|quad)\s+_GLOBAL__sub_I_", text):
        return set()
    arm64 = re.findall(r"\badd\s+(x\d+), \1, :lo12:(\w+)\n\s*str\s+x\d+, \[\1(?:, (\d+))?\]", start[1])
    x64 = re.findall(r"\bmovq\s+[%$]\w+, (?:(\d+)\+)?(\w+)\(%rip\)", start[1])
    return {f"{symbol} {offset or 0}" for symbol, offset in [(s, o) for _, s, o in arm64] + [(s, o) for o, s in x64]}


def judge_tables(text, expected, unused, others, allowed):
    """What is wrong with the tables in a compiler's assembly, as lines; how many entries were compared; how many were not, by
    reason: the compiler left out a table in `unused`, or the check says "unknown:" and why; how many differ in bits that may: 5~4 is 5
    where nothing depends on the 4; and how many are wrong. "?f@A@@*" is a thunk of which only this start is known. That is looked at, but
    the entry counts as declined, so it is in none of these numbers."""
    found, names = read_tables(text)
    wanted = collections.defaultdict(dict)
    for line in expected:
        table, offset, value = line.split()
        wanted[table][offset if offset == "linking" else int(offset)] = value
    # A complete destructor may stand for the base one, and the other way round, where nothing tells them apart.
    alike = lambda value: re.sub(r"D2(?=E)", "D1", value)
    lines, seen, compared, uncompared, tolerated, failed = [], set(), 0, collections.Counter(), 0, 0
    for table, entries in wanted.items():
        symbol, shift = names.get(table, (table, 0))
        seen.add(symbol)
        unknown = collections.Counter(value.partition(":")[2].replace("_", " ") for value in entries.values() if value.startswith("unknown:"))
        partly = sum(value.endswith("*") for value in entries.values())
        if symbol not in found:
            if table in unused:
                uncompared["the compiler leaves out a table that nothing needs"] += len(entries) - partly
            else:
                lines.append(f"MISMATCH {table}: the compiler has no such table")
            continue
        compared += len(entries) - sum(unknown.values()) - partly
        uncompared += unknown
        has = {at - shift: value for at, value in found[symbol].items() if at != "linking"}
        if "linking" in entries:
            has["linking"] = found[symbol]["linking"]
        if re.match("_?lr_mp", table):  # zeros are read as numbers of 4 bytes there: half of one of 8, or padding. A static_assert has the size
            has = {at: value for at, value in has.items() if at in entries or value != "0"}
        if table.startswith("??_R2"):  # how many there are is said elsewhere; compilers leave room or a zero behind them
            has = {at: value for at, value in has.items() if at in entries}
        for at, value in entries.items():
            value, _, free = value.partition("~")
            if free and at in has and (int(value) ^ int(has[at])) | int(free) == int(free):
                tolerated += value != has[at]
                has[at] = entries[at]
        for at, value in entries.items():
            if value.endswith("*") and has.get(at, "").startswith(value[:-1]) and has[at][len(value) - 1:][:1] in ("$", "W", "G", "O"):  # a thunk, public, private or protected
                has[at] = value
        wrong = [at for at in sorted({*entries, *has}, key=str) if not entries.get(at, "").startswith("unknown:") and alike(entries.get(at, "none")) != alike(has.get(at, "none"))]
        failed += sum(not entries.get(at, "*").endswith("*") for at in wrong)
        if wrong:
            lines += [f"MISMATCH {table}: {len(wrong)} entries",
                      *(f"  at {at}: the library says {entries.get(at)}, the compiler {has.get(at)}" for at in wrong[:4])]
    allowed = tell_written(allowed, {*found, *names})
    for table in [*found, *names]:
        if re.match(others, table) and not re.search(r"^[^R]*(_R[0-4][^R]*)?LrUseR\d", table) and table not in wanted and table not in seen and table not in allowed:
            lines.append(f"MISMATCH {table}: only the compiler has this table")
    return lines, compared, dict(uncompared), tolerated, failed


def standards(compiler, version):
    """The standards a compiler has, not counting those whose support had only begun."""
    if "/" in version:  # those where cl has the other setting of /permissive by itself
        return [14, 17] if version.endswith("/permissive-") else [20]
    if compiler == "msvc":  # which has no switch below C++14
        return [14, 17, 20] + [23] * (version >= "19.43")
    major = int(version.split(".")[0])
    first = {17: 7, 20: 10, 23: 11} if compiler == "gcc" else {17: 5, 20: 10, 23: 13}
    return [11, 14] + [std for std, since in first.items() if major >= since]


def containers(only, every):
    """(name, target, compiler, driver, a running container, or None and why not) for each image that is wanted."""
    wanted = []
    for tag, digests in IMAGES.items():
        compiler, number = tag.split("/")[-1].split(":")
        musl = compiler == "alpine-gxx"  # Alpine's own image has no compiler, and a container cannot download one
        compiler = "gcc" if musl else compiler
        for arch, digest in digests.items():
            name = f"docker-linux-{'x64' if arch == 'amd64' else arch}-{compiler}-{number}{'-musl' if musl else ''}"
            if any(only in n for n in (name, f"{name}-for-windows", f"{name}-for-mingw")) and (every or (tag, arch) in FEW_IMAGES):
                wanted.append((name, arch, "musl" if musl else "gnu", compiler, f"{tag.split(':')[0]}@{digest}"))
    if not wanted:
        return []
    code, text = output_of(["docker", "version"], timeout=10)  # one that hangs would never say so
    running, silent = code == 0, code == -1 and "timed out" in text
    if silent and every:  # these versions were asked for: a run without them must not look like a whole one
        raise SystemExit("Docker does not answer, and --all-versions needs it")

    def start(item):
        name, arch, libc, compiler, image = item
        target = {"amd64": "x86_64", "arm64": "aarch64"}[arch] + f"-linux-{libc}"
        place, why = None, "Docker does not answer" if silent else "Docker is not running"
        if running:
            here = output_of(["docker", "image", "inspect", image])[0] == 0
            if not here and every:
                print(f"downloading {name}", file=sys.stderr, flush=True)
                code, text = output_of(["docker", "pull", "--quiet", "--platform", f"linux/{arch}", image], timeout=3600)
                here, why = code == 0, "the download failed: " + text.strip()[:200]
            elif not here:
                why = "not downloaded, --all-versions does"
            place = Container(image, arch) if here else None
        return name, target, compiler, "g++" if compiler == "gcc" else "clang++", place, why

    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        return list(pool.map(start, wanted))


def find_mingw():
    """Makes the first g++ that compiles for x64 the first in this process's PATH, from where it also needs its own DLLs. A 32-bit one is
    often before it, or it is only in CLion. The answer is what Clang must be told to use that one, too."""
    if gnu_version(["g++"], Here(), "x86_64"):
        return []
    path = os.environ["PATH"]
    clion = glob.glob(os.path.join(os.environ.get("ProgramFiles", ""), "JetBrains", "CLion*", "bin", "mingw", "bin"))
    for folder in [*path.split(os.pathsep), *sorted(clion, reverse=True)]:
        if folder and os.path.isfile(os.path.join(folder, "g++.exe")):
            os.environ["PATH"] = folder + os.pathsep + path
            if gnu_version(["g++"], Here(), "x86_64"):
                print(f"MinGW for x64: {folder}", file=sys.stderr)
                return [f"--sysroot={os.path.dirname(folder)}"]
    os.environ["PATH"] = path
    return []


def discover(only="", every=False):
    """The toolchains found, and the names of those missing. `only` and `every` limit what is started in Docker."""
    found, missing, asked = [], [], []
    here = Here()

    # Each answers with a toolchain or the name of one that is missing. Asked all at once: starting them takes a while.
    pool = concurrent.futures.ThreadPoolExecutor(8)

    def ask(name, target, compiler, driver, extra=(), place=here, env=None, object_only=False, numbered=True, tried=False):
        if compiler == "gcc":  # else GCC also defines the names that older versions gave, as aliases
            driver = [*driver, "-fabi-compat-version=0"]
        try:
            version = gnu_version(driver, place, target.split("-")[0])
        except Unreachable as why:
            return f"{name} ({why})"
        if not version:
            return name
        tool = Toolchain(name + (f"-{version.split('.')[0]}" if numbered else ""), target, compiler, version,
                         standards(compiler, version), gnu_compile(target, driver, *extra), place, env, object_only, driver)
        if tried:  # it compiles without headers and libraries, but a program needs them
            src, exe = OUT / f"trial-{name}.cpp", OUT / f"trial-{name}.exe"
            src.write_text("#include <cxxabi.h>\n#include <typeinfo>\nint main() { try { throw 1; } catch (int) { return 0; } return 1; }\n")
            code, text = tool.compile(src, exe, 11)
            if code == 0:
                code, text = tool.run(exe)
            if code != 0:
                return f"{name} (no program of it runs here: {why_not(code, text).splitlines()[0]})"
        return tool

    # Only the toolchains that `only` can mean: one that does not answer (WSL, Docker) would hold up a run that has no use for it. The
    # version that ends most names is not known before it answers.
    stem = re.sub(r"-?\d*$", "", only)

    def add(name, *args, numbered=True, **kw):
        if only in name or (numbered and name.endswith(stem)):
            asked.append(pool.submit(ask, name, *args, numbered=numbered, **kw))

    if WINDOWS:
        sysroot = find_mingw()
        msvc = msvc_toolchains()
        missing += [f"windows-x64-msvc-{version} (vcvarsall fails)" for _, version, env in msvc if not env]
        msvc = [m for m in msvc if m[2]]
        for cl, version, env in msvc:
            found.append(Toolchain(f"windows-x64-msvc-{version}", "x86_64-windows-msvc", "msvc", version,
                                   standards("msvc", version), cl_compile(cl), here, env=env))
            # The other setting of /permissive than cl has by itself, as Visual Studio's projects have it before C++20.
            for name, flag in [("strict", "/permissive-"), ("permissive", "/permissive")] if version >= "19.43" else []:
                found.append(Toolchain(f"windows-x64-msvc-{version}-{name}", "x86_64-windows-msvc", "msvc", version + flag, standards("msvc", version + flag), cl_compile(cl, flag), here, env=env))
        if not msvc:
            missing.append("windows-x64-msvc")
        add("windows-x64-clang", "x86_64-windows-msvc", "clang", ["clang++", "--target=x86_64-pc-windows-msvc"],
            env=msvc[-1][2] if msvc else None)
        add("windows-x64-mingw", "x86_64-windows-gnu", "gcc", ["g++"], extra=["-static", "-Wa,-mbig-obj"])
        # Clang finds the headers and libraries by the g++ in the PATH. That libstdc++ needs threads, which only GCC adds unasked.
        add("windows-x64-mingw-clang", "x86_64-windows-gnu", "clang", ["clang++", "--target=x86_64-w64-mingw32", *sysroot],
            extra=["-static", "-pthread"], tried=True)
        add("linux-x64-gcc", "x86_64-linux-gnu", "gcc", ["g++"], place=Wsl("Ubuntu-22.04"))
    else:
        arch = {"arm64": "aarch64", "aarch64": "aarch64", "x86_64": "x86_64"}[os.uname().machine]
        if sys.platform == "darwin":
            add(f"macos-{arch}-appleclang", f"{arch}-macos", "appleclang", ["clang++"])
        else:
            add(f"linux-{arch}-gcc", f"{arch}-linux-gnu", "gcc", ["g++"])
            add(f"linux-{arch}-clang", f"{arch}-linux-gnu", "clang", ["clang++"])
    # Clang compiles for every system without its headers, which is enough for an object file. Apple's is only asked about
    # Apple's systems, the library declines the others.
    mac = sys.platform == "darwin"
    clang = "appleclang" if mac else "clang"
    for target, triple in TRIPLES.items():
        if target == "x86_64-windows-msvc" or target.endswith("musl"):  # its programs run, or it is not here to ask
            continue
        if mac and not target.endswith(("macos", "ios")):
            continue
        driver = ["clang++", f"--target={triple}"]
        if mac and target.endswith("ios"):  # unasked it takes the headers of the Mac
            sdk = next((line for line in output_of(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"])[1].splitlines() if os.path.isdir(line)), None)
            if not sdk:
                missing.append(f"object-{target}-{clang} (no SDK for the iPhone)")
                continue
            driver += ["-isysroot", sdk]
        add(f"object-{target}-{clang}", target, clang, driver, object_only=True)
    for name, target, compiler, driver, place, why in containers(only, every):
        if place:
            add(name, target, compiler, [driver], place=place, numbered=False)
            # Layouts and tables for Windows changed between versions, too.
            if compiler == "clang" and target.startswith("x86_64"):
                for system, windows, triple in [("windows", "x86_64-windows-msvc", "x86_64-pc-windows-msvc"),
                                                ("mingw", "x86_64-windows-gnu", "x86_64-w64-mingw32")]:
                    add(f"{name}-for-{system}", windows, compiler, [driver, f"--target={triple}"], place=place, object_only=True, numbered=False)
        else:
            missing.append(f"{name} ({why})")
    for answer in asked:
        (missing if isinstance(answer.result(), str) else found).append(answer.result())
    pool.shutdown()
    return found, missing


def why_not(code, text):
    """What a compiler said when it failed, shortened to its reasons: GCC's notes can be thousands of lines before them."""
    if code in (124, 143):  # what `timeout` of GNU and of BusyBox answers
        return "out of time"
    lines = text.strip().splitlines()
    reasons = [line for line in lines if re.search(r"\berror\b|\bKilled\b|\bterminated\b|out of memory|undefined reference", line)]
    if len(reasons) == 1 and re.search(r"\bld returned \d+ exit status|linker command failed with exit code", reasons[0]):
        reasons = [line for line in lines if re.match(r"(.*[/\\])?ld(\.\w+)*: ", line)][:3] + reasons  # the linker's own words
    more = f"\n(4 of {len(reasons)} errors shown)" if len(reasons) > 4 else ""
    return "\n".join(line[:300] for line in reasons[:4] or lines[-4:]) + more or f"exit code {code}"


def first_of_each(text):
    """What a program printed, shortened to the first line about each case, so that no case hides behind another."""
    cases = {}
    for line in text.strip().splitlines():
        short = line if len(line) <= 300 else f"{line[:140]} ... {line[-150:]}"  # what differs is at its end
        cases.setdefault(tuple(line.split()[:2]) if re.match(r"MISMATCH \d", line) else line, short)
    lines = list(cases.values())
    return "\n".join(lines[:12] + ([f"and {len(lines) - 12} more: " + " ".join(k[1] if len(k) == 2 else "?" for k in list(cases)[12:92])]
                                   if len(lines) > 12 else []))


def plus(count, before):
    """Adds two counts, or two sets of counts by reason."""
    if isinstance(count, dict):
        return dict(collections.Counter(count) + collections.Counter(before or {}))
    return count + (before or 0)


def asks_for_others(row, fixed):
    """How what a row always asks, over all its parts, differs from the cases that are always made, or nothing. The generator counts what
    the seed adds apart (Program::of_seed), so this is exact whatever the seed and the count are."""
    if fixed["compiled"] and row["seen"] == "compiled":
        fixed = {**fixed, **fixed["compiled"]}
    return next((f"{field} is {row['always_' + field]} without what the seed adds, and {fixed[field]} in the cases that are always made"
                 for field in ALWAYS if row["always_" + field] != fixed[field]), "")


def left_out_too_much(check, tool, row, fixed):
    """The first thing that a row left out more often than LIMITS allows, or nothing. `fixed` are the numbers of the cases that are
    always made: those are exact, and only what the seed added to them is held against the limits, as a part of all that it added.
    The generator declines and skips for the whole program, so that is a part of all the program asks, also where it does not run."""
    def added(asked, always):
        return [asked + sum(row["declined"].values()) + sum(row["skipped"].values()), always + sum(fixed["declined"].values()) + sum(fixed["skipped"].values())]
    wholes = dict.fromkeys(LEFT_OUT, added(row.get("program_asks", row["planned"]), fixed["planned"]))
    if fixed["compiled"] and row["seen"] == "compiled":
        fixed = {**fixed, **fixed["compiled"]}
        wholes["may_leave"] = added(row["planned"], fixed["planned"])
    for reason, times in row["uncompared"].items():
        if times > row["may_leave"].get(reason, 0):
            return f"too much is uncompared: {times}, and {row['may_leave'].get(reason, 0)} may be. {reason}"
    for field in LEFT_OUT:
        whole, always = wholes[field]
        for reason, times in row[field].items() if field != "uncompared" else ():
            times -= fixed[field].get(reason, 0)
            fields = {field: whole - always, **({"only_ran": whole} if field == "miscompiled" else {})}
            most = next((most * fields[f] + 3 for f, known, who, most in LIMITS[check] if f in fields and known == reason and re.search(who, str(tool))), 0)
            if times > most:
                return f"too much is {field}: {times} of the {whole - always} that the seed added to {always}, {most:.1f} allowed. {reason}"
    return ""


def fixed_cases(gen, check, tool, std, broken=None, seed=1):
    """How much the check asks and leaves out in the cases that are always made, by the generator alone; nothing if it says itself
    that something is wrong."""
    code, text = output_of(generator(gen, check, tool, std, seed, 0, broken))
    answer = json.loads(text) if code == 0 else {}
    return {"planned": answer.get("planned", 0), "declined": answer["declined"], "skipped": answer["skipped"], "may_leave": answer.get("may_leave", {}),
            "miscompiled": answer["known_broken"], "may_write": answer.get("may_write", {}), "compiled": answer.get("compiled", {})} if answer else {}


def totals(fixed):
    compiled = fixed["compiled"] and fixed["compiled"]["planned"] - sum(fixed["compiled"]["may_leave"].values())
    return tuple(fixed[key] if key == "planned" else (compiled or 0) if key == "compiled" else sum(fixed[key].values()) for key in FIXED)


def read_counts():
    """verify/counts.txt as {(check, target, compiler, release, standard): totals() of its fixed cases}."""
    counts = {}
    for line in COUNTED.read_text(encoding="utf-8").splitlines() if COUNTED.exists() else []:
        if line.startswith("#"):
            continue
        (check, *numbers), (compiler, *releases), stds, targets = (part.split() for part in line.split("|"))
        for target, version, std in itertools.product(targets, releases, stds):
            counts[check, target, compiler, version, int(std)] = tuple(map(int, numbers))
    return counts


class Counted:
    """A compiler that only the generator is asked about: it need not be here."""
    def __init__(self, target, compiler, version):
        self.name, self.target, self.compiler, self.version = f"{target}-{compiler}-{version}", target, compiler, version

    def __str__(self):
        return f"{self.target} {self.compiler} {self.version}"


def version_order(version):
    """Sorts 19.9 before 19.50, and one with a flag before the same without."""
    number, slash, flag = version.partition("/")
    return [int(n) for n in number.split(".")], not slash, flag


def counted_as(tool):
    return tool.target, tool.compiler, tool.version if tool.compiler == "msvc" else tool.version.split(".")[0]


def check_counts(gen, checks):
    """A row for the fixed cases of every target, which needs no compiler: for each line of counts.txt, one release and
    standard per target. The others are asked where their compiler is."""
    lines, known = {}, read_counts()
    for (check, target, compiler, version, std), numbers in known.items():
        if check in checks:
            lines.setdefault((check, target, compiler, numbers), (version, std))
    wrong = [f"no numbers for {check} in {COUNTED.name}: python verify/run.py --write-counts" for check in checks if not any(check == key[0] for key in lines)]

    wrong += [f"no numbers for {check} {target} {compiler} {version} C++{std}, which {COVERED.name} has" for target, compiler, version, check, std in read_covered()
              if check in checks and re.search(CHECKS[check].get("targets", ""), f"{target} {compiler} {version}")
              and (check, *counted_as(Counted(target, compiler, version)), std) not in known]

    def ask(one):
        (check, target, compiler, _), (version, std) = one
        tool = Counted(target, compiler, version)
        fixed = fixed_cases(gen, check, tool, std)
        other = other_count(check, tool, std, fixed) if fixed else "the generator finds something wrong"
        return f"{check} {tool} C++{std}: {other}" if other else ""

    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        wrong += filter(None, pool.map(ask, lines.items()))
    return {"row": "counts", "check": "counts", "cases": len(lines), "result": "failed" if wrong else "passed",
            **({"detail": "\n".join(wrong[:12])} if wrong else {})}


def check_seeds(gen, checks):
    """A row that needs no compiler either: with what a seed adds, every check still asks the always made cases exactly, in every standard,
    for the newest release of each compiler, and of Clang for each ABI. So it shows whatever compiler built the generator, and not only where a row happens to run."""
    asked = {(check, compiler, "msvc" in target, std): (target, version)
             for check, target, compiler, version, std in sorted(read_counts(), key=lambda key: (version_order(key[3]), key)) if check in checks}

    def ask(one):
        (check, compiler, _, std), (target, version) = one
        tool, seed = Counted(target, compiler, version), 1 if check in DRAWN else 2
        code, text = output_of(generator(gen, check, tool, std, seed, 20, None))
        if code != 0:
            return f"{check} {tool} C++{std}: {text.strip()}"
        answer, fixed = json.loads(text), fixed_cases(gen, check, tool, std)
        always, compiled = answer["always"], answer.get("compiled", {})
        if not fixed:
            return f"{check} {tool} C++{std}: the generator finds something wrong"
        other = asks_for_others({"seen": "ran", **{"always_" + field: always[field] for field in ALWAYS}}, fixed)
        if compiled:
            other = other or asks_for_others({"seen": "compiled", **{"always_" + field: always[field] for field in ALWAYS}, "always_planned": compiled["always"]}, fixed)
        return f"{check} {tool} C++{std} seed {seed}: {other}" if other else ""

    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        wrong = list(filter(None, pool.map(ask, asked.items())))
    return {"row": "seeds", "check": "seeds", "cases": len(asked), "result": "failed" if wrong else "passed", **({"detail": "\n".join(wrong[:12])} if wrong else {})}


def write_counts(gen, checks, only, more):
    """Counts the fixed cases of every compiler release in covered.txt, in counts.txt and in `more`, and writes counts.txt."""
    before = read_counts()
    counts = {key: numbers for key, numbers in before.items() if re.search(CHECKS[key[0]].get("targets", ""), " ".join(key[1:4]))}
    tools = {}
    for target, compiler, version, _, std in read_covered():
        tools.setdefault(counted_as(Counted(target, compiler, version)), set()).add(std)
    for _, *tool, std in counts:
        tools.setdefault(tuple(tool), set()).add(std)
    for target, compiler, version in map(str.split, more):
        tools.setdefault(counted_as(Counted(target, compiler, version)), set()).update(standards(compiler, version))
    asked = [(check, *tool, std) for check in checks for tool, stds in tools.items() if only in " ".join(tool) and re.search(CHECKS[check].get("targets", ""), " ".join(tool)) for std in stds]

    def count(key):
        check, target, compiler, version, std = key
        return fixed_cases(gen, check, Counted(target, compiler, version), std)

    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        for n, (key, numbers) in enumerate(zip(asked, pool.map(count, asked)), 1):
            if not numbers:
                print("refused, the generator finds something wrong: " + " ".join(map(str, key)), file=sys.stderr)
                return 1
            counts[key] = totals(numbers)
            if n % 100 == 0:
                print(json.dumps({"done": n, "total": len(asked)}), flush=True)
    stds, releases, targets = (collections.defaultdict(set) for _ in range(3))
    for (check, target, compiler, version, std), numbers in counts.items():
        stds[check, numbers, compiler, target, version].add(std)
    for (*same, version), those in stds.items():
        releases[(*same, tuple(sorted(those)))].add(version)
    for (check, numbers, compiler, target, those), versions in releases.items():
        targets[list(CHECKS).index(check), numbers, compiler, tuple(sorted(versions, key=version_order)), those].add(target)
    text = "# Written by run.py --write-counts; do not edit. What a check asks and leaves out in the cases that are always made:\n"
    text += f"# check, {', '.join(FIXED)} | compiler and releases | standards | targets\n"
    for (check, *parts), those in sorted(targets.items()):
        numbers, compiler, versions, cxx = parts
        text += " | ".join(" ".join(map(str, part)) for part in ((list(CHECKS)[check], *numbers), (compiler, *versions), cxx, sorted(those))) + "\n"
    COUNTED.write_text(text, encoding="utf-8", newline="\n")
    print("\n".join([f"{len(asked)} counted, {len(targets)} lines", *changed_counts(before, counts)]), file=sys.stderr)
    return 0


def changed_counts(before, after):
    """What a new counts.txt changes, in a line per check, so that nobody has to find in hundreds of lines that less is asked now."""
    said = []
    for check in CHECKS:
        old, new = ({key: dict(zip(FIXED, numbers)) for key, numbers in counts.items() if key[0] == check} for counts in (before, after))
        parts = [f"{len(more)} compilers and standards {what}" for what, more in (("more", new.keys() - old), ("GONE", old.keys() - new)) if more]
        for field in FIXED:
            by = [new[key][field] - old[key][field] for key in old.keys() & new.keys()]
            for word, some in (("FEWER" if field in ("planned", "compiled") else "fewer", [-n for n in by if n < 0]), ("more", [n for n in by if n > 0])):
                if some:
                    parts.append(f"{field} {min(some)} to {max(some)} {word} in {len(some)} of {len(by)}")
        if parts:
            said.append(f"{check}: {'; '.join(parts)}")
    return said or ["no number changed"]


def other_count(check, tool, std, fixed):
    """How the numbers of the fixed cases differ from those in counts.txt, or nothing."""
    known = read_counts().get((check, *counted_as(tool), std))
    if not known:
        return f"no numbers for this compiler in {COUNTED.name}: python verify/run.py --write-counts \"{tool}\""
    other = [f"{now} {key}, not {before}" for key, now, before in zip(FIXED, totals(fixed), known) if now != before]
    return "the fixed cases are not those of counts.txt (if that is meant, --write-counts): " + "; ".join(other) if other else ""


def settle(row):
    """The one place that says whether everything a check planned was compared, or left out for a reason. What is missing, as lines."""
    parts = {field: sum(row[field].values()) for field in ("uncompared", "miscompiled")}
    if not row.get("compared") or row["compared"] + row.get("undecided", 0) + sum(parts.values()) != row["planned"]:
        return [f"LOST: {row.get('compared', 0)} compared, {parts['uncompared']} uncompared, {parts['miscompiled']} miscompiled and "
                f"{row.get('undecided', 0)} undecided, of {row['planned']} planned"]
    return []


def generator(gen, check, tool, std, seed, count, broken):
    return [str(gen), check, "--target", tool.target, "--compiler", tool.compiler, "--version", tool.version, "--std", str(std),
            "--seed", str(seed), "--count", str(count), *([] if broken in (None, "every_answer") else ["--mistake" if broken in [*MISTAKES, *LOSSES, *ANSWER_PARTS.get(check, [])] else "--sabotage", broken])]


def stem_of(check, tool, std, optimize, seed, broken):
    return f"{check}-{tool.name}-{std}{'-opt' if optimize else ''}-{seed}{'-' + broken if broken else ''}"


def run_case(gen, check, tool, std, optimize, seed, count, broken=None):
    """With `broken`, one fact is wrong on purpose and the row passes only if a comparison found it, in any part of the check, or the
    exact numbers of the cases that are always made. A fact that changes no answer for this target is `unused`, as is one in SILENT: check_all() says
    so when that is true of every toolchain here."""
    total, unnoticed = {}, None
    parts = PARTS if check in IN_PARTS else 1
    for part in range(parts):
        row = run_part(gen, check, tool, std, optimize, seed, count, broken, part, parts)
        for key in {*COUNTS, *LEFT_OUT, *("always_" + field for field in ALWAYS)}:
            if key in row:
                row[key] = plus(row[key], total.get(key))
        total = row
        if broken == "always_wrong":  # in each part
            if row["result"] != "passed":
                break
        elif broken and row.get("detail", "").startswith("not noticed"):  # another part may notice
            unnoticed = unnoticed or row
        elif row["result"] != ("unused" if broken else "passed"):  # unused is only what no part has a use for
            unnoticed = None
            break
    if unnoticed:
        total = {**total, **{key: unnoticed[key] for key in ("result", "detail")}}
    fixed = fixed_cases(gen, check, tool, std, broken)  # nothing: then a part has failed as well
    other = other_count(check, tool, std, fixed) if fixed else ""
    if broken == "only_a_comment":
        total.update(result="passed" if unnoticed and not other else "failed", detail=f"taken for a mistake: {other or total['detail']}" if other or not unnoticed else "")
    elif broken and broken != "always_wrong" and unnoticed and other:
        # What the seed adds must not hide it either: the row's own numbers have to show the loss.
        hidden = broken == "group_dropped" and not asks_for_others(total, fixed_cases(gen, check, tool, std, seed=seed if check in DRAWN else 1))
        total.update(result="failed" if hidden else "passed", detail="only the cases without a seed show that a group is gone" if hidden else other)
    elif not broken and total["result"] == "passed":  # a limit never says that a mistake was noticed
        other = other or asks_for_others(total, fixed_cases(gen, check, tool, std, seed=seed) if seed != 1 and check in DRAWN else fixed) or left_out_too_much(check, tool, total, fixed)
        if other:
            total.update(result="failed", detail=other)
    for field in ALWAYS:  # said its part
        total.pop("always_" + field, None)
    if broken and total["result"] != "failed":  # the parts that did not notice by themselves
        stem = stem_of(check, tool, std, optimize, seed, broken)
        for part in range(parts):
            delete(OUT.glob(f"{stem}-{part}.*" if parts > 1 else f"{stem}.*"))
    return total


def start_row(check, tool, std, optimize, broken):
    compiled = tool.object_only and CHECKS[check].get("static")
    only_compiled = compiled or CHECKS[check].get("object") or CHECKS[check].get("tables")
    return {"row": f"{check} {tool.name} C++{std}{' optimized' if optimize else ''}{' compiled' if compiled else ''}"
                   f"{' without ' + broken if broken else ''}",
            "check": check, "toolchain": tool.name, "target": tool.target, "compiler": tool.compiler, "version": tool.version,
            "std": std, "optimized": optimize, "seen": "compiled" if only_compiled else "ran", **({"fact": broken} if broken else {})}


def run_part(gen, check, tool, std, optimize, seed, count, broken, part, parts):
    """Keeps its files in out/ only if it failed: those of a whole run are many GB."""
    stem = OUT / (stem_of(check, tool, std, optimize, seed, broken) + (f"-{part}" if parts > 1 else ""))
    row = judge_part(gen, check, tool, std, optimize, seed, count, broken, part, parts, stem)
    if row["result"] != "failed":
        delete(OUT.glob(stem.name + ".*"))
    return row


def judge_part(gen, check, tool, std, optimize, seed, count, broken, part, parts, stem):
    kind = next((k for k in ("object", "tables") if CHECKS[check].get(k)), "static" if tool.object_only else "program")
    src, exe = f"{stem}.cpp", f"{stem}.exe"
    row, ended = start_row(check, tool, std, optimize, broken), False
    code, text = output_of([*generator(gen, check, tool, std, seed, count, broken), "--out", src, "--part", str(part),
                            "--parts", str(parts)])
    if code != 0:  # the generator itself may see that an answer is wrong
        return {**row, "result": "passed" if broken and "the library is wrong about" in text else "failed",
                "detail": text.strip() or f"linkrule-gen ended without a word, exit code {code}"}
    if broken == "every_answer":
        program = pathlib.Path(src).read_text(encoding="utf-8")
        pathlib.Path(src).write_text(program.replace("void lr_run() {\n", "void lr_run() {\n" + EVERY_ANSWER), encoding="utf-8")
    answer = json.loads(text)
    symbols, others, row["allowed"] = answer.pop("symbols", []), answer.pop("other_symbols", []), answer.pop("allowed", {})
    tables, unused = (answer.pop(key, []) for key in ("tables", "unused_tables"))
    same, known_broken, always = answer.pop("same", False), answer.pop("known_broken"), answer.pop("always")
    compiled = answer.pop("compiled", {})
    always_compiled = compiled.pop("always", None)
    if kind == "static" and compiled:
        always["planned"] = always_compiled
    row.update({"always_" + field: always[field] for field in ALWAYS})
    if kind == "static":  # which can look at something else than the program: see Program::compiled_planned
        answer.update(compiled, program_asks=answer["planned"])
    row.update(answer, compared=0, uncompared={}, miscompiled=known_broken)
    if row["cases"] == 0:
        return {**row, "result": "failed", "detail": "the program checks nothing"}
    if same and CHECKS[check].get("some_unused") and broken not in LOSSES[:5]:  # those every check has to notice
        return {**row, "result": "unused"}
    for i in range(0 if broken else row.get("refused", 0)):  # what the library says is no C++
        for name, accepted in [("refused", False), ("parts", True)]:
            code, text = tool.compile(f"{src}.{i}.{name}.cpp", f"{src}.{i}.{name}.o", std, "object",
                                      ["-DLR_STATIC"] if kind == "static" else [])
            if code in (-1, 124) or (code == 0) != accepted:  # out of time is not refused
                return {**row, "result": "failed", "detail": f"{name} {i}: the compiler does not agree: {why_not(code, text)}"}
    if not broken and pathlib.Path(f"{src}.strict.cpp").exists():
        for how, flags in {"with": ["/EHsc"], "without": ["/D_HAS_EXCEPTIONS=0"]}.items() if tool.compiler == "msvc" else {"with": ["-Wuseless-cast"] * (tool.compiler == "gcc"), "without": ["-fno-exceptions"]}.items():
            code, text = tool.compile(f"{src}.strict.cpp", f"{src}.strict.o", std, "strict", flags + ["-DLR_STATIC"] * (kind == "static") + ["/O2" if tool.compiler == "msvc" else "-O2"] * optimize)
            if code != 0:
                return {**row, "result": "failed", "detail": f"not without a warning, {how} exceptions: {why_not(code, text)}"}
    result = exe if kind == "program" else f"{stem}.o"
    flags = []
    if CHECKS[check].get("ir"):
        made = f"{stem}.ll.mir" if kind == "static" else f"{stem}.ll.o"
        code, text, row["llvm"] = tool.compile_ir(f"{src}.ll", made, optimize, kind == "static")
        if code != 0:
            return {**row, "result": "failed", "detail": "LLVM does not compile it: " + why_not(code, text)}
        flags.append(tool.place.path(made))
    if check == "records" and tool.compiler == "gcc":
        flags.append("-Wno-packed-bitfield-compat")  # notes about GCC 4.4 that -w keeps, ahead of any error
        if tool.target.startswith("x86_64"):
            # Its own constructors use aligned SSE stores even on a base that `packed` put at an address that is not aligned.
            flags.append("-mno-sse")
    if check == "records" and tool.compiler == "msvc":
        flags.append("/Zc:referenceBinding")  # as with /permissive-: `T&` takes no temporary, see docs/verification.md
    if optimize:
        flags.append("/O2" if tool.compiler == "msvc" else "-O2")
        if kind == "program" and tool.compiler == "gcc" and int(tool.version.split(".")[0]) >= 12:
            # Or it stores the pointers of a virtual base with one instruction for aligned memory where the base is not.
            flags.append("-fno-tree-slp-vectorize")
    if broken == "always_wrong":
        flags.append("-DLR_SHIFT=1")
    if check == "member_pointers" and tool.compiler == "gcc":
        flags.append("-fno-access-control")  # GCC 11 lets the friend LrProbe take the address of a private member, but not of a protected one
    if check == "casts" and std == 23 and tool.target == "x86_64-windows-gnu":
        flags.append("-Wl,--allow-multiple-definition")  # GCC 13.2's typeinfo has an operator== for C++23 that its library has, too
    if check in ("calls", "llvm"):
        if tool.compiler == "gcc" and tool.target.startswith("x86_64"):
            if not optimize:  # or GCC forgets the room it made for an ms_abi call, if the caller holds something aligned above 16
                flags.append("-maccumulate-outgoing-args")
            if tool.version.startswith("7."):  # or its va_arg of an __int128 can crash with -O2
                flags.append("-mno-stv")
    if check == "lifetime" and kind == "static":  # or Clang before 16 takes operator delete for free(), which changes no variable
        flags.append("-fno-builtin")
    if check in ("calls", "llvm", "lifetime"):
        if tool.compiler == "msvc":  # no inline assembly on x64, so the stubs are a file of their own
            code, text = tool.compile(f"{src}.asm", f"{stem}.asm.obj", std, "assembly")
            if code != 0:
                return {**row, "result": "failed", "detail": "does not assemble: " + why_not(code, text)}
            flags.append(f"{stem}.asm.obj")
    if not (CHECKS[check].get("ir") and kind == "static"):  # there LLVM's own code is all there is to see
        code, text = tool.compile(src, result, std, kind, flags)
    if code != 0:  # a size is compared by the compiler; cl 19.29 says only C2338. No other error counts as noticed
        noticed = broken and re.search(r"(static.assert(ion)? failed.*|error C2338: )(MISMATCH|liblinkrule was asked about another).*", text)
        return {**row, "result": "passed" if noticed else "failed", "detail": noticed[0] if noticed else "does not compile: " + why_not(code, text)}
    if kind == "object":
        wrong, row["compared"], row["failed"] = judge_object(result, symbols, others, row["allowed"])
        pathlib.Path(f"{stem}.txt").write_text("\n".join(wrong))
        code, text = int(bool(wrong)), "\n".join(line[:180] for line in wrong[:11])
    elif kind == "static" and CHECKS[check].get("ir"):
        row["uncompared"] = row["may_leave"]
        wrong, row["compared"], undecided, row["failed"] = judge_places(pathlib.Path(made).read_text(encoding="utf-8"),
                                                                pathlib.Path(f"{src}.places").read_text(encoding="utf-8"))
        if undecided:
            wrong.append(f"UNDECIDED: {undecided} places")
        code, text = int(bool(wrong)), "\n".join(wrong)
    elif kind == "tables":
        text = pathlib.Path(result).read_text(encoding="utf-8", errors="replace")
        late = stored_at_start(text) if re.search(CHECKS[check].get("at_start", "^$"), str(tool)) else set()
        if late:  # nothing to see in the file: not compared, and counted as that
            tables = [f"{entry} unknown:{AT_START.replace(' ', '_')}" if entry in late else line for line in tables for entry in [line.rpartition(" ")[0]]]
        wrong, row["compared"], row["uncompared"], tolerated, row["failed"] = judge_tables(text, tables, set(unused), CHECKS[check]["others"], row["allowed"])
        if tolerated:
            row["tolerated"] = tolerated
        pathlib.Path(f"{stem}.txt").write_text("\n".join(wrong))
        code, text = int(bool(wrong)), "\n".join(line[:180] for line in wrong[:11])
    elif kind == "static":
        lines = pathlib.Path(src).read_text(encoding="utf-8").splitlines()
        made = pathlib.Path(result).read_text(encoding="utf-8")
        wrong, row["compared"], not_built, row["undecided"], row["failed"] = judge_comparisons(lines, made)
        row["uncompared"] = {"no object can be made of this class": not_built} if not_built else {}
        code, text = int(bool(wrong)), "\n".join(wrong)
    else:
        code, text = tool.run(exe)
        *said, last = text.strip().split("\n")
        if last.startswith("{"):  # how much it compared, and what it could not
            for key, count in json.loads(last).items():
                row[key] = plus(count, row.get(key)) if key in COUNTS else count
            text = "\n".join(said)
        else:
            ended = True
            code, text = code or 1, f"{text.strip()}\nLOST: the program ended before it said how much it compared, with exit code {code}"
    if not broken and (unknown := [what for what, times in row["allowed"].items() if not times]):
        code, text = 1, f"{text.strip()}\nALLOWED: the compiler may write these and writes none, so nobody knows whether the names are right: {'; '.join(unknown)}"
    if lost := settle(row):
        code, text = code or 1, "\n".join([text.strip(), *lost]).strip()
    if broken:
        # Only a line that names the difference counts, never a CRASH alone: that says nothing about what was compared.
        # An answer that leaves something out has nothing that could be compared.
        named = [line for line in text.split("\n") if "MISMATCH" in line or broken in LLVM_MISTAKES and "UNDECIDED" in line or broken in LOSSES and "LOST" in line and not ended]
        noticed = code != 0 and bool(named)
        if broken == "always_wrong":  # names that are wrong are not there, so none of them was compared
            noticed = row.get("failed", 0) == (row["planned"] if kind == "object" else row["compared"]) > 0
            if not noticed:
                text = f"{row.get('failed', 0)} of {row['compared']} comparisons fail with every answer wrong: the others look at nothing. {text[:200]}"
        if "UNSEEN" in text:
            return {**row, "result": "failed", "detail": next(line for line in text.split("\n") if "UNSEEN" in line)}
        if broken == "every_answer":
            noticed = "UNDECIDED 1 like lr_equal(\"open\"" in text and "lr_equal(\"lost\"" in text and "MISMATCH" not in text
        if broken == "allowed_misnamed" and not noticed and not any(row["allowed"].values()):
            return {**row, "result": "unused", "detail": "this compiler writes none of these names"}
        who, why = SILENT.get(broken, ("", ""))
        if why and not noticed and re.search(who, f"{tool} C++{std}"):
            return {**row, "result": "unused", "detail": why}
        return {**row, "result": "passed" if noticed else "failed", "detail": (named or text.strip().split("\n"))[0].strip()
                if noticed else "not noticed: " + (text.strip()[:600] or ("the check passes" if code == 0 else f"it ended without a word, exit code {code}"))}
    good = code == 0 and "MISMATCH" not in text
    if not good and kind not in ("object", "tables"):
        pathlib.Path(f"{stem}.txt").write_text(text)
    return {**row, "result": "passed" if good else "failed",
            **({} if good else {"detail": first_of_each(text) or f"exit code {code}"})}


def read_covered():
    """verify/covered.txt as {(target, compiler, version, check, standard): ("ran" or "compiled", commit)}."""
    covered = {}
    for line in COVERED.read_text().splitlines() if COVERED.exists() else []:
        if line.startswith("#"):
            continue
        tool, stds, ran, compiled, commit = (part.strip() for part in line.split("|"))
        for seen, *checks in (ran.split(), compiled.split()):
            for check in checks:
                for std in stds.split():
                    covered[(*tool.split(), check, int(std))] = (seen, commit)
    return covered


PLANNED = "planned rows: {}"  # what a run says before its first row, for record() to see whether its log is whole


def kind_of(row):
    """Of rows that compare about the same number of things. Before C++17 there is less to ask, such as no aligned operator new."""
    return row["check"], bool(re.search(MICROSOFT, row["target"] + " ")), row["seen"], row["std"] < 17


def too_thin(rows):
    """The rows that compared less than half of what is usual for their kind, as (row, how much is usual)."""
    neighbours = collections.defaultdict(list)
    for row in rows:
        if row["result"] == "passed":
            neighbours[kind_of(row)].append(row["compared"])
    usual = {kind: statistics.median(many) for kind, many in neighbours.items()}
    return [(row, usual[kind_of(row)]) for row in rows
            if row["result"] == "passed" and 0 < row["compared"] < usual[kind_of(row)] / 2]


def record(commit, logs, thin=()):
    """Adds what the runs in these logs covered. Where they asked again, only the new answer counts, also when it is a failure
    or when nothing was compared; but that programs ran is not forgotten because a later run only compiled. Refuses a log that
    has not all rows it planned, where a failure may be missing, and rows that compared less than half of what the same check
    did elsewhere with that ABI, if they are not named in `thin`. Then the exit code is 1; the rest is recorded."""
    files = [f for log in map(pathlib.Path, logs) for f in (sorted(log.glob("*.txt")) if log.is_dir() else [log])]
    rows, refused = [], 0
    for file in files:
        log = file.read_text(encoding="utf-8", errors="replace")
        there = [row for row in map(json.loads, re.findall(r"\{\"row\": .*\}", log)) if row["check"] in CHECKS]
        planned = [int(n) for n in re.findall(PLANNED.format(r"(\d+)"), log)]
        if planned and len(there) != sum(planned):
            print(f"refused, not complete, {len(there)} of {sum(planned)} planned rows: {file}", file=sys.stderr)
            refused += 1
            continue
        if not planned:
            print(f"does not say how many rows it planned: {file}", file=sys.stderr)
        old = {row["check"] for row in there if row["result"] == "passed" and "planned" not in row}
        if old:  # it counts cases and not comparisons
            print(f"refused, from before {', '.join(sorted(old))} counted what is compared: {file}", file=sys.stderr)
            refused += 1
        rows += [row for row in there if "fact" not in row and row["check"] not in old]
    few = {id(row): usual for row, usual in too_thin(rows) if row["row"] not in thin}
    asked = collections.defaultdict(lambda: collections.defaultdict(set))
    for row in rows:
        good = row["result"] == "passed" and row["compared"] > 0
        if id(row) in few:
            print(f"refused, only {row['compared']} compared, {few[id(row)]:.0f} is usual: {row['row']}", file=sys.stderr)
            refused += 1
            continue
        asked[(row["target"], row["compiler"], row["version"], row["check"], row["std"])][row["seen"]].add((row["optimized"], good))
    covered = read_covered()
    failed, partial = add_answers(covered, asked, commit)
    for key in partial:
        print(f"refused, not all of its rows are in these logs: {' '.join(map(str, key))}", file=sys.stderr)
    lines = collections.defaultdict(lambda: collections.defaultdict(lambda: {"ran": [], "compiled": []}))
    for (*tool, check, std), (seen, at) in sorted(covered.items()):
        lines[(*tool, at)][std][seen].append(check)
    text = []
    for (target, compiler, version, at), stds in lines.items():
        alike = collections.defaultdict(list)
        for std, checks in stds.items():
            alike[" | ".join(" ".join([seen, *names]) for seen, names in checks.items())].append(str(std))
        text += [((target, compiler, [int(n) for n in version.partition("/")[0].split(".")]), f"{target} {compiler} {version} | {' '.join(s)} | {checks} | {at}")
                 for checks, s in alike.items()]
    COVERED.write_text("# Written by run.py --record; do not edit. What passed: target, compiler and version | standards | checks whose\n"
                       "# programs ran | checks that looked at what the compiler wrote | the commit that was checked\n"
                       + "".join(line + "\n" for _, line in sorted(text)), newline="\n")
    print(f"{len(asked)} answers in {len(files)} logs, {failed} of them failures or empty; {len(covered)} covered in all", file=sys.stderr)
    return 2 if not asked else 1 if refused or partial else 0


def add_answers(covered, asked, commit):
    """Changes `covered`. Returns how many failed, and which passed but lack a row, such as the optimized one: of those the old
    answer stays. A failure is one of the whole release, whichever minor versions passed: that is what not_covered() counts in."""
    def of_release(key):
        return (*key[:2], release(*key[1:3]), *key[3:])

    failures = [key for key, ways in asked.items() if any(not passed for rows in ways.values() for _, passed in rows)]
    wrong = set(map(of_release, failures))
    for key in [key for key in covered if of_release(key) in wrong]:
        del covered[key]
    partial = []
    for key, ways in asked.items():
        before = covered.pop(key, None)
        seen = next((s for s in ("ran", "compiled") if ways.get(s) == {(o, True) for o in optimizations(key[3], s == "compiled")}), None)
        if of_release(key) in wrong:
            continue
        if not seen:
            partial.append(key)
        if seen and not (before and before[0] == "ran" and seen == "compiled"):
            covered[key] = (seen, commit)
        elif before:
            covered[key] = before
    return len(failures), partial


def release(compiler, version):
    """What src/evidence.cpp counts versions in: the major one, for cl 1944 for 19.44. With the flag it was given, if any."""
    number, slash, flag = version.partition("/")
    major, _, minor = number.partition(".")
    return f"{int(major) * 100 + int(minor) if compiler == 'msvc' else int(major)}{slash}{flag}"


def not_covered(claims, covered):
    """What the library says was confirmed and no run covered, and how much was covered that it does not say, as lines. A minor
    release of cl inside a claim counts as covered if the ones before and after it are: 19.35 between 19.34 and 19.36."""
    seen = collections.defaultdict(set)
    for (target, compiler, version, check, std), (how, _) in covered.items():
        seen[(target, compiler, release(compiler, version), std)].add((check, how))
    missing, claimed = [], set()
    for claim in claims:
        for number in range(claim["first"], claim["last"] + 1):
            for std in claim["standards"]:
                key = (claim["target"], claim["compiler"], f"{number}{claim['flag']}", std)
                for how in ("ran", "compiled"):
                    for question in claim[how]:
                        claimed.add((key, question, how))
                        between = claim["compiler"] == "msvc" and claim["first"] < number < claim["last"] and not seen[key]
                        keys = [(*key[:2], f"{number + n}{claim['flag']}", std) for n in (-1, 1)] if between else [key]
                        if not all(is_covered(seen[k], question, how) for k in keys):
                            missing.append(f"{' '.join(map(str, key[:3]))} C++{std}: {question}, {how}")
    unsaid = [f"{' '.join(map(str, key[:3]))} C++{key[3]}: {question}, {how}" for key in sorted(seen) for question, ways in ANSWERS.items()
              for how in [next((h for h in ("ran", "compiled") if h in ways and is_covered(seen[key], question, h)), None)]
              if how and (key, question, how) not in claimed]
    return missing, unsaid


def is_covered(seen, question, how):
    checks = ANSWERS[question].get(how, [])
    return bool(checks) and all({(c, "ran"), (c, "compiled")} & seen for c in checks) and (how == "compiled" or any((c, "ran") in seen for c in checks))


def check_evidence(gen, self_test):
    """Whether everything the library says was confirmed is in verify/covered.txt, and whether it refuses the rest. As a
    self-test: whether each row of its table that claimed one release or standard more would be noticed, and whether a failure
    with another minor version takes an answer away."""
    code, text = output_of([str(gen), "evidence"])
    claims = [json.loads(line) for line in text.splitlines() if line.startswith("{")]
    wrong = [line for line in text.splitlines() if not line.startswith("{")]
    covered = read_covered()
    missing, unsaid = not_covered(claims, covered)
    if unsaid:
        print(f"covered, but not in src/evidence.cpp: {len(unsaid)}, such as {unsaid[0]}", file=sys.stderr)
    if self_test and not missing:
        for i, claim in enumerate(claims):
            for more in ({"last": claim["last"] + 1}, {"first": claim["first"] - 1}, {"standards": [*claim["standards"], 98]},
                         {"compiled": [*claim["compiled"], "function calls"]}):
                others = {(c["target"], c["compiler"], n, c["flag"]) for c in claims for n in range(c["first"], c["last"] + 1)}
                at = more.get("last", more.get("first"))
                if at and (claim["target"], claim["compiler"], at, claim["flag"]) in others:
                    continue  # seen, only not with the same standards
                if not not_covered([*claims[:i], {**claim, **more}, *claims[i + 1:]], covered)[0]:
                    wrong.append(f"not noticed: {claim['target']} {claim['compiler']} with {more}")
        left = dict(covered)
        add_answers(left, {(target, compiler, version if compiler == "msvc" else f"{release(compiler, version)}.99", check, std):
                           {"ran": {(False, False)}} for target, compiler, version, check, std in covered}, "")
        wrong += [f"not noticed: a failure of {' '.join(map(str, key))}" for key in left]
        # Half of an answer changes nothing and is said; of rows that were only compiled, lifetime has none with optimization.
        key, other = ("x86_64-linux-gnu", "gcc", "99.1", "lifetime", 17), ("x86_64-linux-gnu", "clang", "99.1", "lifetime", 17)
        left = {key: ("ran", "before")}
        _, partial = add_answers(left, {key: {"ran": {(False, True)}}, other: {"compiled": {(False, True)}}}, "now")
        if partial != [key] or left != {key: ("ran", "before"), other: ("compiled", "now")}:
            wrong.append(f"half of an answer: {partial}, {left}")
        # Rows as --record reads them: one with less than half of its neighbours in every kind, where C++14 asks a third of C++17.
        rows = [{"row": f"{std} {n}", "check": "lifetime", "target": "x86_64-linux-gnu", "std": std, "seen": "compiled", "result": "passed",
                 "compared": (499 if n == 3 else 1000) * (1 if std < 17 else 3)} for std in (11, 14, 17, 20) for n in range(4)]
        found = sorted(row["row"] for row, _ in too_thin(rows))
        if found != ["11 3", "14 3", "17 3", "20 3"]:
            wrong.append(f"refused as too thin: {found}, not the last of each standard")
    detail = wrong + [f"never seen: {line}" for line in missing]
    good = code == 0 and claims and not detail
    return {"row": "evidence" + (" with a claim too many" if self_test else ""), "check": "evidence", "cases": len(claims),
            "result": "passed" if good else "failed", **({} if good else {"detail": "\n".join(detail[:12]) or f"exit code {code}"})}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="append", choices=CHECKS)
    parser.add_argument("--only", default="", help="toolchains whose name contains this")
    parser.add_argument("--std", type=int, action="append")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=200)
    parser.add_argument("--gen", default=None, help="linkrule-gen; found in build*/ by default")
    parser.add_argument("--jobs", type=int, default=JOBS,
                        help="cases at once")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--share", type=share, default=(1, 1), metavar="I/N",
                        help="only the I-th of N shares, to spread a run over computers; together they are the whole run")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--all-versions", action="store_true", help="every compiler version there is an image of")
    parser.add_argument("--record", nargs="+", metavar=("SHA", "LOG"), help="keep in verify/covered.txt what runs of a commit covered")
    parser.add_argument("--thin", action="append", default=[], metavar="ROW", help="record this row although it compared little")
    parser.add_argument("--write-counts", nargs="*", metavar="COMPILER",
                        help="write verify/counts.txt anew: how much each check asks and leaves out in the cases that are always made. "
                             "With --check and --only a part; COMPILER, as in \"x86_64-linux-gnu clang 23.1\", adds one")
    args = parser.parse_args()
    if os.name == "nt":  # what is started here inherits it: a crash opens no window, the exit code still tells
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    if args.record:
        return record(args.record[0], args.record[1:], args.thin)

    OUT.mkdir(exist_ok=True)
    if args.write_counts is not None:
        gen = pathlib.Path(args.gen).resolve() if args.gen else max(ROOT.glob("build*/**/linkrule-gen*"), key=os.path.getmtime)
        return write_counts(gen, args.check or list(CHECKS), args.only, args.write_counts)
    found, missing = discover(args.only, args.all_versions)
    try:
        return check_all(args, [t for t in found if args.only in t.name], missing)
    finally:
        for place in {t.place for t in found if isinstance(t.place, Container)}:
            place.close()


def chosen_standards(args, tool):
    if args.std:
        return [s for s in tool.stds if s in args.std]
    if isinstance(tool.place, Container) and not args.all_versions:  # one is enough for a run that should not take long
        return [max(s for s in tool.stds if s <= 17)]
    if "/" in tool.version and not args.all_versions:  # a flag of a compiler that is here without it, too
        return tool.stds[-1:]
    return tool.stds


def self_test_standard(stds):
    """Which of these --self-test takes: C++17, or the newest where that is not among them."""
    return 17 if 17 in stds else max(stds)


def share(text):
    i, n = map(int, text.split("/"))
    if not 1 <= i <= n:
        raise ValueError
    return i, n


def optimizations(check, compiled):
    """Whether the rows of a check are without optimization, or there are some with it as well. What Clang's optimizer has to work
    out (`compiled`) always has it."""
    by_optimizer = compiled and CHECKS[check].get("static") and not CHECKS[check].get("ir")
    return [False, True] if CHECKS[check].get("optimized") and not by_optimizer else [False]


def in_share(jobs, i, n):
    """Every job is in exactly one share, whatever is installed. All that break one fact are in the same, as only together
    they tell whether something here can show it; the others go one by one."""
    numbers = {}
    return [job for job in jobs if numbers.setdefault((job[0], job[4]) if job[4] else job, len(numbers)) % n == i - 1]


def check_all(args, found, missing):
    for tool in found if args.list else []:
        print(f"{tool.name}: {tool.target}, {tool.compiler} {tool.version}, C++ {' '.join(map(str, tool.stds))}")
    print("not on this machine: " + (", ".join(missing) or "none"), file=sys.stderr)
    if args.list:
        return 0
    gens = [pathlib.Path(args.gen).resolve()] if args.gen else sorted(ROOT.glob("build*/**/linkrule-gen*"), key=os.path.getmtime)
    gens = [g for g in gens if pathlib.Path(g).suffix in ("", ".exe") and pathlib.Path(g).is_file()]
    evidence = check_evidence(gens[-1], args.self_test) if gens else {"result": "failed"}
    print(json.dumps(evidence), flush=True)
    counted = check_counts(gens[-1], args.check or list(CHECKS)) if gens and not args.self_test else {"result": "passed"}
    if "row" in counted:
        print(json.dumps(counted), flush=True)
        if args.share[0] == 1:  # once for each computer that built a generator
            seeds = check_seeds(gens[-1], args.check or list(CHECKS))
            print(json.dumps(seeds), flush=True)
            counted = seeds if counted["result"] == "passed" else counted
    if not gens or not found:
        print("no linkrule-gen built" if not gens else "no toolchain matches", file=sys.stderr)
        return 2
    jobs = [(c, t, s, o, None) for c in args.check or CHECKS for t in found
            if {"object", "static", "tables"} & CHECKS[c].keys() or not t.object_only for s in chosen_standards(args, t)
            if re.search(CHECKS[c].get("targets", ""), str(t))
            and (s >= 14 or not re.search(CHECKS[c].get("headers_need_14", "^$"), str(t) + " compiled" * t.object_only))
            for o in optimizations(c, t.object_only)]
    untested = set()
    if args.self_test:
        # With a flag a compiler is only asked for what the flag changes, by the checks that have a mistake for it.
        untested = {(c, t.name) for c, t, *_ in jobs if "/" not in t.version or any("/" in who for who in CHECKS[c]["facts"].values())}
        jobs = [(c, t, s, o, fact) for c, t, s, o, _ in jobs for fact, who in (CHECKS[c]["facts"] | ANSWER_PARTS.get(c, {}) | dict.fromkeys(LOSSES[:5], "")).items()
                if s == SELF_TEST_STANDARD.get(fact, self_test_standard(chosen_standards(args, t))) and ("/" in t.version) == ("/" in who)
                and re.search(who, str(t) + (" compiled" if t.object_only and not CHECKS[c].get("object") else ""))
                and o == (True in optimizations(c, t.object_only) and not re.search(UNOPTIMIZED.get(fact, "^$"), str(t)))]
    own = {}  # the mistakes of a check itself: those of every check say nothing about its answers
    for job in jobs if args.self_test else []:
        if job[4] in CHECKS[job[0]]["facts"]:
            own.setdefault((job[0], job[1].name), []).append(job)
    untested -= own.keys()
    jobs = in_share(jobs, *args.share)
    unproven = {pair for pair, theirs in own.items() if not set(theirs).isdisjoint(jobs)}  # by this share, until one is noticed or a row fails

    def finished(job, ask):
        """The row that ask() gives, or a failed one, printed."""
        try:
            row = ask()
        except Exception as why:  # fails this row, and the others still run
            row = {**start_row(*job), "result": "failed", "detail": str(why)}
            if not isinstance(why, Unreachable):  # a mistake in here
                row["detail"] = "".join(traceback.format_exception_only(why)).strip().splitlines()[-1]
                traceback.print_exception(why)
        if row["result"] != "unused" and job in own.get((job[0], job[1].name), []):
            unproven.discard((job[0], job[1].name))
        print(json.dumps(row), flush=True)
        return row
    failed, answered, unused, noticed = (evidence["result"] == "failed") + (counted["result"] == "failed"), 0, set(), set()
    print(PLANNED.format(len(jobs)), flush=True)
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        cases = {pool.submit(run_case, gens[-1], c, t, s, o, args.seed, args.count, b): (c, t, s, o, b) for c, t, s, o, b in jobs}
        for case in concurrent.futures.as_completed(cases):
            row = finished(cases[case], case.result)
            answered += 1
            failed += row["result"] == "failed"
            if "fact" in row:
                (unused if row["result"] == "unused" else noticed).add((row["check"], row["fact"]))
    # A share whose own mistakes for a check and toolchain are all unused borrows those of the others, until one is noticed.
    for pair in sorted(unproven):
        for job in own[pair]:
            if pair in unproven and job not in jobs:
                failed += finished(job, lambda: run_case(gens[-1], *job[:4], args.seed, args.count, job[4]))["result"] == "failed"
    for check, name in sorted(untested | unproven):
        print(f"{check} notices no mistake of its own for {name}: nothing shows that it finds a wrong answer there", file=sys.stderr)
    for check, fact in sorted(unused - noticed):
        print(f"not tested here: {check} without {fact}, no toolchain on this machine can show it", file=sys.stderr)
    print(f"{len(jobs) + 1 - failed} of {len(jobs) + 1} {'did not fail' if args.self_test else 'passed'}", file=sys.stderr)
    print(f"{answered} of {len(jobs)} planned rows have a result", file=sys.stderr)
    return 1 if failed or untested or unproven or not jobs or answered != len(jobs) else 0


if __name__ == "__main__":
    sys.exit(main())
