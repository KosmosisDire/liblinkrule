# The map

| Part | Where | Owns | Used by | Should also be used by |
|---|---|---|---|---|
| Facts | `src/target.cpp`, `facts_for` | Every decision that depends on processor, OS, compiler, version or C++ standard. Nothing else may look at them | all rules | |
| Declaration model | `include/linkrule/model.hpp` | What C and C++ declarations look like, without any target | all rules, `verify/` | headers module |
| Comparing types | `src/model.cpp`, `same_type`, `same_parameters` | Whether two types are one, and whether two functions take the same parameters. Pointers to types say less: function types keep qualifiers as written | overriding, results in virtual tables | headers module |
| Result | `include/linkrule/result.hpp` | Answer or reason | all queries | |
| Call plans | `src/call.cpp`, `call_plan` | Where arguments, hidden arguments and results travel: a convention is data (`Rules`), a processor's document sorts a value into a `Shape`, one `Assigner` hands out the places | calls check | LLVM view, wrapper generator |
| Call stubs | `verify/stubs.cpp`, `add_stubs` | The assembly that loads and records registers and stack, per processor. The library itself never calls anything | calls check | object lifetime and vtable checks that call through a plan |
| Runtime of the calls check | `verify/calls_runtime.hpp` | Drives the stubs from a plan and compares only the places it names | calls check | the same |
| Layout | `src/layout.cpp`, `record_layout`, `layout_of` | Sizes, alignment, offsets; what a class may contain | traits, calls, virtual tables | names (member pointers) |
| Class layout, Itanium | `src/layout_itanium.cpp` | Bases, fields, all three bit-field rules outside Microsoft's compiler | layout | |
| Class layout, Microsoft | `src/layout_microsoft.cpp` | The same for its compiler, with vbtable pointers and vtordisps | layout, virtual tables | |
| Empty classes at one address | `src/empties.hpp` | No two empty classes of one type may meet | both class layouts | |
| Class traits | `src/traits.cpp`, `record_traits` | Which special members a class has, what is trivial, empty, plain data, abstract, how it is passed (`Records::calls`) | layout, calls, virtual tables | object lifetime, wrapper generator |
| Classes in one query | `src/records.hpp` | One memo of layouts and traits, so nested types are worked out once and by one path; what only the rules need of a layout (nonvirtual size, primary base, vtordisps) | layout, traits, calls, virtual tables | any rule that asks about many classes |
| What a class inherits | `src/records.hpp`: `inheritance_of`, `has_virtual_bases`, `has_virtual_functions`, `collect_bases`, `collect_virtual_bases`, `member_pointer_form` | One answer to what is virtual, and to which form a Microsoft member pointer has | layout, Microsoft names, virtual tables | calls |
| Names | `src/names.hpp`, `symbol_of` | Every symbol: fixed text with encoded types and declarations between. `src/names.cpp` has C names and the long form, `names_itanium.cpp` and `names_microsoft.cpp` one encoder each, with substitutions and back-references in one place | functions, variables, constructors, operators, compiler-made symbols | exceptions (throw info) |
| Compiler-made symbols | `src/special_names.cpp`, `symbol_name` of a `SpecialSymbol` | Which pieces make the name of a table, type info, guard variable, reference temporary, thread wrapper or thunk. Offsets come from the caller, never from a layout here | virtual tables | type info |
| Overriding | `src/overriders.hpp`: `Subobjects`, `final_overriders`, `find_overridden`, `find_origins` | Which base subobjects a class has, and which function overrides which in them | abstract classes in traits, vtordisps in Microsoft's class layout, virtual tables | |
| Virtual tables | `src/vtables.cpp`, `virtual_tables` and `virtual_call`; `vtables_itanium.cpp` and `vtables_microsoft.cpp` build them | What is in every table and where, how to call through one, what a thunk adjusts. `TableContext` has the one memo, `PlacedSubobjects` the places of all bases. Fills a `SpecialSymbol` for each name and never writes one itself | special check | type info, constructors and destructors, member pointers, wrapper generator |
| Random choices | `verify/generate.hpp`, `Random` | Seeded numbers that are the same on every computer | records, names, special and calls checks | every check |
| Test declarations | `verify/generate.hpp`, `Declarations` | Making namespaces, classes and functions in the model and in the program at once | names and special checks | |
| Test classes | `verify/generate.cpp` | Every small class (hierarchies, bit-fields, special members, overlapping fields, virtual tables) and random larger ones; what is not C++, by what the compiler really accepts (`Request::real`), goes to the compiler to be refused (`forbidden()`) | records, calls, tables and vtables checks | names check |
| C++ spelling | `verify/emit.cpp` | Turning the model into C++ source: types, declarations, templates, definitions; the comparisons, done when run or, with `LR_STATIC`, by Clang's optimizer; the macros and helpers every program starts with | every check | wrapper generator (move to `src/` then) |
| Toolchains | `verify/run.py`, `discover`, `Toolchain` and `Here` | Finding, invoking and running every compiler, and judging a check by its program or by the symbols of its object file, or by the tables in its assembly (`read_tables`), or for targets that can only be compiled for by what the optimizer finds. A place (`Here`, `Wsl`, `Container`) says how a command gets there and what files are called there; nothing else may know | every check, CI | |
| What a check must notice and may decline | `verify/run.py`, `CHECKS` and `DECLINED` | Per check the facts and for whom they matter, and how much the library may decline, judged by `declined_too_much` alone | every check, CI | |

## Known inconsistencies
