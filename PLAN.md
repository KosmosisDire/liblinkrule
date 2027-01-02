# Plan

**Goal:** a generic, dependency-free C++11 library that encodes the C and C++ binary interface for all major compilers
and platforms, so a language can link to C++ and be linked from it. Correctness is shown against real compilers.

## Shape
- **Core** (`include/`, `src/`): description in, answer out. Itanium and Microsoft C++ ABIs.
- **Verification** (`verify/`): see docs/verification.md.
- **Headers module** (`headers/`, optional, needs Clang's libraries): C/C++ headers to the core's model. Later also generated C++
  for what has no symbol to link to (templates, inline functions).

## Decisions
- **C++ versions.** The binary interface mostly follows the compiler and its version, not the C++ standard; that is why old
  binaries keep working. The standard matters in a few places (`noexcept` in names since C++17, `char8_t`,
  `[[no_unique_address]]`, what counts as an aggregate). So there is one implementation of each rule, reading named
  facts; only `facts_for` compares versions. No per-version copies.
- **The core itself is C++11**, so any project that can use what it describes can also build it.
- **Exceptions** become returned values at the boundary. A generated C++ wrapper catches and fills a generic result (state,
  value or error storage) whose layout the library reports, so a result type in any language can map onto it. Native
  unwinding is out of scope for now.
- **Headers are the only input.** Nothing is read out of library files or debug info (decided with the human, 29 Dec): a
  library comes with its headers, and a bare binary cannot tell sizes, fields or C signatures.
- **Headers are read through Clang's C++ interface**, not libclang or its JSON:
  1. libclang does not show the value of `#pragma pack`, nor `trivial_abi`, ABI tags, `empty_bases` and
     `[[msvc::no_unique_address]]`, nor implicit special members, nor template arguments that are addresses, packs, templates or
     class values.
  2. A class made from a template comes without its methods and constructors there.
  3. `-ast-dump=json` has types only as text, lacks some of the same, and is 442 MB for `<string>`.
  4. The C++ interface shows all of it, also what Microsoft's pointers to members depend on.
  5. The price: LLVM's development files, C++17 inside `headers/`, and an interface that changes with each LLVM version. The public
     header names nothing of Clang.
- **Standard library types** (`std::string`...) are read from the real headers, never hard-coded: they change with the
  library and its flags.
- **Fern** is the first user; it needs answers for a VM (registers and stack) and for LLVM (types and attributes).
- **Apple's Clang counts only for Apple's systems.** For Windows, Linux and Android it is declined: software there is built
  with LLVM's own Clang, and Apple's differs in small ways that nobody would meet (coordinator, 29 Dec).
- **Real use before edge cases** (the human, 31 Dec). What counts is that real, complex C++ libraries, built by Visual Studio, GCC or
  Clang, link and run. A shape that no real library's headers have is declined and nobody looks for its rule: never a wrong answer, but no
  probes, random cases or stricter checks for it either. What stops the most real functions is repaired first.
- **A model is asked many times** (the human, 31 Dec): what was worked out about a class stays for the next question, in one object that the
  caller keeps as long as the model (`Session`). What was read from headers can stay in a file; it is taken again only if every header, the request, our reader's own sources and Clang's
  version are the same, by their contents and not by dates (coordinator, 31 Dec).
- **Wrappers in the other direction**, C++ that calls the language: the same writer with a second head; the language implements the same C
  function. `noexcept` functions are refused, and the original exception is not kept: what is thrown is always the user's type.
- **Finished branches go to main together** with one full run on GitHub, not one each (coordinator, 31 Dec).
- **Calypso** only runs tests, never agents.
- One thread, one purpose (the human, 1 Jan): named after it, archived when it is merged. New work gets a new thread; what the next one has to know stands in docs/.
- Functions that are `static` in a header get wrappers, though they have no symbol (coordinator, 1 Jan): any C++ program can call them, and OpenCV's basic operators are such.

## Order
Platforms: Windows x64, Linux x64 and arm64, macOS arm64 and x64, then wasm32, Windows arm64, x86-32, Android, iOS,
arm32, riscv64.

1. [x] Model, facts, harness, built-in types
2. [x] Record layout · call plans · symbol names
3. [x] Names of compiler-made symbols · virtual tables · type info · LLVM view · object lifetime · member pointers
4. [x] Evidence table that turns unverified answers into errors
5. [x] Headers module, `Session` · [ ] wrappers, exceptions as results, standard library types: done, go to main with 6
6. [ ] Real C++ libraries end to end: seven run with Visual Studio, four of them with GCC and Clang, too; Macs being tested. Then the C API, from
   what these programs called
7. [ ] Remaining platforms

## Evidence (step 4)
Decided by the coordinator on 29 Dec: a caller must be able to trust an answer without reading our test logs.
- One table says what was seen: target, compiler, range of versions, standards, and for each kind of answer (scalars, layout,
  calls, names, tables, type info, LLVM view) whether programs ran, whether it was only compiled, or nothing.
- By default a question outside of it is `Errc::Unverified`, and the message says what the nearest confirmed thing is.
- A caller can accept unseen answers for a target by saying so in `Target`, because compilers rarely change and a new version
  of GCC must not stop a project. It is their decision then, and visible in their code. What is known wrong stays declined.
- The table is not written from memory: `run.py` reports what it covered, and a check fails if the table claims more.
- What is cheap to cover is covered before it is declined: C++23, musl (an Alpine image), iOS and Android and more versions of
  Clang for Windows and MinGW as compile-only targets.
- Decided on 30 Dec: a range of versions has no gaps, every release in it was seen, because neighbours do differ (cl 19.50 and
  19.52, Clang 17 and 18). Calls count only where programs ran, so they stay refused on iOS and Android until something runs there.

## Object lifetime (step 3)
Decided on 30 Dec:
- A Microsoft complete object is destroyed with `??1` and then its virtual bases, not with `??_D`: that one exists only in files
  that needed it, so a library may not contain it.
- Constructors and destructors are ordinary call plans with hidden arguments; there is no second way of calling.
- Member pointers are a piece of work of their own: they share almost nothing with the rest.

## Member pointers (step 3)
Decided on 30 Dec:
- `Record` says where the size of its member pointers was needed first (before, inside or after the class), which decides the form: it cannot
  be seen from the class, and a wrong guess would be silent.
- Conversion through a virtual base is refused for every compiler. It is not C++, and only cl takes it.
- Where cl converts wrongly, the answer is the value that works in cl's own code, and the check proves both in one program.

## Wrappers (step 5)
Decided on 30 Dec, the design is docs/wrappers.md on `t/wrappers`:
- The library writes C++ source that the user compiles with the library's own compiler. Each wrapper has a C signature and fills a result in the
  caller's memory: a state, and the value or a copy of the exception's text. The layout is reported, and a caller may give their own.
- The exception itself is not kept for now: the text is enough to report, and a later field breaks nobody, as the layout is reported.
- First the way towards C++ with its check, then C++ calling the language, on a branch of its own.

## C API (step 5)
Decided on 1 Jan, the design is docs/c-api.md on `t/c-api`:
- One thin layer in C11 over the public C++ functions: it converts and decides nothing. The session owns all it gives out, every call that can fail
  returns a status, and no exception leaves it. `headers/client.cpp` moves onto it alone, so every real library checks it.
- The host reads structs, no getters. Until 1.0 a host is compiled with the header of its library, and `lr_open` refuses another one: a struct
  that grows in an array would move all behind it.
- Describing classes by hand waits until a host without headers asks for it. `AbiFacts` stays out for good.
