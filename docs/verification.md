# How the rules are checked

C++ allows endless types, and Microsoft's ABI has no complete public specification, so no test can prove every case.
What can be done is to compare with the compilers themselves, widely, and to refuse to answer where that was not done.

1. **The compiler is the judge.** `linkrule-gen` writes a C++ program that holds the library's answers. The real
   compiler for the target compiles it, and it compares each answer with what the compiler did. Expected values are
   never written by hand.
2. **Small cases exhaustively, larger ones at random.** Most ABI mistakes show up with a few fields or parameters, so
   every combination up to a stated size is tried. Seeded random cases go beyond that; a failure prints its seed.
   A seed gives the same program whichever compiler built the generator, so a failure on GitHub can be repeated here.
3. **Calls really happen, both ways.** Two small assembly stubs per processor load and store registers and stack only as
   the call plan says. Compiled C++ calls a stub, and a stub calls compiled C++.
4. **The checks are checked.** `run.py --self-test` makes one fact wrong at a time. A check that does not notice fails.
   A fact is noticed through a case that is always made, never through a random one: `--self-test --check names --count 0`
   leaves the random ones out and must pass too.
5. **Real libraries.** Used end to end from the library's answers alone.
6. **Nothing unverified is answered by default.** A rule with no passing check for a target returns
   `Errc::Unverified`. (Planned; until then every answer is for development only.)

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

**A bug of GCC, not a rule.** GCC 5 to 9 miss that a function overrides another when the parameter's type comes from a
template argument and only an outer `__restrict` differs, which the language ignores there. GCC 10 to 16 and Clang 20 are
right, and so is every version with `const` in its place or with the types written out:

```cpp
template <class A, class B> struct Base { virtual void f(A) = 0; };
template <class A, class B> struct Derived : Base<A, B> { void f(B); };
static_assert(!__is_abstract(Derived<int*, int* __restrict>), "does not override");
```
