# Backlog

## Working now
- **Real libraries** (`t/real-libraries`): the names of every public function looked up in libraries that Visual Studio and GCC built, then
  programs that use them. The result is a table, and a list of what is declined, ordered by how many real functions it stops
- **Many questions, one model** (`t/many-questions-one-model-3b4c`): layouts and traits are worked out once for a model, not for each question
- **One branch with everything that is finished**, for one full run: Clang 18's names, all of Visual Studio 2022 (cl 19.30 to 19.42), and the
  class rules that real headers needed: order of cl's virtual tables, what is trivial, `#pragma vtordisp`, `volatile` and `__restrict`,
  `/permissive-`, `_Atomic`, `__unaligned`, GCC 5's `explicit`
- **Headers module** (`t/headers-module-9d5e`): done, goes to main behind that branch. Next in it: which functions have a symbol, values of enumerators, then
  default arguments and macros
- **Wrappers** (`t/wrappers`, the other direction `t/wrappers-back`): pass on every system, go to main behind the headers module

## Next
- What the table of real libraries shows (docs/verification.md), first what stops functions of most libraries: template parameters that are
  `auto` or whose type depends on another (4), classes that are incomplete in a call (3), friends that only a class defines, as most
  `operator==` with GCC (2), signatures that depend on an expression in GCC's names (2), private and protected types (2)
- A check for `Defines` and `DefinesOwn`, the wrappers where C++ calls the language (`t/wrappers-back` has only what was tried by hand)
- C API, from what the programs with real libraries called
- "Known inconsistencies" in docs/abstractions.md, in one piece, when no other branch is open in `src/`
- Before the first release: one full run of everything on one commit of main, with `verify/covered.txt` written anew by `--record`

## Refused by default, because no compiler was seen
`python verify/run.py --all-versions` or a machine that has it, then `--record`, then a row in `src/evidence.cpp`, whose table is
what counts (`linkrule-gen evidence`):
- Constructors, destructors and arrays wherever programs did not run, as for function calls below, and with Clang 22 for
  Windows and MinGW, whose runs were before `--record` could read them
- Function calls and calls of virtual functions wherever programs did not run: iOS, Android, Windows on arm64, Clang for macOS,
  Clang for Windows and MinGW other than 20 and 22, Apple's Clang 21 on x64 and 17 on arm64
- Pointers to members with Clang 22 for macOS, iOS, Android and Windows on arm64. How one is used, also wherever
  programs did not run, as for function calls below, and with Clang 22 for Windows and MinGW
- LLVM views: Windows on arm64
- C++23 with cl 19.29 to 19.42, C++11 with cl, C++26
- Whole targets: riscv64, arm32, i686, wasm32, cl and MinGW on Windows arm64, GCC for Apple's systems, Clang with musl
- Versions: MinGW GCC other than 13 and 15, cl before 19.29, 19.45 to 19.49 and 19.51, GCC before 5 (7 on arm64), Clang
  before 7 (11 on arm64), GCC for musl other than 14, Clang other than 18 and 20 to 22 for macOS, iOS, Android and Windows on arm64,
  Apple's Clang other than 17 and 21, everything newer

## Open in finished parts
- Symbol names, what is still refused: templates whose signature the model cannot express (decltype, constraints,
  `auto` parameters, and what `TemplateArg::unlike_param` marks), Microsoft anonymous namespaces and 32-bit names, vectorcall and
  32-bit conventions in Itanium names, deduced results in Microsoft names of cl before 19.29,
  names in nested blocks, names that have or lose the ABI tags of a deduced result by what comes first in the file
  (docs/verification.md). With GCC 5 and 6 also some names whose types have ABI tags (several, a tagged
  template, or in local names and conversions). `__unaligned`: `int* __unaligned`, beside `&` or `&&` behind a member function, on a
  parameter or result itself, in deduced results, behind pointers and references with Clang (whose name depends on typedefs), and with the Itanium ABI (docs/verification.md)
- `_Atomic(T)`, declined: passed or returned by value itself where T is a class, a complex number, a vector, a pointer to member or has 16 bytes; around a class
  without a size (docs/verification.md)
- LLVM views, the `llvm` check: a small value that is widened is only looked at past its own size where it is one part without padding
  (`lr_check_wide`). For the others the value is compared, the widened bits are not, and the row does not say so.
- Calls: a class with a copy constructor of its own that holds a `__m256` or `_Float16` is declined, although it always goes
  by its address
- Compiler-made symbols, what is refused: `thread_local` variables, their guards and the temporaries of `thread_local`
  references on Android and with GCC for Windows (`thread_locals_emulated`: with emulated ones the symbol is
  `__emutls_v.NAME`, which the API level or the build of GCC decides; Target knows neither), temporaries of references with
  cl and GCC before 9 (numbered through the whole file), on Microsoft the guard of a `thread_local` in a function that only
  one file has (with Clang also in the members of a class in it, and where the template arguments, parameters or result
  contain such a class or something in an anonymous namespace), and in a specialization of a template, or a member of
  one, that is not marked inline (an explicit one has another name, and Function does not say which it is), the construction vtable of a base that is
  also in the class's own name with Apple Clang other than 17, thunks with implied ABI tags of GCC 5 and 6
- Compiler-made symbols that have no `SpecialKind` yet: guards of cl with `/Zc:threadSafeInit-` (`??_B`), constructor closures (`??_F`, `??_O`), string literals (`??_C`), what initializes
  and destroys a variable (`??__E`, `??__F`), throw info (`_TI`, `_CT`)

- Virtual tables, declined: with Microsoft's ABI a function in a virtual base that is reached in several ways, if a class on only some
  of them converts its result (with cl also `struct Second : Named, Circle` with
  `clone()`, a shape that libraries have: cl writes the last slot twice, which could be answered once a rule for more than this shape is known), and with Clang for Windows a function whose thunk Clang gets wrong (docs/verification.md);
  with cl only the name and the way to `this` of a thunk with a vtordisp, outside the three cases that are known ("What cl leaves out of a thunk"); an assignment operator that
  nobody wrote and that overrides a virtual one
- Virtual tables, not answered: which file has an Itanium table (the key function). `Function::is_inline` does not say whether
  a function became inline in the class or only at its definition, and compilers and systems treat the second differently
- Constructors, destructors, new and delete, declined: 32-bit targets; a constructor or destructor with a calling convention of its own;
  operators from several bases; a destroying operator delete (C++20); with GCC the cookie of an array without a destructor whose
  class has an `operator delete[]` with size and alignment and none without (docs/verification.md)
- New and delete, not answered: what happens to an array when a constructor throws, the error for a count that is too large, placement
  forms of new, and flags such as `-fsized-deallocation`, or a macOS before 10.12, which turn the size of `delete` on or off
- Type info, declined: 32-bit targets, a class in a function of a template that is not inline, with GCC an incomplete template
  specialization, types whose names or layouts are declined (docs/verification.md)
- Throw info: which place an empty base that cl 19.51 and later moved has in it, the old one (as in type info) or the new one
- Type info, not answered: whether a class has a key function, and so its type info in one file only (`Linking::Shared`)
- Record layout, declined: with Clang 7 for Windows every class that holds a vector outside an array (docs/verification.md)

- Pointers to members, declined: to a member of an empty base that cl 19.51 and later moved inside its class
- Pointers to members whose size cl needed inside the class: declined where the pointer has no room for the way to a base (cl's own is
  wrong there). The headers module has to find such uses and set
  `Record::member_pointers_needed`; the caller has to know of a use before the class
- Pointers to members, declined for cl with virtual bases: to a virtual function in several tables where cl's choice is not known (docs/verification.md,
  "Which table"; the calls themselves work)
- Pointers to members, declined with Clang 7 to 16 for Windows: conversions over several levels of bases, and with 7 and 8 those of data
  pointers with several fields, which these compilers get wrong in constants (docs/verification.md)

## Later
- Names of variable templates, of templates with `auto` or dependent parameters and of signatures with decltype: declined, thousands in real
  headers, but no library was seen to have more than three such symbols, all private (standard libraries and real ones, 30 Dec)
- Run function calls on iOS and Android in a simulator or emulator on GitHub; until then they are refused as unconfirmed
- Record layout, declined today: C's empty structs, bit-fields with their own alignment, virtual
  bases a base inherits privately, `[[msvc::no_unique_address]]` before fields that cl puts on top of others because of it, or with cl from 19.50 on in an empty class below one with virtual functions, virtual bases or
  `#pragma pack` (both in docs/verification.md; in C++20 also with `int : 0` instead of such a field), or on an
  empty class made of several empty ones, or with MSVC before 19.43 (19.29 agrees with the answers for all always-made classes, random ones were not tried); classes above one with only unnamed
  bit-fields with Apple's Clang, whose code contradicts its own layout; with GCC for Windows, packed
  classes with a bit-field wider than its type or with an `alignas` field after a bit-field
- Virtual tables where programs cannot run: the entries are compared, but not `sub_vtts`, `vtordisps` and `vptr_offset`, which only a
  constructor uses
- Class traits, declined with Clang: anonymous unions and structs in others that hold a class with a move written by hand (docs/verification.md)
- Calls: reading `...` in a function of the language's own (`va_arg`): neither the plan nor the LLVM view says how
- Calls, declined: classes with an array without elements that travel by value themselves, not by address (docs/verification.md). The rules of cl, Clang and GCC in C++ were worked
  out in commit 963e6ae, should anybody need them
- Calls, declined: a long double from a `sysv_abi` function by Clang on Windows, which LLVM returns in a way of its own
- The check of the wrappers the other way, C++ functions that call the language (docs/wrappers.md, d), with the audit's mechanism for planted mistakes
- Wrappers: constructors that the class does not have where a class or reference converts (docs/wrappers.md, 2)
- Headers module: the names of variables, operators, constructors, destructors and function templates are only compared with Clang; cl and GCC are asked
  for those of functions whose address a program can take (`headers/check_compilers.cpp`)
- Headers: cl's own `__cpp_*` for each version, as GCC has them in `headers/gcc_macros.hpp`; `cl /Zc:preprocessor /PD /E` prints them. And a
  reason where a header asks `__has_builtin` or `__has_attribute` for something that Clang and the compiler of the library answer differently
- Headers: a reason where `aligned`, `packed`, `ms_struct`, `mode`, `vector_size`, `regparm`, a calling convention, `abi_tag` or
  `trivial_abi` is written and Clang ignores it at that place, because GCC may honour it. Not everything that is ignored: `packed` on a `char`
  and `stdcall` on x64 are ignored by both. `vector_size`, `regparm` and conventions end in the type, not in an attribute
- More compiler flags that change the interface, beside /permissive in `Target::flags` (/Zc:referenceBinding, without which `T&` takes a temporary; /vd,
  -mavx on macOS, /Zp, /vmg, /vmm, /vms and /vmv with `#pragma pointers_to_members`, -fpack-struct, -fshort-enums...) as part of Target
- C API
- Real C++ libraries used end to end
- wasm32, Windows arm64, x86-32, Android, iOS, arm32, riscv64
