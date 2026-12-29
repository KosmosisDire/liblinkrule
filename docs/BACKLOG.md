# Backlog

## Working now
- Record layout: what its last review asked for; then the final check on all machines, and into main
- Call plans: in its fourth review; two wrong answers for `...` with older GCC and Clang; merges after Record layout
- Virtual tables: what is in them and where, and how to call and override through them

## Next
- Type info objects: what a language must write so that `dynamic_cast` and `catch` work with its classes
- Constructors, destructors and member pointers: hidden parameters, who calls what, how a member pointer is stored
- LLVM view of a call plan (types and attributes), compared with Clang's output
- Evidence table: unverified answers become errors

## Open in finished parts
- Symbol names, what is still refused: templates whose signature the model cannot express (decltype, constraints,
  `auto` parameters), Microsoft anonymous namespaces and 32-bit names, as Microsoft template arguments pointers to
  data members, to virtual members, to members of classes with virtual bases, and with cl of classes with an empty
  base in front of another, or one that has bases itself, as traits do not know those yet
  (`member_pointers_ask_offsets`: ask the layout once it knows the offsets), vectorcall and
  32-bit conventions in Itanium names, deduced results in Microsoft names of cl before 19.29,
  names in nested blocks. With GCC 5 and 6 also some names whose types have ABI tags (several, a tagged
  template, or in local names and conversions)
- Symbol names, known wrong: with Clang, member functions of a class in a function from a template whose deduced result has
  ABI tags. In `template <class T> auto f(T)` with a tagged result, `L::m` is `_ZZ1fIiEDaT_EN1L1mEv`, without the tag that
  variables in `f` and `f` itself have; the library writes it
- Compiler-made symbols, what is refused: `thread_local` variables, their guards and the temporaries of `thread_local`
  references on Android and with GCC for Windows (`thread_locals_emulated`: with emulated ones the symbol is
  `__emutls_v.NAME`, which the API level or the build of GCC decides; Target knows neither), temporaries of references with
  cl and GCC before 9 (numbered through the whole file), on Microsoft the guard of a `thread_local` in a function that only
  one file has (with Clang also in the members of a class in it, and where the template arguments, parameters or result
  contain such a class or something in an anonymous namespace), and in a specialization of a template, or a member of
  one, that is not marked inline (an explicit one has another name, and Function does not say which it is), the construction vtable of a base that is
  also in the class's own name with Apple Clang other than 17, thunks with implied ABI tags of GCC 5 and 6
- Compiler-made symbols that have no `SpecialKind` yet: guards of cl with `/Zc:threadSafeInit-` (`??_B`), thunks behind
  pointers to virtual members (`??_9`), constructor closures (`??_F`, `??_O`), string literals (`??_C`), what initializes
  and destroys a variable (`??__E`, `??__F`), throw info (`_TI`, `_CT`)

## Later
- Compiler flags that change the interface (-mavx on macOS, /Zp, -fpack-struct, -fshort-enums...) as part of Target
- Headers module on Clang, with generated wrappers for templates and inline functions
- Exceptions as returned results
- C API
- Real C++ libraries used end to end
- wasm32, Windows arm64, x86-32, Android, iOS, arm32, riscv64
