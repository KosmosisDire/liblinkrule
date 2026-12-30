# How the rules are checked

C++ allows endless types, and Microsoft's ABI has no complete public specification, so no test can prove every case.
What can be done is to compare with the compilers themselves, widely, and to refuse to answer where that was not done.

1. **The compiler is the judge.** `linkrule-gen` writes a C++ program that holds the library's answers. The real
   compiler for the target compiles it, and it compares each answer with what the compiler did. Expected values are
   never written by hand.
2. **Small cases exhaustively, larger ones at random.** Most ABI mistakes show up with a few fields or parameters, so
   every combination up to a stated size is tried. Seeded random cases go beyond that; a failure prints its seed.
   A seed gives the same program whichever compiler built the generator, so a failure on GitHub can be repeated here.
   Classes: every hierarchy, bit-field sequence, set of special members and row of `[[no_unique_address]]` fields up to
   the sizes stated in `verify/generate.hpp`. How a class travels is asked of the compiler as well: a function that takes
   it is called as if it took a pointer, and tells whether its parameter is the caller's own object.
   Classes that the library calls invalid are written to a program of their own, which the compiler has to refuse.
3. **Calls really happen, both ways.** Two small assembly stubs per processor load and store registers and stack only as
   the call plan says. Compiled C++ calls a stub, and a stub calls compiled C++.
4. **The checks are checked.** `run.py --self-test` makes one fact wrong at a time. A check that does not notice fails.
   Every fact is noticed by a case that is always made, not by a lucky random one: `--self-test --count 0` passes too.
5. **Real libraries.** Used end to end from the library's answers alone.
6. **Nothing unverified is answered by default.** A rule with no passing check for a target returns
   `Errc::Unverified`. (Planned; until then every answer is for development only.)

**Targets that cannot run here** (`object-...` toolchains, `compiled` in the rows) are checked with Clang alone. It needs no headers or
linker: its optimizer works out each comparison, and a wrong one is a warning. What it cannot work out is counted as
`undecided`, never as passed silently. This confirms Clang's layout for the target, not that of another compiler there.

**Apple's Clang** has its own version numbers and keeps to rules of Clang 4. The library answers for it on Apple's systems
only: nobody builds for others with it (LLVM's own Clang does that, also in the Android NDK). A Clang of the same LLVM
version with `-fclang-abi-compat=4` answers as it does, which is a way to look into its answers without a Mac.

**Facts the self-test leaves out.** `has_int128` and `has_complex` only say whether a type exists. A wrong one makes the
library decline that type, or makes a program that does not compile; no layout can be wrong because of it.
The register for a returned class (`abi_pod` with Microsoft's ABI) is shown by the calls check, not by this one.

## Checks of symbols
A symbol is visible in the object file, so these programs are compiled and never run. The generator only defines things
and lists the symbols the library expects; `run.py` reads the object file with `llvm-nm` and compares one to one, so a
missing symbol fails and so does an extra one. The programs include no system headers, which lets Clang check targets
whose systems are not here (`object-...` toolchains). GCC's own names there need GCC itself.
Apple's Clang is only asked about Apple's systems, and the library declines it for others: nobody builds for them with it
(LLVM's own Clang does that, also in the Android NDK).
What some compilers define and others leave out is listed as `allowed`, also by its exact name, so a wrong one is still extra.
Functions that only start up or clean up their own file (`_GLOBAL__`, `__cxx_global_`, `??__F`, GCC's `__tcf` on Windows) are left
out by the start of their name (`other_symbols`): no other file can use them, so the library has no kind for them.
The `special` check does this for what compilers make by themselves. It puts one family of classes, with every kind of
base, into many namespaces, templates and classes. The offsets in those names are inputs: they are written in
`verify/special.cpp`, for 64-bit systems.
`CHECKS` in `run.py` marks such a check with `"object": True` and says which facts matter for which targets.
Everything that differs is in `out/<check>-<toolchain>-<standard>-<seed>.txt`.

## Compilers and versions
`run.py --list` shows every toolchain with its version, and what is missing and why. They come from this system, from WSL
and from Docker images, and all go through one `Toolchain` and the place it runs in, so a check never knows the difference.

- `run.py` uses the oldest and the newest GCC and Clang image for x64 and the newest GCC for arm64, each with one
  standard unless `--std` names others. It never downloads: an image that is not here is listed as missing.
- `run.py --all-versions` uses every standard of every image of `verify/images.json`: GCC from 5 and Clang from 7, for x64 and arm64, and
  downloads what is not here, about 45 GB in all. Narrow it with `--only docker-linux-x64-gcc`, `--check` and `--std`.
- Docker must be running; `run.py` does not start it. Images for the other processor run under Docker's own emulation.
- Each image is pinned by digest, one per processor. For a new version, add the digests that
  `docker buildx imagetools inspect --raw gcc:17` lists for `amd64` and `arm64`.
- Each toolchain gets one container for the whole run and only the standards it has. A container ends with `run.py`, also
  when that is killed. If one stays anyway: `docker ps --filter label=linkrule-verify`.
- On Windows, downloads fill the memory WSL shares with Docker, and Windows does not get it back by itself.
  `wsl -u root sh -c "echo 3 > /proc/sys/vm/drop_caches"` returns it.

To find where a compiler changed a rule, run the check over all versions, then confirm the boundary with a small example on
the last version before it and the first one after it, and name the version in `facts_for`.

A toolchain that is missing is listed as missing, never counted as passed. A case the library declines is counted as
`unsupported` in the output, and a row fails when there are more than `CHECKS` in `run.py` allows: none for scalars, and for
the others just above what the library declines today (25% for names with GCC 5 and 6, whose ABI tags have no known rule).
So a check makes no case of what the compiler itself lacks, such as `__int128` with cl, and tells that from the
target, not from the library's facts. What the library must decline because any answer would be wrong is in `refusals()` in `verify/names.cpp`.

A question that a compiler is known to answer with broken code is not asked of that version and counted as `miscompiled`.
There are two: the bug of Clang below, and class traits with GCC 5 and 6.

**GCC 5 and 6** make some special members only to find that they cannot exist, and stop with an error where they should
answer `false`. So they are not asked for the traits of a class in which something is packed, a const object of class
type or without a destructor. Their sizes, offsets and how they are passed are compared like all others. These versions
also ignore an `alignas` above 128 (`max_alignas`), though not `__attribute__((aligned))`, which the model does not have.

**A bug of Clang, not a rule.** Before version 19, Clang for MinGW never writes a bit-field whose unit reaches over a
virtual base with data; from 19 on it writes where the library says. Only reading back that one bit-field is left out.

```cpp
struct A { char c; };
#pragma pack(push, 1)
struct D : virtual A { char p; int f : 6; int : 0; };  // A at 12, the unit of f from 9 to 13
#pragma pack(pop)
void set(D* d) { d->f = -1; }  // clang++-18 --target=x86_64-w64-mingw32 -O1 -S -emit-llvm: store i0 0
```

**A bug of cl, declined.** Some fields after an empty `[[msvc::no_unique_address]]` one are put on top of others, so
writing one destroys the other. The library declines these classes. With every version: an ordinary field after such an empty
one, with bases that take room (data, a vtable pointer, or two empty bases, which take a byte together); it is put on top of the
bases. Seen with cl 19.50, not with 19.43 and 19.44: an ordinary field after two such fields of one type, and, from the third
field on, with a base that has such a field, virtual or not; if that base is virtual and has a vtable pointer, from the second
field on. Seen with 19.43 and 19.44, not with 19.50: a bit-field after one that lies over such an empty one and has an
`alignas`; it starts behind that one's padding. It also declines an ordinary field of an empty class that such a field of a base has, too; cl 19.50 moves it,
19.43 does not. Clang for Windows has none of this, so nothing is declined there.

```cpp
struct E {}; struct X {}; struct P { virtual void f(); };
struct Answered : P { int* p; [[msvc::no_unique_address]] E e; };  // p and e both at 8, as nothing follows e
struct Declined : P { [[msvc::no_unique_address]] E e; int* p; };  // p at 0, on the vtable pointer
struct V { [[msvc::no_unique_address]] E e; int i; };
struct D : virtual V { int a; [[msvc::no_unique_address]] X x; double d; };  // cl 19.50: a and d are both at 8
```

**Where the answers for cl stop.** From cl 19.50 on, the library declines a class that has virtual functions, virtual bases or
`#pragma pack` below 8 (its own or a base's) together with a base or field of an empty class that has empty
`[[msvc::no_unique_address]]` fields or, in C++20, an `int : 0`. In plain classes such empty classes are answered; tuples
and compressed pairs are made of them. In the others their place depends on the version and on what else is in the class, and
random classes kept finding exceptions to every rule we had:

```cpp
struct E {}; struct W { [[msvc::no_unique_address]] E e; };
struct Answered : W { int i; };
struct Declined : W { virtual void f(); };  // W is at 8 with cl 19.50 and 19.52, a base without the field at 7 with 19.52
```

**Packed classes with bit-fields, by GCC for Windows,** are declined if a bit-field is wider than its type, or if a field
with its own `alignas` follows a bit-field. One wide bit-field alone was right in every run, but two in a row were not where the
same rule puts them (GCC 15); and for the alignment no formula we tried gives GCC's places (11 and 16 agree on them). Packed
classes with ordinary bit-fields and no `alignas` after them are answered:

```cpp
struct __attribute__((packed)) Declined { char c[3]; long long f : 24; alignas(2) short s; };  // GCC puts s at 11
struct __attribute__((packed)) Answered { char c[3]; long long f : 24; short s; };             // s at 11
```

**A bug of GCC, not a rule.** GCC 5 to 9 miss that a function overrides another when the parameter's type comes from a
template argument and only an outer `__restrict` differs, which the language ignores there. GCC 10 to 16 and Clang 20 are
right, and so is every version with `const` in its place or with the types written out:

```cpp
template <class A, class B> struct Base { virtual void f(A) = 0; };
template <class A, class B> struct Derived : Base<A, B> { void f(B); };
static_assert(!__is_abstract(Derived<int*, int* __restrict>), "does not override");
```
