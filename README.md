# liblinkrule

The rules for linking with C and C++ code, as a library: sizes and layouts, symbol names, where each argument and
return value travels, vtables, and object lifetime. It is for compilers and runtimes that want to call C and C++, or be
called by them. It answers questions; it never makes a call or reads a binary itself.

- C++11, no dependencies.
- You describe declarations and a target (processor, system, compiler, version, C++ standard). You get the answer, or
  the reason there is none. It never guesses.
- Every rule is checked against the real compilers: see [How it is checked](docs/verification.md).

**Status: early.** Only built-in types work so far. [PLAN.md](PLAN.md) has the order of work.

## Build

    cmake -S . -B build -G Ninja
    cmake --build build
    python verify/run.py              # check the rules against every compiler on this machine
    python verify/run.py --self-test  # break rules on purpose: every check must notice
