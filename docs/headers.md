# Reading headers

`read_headers()` has Clang read the headers for the compiler and system in `Target` and puts what they declare into the model; the README has
[an example](../README.md#from-a-header-to-a-call). Each `Declaration` carries its model, or the reason why there is none. `Function::symbol` and `Variable::symbol` say who has the symbol:
the library, or the files that use it, or each file for itself, and then it takes [a wrapper](wrappers.md). `Declaration::dll_import` says what is reached through `__imp_`, and
`Declaration::value`, `defaults` and `Headers::macros` have the values of constants, default arguments and macros.

With a file name, `read_headers` keeps what it read and takes it from there as long as nothing has changed that it depends on. Four threads may write and load one file at once.
For a program without Clang, or another computer, `save_model()` writes a file of another kind: [Bindings ahead of time](ahead-of-time.md).

It needs the libraries of Clang 18 or 20. LLVM's own archive for Windows needs `-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded` and, outside a Visual Studio prompt, `-DLINKRULE_DIAGUIDS=<Visual Studio>/DIA SDK/lib/amd64/diaguids.lib`; Microsoft's library from 19.50 on refuses Clang 18.

**What a library only names.** Nobody needs `std::vector<int>` complete to call `f(std::vector<int>*)`, but who calls it has to make one. So classes from templates that the library's own functions and variables name
behind pointers and references, or in the type of a function that is called back, are made as well (`complete_named` in `headers/reader.cpp`), with their members. The library's own is what does not stand in a folder of the system. If Clang cannot make one, the class has the reason, and the function stays.

**Libraries like Eigen.** There nearly every function returns another class made from a template, whose functions do the same, without an end. So at most 1000 such classes are filled in
(`kMostLeftClosed` in `headers/reader.cpp`), and a function that takes or returns yet another one is declined. A class that `code` mentions does not count. None of the libraries in
`headers/libraries.py` comes to that, LLVM and Clang included.

## What has a reason instead of an answer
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

What a function calls itself in `__PRETTY_FUNCTION__` and `__FUNCSIG__` is another text for cl, GCC and Clang, and headers that want the name of a type count its characters (Qt's `QMetaType`).
Where that decides a type or a constant, it is a reason, unless the library was made with Clang. In a function that does so, what Clang finds wrong is no error of the headers.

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

`void f() __restrict;`: the reader takes the word over as it is written. In which names it stands, and what the core declines, is said in
[Where compilers differ](compilers.md#names). Behind a header of Apple's system the word is a macro for nothing in C++
(`sys/cdefs.h`), for the reader as for the compiler: a member function declared there has none.

## What is read without a word
Without one, because sizes, places and names do not depend on it, but whoever links needs to know:
- `__declspec(novtable)`: constructors do not set the table.
- `mutable`.
- `__attribute__((visibility("hidden")))`: the function has the symbol, but the library does not export it.
- Who has a function's symbol: with `gnu_inline` the header's body is never one, with `exclude_from_explicit_instantiation` a library that
  instantiates the template leaves it out, `weak` and `selectany` allow several or none.
- An alignment on a variable itself (`alignas(64) extern int x;`): `Variable` has none.
- Enumerators and their values: `Enum` has what is under it, not what is in it.
- The initial value of a constant.

## What Clang does not show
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
- For cl Clang defines `__clang__`, so a header that asks for it shows Clang's side, not that of cl. The questions to the real compiler find
  differences in what both sides declare; what only one side declares is counted as refused.
