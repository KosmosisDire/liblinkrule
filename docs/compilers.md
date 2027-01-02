# Where compilers differ, and where they are wrong

Every compiler is answered as it is. This is for those who wonder why an answer is another one for another compiler, why there is none, or why a program fails that
follows the document of its ABI. *Declined* means `Errc::Unsupported` with the reason. A name in parentheses is the fact in `AbiFacts` that says it. Versions are those where it was seen; [How the rules are checked](verification.md) says how.

- [Calls](#calls) · [LLVM](#llvm)
- [Names](#names) · [Virtual tables](#virtual-tables) · [Pointers to members](#pointers-to-members) · [Type info](#type-info) · [Constructors, destructors, new and delete](#constructors-destructors-new-and-delete)
- [Copies and plain data](#copies-and-plain-data) · [Layout](#layout) · [Code that a compiler refuses](#code-that-a-compiler-refuses)

## Calls
Here the library answers with the plan that the document and the callers follow, and the program can be wrong all the same, with or without the library:

| Compiler | What goes wrong | What helps |
|---|---|---|
| GCC 7 to 16, arm64, `-O2` | `va_arg` of a class of two to four vectors gives wrong bytes | `-O1`, `-fno-strict-aliasing` |
| GCC 7, x86-64, `-O2` | `va_arg` of an `__int128` can crash: it reads the saved registers with an instruction that needs an address divisible by 16 | `-mno-stv` |
| GCC 8 to 16, x86-64, `-O0` | can forget the 32 bytes reserved for a call of an `ms_abi` function when the caller holds something aligned above 16: lost results or a crash | `-maccumulate-outgoing-args` |
| GCC 12 to 16 with AVX, by `-mavx` or as the distribution built it | after a call to an `ms_abi` function it can use its own variables 32 bytes too low | `-march=x86-64` |
| cl 19.30, `/O2` | loses the result of some `__vectorcall` functions: a class of 4 or 8 bytes of floating-point numbers with a copy constructor and a destructor | 19.31 |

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

**Apple's Clang** has its own version numbers and keeps to rules of Clang 4. The library answers for it on Apple's systems only: nobody builds for others with it.

## LLVM
**LLVM and a float for `...` on Apple's arm64.** LLVM makes a double of every `float` it passes there (`CC_AArch64_DarwinPCS_VarArg`).
C++ does that with an argument, but `struct { float a, b, c; }` keeps its bytes, so `llvm_call` passes such a piece as an `i32`. Seen
in the code of LLVM 20: `call void (i32, ...) @f(i32 1, float %x)` gives `fcvt d0, s0`. Only SelectionDAG does
it, so without optimization the `float` arrived as it was. An `i32` is right with every selector, which any answer has to be.

**GCC and results aligned above 16.** Where a result is discarded (`f(1);`), GCC 13 for Windows aligns the slot to 16 with `-O2`,
whatever the class asks for. An `sret ... align 32` let LLVM use instructions that crash there, so it never says more than 16.

**LLVM and a long double on Windows.** LLVM returns an `x86_fp80` through a hidden slot there, also in an `x86_64_sysvcc` function, where System V has it in st(0). The slot takes rdi, so
all arguments move on by one register. Clang for MinGW does the same to its own `sysv_abi` functions, so `call_plan` declines them (`sysv_x87_results_moved`). Seen in the code of LLVM 20.

## Names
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
A front end has to set it, and `deduced_type` for `auto`: the library cannot see that it is missing, and would answer with the older name. Seen with Clang 18.1, 20.1 (also as 17, 11 and 6) and GCC 13.1, 14, 15 and 16.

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
- `f`'s own name, its variables, their guards and temporaries keep the tags with Clang, so they are answered.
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
put it behind all others, GCC 11 in front of all other new functions (`implicit_equality_is_first`).

```cpp
struct W { int a; virtual void y(); virtual std::strong_ordering operator<=>(const W&) const = default; virtual void z(); };
// cl, Clang: y, <=>, z, ==. GCC 11: ==, y, <=>, z
```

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
virtual base of its own does not, though that one does. cl 19.43, 19.50 and Clang agree.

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

Such an entry has its function and slot, but no name and no way to `this`; calls, the layout and the vtordisps do not depend on it. If the function's class is a virtual base and another base,
too, which C++ calls ambiguous, the tables are declined: cl looks for the class by name, so its `this` can be the other one, in a call as well.

**Bugs of Clang for Windows, not rules.** Behind a pure or deleted function that would need a thunk, Clang (20) leaves out the
thunks of the functions after it as well. That table is only in use while the class is being constructed. The library gives the
entries that would be right, as cl has them:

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

**Declined as well:** all tables of 32-bit targets, which no check ever asked for. A function of the class that brings the pointer, if a class on only some of the ways left converts its result (one on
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

### The wrong slot of cl
cl 19.43 and 19.50 call the wrong function of `X` here: the number of the slot is from the
table of `A`, the table is that of `M`. So they take an `R*` for a `D*`. The tables are right, and the library names the right slot.
Clang calls that one, too. The wrong slot can also be behind the end of the table: with `struct A { virtual R* w(); }`,
`struct B : A { virtual void b(); D* w(); }` and `struct X : B, A { D* w(); }` the call crashes, or runs whatever is in the table behind it. The slot can hold
a destructor, too, which then runs.

```cpp
struct V { int v; }; struct R : virtual V { int r; }; struct P { virtual void p(); }; struct D : P, R {};
struct A { virtual R* w(); virtual void a(); }; struct B { virtual V* w(); virtual void b(); };
struct M : virtual A, B { R* w(); };
struct X : virtual M { D* w(); };
D* call(X* x) { return x->w(); }  // gets the R in the D
```

What is behind the end can also be a slot of the right function, out of the next table, so that only its `this` is wrong:

```cpp
struct R {}; struct P {}; struct Q : P, R {}; struct S : Q {};
struct A { virtual void a(); virtual void b(); virtual R* w(); virtual void e(); }; struct C { virtual R* w(); virtual void c(); };
struct D : virtual A, C { Q* w(); }; struct F { virtual S* w(); };
struct X : virtual D, virtual F { S* w(); };
S* call(X* x) { return x->w(); }  // runs X::w with a `this` 16 bytes in front of the right one: slot 5 is of A's table, C's has four
```

## Pointers to members
**Null differs between cl and Clang.** For a class with virtual functions and one field in the pointer, a null pointer to a data member
is 0 for Clang and for cl up to 19.42, as the vtable pointer is there, and -1 for cl from 19.43 on (`null_data_member_by_class`). A null
pointer passed between files of the two is not null on the other side. The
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
first in the object again:

```cpp
struct A { virtual void f(); int a; }; struct B : A { int b; };
struct C : B, A { void f(); }; // cl: the A behind B; Clang: the A in B
struct D : C { void f(); };    // both: the A in B
```

That is not all of cl's rule, and no rule tried fits all classes. The library declines where the simple one can be wrong (`Unsupported`), always with virtual bases: if the class that brings
the chosen table is also in a virtual base; and if every table is in one, for a class that brings two of them, a class between that
has several and does not override the function, and a base that is also a base of the one next to it. Virtual calls are not concerned: for
them any table will do.

```cpp
struct A { virtual void f(); }; struct B { virtual void f(); };
struct C : virtual A, virtual B { void f(); };
struct D : virtual B, virtual C { void f(); }; // &D::f is declined, &C::f is not
```

**A number that nothing reads.** In the largest form without an entry in the vbtable, the place of the vbtable pointer does not
matter, but `==` compares it. cl writes one if it converts between two classes with virtual bases and has anything to change: that of the derived class, or of the new one if the old type had no such number. Else it writes 0; Clang always
0 (`converted_pointers_have_vbptr`). So with cl a pointer that went to a derived class and back is not equal to the one it was.

**Bugs, not rules.** The compiler's own pointer leads elsewhere, the library's to the member.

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
  some, except for functions if both have the largest form.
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
  if the way is not 0 (`constant_conversions_lose_levels`).
- Clang 7 and 8 for Windows also stop, or write a wrong number, at such constants of data members, over one level too, if one of the two types has
  several fields and a number or the count of fields changes. Declined, too (`constant_conversions_lose_fields`).
- [The wrong slot of cl](#the-wrong-slot-of-cl): a pointer to such a function has it, too. The library names the same table and the slot that is right in it.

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

## Type info
**A bit of cl that has no meaning.** The flag 4 of a class hierarchy says that a class is in it several times. cl 19.43 and 19.50 leave it out for
about half of these classes, by no rule that we found. Clang always sets it, and so does the library; casts give the same with and without.

**Which bases cl calls not visible** (attributes 1 and 8) is no rule that Microsoft wrote down. Ours was found with random classes and then
gave the right answer for 4000 others. Clang has a simpler rule, and so `dynamic_cast` differs between the two in some classes with private bases.

**cl from 19.51 on disagrees with itself** about an empty base at the end of a class. It moved that base back by one byte, but type info still
has the old place. So a static conversion and a `dynamic_cast` to the same base give two addresses, in plain C++:

```cpp
struct P { virtual void f() {} int i; }; struct E {}; struct D : E, virtual P { virtual void g() {} };
D d; E* a = &d;                          // 15 bytes into d
E* b = dynamic_cast<E*>((P*)&d);         // 16 bytes into d
```

The library says what the compiler does: 15 in the layout, 16 in type info (`type_info_has_unmoved_bases`). Seen with 19.52.

**Who shares the descriptor of a base** (`??_R1`) of a class that only one file has: cl always shares it if other files can have the base, and so
does the library. Clang writes it as internal if such a class comes first in the file, and shared if another one does. Both work.

**A bug of libstdc++.** Some casts between classes with several ways to a virtual base crash in any C++ program (GCC 5 to 16, and Clang with the
same library, on Linux and with MinGW). They are rare:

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
one without is from the source of libc++ (`<typeinfo>`).

## Constructors, destructors, new and delete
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

## Copies and plain data
**Which function copies a class** (`Record::more_copy_ctors`, `more_assigns`). C++ chooses among all constructors or assignments that take
the class, and all compilers choose the same one. What they make of it differs.  In this example each class around another one is trivially copyable for some compilers only:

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
  the second. Without it a class with `T(T&)` or `operator=(T&)` may be movable though the library says no. Of those tried, only the ones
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
whatever the field's class has: only a copy written by hand can take it. A `volatile` number changes nothing.

```cpp
struct E { int x; };
struct V { volatile E e; };                               // cannot be copied, moved or assigned; trivially copyable for GCC only
struct F { int x; F(const F&) = default; F(const volatile F&) {} };
struct W { volatile F f; };                               // can be copied, and is by address for cl
```

**Copies that a class around cannot reach** (`Record::copy_ctor_access` and its siblings, `CopyFunction::access`, `Record::friends`). For
the class around it a private function is as good as a deleted one, in all three compilers; a protected one is reached from a class below
it, and all are from a friend. The class itself is not changed by it.

Classes inside the class, or inside a friend of it, reach them as well, at any depth and also when they are local to a member function.
The library sees that from `Record::scope`.

```cpp
class P {
    P(const P&) = default;
    struct Deep;
};
struct P::Deep { P p; };                              // can be copied
struct Out { P p; };                                  // cannot
```

**Several templates that take the same.** Which one is more specialized or more constrained the library cannot tell, so the caller lists only the
one that C++ chooses. Two in the list are ambiguous, and nothing is copied by them.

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

```cpp
struct A { A(const A&) = delete; A& operator=(A); };  // cannot be assigned
struct HA { A a; };                                   // can, says every compiler
struct R { R(R&); R& operator=(R); };
struct HR { R r; };                                   // Clang and GCC: can be assigned; cl: cannot
```

An `explicit` constructor does not make that argument (`Record::copy_ctor_explicit`, `CopyFunction::is_explicit`), though it copies a part of a class
as any other.

```cpp
struct X { explicit X(const X&) = default; X& operator=(X); };  // cannot be assigned
```

**Assignments that are `const` or `volatile` themselves** (`Record::has_qualified_assign`) could assign to a field that is. Which one is chosen then the
model cannot say, so a class with such a field is declined.

**Anonymous unions with a member whose move is written by hand** (`anonymous_members_are_own`). The union cannot move, so C++ copies it. Around a
named union that is all. In an anonymous one Clang and GCC look at the member itself, so the class around has no move either and is
copied. Clang does so at some depths of anonymous members in others and not at others; that is declined
(`nested_anonymous_unknown`). GCC 11 does it at every depth.

**An anonymous member that cannot be assigned, before Clang 8** (`anonymous_assigns_unknown`). The class around it cannot be assigned either, but
Clang 7 says that some can and others not, among them ones that are alike: `struct { char a; struct { char b; M m; }; }` with a move constructor of `M`
that is written by hand, but not with a defaulted one. Declined, and so is a class with such a class or union as a field.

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
only hand-written ones and templates do. Of GCC 5 that was seen in 5.4 and 5.5.

**GCC 5 and 6** stop with an error where they should answer `false`, for the traits of some classes. Their sizes, offsets and how they are passed are confirmed. They also ignore an
`alignas` above 128 (`max_alignas`), though not `__attribute__((aligned))`, which the model does not have.

**GCC 15** stops with "is private within this context" where `__is_constructible(T, const T&)` or `(T, T&&)` should be `false`, for some
classes with a private copy or move and not for others that are alike: `struct S { S(); S(const S&) = default; private: S(S&&); };`. GCC 10
to 14 and 16 answer. It also happens from further out: with `struct A { S s; }; struct B { A a; };` when `B` is asked about. So the traits of such classes were not seen with
GCC 15, only their layout and how they are passed.

## Layout
**`[[no_unique_address]] alignas(4) Empty e;` with GCC 9** (`aligned_empty_fields_unknown`). GCC 9.5 gives the class around it the alignment 1 where 10
and later say 4. Declined for GCC 9; without the `alignas`, or for a class with data, it does as the others.

**Two empty classes in a packed class** (`moved_parts_ignore_packing`). Where a field or base would bring an empty class to the address of
another of its type, it moves on. GCC goes on by the alignment that the type has without packing, Clang by the one it has in this
class. Seen with GCC 11 and 15.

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
is part of `-O2` since GCC 12; `-fno-tree-slp-vectorize` avoids it and changes no layout.

```cpp
struct L { long double l; }; struct N { virtual void n(); void* p; };
struct V : virtual N, virtual L { virtual void f(); };  // aligned to 16
struct S { virtual void s(); void *a, *b; };
struct X : S, virtual V { X(); };                       // V at 24, N at 32
X::X() {}                                               // g++-15 -O2: movaps %xmm0, 24(%rdi)
```

**A bug of Clang, not a rule.** In versions 11 to 18, Clang for MinGW never writes a bit-field whose unit reaches over a
virtual base with data; from 19 on it writes where the library says.

```cpp
struct A { char c; };
#pragma pack(push, 1)
struct D : virtual A { char p; int f : 6; int : 0; };  // A at 12, the unit of f from 9 to 13
#pragma pack(pop)
void set(D* d) { d->f = -1; }  // clang++-18 --target=x86_64-w64-mingw32 -O1 -S -emit-llvm: store i0 0
```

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
(`declared_empty_bases_start_at_zero`).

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
`__vectorcall` one that could be homogeneous is declined, too.

```cpp
struct A { int n; int x[]; };     // Clang for Windows passes its address, cl the value in ecx
struct B { float n; int x[0]; };  // on x86-64 Linux GCC passes it in edi, Clang in xmm0
```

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

**Windows, Clang by version:**

| What | Versions |
|---|---|
| Bit-fields for MinGW follow System V | up to 10; Microsoft's rule from 11 on |
| An array of vectors loses its alignment | up to 10 |
| A single vector may lose it: declined | 7 |
| Every empty base at 0 under `empty_bases` | up to 17 |
| Destructors for arrays in tables, and `delete[]` through them | from 22 on |

**`/permissive` and `/permissive-`.** Four facts follow the flag and not the standard: `unnamed_bitfields_are_nothing`, `own_unnamed_bitfields_are_fields`, `unnamed_bitfields_have_access` and
`overlapping_fields_see_inside`. The cookies of arrays, the aligned `operator new` and `noexcept` in names follow the standard. On the command line the later one counts: `/permissive /std:c++20` is strict.

```cpp
struct alignas(4) E {};
struct U { int : 3; };                                               // std::is_empty: 1 with /permissive, 0 with /permissive-
struct S { [[msvc::no_unique_address]] E e; int : 0; int i; };       // 4 bytes, or 8
struct L { int a; private: int : 3; };                               // standard layout, or not
```

## Code that a compiler refuses
**A class that cl refuses.** cl goes through the direct bases in order and reports C2250 once neither of two overriders overrides the other,
although one that overrides both may follow: with `struct B : virtual A`, `struct C : virtual A` and `struct D : virtual B, virtual C` that all
override a function of `A`, `struct E : virtual B, virtual C, virtual D {}` is C++, and cl only takes it with `D` before `B` or `C`.

Before C++20 cl up to 19.38 takes two copies or two moves for the same function, if one of them is defaulted: `struct S { S(const S&); S(S&) = default; };`
is refused with "multiple versions of a defaulted special member functions are not allowed" (C2580), and so is `S& operator=(S&&) = default` beside
`S& operator=(const S&&)` by 19.29. Which pairs it refuses differs between the versions; 19.40 and later take all, and every version does in C++20.

GCC from some version after 5 on refuses a destructor with a body in a class that ends in an array without a size, if the class of its elements has a declared
destructor, even `= default` ("unknown array size in delete", seen in 11, 12, 13 and 16): `struct E { ~E() = default; int a; }; struct S { ~S() {} int n; E f[]; };`.

cl 19.30, 19.34, 19.36, 19.38 and 19.40 in C++20, but not 19.42, do not compile some conversion templates outside their class: `template <class T0> C::operator ::alpha::Box<T0>() {}`.

**A bug of GCC, not a rule.** GCC 5 to 9 miss that a function overrides another when the parameter's type comes from a
template argument and only an outer `__restrict` differs, which the language ignores there. GCC 10 to 16 and Clang 20 are
right, and so is every version with `const` in its place or with the types written out:

```cpp
template <class A, class B> struct Base { virtual void f(A) = 0; };
template <class A, class B> struct Derived : Base<A, B> { void f(B); };
static_assert(!__is_abstract(Derived<int*, int* __restrict>), "does not override");
```
