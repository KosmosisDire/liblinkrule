# Backlog

## Working now
- Record layout: plain structs, unions and arrays are in; next bit-fields, inheritance, virtual bases
- Call plans and the call stubs that prove them
- Symbol names, Itanium and Microsoft

## Next
- Linux toolchains in Docker: GCC 5 to newest, Clang, arm64 under QEMU
- Vtables, type info, constructors and destructors, member pointers
- LLVM view of a call plan (types and attributes), compared with Clang's output
- Evidence table: unverified answers become errors

## Later
- Compiler flags that change the interface (-mavx on macOS, /Zp, -fpack-struct, -fshort-enums...) as part of Target
- Headers module on Clang, with generated wrappers for templates and inline functions
- Exceptions as returned results
- C API
- Real C++ libraries used end to end
- wasm32, Windows arm64, x86-32, Android, iOS, arm32, riscv64
