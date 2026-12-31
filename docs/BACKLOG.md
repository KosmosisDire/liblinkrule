# Backlog

## Working now
- Every check says what it looked at. A program counts
  what it compares and prints it, `run.py` compares that with the generator's number, what the library declines is counted in
  every check, and each of the audit's planted mistakes that passed is in the self-test. Also a seed that gives the same programs
  whichever compiler built the generator. The cases that are always made have exact numbers in `verify/counts.txt`
- Headers module (PLAN.md, step 5), first piece: a reader in `headers/` that turns C and C++ headers into the core's model, compared with
  Clang for every class and function in real headers. In a directory of its own, so it does not wait for the others
- `void v()` overrides `void v() __restrict`: on main it does not, so tables, thunks and calls of such classes are wrong there. Repaired on
  `t/gaps-shown-by-real-headers-feef-review`, with the vcall offsets that Clang then keeps for both
- Random classes with seeds 2 and 3 on every system, 4 on Windows: no wrong answer. What failed were mistakes of the checks and a crash of
  libstdc++'s own `dynamic_cast` with MinGW; the last two repairs come with the branch for cl 19.30 to 19.42
- Every check with cl 19.30 to 19.42, the compilers of most Visual Studio 2022 installations, which are all refused today. On GitHub's
  windows-2022 machine, where the installer adds 19.30, 19.34, 19.36, 19.38, 19.40 and 19.42, three of them in 4 to 5 minutes
- Wrappers: C++ source that any language can call by a C signature, with exceptions as returned results (PLAN.md, "Wrappers"). First the
  writer of C++ types moves from `verify/` into the core

## Next
- The other points of "Known inconsistencies", in one piece, when no other branch is open in `src/`
- Last full run of everything on one commit of main: empty `verify/covered.txt` first and `--record` all of it, so that no answer is
  older than its check, has a version without its minor one or names a commit of a branch that is gone. Then let `--record`
  refuse logs that do not say how many rows they planned, and name the checks whose sources (`verify/*.cpp`) changed since that
  commit: those have to be recorded again
  It also replaces what is too old: all 354 rows of `verify/covered.txt` with `scalars`, `records`, `vtables`, `tables`, `typeinfo`,
  `casts`, `names` or `special` are of commits before these checks counted what they compare. Until then they stay, unless
  counting shows that a check passed over something a row claims; so far it has not.
- The self-test of GCC 5 to 8 on GitHub or with Docker. It plans rows for 5 and 6 now, in C++14; which facts they cannot show is from the
  generator alone, and no program has shown the others there yet

## Refused by default, because no compiler was seen
`python verify/run.py --all-versions` or a machine that has it, then `--record`, then a row in `src/evidence.cpp`, whose table is
what counts (`linkrule-gen evidence`):
- Constructors, destructors and arrays wherever programs did not run, as for function calls below, and with GCC 13 for MinGW and
  Clang 22 for Windows and MinGW, whose runs were before `--record` could read them
- Function calls and calls of virtual functions wherever programs did not run: iOS, Android, Windows on arm64, Clang for macOS,
  Clang for Windows and MinGW other than 20 and 22, Apple's Clang 21 on x64 and 17 on arm64
- Pointers to members with GCC 13 for MinGW and with Clang 22 for macOS, iOS, Android and Windows on arm64. How one is used, also wherever
  programs did not run, as for function calls below, and with Clang 22 for Windows and MinGW
- LLVM views: Windows on arm64
- C++23 with cl 19.29, C++11 with cl, C++26
- Whole targets: riscv64, arm32, i686, wasm32, cl and MinGW on Windows arm64, GCC for Apple's systems, Clang with musl
- Versions: MinGW GCC other than 13 and 15, cl other than 19.29, 19.43, 19.44, 19.50 and 19.52, GCC before 5 (7 on arm64), Clang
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
- More compiler flags that change the interface, beside /permissive in `Target::flags` (/Zc:referenceBinding, without which `T&` takes a temporary; /vd,
  -mavx on macOS, /Zp, /vmg, /vmm, /vms and /vmv with `#pragma pointers_to_members`, -fpack-struct, -fshort-enums...) as part of Target
- C API
- Real C++ libraries used end to end
- wasm32, Windows arm64, x86-32, Android, iOS, arm32, riscv64
