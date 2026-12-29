# The map

| Part | Where | Owns | Used by | Should also be used by |
|---|---|---|---|---|
| Facts | `src/target.cpp`, `facts_for` | Every decision that depends on processor, OS, compiler, version or C++ standard. Nothing else may look at them | all rules | |
| Declaration model | `include/linkrule/model.hpp` | What C and C++ declarations look like, without any target | all rules, `verify/` | headers module |
| Result | `include/linkrule/result.hpp` | Answer or reason | all queries | |
<<<<<<< HEAD
| Layout | `src/layout.cpp` | Sizes, alignment, offsets, class traits | | calls, names (member pointers), vtables |
| Call plans | `src/call.cpp` | Where arguments and results travel | | LLVM view |
| Names | `src/names.cpp` | Symbols | | vtables and type info |
| C++ spelling | `verify/emit.cpp` | Turning the model into C++ source | every check | wrapper generator (move to `src/` then) |
=======
| Layout | `src/layout.cpp` | Sizes, alignment, offsets | | calls, names (member pointers), vtables |
| Class traits | `src/traits.cpp`, `record_traits` | Which special members a class has, what is trivial, plain data, abstract, how it is passed | layout | calls, vtables, object lifetime, wrapper generator |
| Classes in one query | `src/records.hpp` | One memo of layouts and traits, so nested types are worked out once and by one path | layout, traits | any rule that asks about many classes |
| Call plans | `src/call.cpp` | Where arguments and results travel | | LLVM view |
| Names | `src/names.cpp` | Symbols | | vtables and type info |
| Test classes | `verify/generate.cpp` | Every small class and random larger ones, only valid C++ | records check | calls, names and vtable checks |
| C++ spelling | `verify/emit.cpp` | Turning the model into C++ source: types and definitions | every check | wrapper generator (move to `src/` then) |
>>>>>>> origin/main
| Toolchains | `verify/run.py`, `discover` | Finding, invoking and running every compiler | every check, CI | |

## Known inconsistencies
