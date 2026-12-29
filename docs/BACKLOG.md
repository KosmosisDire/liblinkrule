# Backlog

## Working now
- Record layout: fixing what its review and GitHub found, all for Microsoft's compiler; then a last review
- Call plans: in review; the last full run waits for Record layout
- Linux toolchains in Docker: GCC 5 to newest, Clang, arm64 under QEMU; the full run is done, review next

## Next
- Vtables, type info, constructors and destructors, member pointers
- LLVM view of a call plan (types and attributes), compared with Clang's output
- Evidence table: unverified answers become errors

## Open in finished parts
- Symbol names, what is still refused: templates whose signature the model cannot express (decltype, constraints,
  `auto` parameters), Microsoft anonymous namespaces and 32-bit names, as Microsoft template arguments pointers to
  data members, to virtual members, to members of classes with virtual bases, and with cl of classes with an empty
  base in front of another, or one that has bases itself, as traits do not know those yet
  (`member_pointers_ask_offsets`: ask the layout once it knows the offsets), vectorcall and
  32-bit conventions in Itanium names, deduced results in Microsoft names of cl before 19.29 and of Apple Clang other
  than 17, names in nested blocks. With GCC 5 and 6 also some names whose types have ABI tags (several, a tagged
  template, or in local names and conversions)

## Later
- Compiler flags that change the interface (-mavx on macOS, /Zp, -fpack-struct, -fshort-enums...) as part of Target
- Headers module on Clang, with generated wrappers for templates and inline functions
- Exceptions as returned results
- C API
- Real C++ libraries used end to end
- wasm32, Windows arm64, x86-32, Android, iOS, arm32, riscv64
