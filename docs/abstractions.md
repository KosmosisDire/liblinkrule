# The map

| Part | Where | Owns | Used by | Should also be used by |
|---|---|---|---|---|
| Facts | `src/target.cpp`, `facts_for` | Every decision that depends on processor, OS, compiler, version or C++ standard. Nothing else may look at them | all rules | |
| Declaration model | `include/linkrule/model.hpp` | What C and C++ declarations look like, without any target | all rules, `verify/` | headers module |
| Comparing types | `src/model.cpp`, `same_type`, `same_parameters` | Whether two types are one, and whether two functions take the same parameters. Pointers to types say less: function types keep qualifiers as written | class traits (overriding) | vtables, headers module |
| Result | `include/linkrule/result.hpp` | Answer or reason | all queries | |
| Layout | `src/layout.cpp`, `record_layout`, `layout_of` | Sizes, alignment, offsets; what a class may contain | traits | calls, names (member pointers), vtables |
| Class layout, Itanium | `src/layout_itanium.cpp` | Bases, fields, all three bit-field rules outside Microsoft's compiler | layout | |
| Class layout, Microsoft | `src/layout_microsoft.cpp` | The same for its compiler, with vbtable pointers and vtordisps | layout | vtables |
| Empty classes at one address | `src/empties.hpp` | No two empty classes of one type may meet | both class layouts | |
| Class traits | `src/traits.cpp`, `record_traits` | Which special members a class has, what is trivial, empty, plain data, abstract, how it is passed | layout | calls, vtables, object lifetime, wrapper generator |
| Classes in one query | `src/records.hpp` | One memo of layouts and traits, so nested types are worked out once and by one path; what only the rules need of a layout (nonvirtual size, primary base, vtordisps) | layout, traits | any rule that asks about many classes |
| What a class inherits | `src/records.hpp`: `inheritance_of`, `has_virtual_bases`, `has_virtual_functions`, `collect_bases`, `collect_virtual_bases`, `member_pointer_form` | One answer to what is virtual, and to which form a Microsoft member pointer has | layout, Microsoft names | vtables, calls |
| Call plans | `src/call.cpp` | Where arguments and results travel | | LLVM view |
| Names | `src/names.hpp`, `symbol_of` | Every symbol: fixed text with encoded types and declarations between. `src/names.cpp` has C names and the long form, `names_itanium.cpp` and `names_microsoft.cpp` one encoder each, with substitutions and back-references in one place | functions, variables, constructors, operators, compiler-made symbols | exceptions (throw info) |
| Compiler-made symbols | `src/special_names.cpp`, `symbol_name` of a `SpecialSymbol` | Which pieces make the name of a table, type info, guard variable, reference temporary, thread wrapper or thunk. Offsets come from the caller, never from a layout here | | vtables, type info, thunks |
| Random choices | `verify/generate.hpp`, `Random` | Seeded numbers that are the same on every computer | records, names and special checks | every check |
| Test declarations | `verify/generate.hpp`, `Declarations` | Making namespaces, classes and functions in the model and in the program at once | names and special checks | vtable checks |
| Test classes | `verify/generate.cpp` | Every small class (hierarchies, bit-fields, special members, overlapping fields) and random larger ones; what is not C++ goes to the compiler to be refused (`forbidden()`) | records check | calls, names and vtable checks |
| C++ spelling | `verify/emit.cpp` | Turning the model into C++ source: types, declarations, templates, definitions; the comparisons, done when run or, with `LR_STATIC`, by Clang's optimizer; the macros and helpers every program starts with | every check | wrapper generator (move to `src/` then) |
| Toolchains | `verify/run.py`, `discover`, `Toolchain` and `Here` | Finding, invoking and running every compiler, and judging a check by its program or by the symbols of its object file, or for targets that can only be compiled for by what the optimizer finds. A place (`Here`, `Wsl`, `Container`) says how a command gets there and what files are called there; nothing else may know | every check, CI | |

## Known inconsistencies
