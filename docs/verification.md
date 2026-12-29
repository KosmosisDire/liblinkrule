# How the rules are checked

C++ allows endless types, and Microsoft's ABI has no complete public specification, so no test can prove every case.
What can be done is to compare with the compilers themselves, widely, and to refuse to answer where that was not done.

1. **The compiler is the judge.** `linkrule-gen` writes a C++ program that holds the library's answers. The real
   compiler for the target compiles it, and it compares each answer with what the compiler did. Expected values are
   never written by hand.
2. **Small cases exhaustively, larger ones at random.** Most ABI mistakes show up with a few fields or parameters, so
   every combination up to a stated size is tried. Seeded random cases go beyond that; a failure prints its seed.
3. **Calls really happen, both ways.** Two small assembly stubs per processor load and store registers and stack only as
   the call plan says. Compiled C++ calls a stub, and a stub calls compiled C++.
4. **The checks are checked.** `run.py --self-test` makes one fact wrong at a time. A check that does not notice fails.
5. **Real libraries.** Used end to end from the library's answers alone.
6. **Nothing unverified is answered by default.** A rule with no passing check for a target returns
   `Errc::Unverified`. (Planned; until then every answer is for development only.)

A toolchain that is missing is listed as missing, never counted as passed. A case the library declines is counted as
`unsupported` in the output.
