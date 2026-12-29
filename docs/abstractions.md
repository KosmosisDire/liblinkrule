# The map

| Part | Where | Owns | Used by | Should also be used by |
|---|---|---|---|---|
| Facts | `src/target.cpp`, `facts_for` | Every decision that depends on processor, OS, compiler, version or C++ standard. Nothing else may look at them | all rules | |
| Declaration model | `include/linkrule/model.hpp` | What C and C++ declarations look like, without any target | all rules, `verify/` | headers module |
| Result | `include/linkrule/result.hpp` | Answer or reason | all queries | |
| Layout | `src/layout.cpp` | Sizes, alignment, offsets, class traits | | calls, names (member pointers), vtables |
| Call plans | `src/call.cpp` | Where arguments and results travel | | LLVM view |
| Names | `src/names.cpp` | Symbols | | vtables and type info |
| C++ spelling | `verify/emit.cpp` | Turning the model into C++ source | every check | wrapper generator (move to `src/` then) |
| Toolchains | `verify/run.py`, `discover` | Finding, invoking and running every compiler | every check, CI | |

## Known inconsistencies
