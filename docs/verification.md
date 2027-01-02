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
   the call plan says. Compiled C++ calls a stub, and a stub calls compiled C++. Everything the plan does not name holds
   garbage, and the programs also run optimized, as only then does a compiler rely on what the ABI promises.
4. **The checks are checked.** `run.py --self-test` makes one fact wrong at a time. A check that does not notice fails. It must
   notice by the cases that are always made: `--count 0` leaves out what the seed draws, and has to find the same facts.
   It also plants mistakes of the checks themselves (`LOSSES`). In every check: nothing compared, every second comparison dropped, a
   whole group of questions never asked (which the row's own numbers have to show, too, and not only `counts.txt`), and every answer of the compiler shifted by one, where every single comparison has to fail
   (`always_wrong`: a comparison that always says yes does not). A program with one more comment is no mistake, and a check that
   takes it for one fails (`only_a_comment`). Where they apply: no object ever made, half of the templates left out, a library that declines virtual bases, tables too large for the program, a VTT nobody
   looks at, and names that a compiler may write but none does.
   One comparison can look at an answer that has several parts: the bytes of a value, the notes of who was called, the fields of a pointer to
   member. Each part is wrong alone once, with all others right (`ANSWER_PARTS`), or a part that nobody looks at would never show. Of bytes, notes and
   fields it is another one in every comparison, and each of them has to notice: also behind padding, and what is behind the object.
   Each toolchain is tested with C++17, or with its newest standard where it has none (`self_test_standard()`): GCC 5 and 6 with C++14.
   What a compiler or a standard cannot show is in `SILENT` in `run.py` with its reason, and its row says `unused` and why.
   A fact that no compiler on this machine can show to be wrong is listed as not tested here. These general mistakes are no wrong answers, so
   each check also has to notice a mistake of its own for every toolchain it runs on, or the self-test fails and names both.
   That all of them are unused is no excuse. A share that holds only unused ones runs those of the other shares, until one is noticed.
   The programs write what they find at once and catch every crash in one place (`lr_catch_crashes`), as a wrong answer can end them in any way.
   Only a line that names the difference counts as noticing, not a crash.
   The programs of the calls and vtables checks are optimized for this, except for a fact that only shows without it (`UNOPTIMIZED` in `run.py`).
   Leaving out is held to account as well: exactly in the cases that are always made (`verify/counts.txt`), within `LIMITS` in what
   the seed draws. A limit alone never counts as noticing a mistake.
5. **Real libraries.** Used end to end from the library's answers alone.
6. **Nothing unverified is answered by default.** A question that no passing check has asked for a target returns
   `Errc::Unverified`, unless the caller sets `Target::accept_unverified`. See below.

## What was confirmed
`src/evidence.cpp` has it, in one row for each compiler, its versions and its standards; `linkrule-gen evidence` prints it. A caller
asks with `how_seen()`. The rows are checked, not trusted:

- `run.py` says in every row of its output what was asked. `python verify/run.py --record SHA LOG...` keeps what passed in
  `verify/covered.txt`, with the commit that was checked. New answers replace old ones (not those of programs that ran, if now they were only compiled), and a failure takes them away for the whole release, whichever minor versions passed. The logs may be
  those of GitHub as they are, or folders of them.
- A row counts only if it compared something. `--record` leaves out one that compared nothing, and refuses one with less than half of
  what is usual for the check unless `--thin ROW` names it. Usual is the median of the same logs, apart for each ABI, for programs that
  ran and compiled rows, and for C++ before and from 17 on, where there is more to ask. Every row says
  it itself: `planned` comparisons are `compared`, `uncompared` or `miscompiled`, or the row fails with LOST.
  A program counts while it runs and prints the numbers last, so one that ends early fails, too.
- What is left out has a reason and a limit. `declined` is what the library does not answer, `skipped` what the check cannot ask,
  `uncompared` what was planned and cannot be seen, `miscompiled` what the compiler is known to get wrong. An answer `InvalidInput`
  to a question that is right fails the row.
- The cases that are always made have exact numbers in `verify/counts.txt`, for every compiler release and standard in
  `covered.txt`: how much each check plans, declines, skips, and may find uncompared or miscompiled. So a group of questions that
  is gone shows, though it is gone from what was planned and from what was compared. Every run begins by asking the
  generator for them, for all targets and without a compiler (the row `counts`, some 20 s), and each row compares its own again. When a
  change is meant, `python verify/run.py --write-counts` writes them anew and says for each check how much more or
  less is asked and left out than before (`FEWER` is what to look at); the difference is part of the commit; for a new
  compiler, `--write-counts "x86_64-linux-gnu gcc 17"`.
- Every row has to ask exactly that, over all the parts it is built in, whatever its seed and count are. What the seed adds is counted apart where it
  is asked (`Program::of_seed`; `Generator::of_seed` says which classes are the seed's), and the generator prints the rest as `always`. So nothing
  that the seed adds can hide that some of it is lost. The row `seeds` (in the first share of a run) asks the generator for this in every check and standard, without a compiler: a row of
  a program shows it only for its own standard, and cl 19.52 once built a generator that split `typeinfo` in another way than any other. In `calls` and `llvm` the seed also draws how a class that is always asked for is passed, so there
  another seed than 1 is held against its own numbers with `--count 0` (`DRAWN` in `run.py`): what that seed alone would lose at every count is not seen.
  What a check chooses must depend neither on the seed's classes nor on the part: `casts` once took another class to compare with in each part, and asked 132 comparisons fewer than its numbers say.
- The numbers say how much is asked, not what: a question that is asked twice in place of another one is not noticed. Nor is one of the seed's own that is missing in the
  program and in `planned` alike, as only the generator knows what a seed draws.
- `LIMITS` in `run.py` is only for what the seed adds to that: a share of all that it adds, so that it holds for any `--count`, twice
  the largest seen with seeds 1 to 20, and 3 more. A reason without a line may not be added by a seed at all. What is `uncompared` may never be more
  than the generator says of that program (`may_leave`).
- A name that a compiler only may write (`allowed` in `names`, `special` and `typeinfo`) has to be written at least once for each kind, or the
  row fails with ALLOWED: nobody would know whether the names are right.
- The largest is in `tables` and `typeinfo`: tables that the generator lists by name as ones a compiler may leave out
  (`unused_tables`), if it did. They belong to classes that nothing here makes an object of (abstract, or that can neither be built
  nor copied; cl cannot copy a class with a base that is in it twice): 18 % of the planned entries of `tables` with the Itanium ABI and
  7 to 9 % with Microsoft's, whose `typeinfo` has 6 to 7 % (seed 1; the seeds up to 20 reach 22, 12 and 8 %).
  Any other table that is missing fails the row.
- `cases` counts questions and is what `--record` compares with other rows; it is not the number of comparisons.
- A run says how many rows it planned before the first and how many have a result after the last; a difference fails, and `--record`
  refuses a log that has not all of them. An exception in `run.py` itself fails only its row.
- Every run of `run.py` begins by comparing the two. A row that claims a version, a standard or a kind of answer that is not in
  `covered.txt` fails (`ANSWERS` in `run.py` says which checks each kind needs). What was covered and has no row is only mentioned. A minor release of
  cl inside a row (19.35) needs no run of its own if the one before and the one after it are covered.
- The same step asks every public question for every row, once as it is and once without that row: then it must refuse, under its own name.

**A range of versions has no gaps:** every release in it was seen, a release being a major version of GCC and Clang and a minor one of cl.
Neighbours do differ (cl 19.50 and 19.52, Clang 17 and 18, 21 and 22), so what lies between two seen versions is not known. A minor
version of GCC or Clang, such as 13.3, counts as seen with its major one: no check has found two that differ, and `facts_for` tells none apart.

Calls, and constructors, destructors and arrays, need programs that ran; the plan of a constructor or destructor needs both. The other answers may be confirmed by what a compiler wrote, for systems whose programs cannot run here.
So may how a pointer to member is stored, made and converted, but not how it is used. So may LLVM views: they say how LLVM puts a plan's places into code, and that code can be read. The plan is a question of its own, so
on a system where nothing ran there is a view only for a caller who accepts unverified plans.

## Function calls: what compilers get wrong

**Another bug of GCC.** On arm64 with `-O2`, `va_arg` of a class of two to four vectors gives wrong bytes (GCC 7 to 16);
`-O1` and `-fno-strict-aliasing` are right. The callers follow the plan, so the library answers, and the calls check turns
strict aliasing off for GCC on arm64.
It needs nothing of ours: this has no access through a foreign type, and prints 0 with GCC 7, 8, 11, 13, 14 and 16 at `-O2`:

```cpp
#include <stdarg.h>
#include <stdio.h>
typedef float V __attribute__((vector_size(16)));
struct S { V v[2]; };
__attribute__((noinline)) int right(int first, ...) {
    va_list list;
    va_start(list, first);
    S s = va_arg(list, S);
    va_end(list);
    int good = 1;
    for (int i = 0; i < 8; ++i) good &= s.v[i / 4][i % 4] == first + i;
    return good;
}
int main() {
    S s;
    for (int i = 0; i < 8; ++i) s.v[i / 4][i % 4] = 7 + i;
    printf("%d\n", right(7, s));
}
```

**One of GCC 7.** On x86-64 with `-O2`, `va_arg` of an `__int128` can crash: it reads the saved registers with an instruction
that needs an address divisible by 16, and they are only at one divisible by 8. GCC 6, 8 and 9 do not, nor does 7 with
`-mno-stv`, which the calls check turns on for it; without it one of the fixed cases crashes. The caller follows the plan. This has nothing of ours, and crashes:

```cpp
#include <stdarg.h>
#include <stdio.h>
__int128 kept;
__attribute__((noinline)) void take(int count, ...) {
    va_list list;
    va_start(list, count);
    kept = va_arg(list, __int128);
    va_end(list);
}
int main() {
    take(1, (__int128)5 << 64 | 7);
    printf("%d %d\n", (int)(kept >> 64), (int)kept); // 5 7
}
```

**Clang on arm64 disagrees with itself** about where a homogeneous class starts on the stack, and the library declines where
the two places differ. Up to version 17 the caller goes by the elements, or by whichever asks for more, but `va_arg` by the
natural alignment (AAPCS64 5.6): `struct A { float32x4_t v; }; struct B : A {};` for `...` is written at a multiple of 16 and
read at one of 8. In 18 to 20 a class of one element, such as this `B`, starts at a multiple of 16 without optimization and of
8 with it, also as a named argument. From 21 on all of them agree.

**More than 16 bytes of alignment on arm64.** The stack starts at a multiple of 16, so a homogeneous class that is aligned to
32 cannot count on more there: `struct alignas(32) A { double d[4]; }; struct B : A {};`. Two compilers forget this for
functions with `...`, and the library declines:

- GCC 7 to 16: the caller leaves room before a named `B` to get to a multiple of 16, but `va_start` does not count that room.
  In `void f(double, /* nine of them */ double, B, ...)`, called with integers enough to fill the registers, too, `va_arg`
  then reads 8 bytes too early. Aligned to exactly 16 it is right. On x64 GCC 5 to 16 count that room, and it is answered.
- Clang 12 to 22: for a `B` for `...` the caller uses the next multiple of 16, `va_arg` the next one of 32. Before version 21
  this needs the alignment on a member, not on a base.

**Clang up to 18 and a pair of floats on x86-64.** After a `__float128` (up to 17) or a class with a double only in its second
8 bytes (up to 18), Clang believes in one vector register more than there is. If a `struct { float a, b; }` or a
`_Complex float` then gets that one, it goes on the stack as a vector of 16 bytes instead of 8, and everything behind it is
8 bytes later than System V says. A `double`, a single `float` or a vector of two floats stays right.

**Clang up to 20 and vectors in bases.** System V 3.2.3 sends a class above 16 bytes to memory, unless it is one large vector.
Clang asked for that at each field, but not at the bases. `struct A { __m128 a; }; struct B { __m128 b; };
struct Two : A, B {};` travels in xmm0 and xmm1, and `struct alignas(32) Wide : A {}` as well, while the same members without
bases go on the stack. Seen in the code of Clang 7 to 20; 21 and 22 and GCC follow the document. The library declines, also
for every Apple Clang, as it is not known which of them has the change. An 8-byte vector that starts after the first 16
bytes counts for nothing there: `__m128` in the first base and a vector of two floats in the second still go in registers.
What counts is its place in the whole class, so a base that goes on the stack by itself may not do so behind another one.

**Clang's `__vectorcall` and a return slot.** The first six arguments may use vector registers, and the slot is one of them, so
the sixth argument that is written is on the stack. If it is a `double`, a `float` or a 16-byte vector, Clang still takes one
register off for it when it decides whether a homogeneous class fits. After `struct D4 { double a, b, c, d; };
struct Big { int a[8]; };`, `Big __vectorcall g(D4, int, double, int, double, double)` passes the address of `D4`, although
xmm0, xmm1, xmm2 and xmm4 are free. `this` counts as an argument for both. Clang goes by the number of the
argument, not by its place: a seventh one costs nothing, even if the sixth was homogeneous and left its place free. Caller and callee agree, so the library answers.
Seen in Clang 20.

**Clang for Windows and member pointers in `sysv_abi` functions.** One to a member function stops the compiler. Of one to a
data member of an incomplete class (12 bytes) it passes 8, also inside a struct, and one of 8 bytes is torn apart on the
stack. The library declines these, and answers for the 4-byte ones.

**Clang for MinGW and `long double` from `sysv_abi` functions.** It does not come back in st(0), as System V says, but through a
hidden slot whose address takes the first argument's register. The library declines such a function. Clang for Windows with
Microsoft's `long double`, which is a `double`, is not concerned.

**Two more on x86-64.** GCC 8 to 16 without optimization can forget the 32 bytes they reserve for a call of an `ms_abi`
function when the caller holds something aligned above 16: results get lost, or the program crashes. With
`-maccumulate-outgoing-args` they are right, so the calls check says that, and the library answers. This has nothing of ours.
It crashes at `-O0` and prints `7 7` with that option, at `-O2`, and with GCC 5 to 7 and Clang:

```cpp
#include <stdio.h>
struct alignas(32) Wide {
    int a[8];
    ~Wide() {}
};
__attribute__((ms_abi)) int seven(int) { return 7; }
int main() {
    int (*volatile call)(int) __attribute__((ms_abi)) = seven;
    int first, second;
    {
        Wide w = {{1}};
        first = call(w.a[0]);
    }
    {
        Wide w = {{1}};
        second = call(w.a[0]);
    }
    printf("%d %d\n", first, second);
}
```

GCC 8 and 9 with `-O2` stop with an internal error while merging functions that differ only in their convention; the check
forbids that merging for its functions (`no_icf`).

cl 19.30 with `/O2` loses the result of some `__vectorcall` functions: those that return a class of 4 or 8 bytes of floating-point
numbers with a copy constructor and a destructor. The listing says `mov xmm0, DWORD PTR [rcx]`, which no processor has, and xmm0 keeps
what was in it. The caller reads xmm0, as the library says, and cl from 19.31 on fills it. `calls` and `llvm` compare these results
all the same, and count a wrong one as `miscompiled`, for 19.30 and this shape only. A program built with 19.30 has the bug with or without the library.

**A bug of GCC, not a rule.** From version 12 on (11.5 in larger programs) GCC with AVX, by `-mavx` or by how the
distribution built it, can make a frame that is addressed through `rsp`. After a call to an `ms_abi` function it then uses
its own variables 32 bytes too low, the size of the shadow space: it destroys arguments that are not there and stores the
result in another variable. Without AVX the same functions use `rbp` and are right, so `run.py` names the instruction set
(`-march=x86-64`) for every x86-64 GCC and Clang. The rule stays as it is, and there is no fact for this. With
`-O0 -mavx` this prints "bad" with GCC 12, 14 and 16 and ends in "stack smashing detected" with 15.2; GCC 7 and 9 are right:

```cpp
extern "C" int printf(const char*, ...);
struct D { double a; short b; char c; int f; long double g; ~D(); };
const void *arg0, *arg1;
D::~D() { if (this != arg0 && this != arg1) printf("bad\n"); }
__attribute__((ms_abi, noinline)) void callee(D* p, D* q, int) { arg0 = p; arg1 = q; } // how a D travels: by address
void* volatile target = (void*)&callee;
alignas(16) char room[2][sizeof(D)];
__attribute__((noinline)) void caller(const D& x, const D& y, int z) {
    ((void(__attribute__((ms_abi))*)(D, D, int))target)(x, y, z);
}
int main() { caller(*(D*)room[0], *(D*)room[1], 3); }
```

Two guards tell a fault of the check from one of the compiler: what surrounds the stub's frame must stay as it was, and
so must the caller's stack while the check's side of a captured call runs.

What the calls check cannot show: anything a compiler flag such as `-mavx` changes (the library declines those vectors),
and what an unwinder needs.

**Targets that cannot run here** (`object-...` toolchains, `compiled` in the rows) are checked with Clang alone. It needs no headers or
linker: its optimizer works out each comparison, and each leaves its line and its answer in the assembly: 1, 0, the name of
the table a pointer holds, or a register if the optimizer could not work it out (`undecided`). Not one may be undecided or
without an answer, or the row fails, and the self-test puts one of each into the program (`every_answer`). How a class travels shows in the register that
holds the address of a parameter: the one it came in, or another (`LR_BY_ADDRESS`). `linkrule-gen` also says how many
comparisons it asks for (`planned`), and `run.py` counts those that the compiler answered (`compared`) and those about objects that nothing
can make (`uncompared`): nothing compared, or a difference, fails the row. This confirms Clang's layout for the target, not that of another compiler there.

**Apple's Clang** has its own version numbers and keeps to rules of Clang 4. The library answers for it on Apple's systems
only: nobody builds for others with it (LLVM's own Clang does that, also in the Android NDK). A Clang of the same LLVM
version with `-fclang-abi-compat=4` answers as it does, which is a way to look into its answers without a Mac.

**Facts the self-test leaves out.** `has_int128` and `has_complex` only say whether a type exists. A wrong one makes the
library decline that type, or makes a program that does not compile; no layout can be wrong because of it.
The register for a returned class (`abi_pod` with Microsoft's ABI) is shown by the calls check, not by this one.

## The LLVM view of a call plan
`llvm_call` says how to write a plan in LLVM IR. It works from the plan alone and keeps count of where LLVM will put each
parameter (`Places` in `src/llvm_view.cpp`). That model of LLVM can be wrong by itself, so the llvm check looks at LLVM's places
and not only at whether values arrive. For each signature of the calls check, and for constructors and destructors, it writes three functions in LLVM IR and makes five calls:

| Call | Shows |
|---|---|
| C++ calls LLVM, LLVM calls C++ | Every value and result arrives, with the real compiler on the other side |
| LLVM is called by `lr_invoke`, LLVM calls `lr_capture` | The registers and stack that LLVM uses are those of the plan, with garbage in all others |
| LLVM calls LLVM in one module | The same after inlining, with `-O2` |

- Clang compiles the IR, also where the C++ is for cl or GCC. A Clang from 15 on compiles its own, which is how the LLVM versions
  are tried; `llvm` in a row says which one it was.
- **Where no program can run** (`compiled` in the row) Clang stops after instruction selection. There LLVM's code still says
  from which register or stack offset a function reads each parameter and each result of a call, and to which it writes what it
  passes and returns. `judge_places` in `run.py` compares all of them with the plan, and nothing may convert a value on the way.
  What is asked for comes from the plan and not from the answer: every byte of every part, so that a piece the answer leaves out
  is `undecided`.
  Only programs that run show the copies LLVM makes for `byval` in a call (`uncompared` in the row), what is above a small integer, and `al` in System V
  calls with `...`. Extended results only exist on Apple's arm64 here, so of these only a Mac shows them.
  There is a row without optimization and one with it, because LLVM's instruction selectors each place and convert values on
  their own: with `-O2` it is SelectionDAG, without it FastISel on x86-64 and GlobalISel on arm64.
  A row says how many bytes have a place in the plans (`planned`) and how many it `compared`, counted apart from each other. With
  the `uncompared` ones they have to add up, or the row fails, as it does when LLVM's code does not show a place (`undecided`).
  Twice this check passed what it had not looked at: LLVM 18 writes its addresses in another form than 20, and most second pieces of
  a value were asked for by nobody.
- **Mistakes of its own in the self-test.** No fact leads to an answer that leaves out half of a value or swaps two pieces of a
  result. `mistaken()` in `verify/calls.cpp` makes these answers (`MISTAKES` in `run.py`), and every row has to notice them.
- **What LLVM relies on has to be true.** `sret ... align` is compared with the slots of real callers, and the driver gives slots
  that are aligned to 16 and no more. Every C++ caller runs at two depths of the stack, 16 bytes apart, so that nothing is
  aligned to 32 by chance. The number for `byval` comes from the stack's alignment, which the stubs hold every caller to.
- **The argument area belongs to the callee.** `CallPlan::stack_used` is its size before rounding. Both stubs hold every
  convention to it, in the calls check too: `lr_capture` overwrites all of it before returning, and `lr_invoke` guards every
  byte behind it. If LLVM reserves less, an unoptimized cl function writes over the caller's return address. The one place where
  a plan takes stack without a part is a homogeneous class of `__vectorcall` that comes after the registers for its position ran
  out; `llvm_call` fills that with `Unused` parameters.
- **Constructors and destructors** (`structors()` in `verify/calls.cpp`), with the VTT, the int for the most derived class, the flags and the
  returned `this`, have no C++ here: the two calls with C++ are left out. `lifetime` has C++ on both sides of the same plans, and the stubs compare
  LLVM with the plan. Two of the planted mistakes are about them: every hidden argument taken for `this`, and no result where `this` comes back.
- What `llvm_call` declines is counted here, what `call_plan` declines only by the calls check.
- Of a small value that is widened and has several parts or padding, the value is compared, but not the widened bits (`lr_check_wide`).
- What comes for `...` in a function written in LLVM IR is not checked, as the library gives no answer about it.

**LLVM and a float for `...` on Apple's arm64.** LLVM makes a double of every `float` it passes there (`CC_AArch64_DarwinPCS_VarArg`).
C++ does that with an argument, but `struct { float a, b, c; }` keeps its bytes, so `llvm_call` passes such a piece as an `i32`. Seen
in the code of LLVM 20: `call void (i32, ...) @f(i32 1, float %x)` gives `fcvt d0, s0`. Only SelectionDAG does
it, so without optimization the `float` arrived as it was. An `i32` is right with every selector, which any answer has to be.

**GCC and results aligned above 16.** Where a result is discarded (`f(1);`), GCC 13 for Windows aligns the slot to 16 with `-O2`,
whatever the class asks for. An `sret ... align 32` let LLVM use instructions that crash there, so it never says more than 16.

**LLVM and a long double on Windows.** LLVM returns an `x86_fp80` through a hidden slot there, also in an `x86_64_sysvcc` function,
where System V has it in st(0). The slot takes rdi, so all arguments move on by one register. Clang for MinGW does the same to
its own `sysv_abi` functions, so `call_plan` declines them (`sysv_x87_results_moved`). Seen in the code of LLVM 20:
`clang --target=x86_64-w64-mingw32 -O2 -S` gives `movl $5, %esi` for

```llvm
declare x86_64_sysvcc x86_fp80 @a(i32)
define void @call(ptr %p) {
  %v = call x86_64_sysvcc x86_fp80 @a(i32 5)
  store x86_fp80 %v, ptr %p
  ret void
}
```

## Checks of symbols
A symbol is visible in the object file, so these programs are compiled and never run. The generator only defines things
and lists the symbols the library expects; `run.py` reads the object file with `llvm-nm` and compares one to one, so a
missing symbol fails and so does an extra one. The programs include no system headers, which lets Clang check targets
whose systems are not here (`object-...` toolchains). GCC's own names there need GCC itself.
What some compilers define and others leave out is listed as `allowed`, also by its exact name, so a wrong one is still extra.
Functions that only start up or clean up their own file (`_GLOBAL__`, `__cxx_global_`, `??__F`, GCC's `__tcf` on Windows) are left
out by the start of their name (`other_symbols`): no other file can use them, so the library has no kind for them.
The `special` check does this for what compilers make by themselves. It puts one family of classes, with every kind of
base, into many namespaces, templates and classes. The tables of each class, their paths and the offsets of
their thunks come from `virtual_tables`, those of base descriptors from `type_info_of`.
`CHECKS` in `run.py` marks such a check with `"object": True` and says which facts matter for which targets.
Everything that differs is in `out/<check>-<toolchain>-<standard>-<seed>.txt`; only a failed row keeps its files.

**`__restrict` behind a member function.** `void r() __restrict;` has the word in its name with cl and Clang for Windows (`?r@S@@QEIAAXXZ`, the `I`)
and never with the Itanium ABI (`_ZN1S1rEv`). It does not matter for overriding: a function without it overrides one with it, and the other way
round. But with the Itanium ABI Clang gives both a vcall offset in the table of a virtual base (`restrict_splits_vcall_offsets`): four instead of two for `X` in
`struct A { virtual void f() __restrict; virtual void g(); }; struct B : A { void f(); void g() __restrict; }; struct X : virtual B { void f(); };`, and the thunk
takes the one of `B::f`. Clang 18 and 20 and Apple's 17 do it on every system without Microsoft's ABI, GCC 6.3 and 13.1 do not. An override that differs in
`noexcept`, in its result or in how a parameter is written (`const int`, `int[3]`) shares the offset in all of them. In the type of a member function Clang writes it everywhere. cl and GCC do in some names and not in others, so the library declines
those types for both, and for cl also templates of such functions (`restrict_in_function_types`). Asked of cl 19.43, GCC 11 and Clang 20:

```cpp
struct S { void r() __restrict; template <class T> void t(T) __restrict {} };
typedef void (S::*P)() __restrict;
typedef void F() __restrict;
template <class T> struct X {};
template <class T> void deduced(T) {}
template <class T> void written(T) {}
template <class T> void member(T S::*) {}
```

| | cl | GCC | Clang for Linux |
|---|---|---|---|
| `void pointer(P)` | no: `?pointer@@YAXP8S@@EAAXXZ@Z` | no: `_Z7pointerM1SFvvE` | `_Z7pointerM1SrFvvE` |
| `void argument(X<P>)` | no: `?argument@@YAXU?$X@P8S@@EAAXXZ@@@Z` | no: `_Z8argument1XIM1SFvvEE` | `_Z8argument1XIM1SrFvvEE` |
| `void bare(X<F>)` | yes: `?bare@@YAXU?$X@$$A8@@EIAAXXZ@@@Z` | yes: `_Z4bare1XIrFvvEE` | `_Z4bare1XIrFvvEE` |
| `written<P>(&S::r)` | no: `??$written@P8S@@EAAXXZ@@YAXP8S@@EAAXXZ@Z` | no: `_Z7writtenIM1SFvvEEvT_` | `_Z7writtenIM1SrFvvEEvT_` |
| `deduced(&S::r)` | yes: `??$deduced@P8S@@EIAAXXZ@@YAXP8S@@EIAAXXZ@Z` | no: `_Z7deducedIM1SFvvEEvT_` | `_Z7deducedIM1SrFvvEEvT_` |
| `member(&S::r)` | no: `??$member@$$A6AXXZ@@YAXP8S@@EAAXXZ@Z` | no: `_Z6memberIFvvEEvM1ST_` | `_Z6memberIrFvvEEvM1ST_` |

**`__unaligned`** (`QualUnaligned`, Microsoft's names only). Behind `*`, `&`, `&&` and `S::*`, and behind a member function, cl 19.43 and
19.50 write an `F` in front of the letter for `const` and `volatile`: `void p(__unaligned int*)` is
`?p@@YAXPEFAH@Z`, `void S::f() const __unaligned` is `?f@S@@QEFBAXXZ`. Unlike `__restrict` it makes another function: one with it does not
override one without it (cl: C3668), and both may stand in one class. Class layout and traits do not change with fields
that have it (also bit-fields and with `#pragma pack`; the records check has such classes), only `alignof` of the type itself does with Clang (1). Where nothing points to the type, only cl writes the `F`:

| | cl | Clang for Windows |
|---|---|---|
| `__unaligned int v;` | `?v@@3HFA` | `?v@@3HA` |
| `__unaligned int* p;` | `?p@@3PEFAHEFA` | declined |
| `typedef __unaligned int U; U a[2];` | `?a@@3PFAHFA` | `?a@@3PAHA` |
| `void q(U (*)[2])` | `?q@@YAXPEAY01$$CFAH@Z` | `?q@@YAXPEAY01$$CAH@Z` |

Declined with Clang (`unaligned_follows_spelling`): everything that points or refers to such a type, because Clang's name depends on how the
type is written. With `typedef __unaligned int U;`

| | cl 19.43 and 19.50 | Clang 20 |
|---|---|---|
| `void g(__unaligned int*, int)` | `?g@@YAXPEFAHH@Z` | `?g@@YAXPEFAHH@Z` |
| `void g(U*, int)` | `?g@@YAXPEFAHH@Z` | `?g@@YAXPEAHH@Z` |
| `int __unaligned S::* v;` | `?v@@3PEFQS@@HEFQ1@` | `?v@@3PEFQS@@HEQ1@` |
| `U S::* v;` | `?v@@3PEFQS@@HEFQ1@` | `?v@@3PEQS@@HEQ1@` |

An alias template does the same, and there Clang's versions differ from each other: with `MemberPtr<__unaligned int, S>` 11 to 19, 21 and 22
lose the `F`, 7 and 20 keep it. The library sees the type, not how it was written; a front end that has the symbol gives it as `link_name`.
The types above to which nothing points have one name with Clang 20 however they are written, and so have member functions with `__unaligned`,
also when a typedef of the function type declares or overrides them.

Declined: `int* __unaligned`, whose `F` Clang gives to what the pointer points to and cl leaves out; a member function with `__unaligned` and
`&` or `&&` (cl `GF`, Clang `FG`); a parameter or result that is itself `__unaligned`, and deduced results with it, which nobody asked about; and the
Itanium ABI, where Clang writes `U11__unaligned` and GCC does not have the word.

A template of a member function has the word for cl as well (`??$t@H@S@@QEIAAXH@Z`), but cl also takes an explicit instantiation that forgets
it, `template void S::t<int>(int);`, and then the name is `??$t@H@S@@QEAAXH@Z`. Clang refuses that one. GCC and Clang for Linux have `_ZN1S1tIiEEvT_`.

**`_Atomic(T)`** (`TypeKind::Atomic`) is a type of Clang's in C++; GCC and cl have it only in C, and there the library declines it. (With
GCC's `<stdatomic.h>` in C++23 it is a macro for `std::atomic<T>`, an ordinary class.) Clang 20 for Windows, Linux x64 and arm64 and macOS
arm64 agree about all of this:

| | |
|---|---|
| Size (`max_padded_atomic`) | up to 16 bytes the next power of two, and aligned to it: 3 bytes become 4, 12 become 16. A larger T stays as it is |
| Names | `_Z1fPU7_Atomici`, `?f@@YAXPEAU?$_Atomic@H@__clang@@@Z` |
| Class traits | as if the field were a number, also where T is a class. Clang then says that a class with an `_Atomic` class can be copied, and does not compile the copy |
| Plain data | by the C++03 rule not (`pod_allows_atomics`), so a base class gives away the padding behind it: x64, and arm64 except Apple's |
| By value | a number, pointer or enumeration travels like T, but one below 4 bytes is not extended |
| In a class by value | x86-64 System V: the class goes in memory (`atomics_are_memory`). Elsewhere its size decides, and it is never homogeneous |
| Behind it by value | x86-64 System V: Clang does not count the register that a lone one takes. A later class of 16 bytes or `__int128` for which one register too few is left is torn: `f(_Atomic(int), int, int, int, int, __int128)` has half of the last in r9 and half on the stack. Declined, as behind a `nullptr_t` |
| Type info | `__fundamental_type_info` |

Declined: a class, complex number, vector or pointer to member that is itself `_Atomic` and passed by value, which goes in a way of its own on each
target (cl's ABI: one argument for each field); a 16-byte number so passed, which no program confirmed (reading one takes libatomic); and T without a size (`int x[0]`), which gets one byte on Linux. T has to be trivially copyable.

**Template parameters that the argument does not show.** Clang from 18 on writes the parameter in front of the argument in names of function
templates, because two templates can differ in that alone; GCC from 14 on does so for some, and only for a template outside of every namespace
and class or directly in std: a name with `N...E` is as it ever was there, so the column for GCC is about the others alone. Class templates cannot be overloaded, and their
arguments stay as they were:

| Function template | Clang 18 and later | GCC 14 and later, not nested | Before, and Apple's Clang |
|---|---|---|---|
| `template <int...>` with none | `ITpTniJEE` | `IJEE` | `IJEE` |
| `template <template <class> class...>` with none | `ITpTtTyEJEE`, declined | `IJEE` | `IJEE` |
| `template <class T, T...>` with `int` alone | `IiTpTnT_JEE`, declined | `IiJEE` | `IiJEE` |
| `template <template <class...> class>` with `template <class T> struct V` | `ITtTpTyE1VE`, declined | the same, declined | `I1VE` |
| `template <C T>` with `int` | `ITk1CiE`, declined | the same, declined | `IiE` |
| `template <class T, T>` with `int`, 1 | `IiTnT_Li1EE`, declined | `IiLi1EE` | `IiLi1EE` |
| `template <class T, enable_if_t<(sizeof(T) > 2), int> = 0>` with `int` | the whole expression, declined | `IiLi0EE` | `IiLi0EE` |
| `template <auto>` with 1 | `ITnDaLi1EE` | the same | `ILi1EE` |
| `template <auto*>`, `<auto&>`, `<decltype(auto)>` | `TnPDa`, `TnRDa`, `TnDc`, declined | the same, declined | as with `auto` |

Microsoft names have the type of the value if the parameter is declared with `auto`, in class templates, too: `$MH00` for 1 and `$MPEAH1?v@@3HA` for
`&v`. A type that depends on another parameter changes nothing there. cl 19.43 and 19.50 do the same for `auto*`, `auto&` and `decltype(auto)`, without the
`&` of a reference, and write `$M$$VS` for an empty pack; Clang 20 writes `$S`, and for the others sometimes the type and sometimes not, so they are declined
for it. Clang 18 leaves the type of addresses out. Declined as well: `auto` with cl before 19.29 and Clang before 20, null pointers to members, an array
for `auto&` or as a pointer to its first element, and with cl a function with a `const` parameter: cl writes those in several ways.

What is declined needs the parameter itself, which the model does not have; `TemplateArg::unlike_param` says that there is such a one.
A front end has to set it, and `deduced_type` for `auto`: the library cannot see that it is missing, and would answer with the older name. The rule is
from the source of both compilers. The names check makes each kind for every compiler, as functions with names inside of them: global, in a namespace, in an inline one
and in std, and as members; `params_of_open_type` puts values of every type behind `auto` and behind a type that depends on another, in every place of a name. What both write for values was seen with GCC 14, 15 and 16, too
(which also define the older name as an alias), and with Clang 18.1. That GCC leaves nested names alone was seen with all three, too. Seen with Clang 20.1 and GCC 13.1, and Clang 20.1 writing names as 17, 11 and 6 did.

**ABI tags of a deduced result.** Clang and GCC add the tags of a function's result to its name, but forget them if they need the name
before they have seen the `return`. That depends on the body, which the model does not have, so the library declines
(`write` with `before_returns` in `src/names_itanium.cpp`; a name that is the same both ways is answered):

```cpp
struct __attribute__((abi_tag("t"))) S {}; // or std::string
template <class T> auto f(T) { struct L { __attribute__((used)) void m() {} }; return S(); } // Clang: _ZZ1fIiEDaT_EN1L1mEv
template <class T> auto g(T) { if (sizeof(T) > 9) return S(); struct L { __attribute__((used)) void m() {} }; return S(); } // _ZZ1gB1tIiEDaT_EN1L1mEv
auto h() { static int k = start(); return S(); } // GCC 11 and 16: _Z1hv, but _Z1hB1tv with `static int k = 0`
```

- Clang 7, 20 and 22: every name with a class of `f` in it, of whatever kind. Members of the class nearly always lose the tags. A
  function that is no template loses them when another template is instantiated between the class and the `return`. Outside of `f`:

  ```cpp
  template <class T> struct Near { friend constexpr bool near(Near) { return true; } }; // near(Near<L>()) in f: the friend's name
  template <class T> struct Reg { static const int id; };
  template <class T> const int Reg<T>::id = reg(typeid(T).name()); // Reg<L>::id in f: its name, and _ZTI and _ZTS of L
  ```

  Tables, thunks and static variables in members of the class were always tagged in ordinary code, but as the type info of the same class
  is not, and `__attribute__((used))` on a member loses them too, they are declined as well.
- `f`'s own name, its variables, their guards and temporaries keep the tags with Clang, so they are answered. Tried: using the variable
  before the `return` by its address as a template argument, in members of a class, call operators and lambdas that a static member or a
  friend of a template calls, in five kinds of `f`. They had the tag, or Clang itself crashed.
- GCC 11 and 16, in fewer cases 5: `f` itself and all that is in it, if `f` is no template. From a template GCC never writes them.
  What is declared outside with a class of `f` in its type gets its tags from `f`, so it can lose them too, though `f` is not in its
  name. That also depends on what the file names before it:

  ```cpp
  template <class A, class B> struct Two { A first; B second; };
  inline auto h() { static int k = start(); struct L { int v; }; return Two<S, L>{S(), L{k}}; }
  auto v = h().second;                   // GCC 11: v, also with `static int k = 0`
  decltype(v) w() { return h().second; } // GCC 11: _Z1wv, but _Z1wB1tv with `static int k = 0`
  ```

## Virtual tables
Two checks share the classes of `every_small_table()`, all small hierarchies and random classes with several, virtual and
repeated bases, results that need converting, pure and deleted functions.

- **`tables`** compiles to assembly and compares every entry of every table with what the compiler wrote: vtables,
  construction vtables, VTTs and vbtables, with the name of each thunk. It runs nothing, so it also covers systems that are not
  here, and Clang for Windows from version 7 on in Docker (`...-for-windows`). A table that only the compiler has fails, too.
- **`vtables`** is a program, run unoptimized and optimized. Every function writes down who it is and its `this`. Each is called
  through every base as C++ does it and as `virtual_call` says, and both must write the same. Then the object gets tables filled
  from `virtual_tables`, whose functions write down the same, and C++ calls those: the call must go through them, and arrive with
  the right `this` and result. It also compares where the tables say each base is, the vtordisps, and which entries of
  the VTT each constructor finds in the object (unoptimized only: an optimizer does without the VTT).

**The order of the slots.** Itanium's is that of the declarations. Microsoft's puts all functions of one name together, the last declared
one first, where the name is first in the class, whatever has it there: a function that is not virtual, a function template, a
`using`, a nested class or enumeration, also one that is only declared (`Record::earlier_names`). Friends
and what is in an anonymous union do not count, nor do templates of conversions, except one to a fixed type. cl 19.43 and 19.50 and Clang 20 for Windows agree but in two cases, each a fact:

```cpp
struct A { template <class T> void f(T); virtual void g(); virtual void f(int); };  // f, g
struct B { struct f *p; virtual void g(); virtual void f(int); };                   // cl: g, f. Clang: f, g (mentioned_classes_move_slots)
struct C { struct t {}; };
struct D : C { using C::t; virtual void g(); virtual void t(int); };                // Clang: t, g. cl loses t, which cannot even be called:
                                                                                    // no answer about its tables (used_names_hide_functions)
struct E { template <class U = int> operator int(); virtual void g(); virtual operator int(); };  // operator int, g
```

For cl every question about the tables of `D` is declined, also a call of `g`, and so are those of classes below it; its layout and its functions'
names are answered as ever. The same goes for a `using C::t` of an enumerator or a data member, and for `using enum`.

A virtual `operator<=>(const T&) const = default` brings a virtual `operator==` if the class declares none. cl and Clang, for Itanium as well,
put it behind all others, GCC 11 in front of all other new functions (`implicit_equality_is_first`). `every_earlier_name()` and
`every_implicit_equality()` make such classes, the second only for `tables`: nothing in the body of that function could say who it is. The
mistake `earlier_names_unsaid` leaves out what the caller has to say.

```cpp
struct W { int a; virtual void y(); virtual std::strong_ordering operator<=>(const W&) const = default; virtual void z(); };
// cl, Clang: y, <=>, z, ==. GCC 11: ==, y, <=>, z
```

What only tells how a compiler fills slots that nobody calls, or how it names a thunk, no program can see: those facts are in
the self-test of `tables` alone.

**One more slot in Clang than in cl.** Once an override has a slot of its own because its result needs converting, Clang gives each
override below it another one; cl only if the result is another type again. So what follows has another slot in each, and a class
like this cannot be shared between them. Each compiler is answered as it is (`covariant_slots_repeat`):

```cpp
struct P { int p; }; struct R0 { int a; }; struct R1 : P, R0 {};
struct A { virtual R0* w(); };
struct B : A { R1* w(); };                       // two slots in both
struct C : B { R1* w(); virtual void last(); };  // `last` is the third function with cl, the fourth with Clang
```

**`#pragma vtordisp(n)`** (`Record::vtordisps`). It says which virtual bases get the four bytes in front of them, for the classes written
under it. A class that is derived later keeps those that a base has, also under 0, and goes by its own value for the rest. With 2 every
virtual base with a table for virtual functions gets them, without a constructor and without an override; one whose only table is in a
virtual base of its own does not, though that one does. cl 19.43, 19.50 and Clang agree on `every_vtordisp_pragma()`, in the layout and in
every table entry that the library names.

```cpp
struct A { virtual void f(); int a; };
struct N : virtual A { int n; };                                  // no vtordisp: no constructor, no override
#pragma vtordisp(push, 2)
struct T : virtual A { int t; };                                  // one in front of A
#pragma vtordisp(pop)
#pragma vtordisp(push, 0)
struct U : virtual A { U(); void f(); int u; };                   // none
struct K : T { K(); void f(); int k; };                           // the one that T has
#pragma vtordisp(pop)
```

**What cl leaves out of a thunk.** While a base with a vtordisp is under construction, only the object knows how far it is from the
function's class. So a thunk has to take the vtordisp off (`$4` in its name) and, to get to another virtual base, go through the
vbtable (`$R4`). Clang does both. cl (19.43 and 19.50) does not always, which is a bug: the function can get a wrong `this` from a constructor.
The library says what cl does in three cases (`moves()` in `src/vtables_microsoft.cpp`, `vtordisp_thunks_are_partial`):

- The class itself overrides the function: as Clang.
- A base that is not virtual overrides it, and on each step from the class to that base one base alone leads to the table: as Clang, but where
  that base is inside another virtual base cl writes the constant distance that it has in this class, and does not go through the vbtable.
- The slot is one that the class adds for its own converted result, as `clone()` does: without the vtordisp.

Everything else is `SpecialSymbol::unknown`, because cl does it now this way, now that, and each rule that fitted all classes seen met one that it did not fit:

```cpp
struct A { virtual int f(); virtual int g(); }; struct B : virtual A { int f(); }; struct C : virtual B { int f(); };
struct D : virtual B { D() {} int g(); };
struct X : virtual A, C, D {};          // f: ?f@C@@$4..., with the vtordisp
struct Z : virtual A, virtual B, D {};  // f: ?f@B@@W..., without
```

Such an entry has its function and slot, but no name and no way to `this`; calls, the layout and the vtordisps do not depend on it. `tables` looks there
whether the compiler has a thunk of that function, whatever it adjusts, and counts it as not answered. The programs use the thunk that does all
(`whole_tables`), as they look at finished objects, where all ways lead to the same place. If the function's class is a virtual base and another base, too, which
C++ calls ambiguous, the tables are declined: cl looks for the class by name, so its `this` can be the other one, in a call as well.
These shapes are in `every_vtordisp()`, and `random_vtordisps()` makes families of them.

The three cases were also tested by a generator that shares nothing with ours, against all table entries in cl's listings (30 Dec, b6628f3, cl 19.50 and 19.43):
449,140 classes with 1,081,009 entries, of which the library named 956,453, none of them wrong, and declined 124,556.

**Bugs of Clang for Windows, not rules.** Behind a pure or deleted function that would need a thunk, Clang (20) leaves out the
thunks of the functions after it as well. That table is only in use while the class is being constructed. The library gives the
entries that would be right, as cl has them; `tables` does not compare them for Clang, and `vtables` leaves out classes with deleted functions:

```cpp
struct A { virtual void p(); virtual void q(); int i; }; struct B { virtual void p(); virtual void q(); int j; };
struct C : A, B { C(); void p() = 0; void q(); };  // called through B in the constructor, C::q gets a wrong `this`
```

A function in a base (not at offset 0) of a virtual base, that overrides one of a virtual base with a vtordisp, gets a wrong `this`
from Clang's thunk. The library declines the tables of such a class for Clang:

```cpp
struct I { virtual void f(); int i; }; struct Pad { virtual void g(); int p[4]; };
struct O : virtual I { O(); void f(); int o; }; struct V : Pad, O { int v; };
struct D : virtual V { D(); virtual ~D(); int d; };  // ((I*)&d)->f(): right with cl 19.43 and 19.50
```

**Several ways to a virtual base** (Microsoft's ABI). The classes on the way from the last one to the one that brings the pointer decide
which converted results get slots. Clang (seen in 8, 11, 14 and 20) lists the ways in the order of the bases, drops each whose classes are all
on another one, and takes the first. cl (19.43 and 19.50) agrees if every class that converts is on the first way of all. If not, it goes through the
functions of the last class again for another way (`covariant_ways_are_mixed_up`). Then a result converted once more has its last slot twice, which
does no harm; if the last class returns what the class on the way does, the slot of the first result loses the conversion, and a program
gets a wrong pointer. No rule for all such classes is known, so they are declined:

```cpp
struct Shape { virtual Shape* clone(); }; struct Named : virtual Shape { virtual void name(); };
struct Circle : virtual Shape { Circle* clone(); };
struct First : Circle, Named { First* clone(); };   // answered for both
struct Second : Named, Circle { Second* clone(); }; // answered for Clang, declined for cl, which has four slots instead of three
```

**Declined as well:** a function of the class that brings the pointer, if a class on only some of the ways left converts its result (one on
all of them, such as the last of a diamond, is answered; Clang refuses some of these classes itself). For cl that is any
class off the first way, and it counts for the functions of every class between that one and the last. Also a new function in the table of a
base that `__declspec(empty_bases)` and an empty base have moved: calling it crashes with cl and with Clang. And everywhere an assignment operator nobody wrote that overrides a virtual one.

Clang for Windows can also crash itself when it makes an object of such a class, or of one with it inside. Seen with Clang 18 to 22
for x64 and arm64; the same program crashes one version and not the next, so it is luck, and no version is asked:

```cpp
struct V {}; struct T { virtual void v(); }; struct E {}; struct N { N(); };
struct __declspec(empty_bases) M : virtual V, T, E {}; // the vbtable pointer is at 0 and T at 8
struct D : M { virtual ~D(); }; struct X : D { N n; }; // new X: Clang crashes in X::X
```

The checks that need the virtual tables never make one, as the library declines it. `records`, which only asks for the layout, makes it always, but
no object of it for Clang, and counts that as `miscompiled` (`has_new_function_in_moved_table`). It also compares, class by class, that this shape is what the library declines.

## Pointers to members
Two checks on the classes of the virtual tables checks and those of `every_inheritance()`, `every_own_pointer()` and `every_table_choice()`. On Windows the
program needs the size of a pointer before the class for every fifth class, which gives it the largest form, and between the
braces for others, among them at least two of five of those where that matters.

- **`member_constants`** compares the bytes of constants with the assembly: a pointer to every public field and every function of
  a class and its bases, the same converted back to the base, and null pointers. Not for cl, which makes most of them when the
  program starts and stops with an internal error at others. `uncompared` are numbers that mean nothing (all but the address in a null
  pointer to a function of Microsoft's ABI) and what Clang converts wrongly, see below.
  GCC 6 and 7 for x64 and GCC 7 for arm64 make no constant of some function pointers that are converted to a derived class and back (GCC 5
  and 8 do; GCC 6 for arm64 was not tried): the file has 0, and its start function stores the numbers. Those words count as `uncompared`, too, each only if that store is in the assembly, and only
  as many as have been converted back; `member_pointers` compares such conversions when the program runs.
- **`member_pointers`** is a program, run unoptimized and optimized, that takes every member of every class that can be made, in its own class
  and in each base: C++ makes the pointer, converts it and uses it; so does the program with nothing but the library's
  numbers, on bytes. Both must have the same numbers and reach the same field, or the same function with the same `this` and result,
  C++ also with ours and we with C++'s. Bytes that no field has are garbage in ours. Where C++ has a thunk
  (`??_9`), ours points to machine code of the program itself. Null pointers go both ways through every conversion, and `==`
  of C++ is compared with ours on pairs that differ in one number. Every comparison counts: 6 for each member, and up to 9 more for a field, a thunk
  and the conversions. The pairs of `==` are one of them, and whether each of these pointers is null another.

**Null differs between cl and Clang.** For a class with virtual functions and one field in the pointer, a null pointer to a data member
is 0 for Clang and for cl up to 19.42, as the vtable pointer is there, and -1 for cl from 19.43 on (`null_data_member_by_class`). A null
pointer passed between files of the two is not null on the other side. Seen in cl 19.29, 19.30,
19.34, 19.36, 19.38, 19.40, 19.42 (0) and 19.43, 19.44, 19.50, 19.52 (-1), wherever
the size was first needed (the largest form has 0, 0, -1 in all of them), made at run time, as a constant, in zeroed memory and
converted from a base. The
name of a null pointer as a template argument is no sign of it: it has 0 (`$0A@`) in all of them.

**Which table.** Several tables can have a function, and the numbers of a pointer to it say which. All of them work; only the right
one is equal to C++'s. Clang takes the one that needs no virtual base, then the first in the object. cl takes the first in the object
of those that need no virtual base, too. If there is none, it takes what it would take for the first base that has any, though
another can be in front of that in the object:

```cpp
struct A { virtual void f(); }; struct B { virtual void f(); }; struct C : virtual A, B { void f(); };
struct D : virtual C { void f(); }; // cl: the B in C; Clang: the A, which is in front of C
```

If a class has the first one's class again as a direct base, cl takes that copy, wherever it lies; a class derived from it takes the
first in the object again. cl 19.43 and 19.50 were asked about 2799 classes with up to three bases, 420 of them with a virtual one
next to those, and the rule fits all of them:

```cpp
struct A { virtual void f(); int a; }; struct B : A { int b; };
struct C : B, A { void f(); }; // cl: the A behind B; Clang: the A in B
struct D : C { void f(); };    // both: the A in B
```

That is not all of cl's rule. It was asked about 3600 random hierarchies, 2889 of them with several tables, and no rule tried fits
them all. The library declines where the simple one can be wrong (`Unsupported`), always with virtual bases: if the class that brings
the chosen table is also in a virtual base; and if every table is in one, for a class that brings two of them, a class between that
has several and does not override the function, and a base that is also a base of the one next to it. Of the 2889, 1297 are answered,
all right, among them all 805 without a virtual base; none of these was such a class. Virtual calls are not concerned: for
them any table will do.

```cpp
struct A { virtual void f(); }; struct B { virtual void f(); };
struct C : virtual A, virtual B { void f(); };
struct D : virtual B, virtual C { void f(); }; // &D::f is declined, &C::f is not
```

**A number that nothing reads.** In the largest form without an entry in the vbtable, the place of the vbtable pointer does not
matter, but `==` compares it. cl writes one if it converts between two classes with virtual bases and has anything to change: that of the derived class, or of the new one if the old type had no such number. Else it writes 0; Clang always
0 (`converted_pointers_have_vbptr`). So with cl a pointer that went to a derived class and back is not equal to the one it was.

**Bugs, not rules**, counted as `miscompiled`. The program proves each one: the compiler's own pointer leads elsewhere, the library's to
the member in the same run.
- cl 19.43 and 19.50, unoptimized and optimized, can forget where the offset counts from if one of the classes has virtual bases:

  ```cpp
  struct A { int a; }; struct B : virtual A { int b; }; struct Q { virtual void q(); int r; };
  struct D : Q, B { int d; };
  int D::*to = &Q::r;                            // right
  int Q::*volatile back = static_cast<int Q::*>(to); // leads 32 bytes in front of r
  ```
- cl 19.43 and 19.50, unoptimized and optimized, can keep the old class's entry of the vbtable though the new class has another
  place for that virtual base. Seen where a class in between has a virtual function of its own:

  ```cpp
  struct X { virtual int f(); }; struct E : virtual X { int e; };
  struct A { virtual int f(); }; struct B : virtual A { int b; int f(); };
  struct M : B { virtual void g(); int m; }; struct D : E, M {};
  int (B::*own)() = &B::f;  // entry 4
  int (D::*to)() = own;     // still 4, which is X in D: calls X::f. With 8, as the library says, cl calls B::f
  ```
  Without `g` cl writes 8, too: `M` is then not at offset 0 of `D`. Where it is, cl thinks that nothing changes, also on the way back to
  the base. In the largest form it leaves the place of the vbtable pointer as well (8 and 4 instead of 16 and 12). Read as numbers that
  would lead to the member, but cl does not read that place once the class is complete (any number does) and takes the table of `D`. So here cl's own pointer has to run another function than cl's direct call before the program calls it wrong.
- cl 19.43 and 19.50 keep the place of the vbtable pointer in the derived class if a pointer in the largest form is converted back to a
  base that has its own elsewhere. cl's own calls do not read it, but `==` says that it is not the pointer it was, and it is wrong as a number: following it, as the library's way does, leads elsewhere.
- cl has an internal error (C1001) at converting from the largest form of a class without virtual bases to a class that has
  some, except for functions if both have the largest form. That side of C++ is left out and counted, too.
- Clang (20) for Windows forgets the offset inside a virtual base. The pointer calls another function:

  ```cpp
  struct X { virtual void x(); int f; }; struct W { virtual void w(); };
  struct V : X, W { void w(); }; struct B : virtual V { void w(); }; struct D : B {};
  void (B::*own)() = &B::w;       // right
  void (D::*converted)() = own;   // calls X::x
  ```
- Clang 7 to 16 for Windows (x64 and arm64) loses the offset if it works out a conversion over two or more levels of bases as a constant,
  as for a global, a static or a `constexpr` one. 17 to 20 have it right, and so has every version for a local pointer and one
  converted when the program runs:

  ```cpp
  struct N { int i; }; struct V : N { virtual void v(); }; struct D : V {};
  int D::*wrong = &N::i;                       // 0, the vtable pointer
  int D::*right(int N::*p) { return p; }       // adds 8
  int V::*one_level = &N::i;                   // 8
  ```
  So one pointer has two values in one program, which are not equal. The library declines such a conversion, and a pointer made with one,
  if the way is not 0 (`constant_conversions_lose_levels`): 1454 of the generated ones.
- Clang 7 and 8 for Windows also stop, or write a wrong number, at such constants of data members, over one level too, if one of the two types has
  several fields and a number or the count of fields changes. Declined, too (`constant_conversions_lose_fields`): 1588 with Clang 8.
- The wrong slot of cl, see below: a pointer to such a function has it, too. The library names the same table and the slot that is right in it.

**The form is fixed where the size is first needed**, for cl also between the braces of the class. There the class has no vtable pointer of its
own yet, whether its virtual functions are in front of that place or behind it:

```cpp
struct N { int i; void n(); };
struct T : N { typedef void (T::*H)(); static const H table[2]; int k; virtual void f(); void g(); };
// sizeof(T::H) is 8, also after the class, and 16 without the table
void (T::*lost)() = &N::n; // compiles, and calls n with a `this` 8 bytes in front of the N
```

What was tried between the braces of `struct U : N`, with `typedef void* (U::*H)();` there (cl 19.43 and 19.50):

| Needs the size: `InsideClass` | Does not: `AfterClass` |
|---|---|
| a field, a static array `static H h[2];` | a static member without a value, `static H one;`, and an array of holders, `static Hold<U> h[2];` |
| `sizeof(H)`, also in a `static_assert` | `alignof(H)`, `alignas(alignof(H))`, `noexcept(sizeof(H) == 8)` |
| an array type, `typedef H Pair[2];`, also as a parameter, `void take(H a[2]);` | a typedef, a parameter, a result, a pointer or reference to one |
| a template argument, `typedef Nt<U, &U::u1> OnClick;` or `Nt<U, nullptr>* q;` | inline bodies, default arguments, initializers of fields |
| `static constexpr H none = nullptr;`, also `static inline` | nested templates, nested classes of a template, a nested class defined behind the braces |
| all that in a class nested at any depth | |
| only cl 19.43: `decltype(&U::u1)`, `static constexpr H one = &U::u1;` | only cl 19.50: the same two |

**The table is not complete, and the last row shows that it depends on the version.** To be sure, ask the compiler in question behind the class
for `sizeof(void (U::*)())` and take the value with which `layout_of` gives that size: for the classes where it matters 8 is
`InsideClass`, 16 `AfterClass` and 24 `BeforeClass` on x64. A `static_assert` keeps it so. It matters only if the class is the first
with virtual functions and all its bases are at offset zero without them (`member_pointers_fixed_in_class`).

A field that holds such a pointer shows it: one of a nested class or of a template (`Hold<T>`) is inside, one of a plain class is before,
as that class was there first, and so is a base, even `Hold<T>`. The library works that out (`first_needed`), but takes every template for
one made inside: for a field of an explicit specialization in front of the class (`template <> struct Hold<T> {...};`) say `BeforeClass`. For the rest the caller has to say it in
`Record::member_pointers_needed`, or gets the wrong form. What such a pointer cannot say, as `lost` above, is declined. Clang refuses the class
if the place is in front of the first virtual function, and counts the vtable pointer behind it, so there the form is that after the class. Null of a
data member does not depend on the place.

**No choice by keyword.** `struct __multiple_inheritance C;` is an error in cl and Clang if the class would have another form anyway. The one
that a header can choose is the largest, by needing the size of a pointer before the class (`MemberPointersNeeded::BeforeClass`).
Targets that are only compiled for have nothing but `member_constants`: the numbers, their places and null are compared, but not how one is
used or compared (`MemberPointerUse`). A mistake there shows only where a program runs, so that is a question of its own:
`member_pointer_use` answers only where `member_pointers` ran, the others also where `member_constants` passed.

## Type info
Two checks again, on every way to inherit from up to two classes that share a base (`every_small_inheritance()`), and on random
families in which bases are private, protected, repeated and virtual more often than elsewhere.

- **`typeinfo`** compiles to assembly and compares every field, every text and who shares it (`linking`) with what the
  compiler wrote, for these classes and for pointers, member pointers, functions, arrays and enumerations of types that are
  complete, incomplete, in templates, in functions and in anonymous namespaces. An object that only the compiler has fails, too.
- **`casts`** is a program, run unoptimized and optimized. C++ first answers with its own objects. Then the same objects get
  virtual tables and type info that are made from the library's answers alone, and C++ has to give the same answers:
  `dynamic_cast` from every base to every other class (down, across, to `void*`, ambiguous, not public), `typeid` with `==`, `name()` and
  `hash_code()`, and `catch` by reference, value and pointer. On Windows C++ throws, and our type descriptors take
  the place of the compiler's before anything looks for a handler. Elsewhere the program calls `__cxa_throw` as compilers do, and also
  asks our type info whether it catches what C++ throws. macOS on x64 tells types apart by address, where a copy is never
  equal: there both sides are ours, and `__dynamic_cast` is called directly.

`type_info_sees_shared_once` and the other facts that no cast depends on are in the self-test of `typeinfo` alone.

**A bit of cl that has no meaning.** The flag 4 of a class hierarchy says that a class is in it several times. cl 19.43 and 19.50 leave it out for
about half of these classes here (164 of 327 with seed 1, 175 of 336 with seed 2, without `every_moved_base()`; both versions the same), and the best rule we found is wrong for one class in a hundred. Clang always sets it, and so does the library. `typeinfo` compares this bit for Clang only and
counts the differences of cl as `tolerated`; no other bit may differ. `casts` runs everything a second time without the bit, with the same results.

**Which bases cl calls not visible** (attributes 1 and 8) is no rule that Microsoft wrote down. Ours was found with 2100 random classes and then
gave the right answer for 4000 others. Clang has a simpler rule, and so `dynamic_cast` differs between the two in some classes with private bases.

**cl from 19.51 on disagrees with itself** about an empty base at the end of a class. It moved that base back by one byte, but type info still
has the old place. So a static conversion and a `dynamic_cast` to the same base give two addresses, in plain C++:

```cpp
struct P { virtual void f() {} int i; }; struct E {}; struct D : E, virtual P { virtual void g() {} };
D d; E* a = &d;                          // 15 bytes into d
E* b = dynamic_cast<E*>((P*)&d);         // 16 bytes into d
```

The library says what the compiler does: 15 in the layout, 16 in type info (`type_info_has_unmoved_bases`). Seen with 19.52. `every_moved_base()` has
such a base alone, with bases of its own, below other classes, virtual and twice, and functions whose result is converted to it.

**Who shares the descriptor of a base** (`??_R1`) of a class that only one file has: cl always shares it if other files can have the base, and so
does the library. Clang writes it as internal if such a class comes first in the file, and shared if another one does. Both work, also
with ours next to them, so `typeinfo` does not compare this one bit for Clang.

**A bug of libstdc++.** Some casts between classes with several ways to a virtual base crash in any C++ program (GCC 5 to 16, and Clang with the
same library, on Linux and with MinGW). A cast that crashes with the compiler's own type info is not asked with ours, only the `typeid` of its object, and counted as `miscompiled`,
of which there may only be a few (0 to 3 of 23000 seen, with 13 seeds):

```cpp
struct S { virtual void f() {} int i; }; struct A : virtual S {}; struct B : virtual S, protected A {};
struct C : virtual protected S, virtual B, virtual A { virtual void g() {} };
struct D : protected S, protected B, C { char c; };
D d; A* a = dynamic_cast<A*>((S*)(void*)&d);  // from the S that D itself has: a crash
```

**Declined:** 32-bit targets; the type info of a class in a function of a template that is not inline, which may be explicitly specialized;
with GCC that of a template specialization that is not complete (shared or not, depending on the version and on whether the
template is defined); and every class whose layout or tables are declined.

**Key functions** are not known to the model, see `Linking::Shared` in `abi.hpp`. That a type info with Apple's mark never equals
one without is from the source of libc++ (`<typeinfo>`); `casts` asks it of every class on Macs with arm64.

## Constructors, destructors, new and delete
**`lifetime`** is a program, run unoptimized and optimized. Each object is made and destroyed in two ways: as C++ does it, and by calls that
follow only `structor_call`, `call_plan`, `allocation`, `array_cookie` and `virtual_call`. All four combinations have to leave the same log
(who was constructed or destroyed where, which operator was called with what, which function a virtual call finds at that time) and
the same bytes, except in padding: no field or pointer has those, and compilers do write there (Ubuntu's GCC 15 stores a last int with 8 bytes). The classes have arguments of every kind, one or several bases, virtual ones, virtual destructors, alignments up to
64 and every set of up to two operators of their own. Some constructors and destructors are only declared: there the symbol is a stub of ours that
reads its arguments by the plan, so C++ is the caller. And deleting destructors of ours stand in tables of ours for each way to write `delete`.

Where no program can run, `lr_run()` compares arrays and single objects of classes without bases and virtual functions (memory, alignment, start,
the first 64 bytes, what is freed) by what Clang's optimizer finds (with
`-fno-builtin`, or older ones take `operator delete` for a `free` that changes no variable). It asks the same number of things of every class, whatever the
library answers: where the library says that there is no cookie, no size or no element size, the compiler must not have written or passed one.
What the generator itself finds wrong or missing (`mismatch`) is a line in both kinds of program. That a constructor returns `this` on macOS arm64 only a program there can see.

No fact leads to an answer that forgets something, so the self-test also plants mistakes (`MISTAKES` in `run.py`, `mistaken()` in `verify/lifetime.cpp`),
in programs and in rows that are only compiled: no arrays at all, none of classes aligned to more than 8, no word about the size of an
element in front of an array, and a size for the global `operator delete[]` of an array without a cookie.

What compilers do that no document says, or that differs from it:

| What | Seen in |
|---|---|
| In C++14 a cookie is never above 16 bytes, so the elements of an `alignas(32)` class are not aligned | cl 19.43, 19.50; not Clang for Windows |
| `delete[]` passes the size of one element to the class's own operator, if there is no cookie; of a `T[n][3]` that of one `T` | cl 19.43, 19.50, Clang 7 to 22 for Windows |
| `-std=c++1z` has no `operator new` with an alignment | GCC 5 and 6 |
| `delete` passes no size to the global operator, also in C++14 and later | Clang 7 to 18 everywhere, Clang 7 to 22 for MinGW, Apple's Clang 17 and 21; not GCC, cl and other Clangs from 19 on |
| The deleting destructor frees the memory for every flag that is not 0 | Clang 20 for Windows |
| `::delete p` calls it with flags 0 and frees the address that comes back | Clang 20 for Windows |
| `??_D`, `??_G` and `??_E` are only in files that needed them | cl, Clang for Windows |

**A bug of GCC, declined** (`cookies_ignore_aligned_delete`). It writes a count only if there is an `operator delete[](void*, size_t)`, but its
`delete[]` may choose one with an alignment, and then reads a count that nobody wrote:

```cpp
struct alignas(32) A { int i; static void operator delete[](void*, size_t, std::align_val_t); };
A* p = new A[3];  // no cookie
delete[] p;       // reads one in front of p
```

Not compared: what happens when a constructor of an array throws, and `new T[n]` with a count that is too large.

## Wrappers
**`wrappers`** checks the text of `write_wrappers()`. The program declares functions of every kind over many types (free, static and virtual
ones, with every qualifier, operators, conversions, templates, copies, moves and destructors of nine classes, constructors that take each type, variables, some members of
`std::string` and `std::vector`) and has the text of two units in it: one with the usual `ResultLayout`, one with places and states that the
seed draws. Each wrapper is called by its C signature nine times: once so that nothing is thrown, and with a `std::exception` and with an `int`
at each of the first four places that can throw, which are the constructors of parameters and results and the end of the function. Every
call compares seven things: the state, which function ran, its `this`, its arguments (of references where they are), the value or the text, how many
objects are alive after the value was ended, and that nothing beside the parts of the result was written.

- The text also has to compile without a warning (`-Wall -Wextra -Wconversion -Wold-style-cast -Wshadow -Werror`, for GCC `-Wuseless-cast` too,
  `/W4 /WX /permissive-`), with exceptions and without (`Program::strict`). There the functions around it count as a system header. Only
  `-Wuseless-cast` is switched off in the text, by name: `#pragma GCC system_header` does nothing in a source file but warn about itself.
- Friends that only a class declares have the shapes of bullet and fmt: in a class template, by value in an inline namespace, with a number beside
  the class, by a pointer, and beside visible functions and templates of the same name; and of LLVM, found through a class derived from the one that
  declares it, or inside it.
- Classes that nothing needed before the call: one of a template by value, which the call fills in, and one that is only declared, by reference and pointer.
  By value a class that is only declared is refused.
- Private and protected types in the signatures of public functions, from C++14 on: classes, a class template's specialization, enumerations, one
  inside another, and a private function's address as a template argument. C++11 has to refuse them, and Clang 7, which does not take the text for it.
- Eleven texts for a wrong idea of the library must not compile (`Program::refused`): another size of a class, another parameter, result or `const` of
  a function, another type of a variable, another parameter of a constructor or one more, another parameter or result of a friend. The right one must. What cannot be wrapped must be refused by the library, each wrong place in a
  `ResultLayout` alone as well (`refusals()`).
- Where programs cannot run, the text compiles, which holds its sizes and types, and the signatures are compared.
- Each part of a result is planted wrong alone (`WRAPPER_MISTAKES`), and in the text: no `catch (...)`, the text of the exception not
  copied, a neighbouring overload.
- A constructor that the model describes wrongly is not always noticed: [wrappers.md](wrappers.md) says when.
- With Microsoft's headers Clang needs C++14.
## The headers module

Real headers go through `read_headers`, and the core answers for every declaration that came out:

```
cmake -B build/headers -DLINKRULE_HEADERS=ON -DCMAKE_PREFIX_PATH=<LLVM 18 or 20 with its development files>
cmake --build build/headers --target linkrule-headers-check
python headers/check.py                # every library that is here; --only std-gnu for some
python headers/check.py --self-test    # one planted mistake in the reader at a time
```

LLVM's own archive for Windows (`clang+llvm-20.1.8-x86_64-pc-windows-msvc`) works; it needs `-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded` and a
Visual Studio environment, or `-DLINKRULE_DIAGUIDS=<Visual Studio>/DIA SDK/lib/amd64/diaguids.lib`. After a configure that failed, delete the build folder: with
`CMAKE_CXX_COMPILER` given again, CMake drops its cache and with it `LINKRULE_HEADERS`. Microsoft's library from 19.50 on refuses Clang 18.

- **Clang** says what is declared: every type level by level, qualifiers, `noexcept`, conventions, access, deleted, virtual, pure, final, inline,
  special members, bit widths, what a typedef stands for, what is under an enumeration, `thread_local`. And what follows from it: size,
  alignment, places of fields and bases, traits, symbol names, the name of the type info, the size of a pointer to a member, and the
  virtual tables entry by entry with their thunks. The walk through Clang's side (`check_clang.cpp`, `check_types.cpp`) is written a second time
  and shares nothing with the reader. The core is asked as this Clang for that, since it is Clang that is compared with.
- **cl and GCC themselves** are then asked, with the core answering for that compiler, about what a program can name: classes (with the types of their
  fields), enumerations, typedefs, functions whose address it can take, and pointers to virtual functions, which hold the place in the
  table (cl: the name of what they point to). In C as well. There GCC takes `_Float32` and `float` for two types, and the reader has one for both, as
  they have the same format and are passed the same way. The question is then whether the type is any of those of that format (`associations()`), so no
  question is left out, and `_Float32` read as `double` is an error. The numbers are read from the object file; nothing of a library is run. Where the
  target is cl, only this part says something about cl.
- **Row `odd`** (`headers/odd.py`): small headers with everything that once came out wrong. Each has to be right, or be declined for exactly the
  reason that is written there. For some of its functions the core also has to say how they are called
  (`called`), as for one with the `std::string` of libc++; every row counts the functions it does not say it for, by reason. Row `surroundings`: with every variable set that Clang's libraries ask the environment for, and a header in the
  current folder, nothing of that is read. `headers/table_order.hpp` has the classes whose table cl orders differently, with what cl, Clang for
  Windows and GCC say of each.
- **Planted mistakes** (`--self-test`): each is made in everything the reader said about a small header with something of everything. The comparison
  with Clang has to notice it; the real compilers are asked with the mistake, too, and the run says which part noticed.
- **Nothing goes missing:** `check_clang.cpp` counts the declarations by a walk of its own. Each one is compared, declined with a
  reason, has nothing to link to (`static`, anonymous namespaces; static members are compared), or is a member of a class that says so
  (`Declaration::members_left_out`), which only one that Clang made from a template may. A reason that is not in `DECLINED`
  fails, and so do a difference, a row that compared nothing, a run whose `--only` chose no row, and a real compiler that refuses more than a fifth of the questions.
- **Who has a symbol:** `Declaration::symbol` says whether a caller can link with the library (`InLibrary`), needs a wrapper (`InUsers`: inline, a
  template with its body in the header), or neither. The reader takes it from Clang's linkage, the check from the words of the source, and for headers of
  ours the object file of cl and GCC has to agree. `Declaration::constants` are the enumerators; the compilers are asked for their values.
- **Other constants:** `Declaration::value` (a const variable), `Declaration::defaults` (default arguments) and `Headers::macros` have a `Value`, which Clang
  works out for the target (`headers/values.cpp`). A macro has no type and need not be an expression, so the headers are read a second time with one
  variable for each macro behind them; the errors of that are not told. The rows "values of ..." say what has to come out. No other compiler is asked.
- **DLLs:** `Declaration::dll_import` says what is reached through `__imp_`. A program that knows only the symbols and this bool is linked with a
  DLL made for it (the row `dll`): every address has to be the one the DLL gives, a function also works by its own symbol, and a variable must
  not link by it. In the other rows cl has to ask for `__imp_` for exactly these functions.
- **A saved model** (`read_headers` with a file): in every row the model goes through the file's tables and back, and has to be the same byte for byte and give the
  same answers. The row `saved model` (`headers/check_saved.cpp`) changes what the file depends on, one thing at a time: a header (of the same length), one that
  comes to stand in an earlier folder, one that `__has_include` asked for, each kind of thing in the request, the current folder, the reader, any byte of the file, its length. It must
  not be taken then, and must be when all is as before. Four threads write and load one file at once. `--self-test` plants five mistakes in that, a word
  in each source of the reader in turn, which has to change the key (`headers/reader_hash.cmake`), and a new field in each struct of the model, which
  has to stop the build.
- **On GitHub** (`.github/workflows/headers.yml`): Ubuntu with its GCC, GNU's and LLVM's library, and macOS on arm64 with Apple's SDK, compared with
  LLVM 20 and with Apple's own Clang. A new version there that the core was never checked with fails the row, as nothing can be asked then.
- **What a user misses:** of what is declined, the run lists apart what a library can have a symbol for: `dllimport`, `extern template`, or
  no body in the headers, also not in the template it was made from. Microsoft's headers are read as with `/MD`; otherwise they do not say
  what their library exports.

### What Clang shows and the model cannot say

With a reason, also for everything that has it by value: variable templates; template arguments that are alias templates, class values, floating-point numbers or wider
than 64 bits; signatures that depend on a parameter through an expression; signatures with `void_t<typename T::x>*`, which GCC abbreviates as `void*` and Clang does not;
`requires` and `enable_if` on a function; `consteval`; `this`
as a declared parameter; functions in several versions for different processors; things in an inner block of a function; an assignment that is itself
`const` or `volatile`, unless it is deleted, or that only temporaries have (`operator=(...) &&`); a constructor from `volatile T&&`; a class whose copies or moves `requires` rules out;
typedefs that change an alignment; `packed` on one field; `ms_struct`, `layout_version`, `randomize_layout`, mac68k alignment;
`_Atomic` unless the compiler is Clang, vectors of `bool`, NEON's outside of a field, address spaces and other types the model lacks, among them `_Float32`, `_Float64`, `_Float128`, `_Float32x` and
`_Float64x`, which are types of their own for GCC from version 13 on; `regparm`; outside of Windows, a type
inside of another that is a function with a `noescape` parameter, because Clang's name says so and GCC's does not (for a function itself, neither its name nor its calls do); C functions without a prototype;
Microsoft's `abstract` behind the name of a class; pointers to members whose form a pragma or a keyword chose
(`pointers_to_members`, `__virtual_inheritance`), and the classes behind such a pragma; `noexcept` that depends on a parameter, in a function type
inside of a signature; a `thread_local` with `constinit`, which may be used without its wrapper; a function with `target("...")` that takes or
returns more than 16 bytes that are or may hold a vector; variables of typedefs with an alignment of their own.

Every attribute that `headers/attributes.hpp` does not list, on a class, enumeration, typedef, function, parameter, field, variable or type,
is a reason with its name in it: `transparent_union`, `pass_object_size` and `interrupt` are, and so is what a newer Clang adds. The list has two
parts: what the reader looks at itself or Clang puts into the type, and what changes no name, layout or call. For a new one: find out which it is
with the compilers, then list it; if Clang 18 does not have it, in `clang_version.hpp`.

Attributes of cl and GCC that Clang does not know are not in its tree. Nor are those that only a Clang newer than the reader's knows, or Apple's: for these targets, too, an unknown attribute is a reason. The reader looks at every one that is written, also in system headers and
with `-w`. What is known not to matter (`is_harmless_when_skipped`) passes. Every other name is a reason of the declaration that it stands on, which the
places in the source tell: `scalar_storage_order`, `[[vendor::x]]`, `__declspec(x)`. Where nothing is found, as on a namespace, and for
`#pragma scalar_storage_order`, there is an error in `Headers::messages`. Inside of a function's body and on an enumerator it does not matter.
If the library was made with this Clang or an older one, none of this is asked: it skipped them there, too. Not noticed: `#pragma GCC target` and `optimize`, and a header that asks
`__has_attribute` for what only GCC has, and is told no. Also not noticed: an attribute that Clang knows and ignores where it stands, if GCC honours it there.

**Which macros the headers see.** They choose code by them: `std::variant` of libstdc++ 13 is another class with `__cpp_concepts` 202002 (GCC 13)
than with 201907 (Clang 18). For GCC the reader sets, by version from 5 on and by standard, every `__cpp_*` that GCC has without further flags, and
takes away those that only Clang has (`headers/gcc_macros.hpp`, written by `headers/gcc_macros.py` from GCC's own `c-cppbuiltin.cc`), and `__cplusplus`, which is 202100 for C++23 before 14;
`__GNUC__`, `__GNUC_MINOR__` and `__GXX_ABI_VERSION`; and there is no `__clang__`, `__clang_*__` or `__llvm__`. The values are those of the last release of
each version: GCC 12.1 and the like can have an older one. A header that then uses what Clang cannot do is an error in `Headers::messages`
(the library of GCC 16 has `this` parameters before C++23, which Clang 18 and 20 refuse; as C++23 Clang 20 reads it);
only `__builtin_isnanf`, `isnanl`, `isinff` and `isinfl` (OpenCV) are functions in front of the header, with
the conversion to `float` or `long double` that GCC makes, `__builtin_isinf` is given the meaning of `__builtin_isinf_sign` (minus infinity is -1 for GCC), and
the attribute `__assume__` (libstdc++ from 13) is one that says nothing. In C `_Float32` and its like are words for `float`, `double`, `long double` and `__float128`.
On arm64 GCC has 30 vector types built in (`__Float32x4_t`, `__Int8x16_t`...), and glibc's `bits/math-vector.h` uses two of them, so every `<math.h>` does: each is a
typedef of Clang's own NEON type in front of the headers, which has the same name in symbols.
None of these is a macro, or `#ifdef`, `#` and `##` would show it. In C the four builtins have no value: the size of an array that needs one is an error. So is, once `_Float32` or
its like was used, `_Generic` or `__builtin_types_compatible_p` outside of the body of a function: they are types of their own for GCC.
Whether `delete` is told the size comes from the core for every compiler (`has_sized_delete`), not from the Clang that reads: `__cpp_sized_deallocation` says it to headers, and the size of a class can depend on it. The row
"macros of GCC" asks GCC for each. `__has_attribute` is asked as GCC understands it: also for the attributes of the standard (nlohmann/json puts `no_unique_address` on a field so),
and not for Clang's own. Still Clang's answers: `__has_builtin`, `__has_cpp_attribute`, and no to an attribute that only GCC has; `__has_feature` and
`__has_extension`, which GCC has from 14 on and Clang's own headers need; what flags such as `-fconcepts` change. For cl, `__has_attribute` is not defined, as
cl has none (Abseil would put an `enable_if` on functions that cl's do not have); `_MSC_VER` and its like are set, and `__cplusplus` is 199711 as without `/Zc:__cplusplus` (with it: `defines`; yaml-cpp has two functions more then), but `__cpp_*` and `__clang__` are Clang's: in C++20 cl 19.43 has `__cpp_constexpr` 202002, `__cpp_consteval` 201811 and
`__cpp_nontype_template_args` 201911, Clang 201907, 202211 and 201411.

A class with `internal_linkage` has a reason, and so has what is in it or has it as a template argument: the names of its members and tables are
others (`_ZNL1A1fEv`).

With a reason unless the target is Clang, because Clang understands it in another way than the compiler of the library: `#pragma pack` between the
braces of a class; an alignment on a declaration in front of the class (cl forgets it); an alias template with an alignment (GCC keeps
it); a template that is declared once as `class` and once as `struct`, as a template
argument for cl.
Alignments of typedefs: cl takes the largest on the way through typedefs of typedefs, arrays and `const`; Clang and GCC the last one. For cl and Clang
for Windows, one that is written counts under `#pragma pack` even if the type has it anyway, so the reader passes all of them on as
`Field::align`; for GCC and Clang elsewhere it is the alignment of the type, which `packed` takes away and `#pragma pack` limits. With a reason
where cl and Clang part: typedefs of typedefs whose last alignment is not the largest, one behind `decltype` (cl forgets it), an array of a
typedef that lowers it, and templates with such a typedef as an argument.
There cl keeps the alignment, `Box<int>` is then what was made first, and the alignment goes on: into the templates that `Box` uses, out of `A*`
and `A()` into what a specialization makes of them, out of the default of a parameter, out of `Traits<int>::type` and out of what a call deduces
(cl 19.43; an alias template with an alignment loses it). So with one such argument anywhere, every class of a template that has the type under the
typedef among its arguments is a reason, `std::vector<int>` as well.
`typedef const struct {...} X;` and `typedef struct {...} X[2];` name no class for Clang, so nothing with one in its type can be linked with; cl
does link it, under a name that the model does not have: a reason there.
`using X = struct {...};` has no name for GCC that others can link with. What only holds such an X has one, as Jolt's `DVec3`.

`void f() __restrict;`: the reader takes the word over as it is written. In which names it stands, and what the core declines, is said above under
"`__restrict` behind a member function". Behind a header of Apple's system the word is a macro for nothing in C++
(`sys/cdefs.h`), for the reader as for the compiler: a member function declared there has none.

Without one, because sizes, places and names do not depend on it, but whoever links needs to know:
- `__declspec(novtable)`: constructors do not set the table.
- `mutable`.
- `__attribute__((visibility("hidden")))`: the function has the symbol, but the library does not export it.
- Who has a function's symbol: with `gnu_inline` the header's body is never one, with `exclude_from_explicit_instantiation` a library that
  instantiates the template leaves it out, `weak` and `selectany` allow several or none.
- An alignment on a variable itself (`alignas(64) extern int x;`): `Variable` has none.
- Enumerators and their values: `Enum` has what is under it, not what is in it.
- The initial value of a constant.

### What the model can say and Clang does not show

- Templates in `Record::more_copy_ctors` and `more_assigns`: only those that Clang chooses for a `T&`, `const T&`, `T&&` or `const T&&`.
- `Record::member_pointers_needed`: Clang decides it by its own rules. Which uses count for cl depends on cl's version, so the reader
  looks for uses between the braces itself, and the rest is Clang's view.
- What is trivial, and how a class is passed: the reader says who wrote which special member and never what its own Clang concludes from it. That
  conclusion depends on the version: Clang up to 14 and Apple's take a copy or an assignment for non-trivial whose parameter is not the one the compiler
  itself would write (`X(X&) = default;`, `volatile`). The core has that rule; an answer copied from the reading Clang would be wrong for Apple.
- What a header asks the compiler is answered by the Clang that reads it, not by the version in `Target`: `__has_builtin`, `__has_feature`,
  `__clang_major__`, and builtins like `__is_trivially_relocatable`. One answer is set right: Apple's Clang says no to `__has_feature(modules)` in C++20,
  LLVM's yes, and `__darwin_wchar_t` depends on it. Where Clang itself is the compiler of the library, `check.py`
  leaves out the private typedefs in `BY_VERSION` when it asks that compiler.
- What a function calls itself in `__PRETTY_FUNCTION__` and `__FUNCSIG__`: cl, GCC and Clang each write another text, and headers that want the name of a
  type count its characters (Qt's `QMetaType`, for one). Where that decides a type or a constant, it is a reason, unless the library was made with Clang. In a
  function that does so, what Clang finds wrong is no error of the headers: with GCC's macros Qt looks for GCC's text. In a message it matters to nobody.
- For cl Clang defines `__clang__`, so a header that asks for it shows Clang's side, not that of cl. The questions to the real compiler find
  differences in what both sides declare; what only one side declares is counted as refused.

## Real libraries
`python headers/real.py` takes the public headers of a library, asks for everything they declare, looks the symbols up in the library that
the compiler built, and compiles and links a wrapper for the rest. Then a client in LLVM IR, made from the steps in
`headers/scenarios/NAME.steps` and our answers alone, has to print the same as `NAME.cpp`. So has `linkrule-vm` (`headers/vm.cpp`), which does the same steps
without a compiler, as the runtime of a language: it loads a DLL with the library and its wrappers, looks the symbols up, and makes each call and each
callback from the call plan alone, over the two assembly stubs of the calls check. `headers/by_plan.hpp` is the part that a host would copy. What was read stays in the library's folder in `out/real` (`real.model`, `client.model`), so only the
first of several questions about the same headers reads them. 1 January 2027, functions and variables:

| Library | Compiler | Public | Symbol | Table | Wrapper | Value | Not for C++ either | Ours |
|---|---|---|---|---|---|---|---|---|
| LLVM and Clang | cl 19.43 | 68730 | 9963 | 78 | 54903 | 1221 | 1869 | 696 |
| LLVM 18.1.6, core and passes | cl 19.43 | 17546 | 2190 | 47 | 14078 | 378 | 765 | 88 |
| LLVM 20.1.8, the same, static runtime | cl 19.43 | 15762 | 2241 | 38 | 12442 | 380 | 503 | 158 |
| | Clang 20 for Windows | 15762 | 2241 | 38 | 12447 | 380 | 503 | 153 |
| LLVM 18 of Ubuntu 24.04 | GCC 13 on Linux, x64 and arm64 | 17612 | 2219 | 47 | 14129 | 388 | 730 | 99 |
| SFML | cl 19.43 | 1078 | 841 | 16 | 186 | 9 | 26 | 0 |
| bullet 3.25 | cl 19.43, 19.50, 19.43 `/MDd` | 4628 | 676 | 152 | 3716 | 4 | 78 | 2 |
| | Clang 20 for Windows | 4628 | 672 | 152 | 3717 | 4 | 82 | 1 |
| | GCC 13 for MinGW | 4715 | 672 | 152 | 3793 | 4 | 93 | 1 |
| | GCC 11 on Linux | 4715 | 672 | 152 | 3793 | 4 | 93 | 1 |
| spdlog 1.15.3 | cl, the same three | 669 | 150 | 6 | 464 | 17 | 28 | 4 |
| | Clang 20 for Windows | 669 | 150 | 6 | 464 | 17 | 28 | 4 |
| | GCC 13 for MinGW | 726 | 149 | 6 | 512 | 17 | 25 | 17 |
| | GCC 11 on Linux | 726 | 148 | 6 | 513 | 17 | 25 | 17 |
| yaml-cpp 0.8.0 | cl, the same three | 539 | 96 | 9 | 365 | 55 | 11 | 3 |
| | Clang 20 for Windows | 541 | 96 | 9 | 367 | 55 | 11 | 3 |
| | GCC 13 for MinGW | 547 | 96 | 9 | 373 | 55 | 11 | 3 |
| | GCC 11 on Linux | 547 | 96 | 9 | 373 | 55 | 11 | 3 |
| RE2 2025-08-12 | cl, the same three, and Clang 20 for Windows | 86 | 42 | 0 | 43 | 1 | 0 | 0 |
| | GCC 13 for MinGW | 85 | 41 | 0 | 43 | 1 | 0 | 0 |
| | GCC 11 on Linux | 86 | 42 | 0 | 43 | 1 | 0 | 0 |
| JoltPhysics 5.7.0 | cl 19.43 and 19.50 | 20283 | 2358 | 170 | 16972 | 306 | 458 | 19 |
| | cl 19.43 `/MDd`, with `JPH_DEBUG` | 20319 | 2360 | 170 | 17004 | 308 | 458 | 19 |
| | Clang 20 for Windows | 20283 | 2358 | 170 | 16972 | 306 | 458 | 19 |
| | GCC 13 for MinGW, GCC 11 on Linux | 20289 | 2358 | 170 | 16975 | 306 | 458 | 22 |
| nlohmann/json 3.12.0 | cl, the same three as for bullet | 1086 | 0 | 15 | 800 | 175 | 56 | 40 |
| | Clang 20 for Windows | 1086 | 0 | 15 | 777 | 175 | 79 | 40 |
| | GCC 13 for MinGW | 1044 | 0 | 17 | 784 | 144 | 61 | 38 |
| | GCC 11 on Linux | 1044 | 0 | 17 | 783 | 144 | 62 | 38 |
| Abseil 20250512.1 | cl 19.43 and 19.50 | 4088 | 836 | 7 | 2942 | 175 | 67 | 61 |
| | Clang 20 for Windows | 4116 | 835 | 7 | 2944 | 175 | 68 | 87 |
| | GCC 13 for MinGW | 4253 | 832 | 7 | 3109 | 175 | 66 | 64 |
| Qt 6.8.3, Core, Gui and Widgets | cl 19.43 | 53217 | 15912 | 187 | 34170 | 634 | 1317 | 997 |
| | Clang 20 for Windows | 53217 | 15914 | 187 | 34602 | 634 | 1593 | 287 |
| | GCC 13 for MinGW | 53528 | 12372 | 187 | 37997 | 638 | 1894 | 440 |
| Skia m151, static | cl 19.43 | 4664 | 1293 | 62 | 2904 | 76 | 34 | 295 |
| | Clang 20 for Windows | 4664 | 1293 | 62 | 2912 | 76 | 94 | 227 |
| Dear ImGui 1.92.5 | cl 19.43 and 19.50 | 4019 | 1106 | 0 | 2592 | 0 | 311 | 10 |
| | Clang 20 for Windows, GCC 13 for MinGW, GCC 11 on Linux | 4019 | 1106 | 0 | 2592 | 0 | 321 | 0 |
| OpenCV 4.12.0, core and imgproc | cl 19.43 and 19.50 | 7599 | 907 | 76 | 5247 | 13 | 958 | 398 |
| | Clang 20 for Windows | 7599 | 907 | 76 | 5392 | 13 | 813 | 398 |
| | GCC 13 for MinGW, GCC 11 on Linux | 7518 | 907 | 76 | 5404 | 13 | 815 | 303 |

FLAC, FLAC++, zlib, zstd, brotli, libpng, bzip2 and FreeType with cl 19.43 have none of ours, Vorbis 5. Clients that print the same: zlib,
SFML and FLAC++ with cl 19.43, LLVM as in its four rows, and spdlog, bullet, yaml-cpp, RE2, Jolt, nlohmann/json, Abseil, Dear ImGui, OpenCV, Qt and Skia with every compiler of their rows. The row with Clang's own headers has no client.

LLVM's client makes a module with a function that adds and branches, has it verified, prints it, runs the pass SROA over it and prints it again; a stream of
its own, derived from `raw_ostream`, gets what the verifier says about a block without an end. LLVM is built without type info and exceptions, which changes
none of our answers ([wrappers](wrappers.md)). Reading its headers takes about 7 seconds for 18 and 5 for 20, and from the saved model (19 and 17 MB) about
one; the computer was busy with other work. The place `ours` in `libraries.py` is the LLVM that linkrule itself was built with: on Linux that is the
distribution's, and that row runs only on GitHub, where client and vm are equal on x64 and arm64. All LLVM rows are read with `NDEBUG`, as the libraries were built. Ours with cl, the largest first: 25 overloads of `isa` and its like that the text of a wrapper cannot
tell apart, 16 that are in a block inside of a function, 10 whose `auto` result Clang finds a mistake in, and with LLVM 20 iterators over a lambda (76).

Bullet with `/MDd`: the client prints the same, and `linkrule-vm` 0.49999997 for 0.5. Bullet defines `BT_USE_SSE_IN_API` in six of its own files only, so a debug build, which has nothing inlined,
holds two versions of `btVector3::normalize()`, and the linker takes one for the whole program: the exact one for both programs, the one that estimates for the DLL. `/MAP` of the linker says from which file it is.

The reader cannot be told processor flags such as `/arch:AVX2` or `-mavx2`, so Jolt is built without, for any x86-64 processor; the defines of a library's build have to be given to it, since layouts depend on them. A debug build can have
more of them (`debug` in `libraries.py`): with `/MDd` Jolt has `JPH_DEBUG`, which gives some classes more members, and a client that was not told so stops before its first line. Jolt's client makes a class of its own for each interface that Jolt
leaves to its user, and lets a ball fall onto a floor. Ours with cl: 8 sort functions called with a lambda,
8 that are `static` in the header, and 3 constructors of an allocator that can be neither copied nor moved. With GCC also 3 that take a vector class
without a name. What C++ cannot use either is mostly members of Jolt's arrays, whose elements or allocators cannot be compared or assigned.

nlohmann/json is only headers, so its client has nothing but wrappers to call, for the instantiations that its row names. Ours with cl: 33 overloads of
`concat_into` that the text of a wrapper cannot tell apart, 3 that are the same function as another, 2 whose classes cannot be copied, and 2 that are
`static` in the header. With GCC 33, 2, 1 and 2.

Abseil's client joins and splits strings, makes and asks `Status` and `StatusOr<int>`, reads, adds and writes times, and fills, searches and walks through a
`flat_hash_map<std::string, int>`; the types that its templates are made for stand in its row. Names leave out Abseil's inline namespace (`absl::Time`), symbols and wrappers
have it. Ours with cl, the largest first: 18 that are the same function as another, 13 constructors of `civil_time` that are ambiguous for C++ as well, 12 with a lambda or
a class from inside a function, 6 templates (`apply`, `try_emplace`) whose overload the text of a wrapper cannot name, 4 that take a `timeval`, which the headers only declare. With Clang also 26 with
`enable_if`, which is in their names. With GCC 18 are ambiguous and 14 the same as another. 11 classes are declined: a template argument of theirs is a template, but not of classes.
Its `TrivialDeleter` has a field only where `__cpp_sized_deallocation` is set: a reader with LLVM 18 once gave cl's the wrong size, and the assertion in its wrapper said so.

Dear ImGui has no CMakeLists.txt, so `LISTS` in `libraries.py` has one. Its client makes four frames without a window, in which the mouse presses a button. Its own functions are called back for the
size of the window and the heights of a plotted line, and what is to be drawn is counted. The texts go through `...`, where the client gives what C makes of each value: a `float` is a `double`
there (the planted mistake `not_promoted` leaves it out). A function with `...` that only a wrapper reaches cannot be called; these headers have none that the client needs. Ours with cl: 10 members of
`ImVector<stbrp_node>`, a class that the headers only declare; the other compilers' messages count them as what C++ cannot use. Those are `contains` and `find` of elements without `==`, and `clear_delete` of elements that are no pointers.

OpenCV's client makes a picture, draws on it, converts, blurs and averages it, reads it through `at<>`, adds two pictures as a matrix expression, and gets two errors, each as a call of its own error callback and as the
text of an exception. Built are two modules and OpenCV's own zlib, without all that it would load or look for. What C++ cannot use either are mostly `static_assert`s of `Vec` and `Matx`: constructors with more values than elements, and `cross` of other than three.
Ours: 380 functions that are `static` in the headers (GCC 285), 16 constructors of `Ptr` that are the same function as another, and 2 with `GpuMat`, which these headers only declare.
With `/MDd` OpenCV has its classes in a namespace `debug_build_guard` of their own, so the row names three of them by typedefs, and it writes a log with times to stdout: the client prints the same with `OPENCV_LOG_LEVEL=ERROR`.

**Functions that are `static` in a header** have no symbol, and a wrapper for them is not built yet, though it could call them as every C++ program does: its file includes the header. It needs a mark in `Function`, so that `symbol_name()` refuses.
OpenCV has most of them, and its users need them: `+`, `-` and `==` of `Point`, `Size`, `Vec` and `Scalar`, `saturate_cast`, `cvRound`. LLVM with Clang has 26 in its headers, Jolt 8, nlohmann/json, Abseil and LLVM alone 2 each, bullet 1, and spdlog 1 with GCC.

OpenCV and Skia hide their symbols on Linux even in a static library, so a `.so` made of one for the vm gives none of them out: `real.py` links a [table of addresses](c-api.md#a-static-library-whose-symbols-are-hidden) with it. GCC and Clang on Linux can give a constructor two names, `C1` and `C2`, at one address: the linker names one as missing where a wrapper calls the other, so `real.py` follows all names of an address to find the wrapper to leave out.

For an error in a member of a class template cl names two places: first who used the class first, and behind that who used the member. Until OpenCV, `real.py` blamed the first, and counted functions that C++ can call as some that it cannot: 869 of OpenCV's.

Qt's client starts a `QApplication` with the platform plugin `offscreen`, so no window comes up. It passes texts, lists and variants there and back, lets a
parent delete its children, connects signals of Qt to a function of the language by pointer to member and to a slot by name, and runs the event loop until a timer
ends it. Classes of its own override `QObject::event` and `QWidget::paintEvent`, and the pixels of the painted image are summed. `QObject::connect` with a function is a template, so
a language has to name the instantiation that it wants (`code` in `libraries.py`), with a pointer to a function in place of the lambda.

Ours with Clang, the largest first: 66 that only the source file which includes the header has, 59 friends, 53 with `...`, and 29 templates that are friends. The friends are mostly from
`Q_FLAG` and take `QFlags<E>` with an E inside the class. C++ would find them; the one that `Q_ENUM` declares for E itself has a wrapper and gives the same `QMetaObject`. cl has 445 that touch a class which
Qt's headers only declare (`QUrlQueryPrivate`): its message does not say whose fault that is, so they count as ours, and with the other compilers they stand under "not for C++ either". It also has
192 around `asKeyValueRange()`, overloads with the result `auto` that it cannot tell apart by address (Qt's iterators do the same work), and 57 whose types depend on what a function calls itself (108 with GCC).
Qt's own faults, found by linking: `QPropertyBindingPrivatePtr::reset` is used by inline functions and not exported, and two templates `qHypot` get one symbol from cl, whose linker then refuses the file.
On Linux the row takes Ubuntu's Qt 6.4.2 and runs only on GitHub, where all wrappers link, on x64 and arm64 (33986 and 33984). There `connect` takes the function by value and not by reference, so the
instantiation in `libraries.py` asks `QT_VERSION`. To try another Qt without installing it, unpack its packages below `out/` and give their folders to `linkrule-client`: that shows what the steps cannot name.

A class of the language with signals and slots of its own needs what moc would write, and the client fills it in by hand. Everything it takes is known to the library but the layout of two arrays, which is
moc's own format (the client writes revision 10, and Qt 6.8 reads it, too):
- a `QMetaObject`: `superdata` is the base's `staticMetaObject`, then `stringdata`, `data`, `static_metacall` and `metaTypes`;
- `stringdata`: pairs of offset and length, then the names with a zero behind each; `data`: 14 numbers about the class, 6 for each signal or method, signals first, then the types of results and parameters;
- `metaTypes`: a `QMetaTypeInterface` for each type, which `QMetaType(id).iface()` gives for Qt's own;
- an override of `metaObject()` that returns it, and a function `static_metacall(object, call, index, values)` that calls the slot. To emit is `QMetaObject::activate(object, meta, index, values)`.

That is enough to connect by name and to emit. `qt_metacast` and `qt_metacall` were not needed for it; `inherits()` asks the first, so
it knows the class itself only with an override of it. What goes by index through the object, as properties do, asks the second and was not tried. `derive` does not write the two arrays: they are Qt's format and no part of an ABI, so they belong in the language's binding for Qt.

**Libraries that their makers built.** What takes long to build from source comes from `PREBUILT` in `libraries.py`; `unpacked()` in `build.py` gets it, and
nothing is unpacked whose SHA-256 is another. What the next one has to know:
- Its defines and language words must be those of its build. Layouts depend on them, and the archive does not say so: look in its CMake or pkg-config files, or
  in a configuration header. With cl Qt wants `/Zc:__cplusplus /permissive-` (`strict`), else its first header stops the compiler.
- One archive for cl serves cl and Clang for Windows, and MinGW needs its own: names, tables and exceptions differ. `static` in `PREBUILT` is for an archive of
  static libraries, which on Windows also want the static runtime (`/MT`); the others are DLLs and compile with `/MD`.
- `include` and `lib` say where its headers and libraries are, if not in folders of these names. What is so for one of its archives alone stands in that
  `Archive`: defines, what it needs of the system, and words for the compiler, as `-fno-rtti` where it was built without type info: a class of the C++ program
  that is derived from one of the library's would ask for the base's.
- Only release builds are read, so `--debug` leaves these rows out. `loaded()` finds the DLLs beside `lib`, in `bin`, and a plugin has to lie where the library looks.
- On Linux it is an archive, too, or the distribution's package, in `/usr`, and then the row runs only on GitHub: `packages` in `real.yml` names it, and `linux` in `PREBUILT` where its headers are.
  Its version is another than that of the archives, so the scenario may use only what both have.

**Skia** is built with depot_tools, GN and hundreds of MB of other sources, so the row takes the archives of the makers of Aseprite, who link them themselves: m151, static, for
Windows x64, Linux x64 and both Macs, each with the `args.gn` of its build. JetBrains' archives (skia-pack) also have Linux on arm64, but are older, hold no `args.gn`, and on Linux have the strings
from before C++11 (`_GLIBCXX_USE_CXX11_ABI=0`), which programs of today do not. Where its defines were read:
- `out/Release-*/args.gn` in the archive: `is_official_build`, no PDF, and on Windows `is_trivial_abi = false` and `-MT`. On Linux and the Mac the first is not named there, and its
  default in `gn/BUILDCONFIG.gn` is `false`, too. That matters most: with it every `sk_sp` would be passed in a register, which only Clang can do.
- `gn/BUILDCONFIG.gn` of that commit: `NDEBUG` for what is no debug build. `SkTypes.h` makes `SK_DEBUG` or `SK_RELEASE` of it.
- `skia_public` in `BUILD.gn`, for everybody who includes the headers: `SK_CODEC_DECODES_BMP`, `SK_CODEC_DECODES_WBMP`, `SK_ENABLE_PRECOMPILE`, `SK_GANESH`, and with an official build
  `SK_DISABLE_TRACING`. On Linux also `SK_R32_SHIFT=16` (which order of colours is the computer's own) and `SK_USE_PERFETTO`; on the Mac the latter, `SK_ASSUME_GL=1` and `SK_ENABLE_API_AVAILABLE`.
- `gn/skia/BUILD.gn`: C++20, and no type info but on the Mac (`-frtti` in its `args.gn`). `include/config/SkUserConfig.h` in the archive defines nothing.

On Linux and the Mac `libskia.a` lacks the path operations, so the row links `sksg` as well, which has them. Its client paints into memory, without a window or a processor for graphics: a gradient, a path by
`SkPathBuilder` under a matrix and a clip, where two paths overlap, an image of the client's own pixels, and a picture. A class of its own derived from `SkDrawable` is asked for its size (an `SkRect` by value) and draws
itself, one derived from `SkWStream` gets the PNG file, and the pixels are summed. `sk_sp` goes there by value and comes back, and after each step Skia says whether ours is the only reference; a function of the client's is called when
the last one is gone. Not tried: text, as on Windows this build finds fonts only in the system, and what draws with a graphics processor.

What is ours with Clang: 105 template constructors of `SkSpan` and `sk_sp` that take their own class, and so would get the wrapper that the plain copy or move constructor beside them already has; 70 functions and 47 constants
(`SkAlphaTypeIsOpaque`, `SkColors::kTransparent`) that each source file has for itself, so there is nothing to link to; and 5 with a class that the headers only declare, 3 of them by `SkYUVAInfo::YUVALocations`, whose class is defined in Skia's `src`. With cl it is 68 more, members of `sk_sp<T>` and the like for
a `T` that Skia's headers only declare: cl's message does not say whose fault that is. Clang's does for 60 of them, and it compiles the other 8.

**A class that is passed by value** and has a destructor is ended by the function in Microsoft's calls, and by the caller everywhere else (`callee_destroys` in the call plan); a wrapper only moves from it, so its caller ends it, too.
The steps did neither until Skia refused an image on Linux: it left the `sk_sp` as it was, and the pixels were never given back. Now what is passed so is gone for the client, as after `f(std::move(x))`, and the steps end it where the function does not. The planted mistake `ended_by_the_other` swaps the two: nobody ends it on Linux, and on Windows both do.

Clang for Windows has cl's library and linker, and both mix: the rows `..., libraries of ...` take a library that cl built and wrappers, client
and C++ program from Clang, and the other way around. Clang on Linux (with GNU's library and with LLVM's) and Apple's Clang run on GitHub
(`.github/workflows/real.yml`), where somebody has to start them. The row for arm64 needs `macos-26`: Apple's Clang 17 on `macos-15` was never
seen calling anything there, so the library declines its constructors.

What was ours and why, before and after private types got a name in wrappers and functions without a name of ours got a wrapper, too: C++
knows what it calls, so a declined symbol or call is none of its business. The library names most of those with `auto` or a dependent type itself by now
([above](#checks-of-symbols)); the numbers count both.

| Reason | LLVM, cl | spdlog, cl | spdlog, MinGW | yaml-cpp, cl | yaml-cpp, MinGW |
|---|---|---|---|---|---|
| A private or protected type in a public signature | 2307 -> 0 | 0 | 0 | 9 -> 0 | 5 -> 0 |
| No name: a template parameter that is `auto` or depends on another | 1037 -> 0 | 13 -> 0 | 16 -> 0 | 2 -> 0 | 1 -> 0 |
| No name: an expression in the signature (GCC) | 0 | 0 | 10 -> 0 | 0 | 35 -> 0 |
| A template that the library does not define (`convert<T>`): not for C++ either | 0 | 3 -> 0 | 0 | 9 -> 0 | 0 |
| All | 4121 -> 836 | 20 -> 4 | 42 -> 17 | 23 -> 3 | 42 -> 3 |

Left are shapes that one library has once, and nothing is planned for them: in LLVM `isa<To, From>`, two overloads that a call tells apart and an
address does not (276); classes that the headers read here only declare, which C++ cannot use either before it includes the one that defines them
(about 250); `OMPClauseVisitorBase` with an alias template as its argument (92); `StringLiteral`, whose `enable_if` only Clang sees (48). In fmt
with GCC everything with `basic_format_arg` by value (12), a class about whose copies GCC changes its answer. In yaml-cpp `test(...)`, `Node(Zombie)`, which C++ cannot call, and a constructor that is there twice.

A class is incomplete in a call only where the headers themselves just declare it, 25 functions of LLVM and Clang: C++ cannot call those either
before it includes the header with the class.

Classes that are only there because of a call can go on without end: in Eigen nearly every function returns another class made from a
template, whose functions do the same. So the reader has at most 1000 such classes filled in
(`kMostLeftClosed` in `headers/reader.cpp`), and a function that takes or returns yet another one is declined: "one of more than 1000 classes
that only functions of such classes need". A class that `code` mentions does not count. LLVM and Clang need 561, nlohmann/json 122, all others fewer, so only Eigen
comes that far: 130026 of 612336 declarations in its own headers with GNU's library, 143871 of 616057 with cl's. 1 January 2027, seconds to read the headers and
to say what `linkrule-real` says of each declaration, on one computer:

| Library | Compiler | Without the limit | With it |
|---|---|---|---|
| Eigen | GCC 11 | no end, more than 24 GB | 12 |
| | Clang with LLVM's library | not measured alone | 12 |
| | cl 19.43 | not measured alone | 12 |
| LLVM and Clang | cl 19.43 | 7.4 | 7.0 |
| spdlog of Ubuntu, with all that it includes | GCC 11 | 2.8 | 2.5 |
| JoltPhysics | cl 19.43, GCC 13 for MinGW | 1.4, 1.7 | 1.4, 1.7 |
| Abseil | cl 19.43, GCC 13 for MinGW | 1.3, 1.6 | 1.4, 1.4 |
| nlohmann/json | cl 19.43, GCC 13 for MinGW | 1.0, 1.1 | 1.0, 1.1 |
| All others of `headers/libraries.py` | theirs | at most 1.9 | at most 1.9 |

But for Eigen, what is said is the same byte for byte in all 39 readings. Eigen's 12 seconds are the reading alone; with all
that is said of its 612336 declarations it is 22, and 10 from the saved model, which has 104 MB. The row `classes that only classes of calls need` has 1002 of them, and the row `eigen` fails if the
reader has not ended after two minutes.

### One more library

1. `SOURCES` in `headers/libraries.py` pins the archive, with options that leave out everything it would load or find on the computer; without a CMakeLists.txt of its own it gets one in `LISTS`.
   The repr of its `Source` decides what is built again: a new field there builds every library again. `LIBRARIES` gets the row. `own` are parts of paths and have to fit the library's headers alone:
   `/include/im` for Dear ImGui also took `immintrin.h`, and with it functions of the compiler. `defines` have to be those of the library's build.
2. `code` instantiates what the steps call from templates, member by member: `template struct ImVector<int>;` also makes members that C++ cannot compile for `int`, and the reader says so.
   Typedefs in it name what is long. Steps use the reader's spelling (`cv::Mat::at<cv::Vec<unsigned char, 3>>(int, int)`, not `Vec3b`; a conversion function as in the header, `cv::MatExpr::operator Mat`);
   a wrong name is answered with what there is.
3. `NAME.cpp` and `NAME.steps` print the same: integers in decimal, the bits of floating point with `%016llx`. Something printed has to depend on each step: what the callback of a plot returned was
   at first in no line, and only the planted mistake `answer_dropped` showed it. It needs a `give` of a place, not of a number.
4. `python headers/real.py --only NAME` with cl, MinGW and Clang, then `--version 19.50` (its library needs a reader with LLVM 20) and `--debug`; `MISTAKES` in `real.py`, the matrix in `.github/workflows/real.yml`
   and the table above. Linux and Apple run there.

JUCE 9 (not done): `juce_TargetPlatform.h` stops MinGW with an `#error`, so its row needs a way to leave a compiler out. Its modules are `.cpp` files (`.mm` on Apple) and want `JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1`
for library, program and reader; `juce_audio_processors_headless` has `AudioProcessor` and needs only `juce_audio_basics` and `juce_events`, while `juce_audio_processors` needs `juce_gui_extra`. It is under the AGPLv3: nothing of it belongs into this repository.

## The examples in the README
`cmake --build build --target linkrule-readme` builds the programs in `README.md` from the text that stands there and compares what they print. With
`LINKRULE_HEADERS` also the project that goes from a header to a call, configured on its own as by somebody who copies it, with the compiler of the
build and the library that the build installs for it. Only the values of `CMAKE_PREFIX_PATH` and `BUILT_BY` are others than in the README. It needs a compiler whose calls were confirmed. The C example is
compiled by the C compiler that belongs to it, and prints the same everywhere, since it asks for GCC on Linux.

## In somebody's project
`cmake --build build --target linkrule-install-check` installs the library into an empty folder below the build, static and shared, on Windows Release
and Debug into the same one. Projects in folders of their own (`verify/project`), in C++11 and in C11, then find it, take it as a folder and take it by
FetchContent, here from this checkout in place of GitHub; each is built and run. The lines for that are the blocks of `README.md`. Two projects that ask
for what the package cannot give have to be refused with the reason. It builds without the headers module: an installed `linkrule::headers`
is used by the project of `linkrule-readme`, which is not told where LLVM is.

## The C interface
`cmake --build build --target linkrule-c-check` builds and runs `verify/c_api.c`, a host in C11: it asks every function of `linkrule.h` once wrongly and
looks at status and reason, and with the headers module in the library also once rightly. That the answers are all there shows `headers/client.cpp`, which
knows the library only by this interface: the clients of the real libraries above are made through it.

`python verify/c_names.py` compiles nothing: it looks for every field, enumerator and function of the public C++ headers in the C interface. A field has
to be read by the `view()` of its struct, and where the host gives the struct, set by the function that takes it. It plants nine mistakes that it has to
notice. What C leaves out on purpose is listed there with the reason. `python verify/c_names.py BUILD`, with a folder that was configured with
`-DLINKRULE_C_LIBRARY=SHARED`, also compares what the library gives out with the functions of `linkrule.h`: nothing may be missing, and nothing of the
core, of `std` or of Clang may be there, since a host can have its own. Before the linker was told so, the library on Linux gave out 423 such names.

## Compilers and versions
`run.py --list` shows every toolchain with its version, and what is missing and why. They come from this system, from WSL
and from Docker images, and all go through one `Toolchain` and the place it runs in, so a check never knows the difference.

- `run.py` uses the oldest and the newest GCC and Clang image for x64 and the newest GCC for arm64, each with one
  standard unless `--std` names others. It never downloads: an image that is not here is listed as missing.
- `run.py --all-versions` uses every standard of every image of `verify/images.json`: GCC from 5 and Clang from 7, for x64 and arm64, and
  downloads what is not here, about 45 GB in all. Narrow it with `--only docker-linux-x64-gcc`, `--check` and `--std`.
- Clang with MinGW's headers and libraries is a toolchain of its own (`windows-x64-mingw-clang`), if there is a `g++` that
  Clang finds them through. It is only listed when a small program of it builds and runs. `run.py` takes the first `g++` in the path
  that makes programs for x64, else the one CLion brings, and says which when it is not the first.
- Each Clang image for x64 is asked about Windows, too, in every check that needs no running program: for MinGW
  (`docker-linux-x64-clang-N-for-mingw`) and for Microsoft's ABI (`...-for-windows`). For MinGW, bit-fields follow
  System V up to version 10, and Microsoft's rule from 11 on. What differs for Microsoft's ABI, by version:

  | What | Versions |
  |---|---|
  | An array of vectors loses its alignment | up to 10; not from 11 on |
  | A single vector may lose it: declined | 7; not from 8 on |
  | Every empty base at 0 under `empty_bases` | up to 17; not from 18 on |
  | Destructors for arrays in tables, and `delete[]` through them | from 22 on; not in 20 and 21 |
- C++23 is `gnu++2b` from GCC 11 and Clang 13 on, and `/std:c++latest` from cl 19.43 on: in 19.29 that was still an unfinished C++20.
- cl with the setting of `/permissive` that it does not have by itself is a toolchain of its own: `windows-x64-msvc-19.50-strict` with
  `/permissive-` in C++14 and 17, and `...-permissive` with `/permissive` in C++20 (`Target::flags`). Only its last standard is asked, unless
  `--std` or `--all-versions` names more. `verify/covered.txt` has the flag behind the version, and `src/evidence.cpp` rows of their own, so a
  setting that no run covered is refused. `verify/counts.txt` has its numbers apart, too, and the self-test asks such a toolchain only for the
  mistake that forgets the flag (`flags_unsaid`). Four facts follow the flag and not the standard: `unnamed_bitfields_are_nothing`,
  `own_unnamed_bitfields_are_fields`, `unnamed_bitfields_have_access` and `overlapping_fields_see_inside`. The cookies of arrays, the aligned
  `operator new` and `noexcept` in names follow the standard. On the command line the later one counts: `/permissive /std:c++20` is strict.

  ```cpp
  struct alignas(4) E {};
  struct U { int : 3; };                                               // std::is_empty: 1 with /permissive, 0 with /permissive-
  struct S { [[msvc::no_unique_address]] E e; int : 0; int i; };       // 4 bytes, or 8
  struct L { int a; private: int : 3; };                               // standard layout, or not
  ```
- cl 19.30, 19.34, 19.36, 19.38 and 19.40 in C++20, but not 19.42, do not compile `template <class T0> C::operator ::alpha::Box<T0>() {}`
  outside its class: 19.30 only where another `alpha` is around `C`, the others already in `std::__cxx11`. `names` has no conversion
  templates there for 19.30 to 19.41 (19.31 to 19.33 and 19.41 were not asked); in C++14 and 17 it has them.
- musl is GCC 14 in an image made from Alpine (`...-musl`): Alpine's own has no compiler, and our containers have no network.
- Docker must be running; `run.py` does not start it. Images for the other processor run under Docker's own emulation.
- Each image is pinned by digest, one per processor. For a new version, add the digests that
  `docker buildx imagetools inspect --raw gcc:17` lists for `amd64` and `arm64`.
- A container that ends early, or gives no answer 30 s after a command had to be over, fails the rows that wait for it, and the
  next command starts a new one. A row that compiled in the old one and only then runs fails, too: its program is gone.
- Each toolchain gets one container for the whole run and only the standards it has. A container ends with `run.py`, also
  when that is killed. If one stays anyway: `docker ps --filter label=linkrule-verify`.
- On Windows, downloads fill the memory WSL shares with Docker, and Windows does not get it back by itself.
  `wsl -u root sh -c "echo 3 > /proc/sys/vm/drop_caches"` returns it.

To find where a compiler changed a rule, run the check over all versions, then confirm the boundary with a small example on
the last version before it and the first one after it, and name the version in `facts_for`.

A toolchain that is missing is listed as missing, never counted as passed. A case the library declines is counted as
`unsupported` in the output and under `declined` with its reason, and a row fails when that is not what `verify/counts.txt` says or
more than `LIMITS` in `run.py` allows a seed to add. Most is allowed for names with GCC 5 and 6, whose ABI tags have no known rule.
So a check makes no case of what the compiler itself lacks, such as `__int128` with cl, and tells that from the
target, not from the library's facts. What the library must decline because any answer would be wrong is asked with `Program::refuse`, in the
`names` and `special` checks.

A comparison that a compiler is known to get wrong counts as `miscompiled`, with its reason. An excuse takes out only what the bug itself spoils, never
the rest of the case, and counts exactly that. These are all of them; `tables`, `llvm` and `lifetime` have none:

| Check | What is wrong | Taken out each time | Asked all the same |
|---|---|---|---|
| `vtables` | cl calls the slot of another result, and runs another function or crashes | 1: cl's call through the library's tables | the library's call has to run the last overrider, in cl's tables and in the library's |
| `vtables` | the same, but the right function runs and only the result is wrong | 1: that the library's call gives what cl's gives | the function, its `this`, and all calls through the library's tables, where cl may enter another slot than the library |
| `member_pointers` | the same | 1: the number of the slot in cl's thunk, if it is another | cl's own call with the library's pointer, sizes and every conversion |
| `member_pointers` | cl stops with an internal error at a conversion | 3: the converted pointer, its use, and C++'s null (not asked, it would not compile) | the library's conversion of the same pointer, and its use by cl |
| `member_pointers` | cl or Clang converts a pointer so that it does not lead to the member | 2 to the derived class: the pointer and its use; 1 back to the base: the pointer | the library's conversion, both ways |
| `casts` | libstdc++ crashes in a cast with the compiler's own type info | up to 2: `dynamic_cast` and `__dynamic_cast` with the library's (not asked) | `typeid` of the same object |
| `records` | Clang before 19 stores nothing in a bit-field over a virtual base | 1: that bit-field (not asked) | the rest of the class |
| `records` | Clang for Windows can crash when it makes the object | the places of the vtable and vbtable pointers and of the virtual bases (not asked) | size, alignment, fields, other bases, traits |
| `records` | GCC 5 and 6 fail to compile the question for the traits | 1: the traits (not asked) | the rest of the class |

What is asked all the same is what makes the excuse good: a wrong slot or a lost pointer only counts where the program itself proves that the compiler is
wrong and the library is right, and classes that show it are always made.

**Which function copies a class** (`Record::more_copy_ctors`, `more_assigns`). C++ chooses among all constructors or assignments that take
the class, and all compilers choose the same one. What they make of it differs. `every_copy_function()` has every pair of them, and
classes that hold or inherit such a class. In this example each class around another one is trivially copyable for some compilers only:

```cpp
struct P { int a; P() = default; P(const P&) = default; P& operator=(const volatile P&) = delete;
           template <class T = int, class = T> P& operator=(const P&) { return *this; } }; // as Microsoft's std::pair
struct F { P p; };                             // cl 0, Clang 0, GCC 1
struct V { int a; V(const V&) = default; V& operator=(const volatile V&) = delete; };
struct FV { V v; };                            // cl 1, Clang 0, GCC 1
```

- GCC asks whether the class or a part of it has a copy or a move that is written by hand. A template is neither, so it never counts,
  until something copies the class: from then on GCC 11 calls a class whose part is copied by a template not trivially copyable. That is
  declined (`template_copies_seen_late`).
- Clang asks whether what is chosen for each part needs code, also if it is deleted, and takes "there is none" for yes: `V` cannot be moved
  from a temporary. A deleted copy by value, or a deleted move from `const T&&`, needs code for it, any other deleted one does not
  (`unusual_copies_need_code`).
- For Clang before 15 and for Apple's, 21 included, only a copy from `const T&` can do without code (`other_copies_need_code`; CWG 2171,
  `-fclang-abi-compat=14`): `struct R { R(const R&) = delete; R(R&) = default; int i; };` is passed by address there, and in registers since. Apple's
  also counts a copy that is deleted because nothing takes a volatile part, `struct { Plain volatile p; }`: by address.
- cl asks the same as Clang, but leaves out what is deleted.
- Before C++20 cl also lets `T&` take a temporary, unless `/permissive-` or `/Zc:referenceBinding` is given. The library answers as with
  the second, which the check uses. Without it a class with `T(T&)` or `operator=(T&)` may be movable though the library says no. Of more than 600 tried, only those
  with `T&` and a deleted `const volatile T&` also change whether a class around them is trivially copyable. Sizes and calls do not depend on it.

**How cl passes a class with several copy constructors** (`last_copy_decides_calls`; 19.43 and 19.50 agree). For the class itself the one
declared last decides, and a deleted or hand-written one means by address. For a part of it cl takes the one that is nearest to `const T&`,
wherever it stands: `const T&`, `const volatile T&`, `T&`, `volatile T&`. A part that is `const` and has none of the first two means by address. Seen in
every order of one, two or three of them.

```cpp
struct A { A(const A&) = default; A(A&) {} int x; };  // by address
struct B { B(B&) {} B(const B&) = default; int x; };  // by value
struct HA { A a; };                                   // by value
```

So `Record` has to say the order: `more_copy_ctors` as declared, and `CopyFunction::before_usual` for those before `const T&`.

**A `volatile` field of class type** is copied from a volatile object, so only a function that takes one copies it, which `const T&` does
not; and nothing assigns to it. All compilers agree on that, and on the traits that follow. cl passes the class around it by address,
whatever the field's class has: only a copy written by hand can take it. A `volatile` number changes nothing. `every_volatile_field()` makes them.

```cpp
struct E { int x; };
struct V { volatile E e; };                               // cannot be copied, moved or assigned; trivially copyable for GCC only
struct F { int x; F(const F&) = default; F(const volatile F&) {} };
struct W { volatile F f; };                               // can be copied, and is by address for cl
```

**Copies that a class around cannot reach** (`Record::copy_ctor_access` and its siblings, `CopyFunction::access`, `Record::friends`). For
the class around it a private function is as good as a deleted one, in all three compilers; a protected one is reached from a class below
it, and all are from a friend. The class itself is not changed by it. `every_unreachable()` makes them.

Classes inside the class, or inside a friend of it, reach them as well, at any depth and also when they are local to a member function.
The library sees that from `Record::scope`. `every_class_inside()` makes them, and the mistake `scope_unsaid` leaves the scope out.

```cpp
class P {
    P(const P&) = default;
    struct Deep;
};
struct P::Deep { P p; };                              // can be copied
struct Out { P p; };                                  // cannot
```

**Several templates that take the same.** Which one is more specialized or more constrained the library cannot tell, so the caller lists only the
one that C++ chooses. Two in the list are ambiguous, and nothing is copied by them. `every_beaten_template()` writes both into the program and
tells the library of one; the mistake `beaten_template_said` tells it of both.

```cpp
struct S {
    S() = default; S(const S&) = default;
    template <class U> S(U&) = delete;                // not in more_copy_ctors, but has_other_ctors
    template <class U> requires true S(U&) {}         // takes S&
};
```

**`T& operator=(T)`** needs a constructor of `T` to make its argument. `T` itself can only be assigned if there is one that everybody can
use, and for Clang and GCC a destructor as well (`assigned_values_are_destroyed`). A class around `T` does not ask that: for all of them it can
be assigned as soon as that function is the one chosen, although doing it is an error. cl does not consider the function at all where no
constructor takes the object, which only happens with nothing but `T(T&)` or `T(volatile T&)` (`assigned_values_ask_ctors`).
`every_assigned_value()` makes them.

```cpp
struct A { A(const A&) = delete; A& operator=(A); };  // cannot be assigned
struct HA { A a; };                                   // can, says every compiler
struct R { R(R&); R& operator=(R); };
struct HR { R r; };                                   // Clang and GCC: can be assigned; cl: cannot
```

An `explicit` constructor does not make that argument (`Record::copy_ctor_explicit`, `CopyFunction::is_explicit`), though it copies a part of a class
as any other. The mistake `explicit_copies_unsaid` leaves the word out.

```cpp
struct X { explicit X(const X&) = default; X& operator=(X); };  // cannot be assigned
```

**Assignments that are `const` or `volatile` themselves** (`Record::has_qualified_assign`) could assign to a field that is. Which one is chosen then the
model cannot say, so a class with such a field is declined.

**Anonymous unions with a member whose move is written by hand** (`anonymous_members_are_own`). The union cannot move, so C++ copies it. Around a
named union that is all. In an anonymous one Clang and GCC look at the member itself, so the class around has no move either and is
copied. Clang does so at some depths of anonymous members in others and not at others; that is declined
(`nested_anonymous_unknown`). GCC 11 does it at every depth.

**Names that crash old Clangs.** Clang 7 to 12 for Windows can crash while they compile the program of the names check: 7, 8 and 9 in C++11, 14 and 17, 10 and 11
in C++14, 12 in C++17. 10 and 11 passed with the same names in the run before, so it does not happen every time. Which of the names does it was not
looked for. The names check has no rows for these six, so nothing in it has looked at their names since; what verify/covered.txt says about them is from
the older commit that it names. Clang 13 to 22 pass.

**An anonymous member that cannot be assigned, before Clang 8** (`anonymous_assigns_unknown`). The class around it cannot be assigned either, but
Clang 7 says that some can and others not, among them ones that are alike: `struct { char a; struct { char b; M m; }; }` with a move constructor of `M`
that is written by hand, but not with a defaulted one. Declined, and so is a class with such a class or union as a field.

**`[[no_unique_address]] alignas(4) Empty e;` with GCC 9** (`aligned_empty_fields_unknown`). GCC 9.5 gives the class around it the alignment 1 where 10
and later say 4. Declined for GCC 9; without the `alignas`, or for a class with data, it does as the others.

```cpp
struct M { M(const M&) = default; M(M&&); int f; };
struct S { char a; union { char b; M m; }; };   // trivially movable: Clang 1, GCC 1; trivially copyable: both 0
union U { char b; M m; };
struct N { char a; U u; };                      // trivially movable: Clang 1, GCC 0; trivially copyable: Clang 1, GCC 0
```

**Which constructors end plain data** (`Record::other_ctors`, `has_explicit_ctor`). That decides whether cl returns a class in rax and whether GCC reuses
its tail padding. A deleted constructor beside the default, copy and move ones does not count for any of them, `S(int*) = delete`, except as a template
for Clang on Windows and GCC before 10 (`deleted_templates_are_ctors`: `template <class T> S(T*) = delete`, also one that copies)
and where GCC counts defaulted ones too (C++20 before GCC 16). But one that is
`explicit` always counts for GCC from 6 on and cl, even `explicit S() = default` (`explicit_ctors_end_pod`), and never for Clang and GCC 5, where
only hand-written ones and templates do. Of GCC 5 that was seen in 5.4 and 5.5, C++11 and C++14; 5.1 to 5.3 no longer run anywhere here.

**GCC 5 and 6** make some special members only to find that they cannot exist, and stop with an error where they should
answer `false`. So they are not asked for the traits of a class in which something is packed, a const object of class
type or without a destructor that everybody can use. Their sizes, offsets and how they are passed are compared like all others. These versions
also ignore an `alignas` above 128 (`max_alignas`), though not `__attribute__((aligned))`, which the model does not have.

**GCC 15** stops with "is private within this context" where `__is_constructible(T, const T&)` or `(T, T&&)` should be `false`, for some
classes with a private copy or move and not for others that are alike: `struct S { S(); S(const S&) = default; private: S(S&&); };`. GCC 10
to 14 and 16 answer. It also happens from further out: with `struct A { S s; }; struct B { A a; };` when `B` is asked about. So GCC 15 is asked for
the traits of no class that has a special member that is not public or holds such a class at any depth, only for its layout and how it is passed,
and the mistake `scope_unsaid`, which only those classes show, is not planted there.

**Two empty classes in a packed class** (`moved_parts_ignore_packing`). Where a field or base would bring an empty class to the address of
another of its type, it moves on. GCC goes on by the alignment that the type has without packing, Clang by the one it has in this
class. Ours was Clang's for both until `records` with seed 3 met it in GCC 15; GCC 11 agrees, and `every_moved_part()` makes them now.

```cpp
struct E {};
struct I : E { int i; };
#pragma pack(push, 1)
struct N : E { I f; };                                    // E is at 0, so f cannot be: at 4 with GCC, at 1 with Clang
#pragma pack(pop)
```

**A bug of GCC with virtual bases.** With `-O2`, GCC 13 to 16 (11 with `-O3`) stores two vtable pointers at once in a constructor, with an instruction for
memory aligned to 16, because the virtual base it stores them in has that alignment as a class of its own. Inside another class it does not: there
its own part, one pointer, may be at any multiple of 8. The object is where it should be and the program crashes. The vectorizer does it, which
is part of `-O2` since GCC 12, so optimized programs are built with `-fno-tree-slp-vectorize` from 12 on. That changes no layout.

```cpp
struct L { long double l; }; struct N { virtual void n(); void* p; };
struct V : virtual N, virtual L { virtual void f(); };  // aligned to 16
struct S { virtual void s(); void *a, *b; };
struct X : S, virtual V { X(); };                       // V at 24, N at 32
X::X() {}                                               // g++-15 -O2: movaps %xmm0, 24(%rdi)
```

**A bug of Clang, not a rule.** In versions 11 to 18, Clang for MinGW never writes a bit-field whose unit reaches over a
virtual base with data; from 19 on it writes where the library says. Only reading back that one bit-field is left out.

```cpp
struct A { char c; };
#pragma pack(push, 1)
struct D : virtual A { char p; int f : 6; int : 0; };  // A at 12, the unit of f from 9 to 13
#pragma pack(pop)
void set(D* d) { d->f = -1; }  // clang++-18 --target=x86_64-w64-mingw32 -O1 -S -emit-llvm: store i0 0
```

**The wrong slot of cl, not a rule.** cl 19.43 and 19.50 call the wrong function of `X` here: the number of the slot is from the
table of `A`, the table is that of `M`. So they take an `R*` for a `D*`. The tables are right, and the library names the right slot.
Clang calls that one, too. The wrong slot can also be behind the end of the table: with `struct A { virtual R* w(); }`,
`struct B : A { virtual void b(); D* w(); }` and `struct X : B, A { D* w(); }` the call crashes, or runs whatever is in the table behind it. The slot can hold
a destructor, too, which then runs. The checks only believe this if the library's call gives what C++ itself makes of the result of the function
that ran, as a pointer to the class that was asked for, and cl's call does not. If cl ran something else or crashed, the library's call also has to run
the last function that overrides, with its own class's place in the object as C++ converts to it.
Only what needs cl's wrong call or number counts as `miscompiled`, one comparison each time: in `vtables` cl's result, or its call through the library's
tables where it ran something else or crashed; in `member_pointers` the number of the slot. Everything else is compared as ever, and the mistakes
`lost_slot`, `size_beside_slip` and `tables_beside_slip` show it.

```cpp
struct V { int v; }; struct R : virtual V { int r; }; struct P { virtual void p(); }; struct D : P, R {};
struct A { virtual R* w(); virtual void a(); }; struct B { virtual V* w(); virtual void b(); };
struct M : virtual A, B { R* w(); };
struct X : virtual M { D* w(); };
D* call(X* x) { return x->w(); }  // gets the R in the D
```

What is behind the end can also be a slot of the right function, out of the next table, so that only its `this` is wrong. The checks take that for the
same mistake, on the same terms:

```cpp
struct R {}; struct P {}; struct Q : P, R {}; struct S : Q {};
struct A { virtual void a(); virtual void b(); virtual R* w(); virtual void e(); }; struct C { virtual R* w(); virtual void c(); };
struct D : virtual A, C { Q* w(); }; struct F { virtual S* w(); };
struct X : virtual D, virtual F { S* w(); };
S* call(X* x) { return x->w(); }  // runs X::w with a `this` 16 bytes in front of the right one: slot 5 is of A's table, C's has four
```

**A class that cl refuses.** cl goes through the direct bases in order and reports C2250 once neither of two overriders overrides the other,
although one that overrides both may follow: with `struct B : virtual A`, `struct C : virtual A` and `struct D : virtual B, virtual C` that all
override a function of `A`, `struct E : virtual B, virtual C, virtual D {}` is C++, and cl only takes it with `D` before `B` or `C`. The generator does
not make such classes for cl.

Before C++20 cl up to 19.38 takes two copies or two moves for the same function, if one of them is defaulted: `struct S { S(const S&); S(S&) = default; };`
is refused with "multiple versions of a defaulted special member functions are not allowed" (C2580), and so is `S& operator=(S&&) = default` beside
`S& operator=(const S&&)` by 19.29. Which pairs it refuses differs between the versions; 19.40 and later take all, and every version does in C++20. So the
generator makes no class for cl before 19.40 and C++20 that has two copy constructors, two move constructors, two copy assignments or two move assignments
(templates do not count) of which one is defaulted, and counts those it leaves out. A copy beside a move stays.

GCC from some version after 5 on refuses a destructor with a body in a class that ends in an array without a size, if the class of its elements has a declared
destructor, even `= default` ("unknown array size in delete", seen in 11, 12, 13 and 16): `struct E { ~E() = default; int a; }; struct S { ~S() {} int n; E f[]; };`.
Those are left out and counted, too, for every GCC.

**Vectors with Clang for Windows.** The types of vectors have an attribute there that `#pragma pack` does not lower, and that
the gap of a vtordisp follows. Up to version 10 an array of them has lost it (`vector_arrays_lose_alignment`). In version 7 a
single one loses it, too, if its type comes from a template, and keeps it if it is written like `__m128`. The library is not told
how, so it declines these classes for that version (`vector_alignment_is_unknown`).

```cpp
typedef float M __attribute__((vector_size(16), aligned(16)));
#pragma pack(push, 1)
struct A { char c; M m[2]; };  // m at 1 up to Clang 10, at 16 from 11 on
#pragma pack(pop)
```

**`__declspec(empty_bases)` with Clang for Windows.** Up to version 17 every empty base of such a class is at 0, also one that takes
room behind the others because it has several empty classes itself. From 18 on, and with cl, that one is where it takes the room
(`declared_empty_bases_start_at_zero`; 43 shapes agree in 7 and 17, and in 18 and 22).

```cpp
struct E1 {}; struct E2 {}; struct EE : E1, E2 {}; struct I { int a; };
struct __declspec(empty_bases) A : I, EE {};  // 8 bytes; EE at 0 up to Clang 17, at 4 from 18 on
```

**Arrays without elements in unions.** For cl `T x[]` and `T x[0]` take the room of one `T` in a union, named or anonymous
(`empty_arrays_fill_unions`; 19.43 and 19.50). Of `T x[0][4]` they take four. For Clang for Windows and GCC they take none, and in
a struct they take none for cl either. Real headers have them: `_STORAGE_QUERY_DEPENDENT_VOLUME_RESPONSE` of `<winioctl.h>` has 76
bytes with cl and 12 with Clang.

```cpp
struct V { int a[4]; };
struct A { int n; union { V x[]; V y[]; }; };  // cl 20, Clang 8: a union of size 0 is made as large as its alignment
```

By value a class with such an array is declined for every compiler if the class itself travels (`trivial_for_calls`), since how it does differs
between them, and in GCC between C and C++. Where only its address does, the array cannot matter, and it is answered: with a copy
constructor of its own, for a result in a hidden slot, as `this`. So is the `std::string` of libc++, which holds `char x[0]`. With
`__vectorcall` one that could be homogeneous is declined, too. The calls check asks for all of these and calls those that are answered.

```cpp
struct A { int n; int x[]; };     // Clang for Windows passes its address, cl the value in ecx
struct B { float n; int x[0]; };  // on x86-64 Linux GCC passes it in edi, Clang in xmm0
```

The records check makes such unions and structs always and at random, written with `[0]` where the compiler refuses `[]`. C++ lets no
field follow a class with `T x[]` (GCC 15 insists on it), and cl none after one with `T x[0]` either, so there its data size is not
asked; `skipped` in a row counts them.

**`[[no_unique_address]]` on a field that is no class** (a number, an enumeration, a pointer, a reference, a vector, an array, also
one of classes) moves nothing in the class itself: such a field takes all its room. For GCC the class around it is no plain data
any more, so what follows it as a base or as such a field goes into its tail padding. For Clang an empty field further on then keeps
away from every empty class in such an array, not only from the first. cl changes nothing at all. On a
bit-field GCC ignores the attribute, the others refuse it.

```cpp
struct S { int a; [[no_unique_address]] int b; };             // as without the attribute, everywhere; <chrono> of GCC 13 has one
struct P { char a; [[no_unique_address]] int b; char c; };    // 12 bytes everywhere
struct D : P { char d; };                                     // GCC: d at 9 and 12 bytes; Clang on Linux: d at 12 and 16 bytes
struct E {}; struct W { [[no_unique_address]] E e; };
struct A { [[no_unique_address]] E a; [[no_unique_address]] W b[2]; [[no_unique_address]] E c; char d; };  // Clang for Windows: c at 3, without the one on b at 1
```

The records check puts it on each of these types, always and at random, and the calls check passes some by value. cl's `offsetof`
says 0 for every reference, so there only the field behind it and the size are asked (`skipped`).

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
