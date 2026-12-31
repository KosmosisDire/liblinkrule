# Wrappers (design, nothing is built yet)

`write_wrappers(abi, unit, includes, items)` answers with one C++ source file, which the user compiles with the compiler and flags of the
library, and for each item its symbol, its C signature as a `FunctionType`, and its `ResultLayout`. `call_plan()`, `llvm_call()` and
`layout_of()` answer everything else, so there is no second rule and no new kind of evidence.

**1. The result.** The caller gives memory; the wrapper writes a state (0 value, 1 C++ exception, 2 anything else thrown) and in the same
room either the value, constructed in place, or the error: `char* text; size_t length`, a copy of `what()`, null for state 2 or without memory.
- The value belongs to the caller, who ends it with the wrapped destructor, only in state 0. It needs no default constructor. A type that can
  be neither copied nor moved is refused before C++17. A reference is stored as its address, and `void` has no value.
- The text belongs to the file that made it, as each DLL can have a `malloc` of its own: `<unit>_free` frees it, `<unit>_alloc` makes one.
- `ResultLayout` is numbers: size, alignment, the places of state, value and error, the size of the state, and its three values. The caller may
  give their own. It is worth it: the text holds such numbers anyway, and a language's own result type is then filled without a copy.

**2. What can be wrapped.** Free, static and member functions, virtual calls, constructors, destructors, operators, conversions, the address of a
variable (also of a thread-local one), and one specialization of a template, all given as the `Function` or `Variable` of the model.
- In C, integers up to 64 bits, `float`, `double` and pointers stay as they are, an enum is its integer, and a reference is an address. All else goes by
  address: the wrapper moves from it, or copies if there is no move, and the caller still ends it.
- The text picks a function by its exact type (`static_cast` of its address), so a wrong overload or a wrong model does not compile.
- Refused, with the reason: what is private, protected or deleted; making an abstract class; `...`; names in functions or unnamed namespaces;
  types without a name; parameters that can be neither moved nor copied. The model does not know a friend that is only declared inside
  its class: that does not compile.

**3. Writing C++.** `verify/emit.cpp` is that writer. What spells a type, a scope, template arguments and a function's name (about 170 lines) moves
to `src/spelling.cpp`; `define()`, `declare()`, the macros and the preludes stay in `verify/` and use it. It must refuse what it cannot say, where
today it writes `/* unknown type */` or leaves an unnamed namespace out, and its aliases (`Id`, `Vec`, `MemberPtr`) get a namespace. The audit
changes that file too, so the move comes after its merge. The user names the headers: the model does not know them.

**4. Symbols.** `extern "C"`, `<unit>_<name>_<16 hex digits>`: a hash of what is wrapped, as the text spells it, so it stays the same from run to run.
Two files collide only with the same `unit`, which the user picks; two equal hashes in one file are an error. `LINKRULE_EXPORT` is empty unless the user
defines it, for a DLL.

**5. The other way.** For a C++ function type and the C symbol of a function of the language, the text defines a C++ function that calls it with
the same C signature and result, moves the value out and ends it, or throws `linkrule_error`, a `std::runtime_error` with the text, and frees that.
A virtual function is overridden in a written class that holds one pointer for the language. Without exceptions it calls `std::abort()`.

**6. Proof.** A check `wrappers` on every toolchain and standard: random signatures over the test classes, called by their C signature,
throwing at every place (argument, function, constructor); it compares values, state, text, and that all that was made is ended once.
- Also without exceptions, with random layouts, with two units in one program, without a warning (`/W4 /WX`, `-Wall -Wextra -Werror`), and
  compile-only elsewhere, where the `static_assert`s and the symbols of the object file count.
- Planted: no catch-all, states swapped, the text not copied, a value never ended or ended twice, a neighbouring overload, a wrong place, a wrong
  size. Counted as in all checks: `planned` against `compared`.

**7. Left out at first.** Keeping the exception itself, the type of the exception, `...`, default arguments, calling a base's version of a virtual
function, coroutines, Windows' structured exceptions, and `pthread_cancel` through a wrapper (glibc ends the program there).

## Example
`struct Shop { std::string name(int id) const; };` with a second `name(long)`, for libstdc++ and unit `shop`. Each file starts with the helpers:
`shop_alloc`, `shop_free`, `shop_failed` (copies the text) and `LINKRULE_TRY`, `LINKRULE_CATCH`, which are empty without exceptions.
```cpp
extern "C" LINKRULE_EXPORT void shop_name_5d1c0a97e2b4f683(void* out, const ::Shop* self, int a0) noexcept {
    typedef ::std::__cxx11::basic_string<char, ::std::char_traits<char>, ::std::allocator<char>> Value;
    static_assert(sizeof(Value) == 32 && alignof(Value) == 8, "liblinkrule was asked about another library or compiler");
    char* const at = static_cast<char*>(out);
    int state = 0;
    LINKRULE_TRY {
        ::new (static_cast<void*>(at + 8)) Value((self->*static_cast<Value (::Shop::*)(int) const>(&::Shop::name))(a0));
    }
    LINKRULE_CATCH(state, at + 8) // std::exception: 1 and shop_failed(at + 8, e.what()); ...: 2 and shop_failed(at + 8, nullptr)
    std::memcpy(at, &state, 4);
}
```
Layout: size 40, alignment 8, state at 0 (4 bytes), value at 8 (32 bytes), or text at 8 and length at 16. The call, from C or as `call_plan()` says for
`void(void*, const void*, int)`:
```c
struct { int state, unused; union { double align; char value[32]; struct { char* text; size_t length; } error; } u; } r;
shop_name_5d1c0a97e2b4f683(&r, shop, 3); /* state 0: end r.u.value with the wrapped destructor; else shop_free(r.u.error.text) */
```
Written by hand (the hash is made up) and tried with GCC 13 and Clang 20 for MinGW (C++11, 17) and cl 19.43 and 19.50 (C++14, 17), with and without
exceptions, warnings as errors: value, `std::out_of_range` and a thrown `int` came back as said. With a wrong size it does not compile.

## To decide
1. **Keep the C++ exception itself** (`std::exception_ptr` next to the text), so that it can pass through the language and be thrown again with its type?
   Recommended: not now. The text is enough to report, and as the layout is reported, a later field breaks nobody.
2. **Both directions at once?** Recommended: first 1 to 4 and their check, then 5 on a branch of its own. It uses the same result and text writer.
