# The map

| Part | Where | Owns | Used by | Should also be used by |
|---|---|---|---|---|
| Facts | `src/target.cpp`, `facts_for` | Every decision that depends on processor, OS, compiler, version or C++ standard. Nothing else may look at them | all rules | |
| Declaration model | `include/linkrule/model.hpp` | What C and C++ declarations look like, without any target | all rules, `verify/` | headers module |
| Comparing types | `src/model.cpp`, `same_type`, `same_parameters` | Whether two types are one, and whether two functions take the same parameters. Pointers to types say less: function types keep qualifiers as written | class traits (overriding) | vtables, headers module |
| Result | `include/linkrule/result.hpp` | Answer or reason | all queries | |
| Layout | `src/layout.cpp` | Sizes, alignment, offsets | | calls, names (member pointers), vtables |
| Class traits | `src/traits.cpp`, `record_traits` | Which special members a class has, what is trivial, empty, plain data, abstract, how it is passed | layout, Microsoft names (empty bases) | calls, vtables, object lifetime, wrapper generator |
| Classes in one query | `src/records.hpp` | One memo of layouts and traits, so nested types are worked out once and by one path | layout, traits | any rule that asks about many classes |
| What a class inherits | `src/records.hpp`, `inheritance_of`, `has_virtual_bases`, `has_virtual_functions` | One answer to which form a Microsoft member pointer has, and to what is virtual | layout, Microsoft names | vtables, calls |
| Call plans | `src/call.cpp` | Where arguments and results travel | | LLVM view |
| Names | `src/names.hpp`, `symbol_of` | Every symbol: fixed text with encoded types and declarations between. `src/names.cpp` has C names and the long form, `names_itanium.cpp` and `names_microsoft.cpp` one encoder each, with substitutions and back-references in one place | functions, variables, constructors, operators | vtables, type info, thunks, guard variables |
| Random choices | `verify/generate.hpp`, `Random` | Seeded numbers that are the same on every computer | records and names checks | every check |
| Test classes | `verify/generate.cpp` | Every small class and random larger ones, only valid C++ | records check | calls, names and vtable checks |
| C++ spelling | `verify/emit.cpp` | Turning the model into C++ source: types, declarations, templates, definitions, and the macros and helpers every program starts with | every check | wrapper generator (move to `src/` then) |
| Toolchains | `verify/run.py`, `discover`, `Toolchain` and `Here` | Finding, invoking and running every compiler, and judging a check by its program or by the symbols of its object file. A place (`Here`, `Wsl`, `Container`) says how a command gets there and what files are called there; nothing else may know | every check, CI | |

## Known inconsistencies
