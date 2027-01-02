# How the rules are checked

C++ allows endless types, and Microsoft's ABI has no complete public specification, so no test can prove every case.
What can be done is to compare with the compilers themselves, widely, and to refuse to answer where that was not done.
What came out of it is in [Where compilers differ](compilers.md).

    python verify/run.py                # every check, with the compilers of this machine
    python verify/run.py --list         # which those are, what is missing and why
    python verify/run.py --check calls --only windows-x64-msvc --std 17
    python verify/run.py --self-test    # one planted mistake at a time: every check must notice
    python verify/run.py --all-versions # every standard of every image in verify/images.json, 45 GB

1. **The compiler is the judge.** `linkrule-gen` writes a C++ program that holds the library's answers. The real
   compiler for the target compiles it, and it compares each answer with what the compiler did. Expected values are
   never written by hand.
2. **Small cases exhaustively, larger ones at random.** Every combination up to the sizes stated in `verify/generate.hpp` is tried, and seeded
   random cases go beyond that. A failure prints its seed, which gives the same program on every computer. Classes that the library calls
   invalid go into a program of their own, which the compiler has to refuse.
3. **Calls really happen, both ways.** Two small assembly stubs per processor load and store registers and stack only as
   the call plan says. Compiled C++ calls a stub, and a stub calls compiled C++. Everything the plan does not name holds
   garbage, and the programs also run optimized, as only then does a compiler rely on what the ABI promises.
4. **The checks are checked.** `--self-test` makes one fact wrong at a time, and plants mistakes that no fact leads to. Only a line that names the difference
   counts as noticing, not a crash. See [the self-test](#the-self-test).
5. **Real libraries** are used end to end from the library's answers alone: [below](#real-libraries).
6. **Nothing unverified is answered by default.** A question that no passing check has asked for a target returns
   `Errc::Unverified`, unless the caller sets `Target::accept_unverified`.

## What was confirmed
`src/evidence.cpp` has one row for each compiler, its versions and its standards; `linkrule-gen evidence` prints it, and a caller asks with `how_seen()`.

- **The rows are checked, not trusted.** `python verify/run.py --record SHA LOG...` (logs, also GitHub's, or folders of them) keeps what passed in
  `verify/covered.txt`, with the commit. A failure takes away the whole release. Every run begins by comparing the two: a row that claims what
  is not in `covered.txt` fails (`ANSWERS` in `run.py` says which checks each kind of answer needs). The same step asks every public question for every row,
  once as it is and once without that row: then it must refuse.
- **A range of versions has no gaps:** every release in it was seen, a release being a major version of GCC and Clang and a minor one of cl. Neighbours do
  differ (cl 19.50 and 19.52, Clang 17 and 18). Only a minor release of cl inside a row needs no run if the one before and the one after it are
  covered. A minor version of GCC or Clang counts as seen with its major one: no check has found two that differ.
- **Ran or compiled.** Calls, and constructors, destructors and arrays, need programs that ran. Layouts, names, tables, type info, LLVM views, and how a pointer to member is stored,
  made and converted (not how it is used) may be confirmed by what a compiler wrote, for systems whose programs cannot run here. The plan is a question of its own, so on a
  system where nothing ran there is an LLVM view only for a caller who accepts unverified plans.

## Nothing is left out in silence
- Every planned comparison is `compared`, `uncompared` (it cannot be seen) or `miscompiled` (the compiler is known to get it wrong), or the row fails with LOST. What is
  not planned is `declined` by the library or `skipped` by the check, each with a reason. `InvalidInput` for a question that is right fails the row. A program prints its numbers last,
  so one that ends early fails, too.
- `verify/counts.txt` has the exact numbers of the cases that are always made, for every release and standard in `covered.txt`. Every run first asks the generator for
  them without a compiler (the row `counts`), and every row compares its own, whatever its seed and count are. When a change is meant:
  `python verify/run.py --write-counts`, which says for each check what is asked more or less (`FEWER` is what to look at); for a new compiler
  `--write-counts "x86_64-linux-gnu gcc 17"`. The difference is part of the commit.
- What the seed adds is counted apart (`Program::of_seed`), and `LIMITS` in `run.py` says how much of that may be left out: a share twice the largest seen with seeds 1 to 20, and 3 more. A
  reason without a line there may not be added by a seed at all. The row `seeds` holds the generator's own numbers against each other.
- `--record` leaves out a row that compared nothing, and refuses one with less than half of what is usual for the check, unless `--thin ROW` names it. A run says how many
  rows it planned and how many have a result; a log that lacks some is refused.
- A name that a compiler only may write (`allowed`) has to be written at least once for each kind. Tables that it may leave out (`unused_tables`) belong to classes that
  nothing makes an object of; any other table that is missing fails the row.
- **Not noticed:** a question asked twice in place of another one, as the numbers say how much is asked and not what; one of the seed's own that is missing in the program and in `planned`
  alike; and in `calls` and `llvm`, what one seed other than 1 would lose at every count.

### What a compiler gets wrong
`miscompiled` takes out only what the bug itself spoils and counts exactly that. Classes that show it are always made, and the program itself has to prove that the compiler is wrong
and the library right, or the excuse does not count. These are all of them:

| Check | What is wrong | Taken out each time | Asked all the same |
|---|---|---|---|
| `vtables` | [the wrong slot of cl](compilers.md#the-wrong-slot-of-cl): another function runs, or a crash | 1: cl's call through the library's tables | the library's call has to run the last overrider, in cl's tables and in the library's |
| `vtables` | the same, but only the result is wrong | 1: that the library's call gives what cl's gives | the function, its `this`, and all calls through the library's tables |
| `member_pointers` | the same | 1: the number of the slot in cl's thunk, if it is another | cl's own call with the library's pointer, sizes and every conversion |
| `member_pointers` | cl stops with an internal error at a conversion | 3: the converted pointer, its use, and C++'s null | the library's conversion of the same pointer, and its use by cl |
| `member_pointers` | cl or Clang converts a pointer so that it does not lead to the member | 2 to the derived class; 1 back to the base | the library's conversion, both ways |
| `casts` | libstdc++ crashes in a cast with the compiler's own type info | up to 2: `dynamic_cast` and `__dynamic_cast` with the library's | `typeid` of the same object |
| `records` | Clang before 19 stores nothing in a bit-field over a virtual base | 1: that bit-field | the rest of the class |
| `records` | Clang for Windows can crash when it makes the object | the places of the table pointers and of the virtual bases | size, alignment, fields, other bases, traits |
| `records` | GCC 5, 6 and, for classes with a member that is not public, 15 fail to compile the question for the traits | 1: the traits | the rest of the class |
| `calls`, `llvm` | cl 19.30 with `/O2` loses the result of some `__vectorcall` functions | 1: that result | the rest of the call |

## The checks
**`records`** compares sizes, places of fields and bases, traits and how a class is passed, for every small hierarchy, bit-field sequence, set of special members and row of `[[no_unique_address]]` fields. Whether a
class is passed by address is asked with a function that takes it and is called as if it took a pointer.

**`calls`** makes each call over the stubs. Two guards tell a fault of the check from one of the compiler: what surrounds the stub's frame must stay as it was, and so must the caller's
stack while the check's side of a captured call runs. It cannot show what an unwinder needs, or what a flag such as `-mavx` changes (the library declines those vectors).

**`llvm`** compiles functions in LLVM IR that are written from `llvm_call`. LLVM's places are looked at, not only whether values arrive:

| Call | Shows |
|---|---|
| C++ calls LLVM, LLVM calls C++ | Every value and result arrives, with the real compiler on the other side |
| LLVM is called by `lr_invoke`, LLVM calls `lr_capture` | The registers and stack that LLVM uses are those of the plan, with garbage in all others |
| LLVM calls LLVM in one module | The same after inlining, with `-O2` |

- Clang compiles the IR, also where the C++ is for cl or GCC; `llvm` in a row says which version. There is a row with and one without optimization, as LLVM's instruction selectors each place and
  convert values on their own.
- Where no program can run, `judge_places` in `run.py` reads from LLVM's own code where it puts each byte of each part of the plan. Only programs that run show the copies for `byval`,
  what is above a small integer, and `al` in System V calls with `...`; extended results only a Mac shows.
- The argument area belongs to the callee (`CallPlan::stack_used`): `lr_capture` overwrites all of it, and `lr_invoke` guards every byte behind it.
- Constructors and destructors have no C++ here; `lifetime` has it on both sides of the same plans. Not compared: the widened bits of a small value with several parts or padding, and what comes for `...` in a
  function written in LLVM IR.

**`names`, `special`** are compiled and never run: `llvm-nm` lists the symbols of the object file, and one that is missing or extra fails. `special` asks for what compilers make by themselves. Functions that only
start up or clean up their own file are left out by the start of their name (`other_symbols`).

**`tables`** compares every entry of every virtual table, construction table, VTT and vbtable with the compiler's assembly, with the name of each thunk. **`vtables`** runs: each function is called
through every base as C++ does it and as `virtual_call` says. Then the object gets tables filled from `virtual_tables`, and C++ calls those.

**`member_constants`** compares the bytes of constants with the assembly, not for cl, which makes most of them when the program starts. **`member_pointers`** runs: C++ and the
program with nothing but the library's numbers each make, convert and use every pointer, and each uses the other's. Where nothing can run, how one is used or compared is not seen, so
`member_pointer_use` is a question of its own that needs the second check.

**`typeinfo`** compares every field, every text and who shares it with the assembly. **`casts`** runs: the objects get virtual tables and type info made from the library's answers alone, and C++ has to give the
same answers for `dynamic_cast`, `typeid` and `catch` as with its own.

**`lifetime`** makes and destroys each object as C++ does it, and by calls that follow only `structor_call`, `call_plan`, `allocation`, `array_cookie` and `virtual_call`. All four
combinations have to leave the same log and the same bytes, except in padding. Not compared: a constructor of an array that throws, and `new T[n]` with a count that is too large.

### Wrappers
**`wrappers`** declares functions of every kind over many types and has the text of `write_wrappers()` in it twice: with the usual `ResultLayout`, and with places and states that the seed draws. Each wrapper is called
by its C signature nine times: once so that nothing is thrown, and with a `std::exception` and with an `int` at each of the first four places that can throw. Every call compares the state, which function ran, its `this`,
its arguments, the value or the text, how many objects are alive, and that nothing else was written.

- The text has to compile without a warning (the flags are in `run.py`, `Program::strict`), with exceptions and without. With Microsoft's headers Clang needs C++14.
- Texts for a wrong idea of the library must not compile (`Program::refused`), and the library has to refuse what cannot be wrapped (`refusals()`). A constructor that the model describes wrongly
  is not always noticed: [wrappers.md](wrappers.md) says when.
- Where programs cannot run, the text compiles, which holds its sizes and types, and the signatures are compared.

### Without a system
Targets that cannot run here (`object-...` toolchains, `compiled` in the rows) are checked with Clang alone. It needs no headers or linker: its optimizer works out each comparison and
leaves the answer in the assembly. One that is undecided or without an answer fails the row. This confirms Clang's answer for the target, not that of another compiler there.

## The self-test
- Each check has to notice each fact that matters to it, by the cases that are always made (`--count 0`), and at least one mistake of its own for every toolchain it runs on. What a compiler or a standard cannot show
  is in `SILENT` in `run.py` with its reason; its row says `unused`. A fact that no compiler on this machine can show is listed as not tested.
- Mistakes that no fact leads to: wrong answers (`MISTAKES`, `mistaken()` in the checks), a comparison that is lost (`LOSSES`), and, where one comparison looks at several parts of an answer, each part wrong
  alone with all others right (`ANSWER_PARTS`).
- It runs with C++17, or a toolchain's newest standard where it has none (`self_test_standard()`). `has_int128` and `has_complex` are left out: a wrong one declines a type or does not compile.

## The headers module
Real headers go through `read_headers`, and the core answers for every declaration that came out. What the reader declines is in [Reading headers](headers.md).

```
cmake -B build/headers -DLINKRULE_HEADERS=ON -DCMAKE_PREFIX_PATH=<LLVM 18 or 20 with its development files>
cmake --build build/headers --target linkrule-headers-check
python headers/check.py                # every library that is here; --only std-gnu for some
python headers/check.py --self-test    # one planted mistake in the reader at a time
```

- **Clang** says what is declared and what follows from it: sizes, places, traits, names, virtual tables. The walk through Clang's side (`check_clang.cpp`, `check_types.cpp`) shares nothing with the reader.
- **cl and GCC themselves** are asked about what a program can name: classes, enumerations, typedefs, functions whose address it can take, and pointers to virtual functions. The numbers are read from
  the object file. Where the target is cl, only this part says something about cl.
- **What each file has for itself** (`static`, unnamed namespaces, constants) has to be marked so, and the question for its symbol has to be refused. The marks of what the core makes itself, constructors and destructors
  that nobody wrote, are compared, too, also in virtual tables. A class or enumeration whose name the core refuses is counted with the reason.
- **Nothing goes missing:** `check_clang.cpp` counts the declarations by a walk of its own. Each one is compared, declined with a reason that `DECLINED` lists, or is a member of a class that
  says so (`Declaration::members_left_out`). A real compiler that refuses more than a fifth of the questions fails the row.
- **Rows of our own:** `odd` (`headers/odd.py`, small headers that once came out wrong), `surroundings` (nothing of the environment or the current folder is read), `values of ...` (constants, default arguments, macros: only
  Clang says these), `macros of GCC`, `dll` (a program that knows only the symbols and `dll_import` is linked with a DLL), `classes that only classes of calls need`, and `eigen`, which fails if the reader has not ended after two minutes.
- **A model** is written in every row, here and for the real libraries, and opened by `linkrule-open-model` (`verify/open_model.cpp`), which is linked with the core alone: saved again it has to be the same bytes, and everything that
  `verify/answers.cpp` asks, the text of the wrappers included, has to be what came out behind the headers. The self-test cuts a small model at every length and changes every byte. All of that is refused; with a checksum that
  fits again some still open, and are then asked everything.
- **The file that `read_headers` keeps:** the row `saved model` changes what it depends on, one thing at a time, and it must not be taken then.
- **The version of the format:** `verify/c_names.py` fails if the fields or enumerators in a model change and `kFormat` does not.
- On GitHub `.github/workflows/headers.yml` does the same on Ubuntu and on macOS with Apple's SDK.

## Real libraries
`python headers/real.py` calls [`linkrule-bind`](ahead-of-time.md#what-to-make-for-each-target) for a library as any user does, and counts its `list.txt`. Then
a client in LLVM IR, made from `headers/scenarios/NAME.steps` and our answers alone, has to print the same as `NAME.cpp`. So has `linkrule-vm` (`headers/vm.cpp`), which does the same steps from the model alone, without headers or a compiler, as the runtime
of a language: `headers/by_plan.hpp` is the part that a host would copy.

Functions and variables, 2 January 2027. *Wrapper* and *value* need no symbol in the library; *not for C++ either* are those that a C++ program cannot use; *left* are the ones
that this library should be able to answer and does not. Versions and the other compilers are in `headers/libraries.py`:

| Library, with cl 19.43 | Public | Symbol | Table | Wrapper | Value | Not for C++ either | Left | The same client as C++ |
|---|---|---|---|---|---|---|---|---|
| LLVM and Clang 18 | 70281 | 9963 | 78 | 56328 | 1221 | 2063 | 628 | no client |
| LLVM 20.1.8, core and passes | 16326 | 2241 | 38 | 12984 | 380 | 526 | 157 | also Clang; GCC 13 on Linux with LLVM 18 |
| Qt 6.8.3, Core, Gui and Widgets | 54144 | 15912 | 187 | 35146 | 640 | 1240 | 1019 | also Clang, MinGW |
| JUCE 9.0.7, seven modules | 25783 | 6173 | 491 | 18217 | 237 | 268 | 397 | also `/MDd`, Clang; GCC 13 and Clang on Linux, also with libc++; Apple's Clang, both Macs |
| JoltPhysics 5.7.0 | 20484 | 2358 | 170 | 17167 | 312 | 458 | 19 | also Clang, MinGW, GCC 11 on Linux |
| OpenCV 4.12.0, core and imgproc | 7630 | 907 | 76 | 5438 | 13 | 813 | 383 | also Clang, MinGW, GCC 11 on Linux |
| bullet 3.25 | 4648 | 676 | 152 | 3736 | 4 | 78 | 2 | also Clang, MinGW, GCC 11 on Linux |
| Skia m151, static | 4664 | 1293 | 62 | 3014 | 76 | 34 | 185 | also Clang |
| Abseil 20250512.1 | 4088 | 835 | 7 | 2950 | 175 | 67 | 54 | also Clang, MinGW, GCC 11 on Linux |
| Dear ImGui 1.92.5 | 4019 | 1106 | 0 | 2592 | 0 | 311 | 10 | also Clang, MinGW, GCC 11 on Linux |
| nlohmann/json 3.12.0 | 1086 | 0 | 15 | 803 | 175 | 56 | 37 | also Clang, MinGW, GCC 11 on Linux |
| SFML | 1079 | 841 | 16 | 187 | 9 | 26 | 0 | yes |
| spdlog 1.15.3 | 669 | 150 | 6 | 464 | 17 | 28 | 4 | also Clang, MinGW, GCC 11 on Linux |
| yaml-cpp 0.8.0 | 539 | 96 | 9 | 366 | 55 | 11 | 2 | the same |
| Dawn of 23 April 2026, C++ (`dawn`), cl 19.50 | 1639 | 341 | 2 | 1111 | 159 | 2 | 24 | also Clang; GCC 13 on Linux |
| The same, C (`webgpu`), cl 19.50 | 316 | 276 | 0 | 0 | 39 | 1 | 0 | also Clang; GCC 13 on Linux |
| RE2 2025-08-12 | 86 | 41 | 0 | 44 | 1 | 0 | 0 | the same |

Clients for zlib and FLAC++ print the same with cl, too. Most of what is left are overloads that the text of a wrapper cannot tell apart, and functions with a lambda or a class from inside a function in their type.
What [each file has for itself](wrappers.md#what-each-file-has-for-itself) has no symbol and goes through a wrapper: 380 in OpenCV, among them `+` and `==` of `Point` and `Size`. The rows
`..., libraries of ...` mix cl and Clang for Windows, both ways. Clang 20 on Linux runs beside GCC in [WSL](#the-rows-with-gcc-on-linux-in-wsl), and it and Apple's Clang on GitHub (`.github/workflows/real.yml`), where somebody has to start them.

`--self-test` plants mistakes, gives `linkrule-bind` good functions beside broken ones in files of two sizes, puts a program in front of the compiler that breaks or is ended, gives it C headers over a library in C++ and a library that asks a client's classes by `dynamic_cast`, and runs `linkrule-bind-check` (`headers/check_bind.cpp`): examples of what each compiler and linker says, and of who uses what in object files.

- The defines of a library's build have to be given to the reader, since layouts depend on them (`debug` in `libraries.py`): a client that was not told so stops before its first line.
- The reader cannot be told processor flags such as `/arch:AVX2`, so Jolt is built without.
- Jolt's own build gives cl `/fp:fast`, and a program that uses it has no such flag. That does no harm, as `linkrule-bind` links the wrappers behind the library. With the wrappers in front the linker took the inline functions from them, and `linkrule-vm` printed 0.4999991 for 0.5000006; so it did with Bullet and `/MDd`.
- OpenCV with `/MDd` has its classes in a namespace `debug_build_guard` and writes a log with times: the client prints the same with `OPENCV_LOG_LEVEL=ERROR`. On Linux it and Skia hide their symbols even in a static library, so `linkrule-bind` links a [table of addresses](c-api.md#a-static-library-whose-symbols-are-hidden) for `linkrule-vm`.
- JUCE: `LISTS` makes a static library of seven modules, as its own CMakeLists.txt installs none. MinGW is left out, its headers stop it with an `#error`. It is under the AGPLv3: nothing of it belongs into this repository. Constants such as
  `Colours::red`, which each file has for itself, are read through a wrapper. Left with cl are 68 functions whose result is `auto`, and most of the others need a class that the headers only declare, or compare elements that have no `==` or `<`.
- JUCE asks by `dynamic_cast` what the client's own classes are, so `derive` writes their type info (`lr_type_info_of`); the planted mistake `type_info_of_base` gives that of another class. Microsoft's counts addresses from the start of a DLL in 32 bits:
  `linkrule-vm` keeps all of it in one block, which stands for one.
- Windows reads no manifest beside a DLL. JUCE asks for version 6 of `comctl32` in it, so it is embedded (`/MANIFEST:EMBED`); a runtime that loads a library with windows needs the same, or gets error 182.
- Skia comes as the archive that the makers of Aseprite link themselves, for Windows x64, Linux x64 and both Macs; to build it takes depot_tools and GN. Its defines are from `out/Release-*/args.gn` in the archive and from `gn/BUILDCONFIG.gn` and
  `skia_public` in `BUILD.gn` of that commit. `is_trivial_abi = false` matters most: with `true` every `sk_sp` would go in a register, which only Clang can do. On Linux and the Mac the path operations are in `sksg`. Not tried: text, and
  what draws with a graphics processor. Left with Clang are 5.
- A class with a destructor that is passed by value is ended by the function in Microsoft's calls and by the caller everywhere else (`callee_destroys` in the call plan); a wrapper only moves from it, so its caller ends it, too. For the steps
  it is gone then, as after `f(std::move(x))`. The same the other way: what a callback or an override of the client got by value, it ends itself in Microsoft's calls (Dawn's callbacks get an adapter and a device so, an override for spdlog a formatter).
  The planted mistake `ended_by_the_other` swaps the two.
- Dawn comes as the static library that its makers put on GitHub, for Windows x64, Linux x64 and both Macs. A static library needs the C++ library of its compiler or a later one (`least` in its `Archive`): this release, the last on Windows
  that cl 19.50 links, needs cl 19.44 or GCC 13. So cl 19.43 is left out, `real.py` takes the next cl that is here, and GCC 11 on Linux is left out, too. Later releases need cl 19.51. Linux on arm64 and MinGW are left out: there are no binaries for them.
- Which adapter Dawn's rows use stands above their result: a line of `NAME.cpp` on stderr that starts with `uses `, which `real.py` shows for any library. `dawn` takes the last of `EnumerateAdapters()` for the system's backend: WARP on Windows (in software), llvmpipe on Linux without a graphics processor, the Metal device on a Mac.
  `webgpu` takes what Dawn prefers, as the C interface cannot ask for WARP: here an RTX 4080. `forceFallbackAdapter` means SwiftShader alone, which is not in the archive. Without an adapter, or with Dawn's Null backend alone, which computes nothing, the C++ program ends with code 77, and the row says
  "not here" with the reason and fails.
- Dawn looks for `d3dcompiler_47.dll` only in the program's folder, so `real.py` copies that of Windows there (`beside`). The toggle `use_dxc` is off, because `dxil.dll` and `dxcompiler.dll` are neither in Windows nor in the archive.
  Not read: the backend header for Vulkan, which needs Vulkan's own, that for Metal, which is Objective-C, the wire client, and Tint. Left are 23 functions that are `static` in the header, five of which
  people call (`wgpu::CreateInstance`, `GetProcAddress` and three about what an instance can do; `wgpuCreateInstance` and so on do the same), and one constructor of `OptionalBool`.
- LLVM is built without type info and exceptions, which changes none of our answers ([wrappers](wrappers.md)).

### The rows with GCC on Linux, in WSL
`wsl -d Ubuntu-22.04 -- sh headers/build_in_wsl.sh LLVM BUILD` builds `linkrule-bind` and the clients there with nothing installed: it wants the distribution's g++, CMake, make and Python, and LLVM's own archive
`LLVM-20.1.8-Linux-X64.tar.xz` (SHA-256 `1ead36b3dfcb774b57be530df42bec70ab2d239fbce9889447c7a29a4ddc1ae6`), of which it needs `include`, `lib/*.a`, `lib/cmake`, `lib/clang`, `lib/x86_64-unknown-linux-gnu`, and of `bin`
`clang-20`, `lld` and `llvm-ar`. BUILD has to be on a disk of Linux. Its last lines say how `real.py` is started there.

`wsl -d Ubuntu-22.04 -- bash headers/ubuntu24_in_wsl.sh ARCHIVE PLACE --only llvm --compiler "Linux GCC"` runs rows as GitHub's Linux machines do, with Ubuntu 24.04's GCC 13 and LLVM 18: the rows of LLVM, `dawn` and
`webgpu` need that. It is an Ubuntu of its own in the folder PLACE, again on a disk of Linux, from Ubuntu's base and packages, whose address and SHA-256 are in the script. Nothing is installed in the distribution around it.
ARCHIVE keeps it packed, and is made the first time.

### One more library
1. `SOURCES` in `headers/libraries.py` pins the archive, with options that leave out everything it would load or find on the computer; without a CMakeLists.txt of its own it gets one in `LISTS`. The repr of its
   `Source` decides what is built again. `LIBRARIES` gets the row: `own` are parts of paths that fit the library's headers alone (`/include/im` also took `immintrin.h`), `defines` those of the library's build.
2. `code` instantiates what the steps call from templates, member by member: `template struct ImVector<int>;` also makes members that C++ cannot compile for `int`. Typedefs in it name what is long. Steps use the
   reader's spelling (`cv::Vec<unsigned char, 3>`, not `Vec3b`); a wrong name is answered with what there is.
3. `NAME.cpp` and `NAME.steps` print the same: integers in decimal, the bits of floating point with `%016llx`. Something printed has to depend on each step.
4. `python headers/real.py --only NAME` with cl, MinGW and Clang, then `--version 19.50` (needs a reader with LLVM 20) and `--debug`; `MISTAKES` in `real.py`, the matrix in `.github/workflows/real.yml` and the table above.

A library that its maker built (`PREBUILT`) is unpacked only if its SHA-256 is right. Its defines and language words must be those of its build, and the archive does not say so: look in its CMake, GN or pkg-config files. What is so for one
archive alone stands in its `Archive`: defines, what it needs of the system, and words such as `-fno-rtti` where it was built without type info. `static` is for static libraries, which on Windows also want the static runtime. With cl Qt
wants `/Zc:__cplusplus /permissive-` (`strict`). One archive serves cl and Clang for Windows, MinGW needs its own, and `--debug` leaves these rows out. On Linux it is an archive, too, or the distribution's package (Ubuntu's Qt 6.4.2); that row
runs only on GitHub.

Headers that ask for the version of C++ by `__cplusplus` need `strict`, too: cl says 199711 without it, and so does the reader. `refused` leaves out a compiler that the library itself turns away, and the output says so.

### Qt without moc
A class of the language with signals and slots of its own needs what moc would write; `qt.steps` fills it in by hand. Only the layout of two arrays is moc's own format (the client writes revision 10, which Qt 6.8 reads):
- a `QMetaObject`: `superdata` is the base's `staticMetaObject`, then `stringdata`, `data`, `static_metacall` and `metaTypes`;
- `stringdata`: pairs of offset and length, then the names with a zero behind each; `data`: 14 numbers about the class, 6 for each signal or method, signals first, then the types of results and parameters;
- `metaTypes`: a `QMetaTypeInterface` for each type, which `QMetaType(id).iface()` gives for Qt's own;
- an override of `metaObject()` that returns it, and a function `static_metacall(object, call, index, values)` that calls the slot. To emit is `QMetaObject::activate(object, meta, index, values)`.

That is enough to connect by name and to emit. `inherits()` also needs an override of `qt_metacast`; properties, which go through `qt_metacall`, were not tried. `QObject::connect` with a function is a template: `code` names the instantiation.

## README, package and C interface
- `cmake --build build --target linkrule-readme` builds the programs in `README.md` from the text that stands there and compares what they print; with `LINKRULE_HEADERS` also the project that goes from a header to a call.
- `--target linkrule-install-check` installs the library into an empty folder, static and shared, on Windows Release and Debug into the same one. The projects in `verify/project` then find it, take it as a folder and
  take it by FetchContent, here from this checkout in place of GitHub. Two that ask for what the package cannot give have to be refused with the reason.
- `--target linkrule-c-check` and `python verify/c_names.py [BUILD]`: see [the C interface](c-api.md#how-it-is-checked).

## Compilers and versions
Toolchains come from this system, from WSL and from Docker images. One that is missing is listed as missing, never counted as passed.

- `run.py` uses the oldest and the newest GCC and Clang image for x64 and the newest GCC for arm64, each with one standard unless `--std` names others, and never downloads. `--all-versions` takes
  GCC from 5 and Clang from 7, for both processors; narrow it with `--only`, `--check` and `--std`. Docker must be running; `run.py` does not start it.
- Each Clang image for x64 is asked about Windows, too, in every check that needs no running program (`...-for-mingw`, `...-for-windows`).
- Clang with MinGW's headers and libraries is listed if there is a `g++` that Clang finds them through and a small program runs.
- cl with the setting of `/permissive` that it does not have by itself is a toolchain of its own, `windows-x64-msvc-19.50-strict` and `...-permissive` (`Target::flags`), with its own rows in `covered.txt`, `counts.txt` and `evidence.cpp`.
- C++23 is `gnu++2b` from GCC 11 and Clang 13 on, and `/std:c++latest` from cl 19.43 on. musl is GCC 14 in an image made from Alpine.
- Each image is pinned by digest, one per processor: `docker buildx imagetools inspect --raw gcc:17` lists them.
- A container serves one toolchain for a run and ends with `run.py`. If one stays: `docker ps --filter label=linkrule-verify`. On Windows, downloads fill the memory that WSL shares with Docker;
  `wsl -u root sh -c "echo 3 > /proc/sys/vm/drop_caches"` returns it.

To find where a compiler changed a rule, run the check over all versions, then confirm the boundary with a small example on
the last version before it and the first one after it, and name the version in `facts_for`.

Left out because old compilers stop or crash: the names check has no rows for these versions of Clang for Windows, which can crash at it (7, 8 and 9 in C++11, 14 and 17, 10 and 11 in C++14, 12 in C++17), so what `covered.txt` says about them is
from the older commit that it names; and no conversion templates in C++20 for cl 19.30 to 19.41.
