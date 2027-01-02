# Wrappers (in `include/linkrule/wrappers.hpp`; the check of point 5 is not built yet)

`write_wrappers(abi, unit, includes, items)` answers with one C++ source file, which the user compiles with the compiler and flags of the
library, and for each item the wrapper as a `Function`, which has its name and C signature, and its `ResultLayout`. `call_plan()`, `llvm_call()` and
`layout_of()` answer everything else, so there is no second rule and no new kind of evidence.

A library without type info, as LLVM's own build: GCC and Clang need `-fno-rtti` for its wrappers, as for any C++ that uses it. A wrapper that makes an
object of a class whose virtual functions are all inline writes the class's table, too, and with type info that asks for the base's, which the library
does not have: the linker says so. No answer changes: the place for the type info stays in the table and holds 0. cl needs nothing, each object
file has the type info that it asks for.

**1. The result.** The caller gives memory; the wrapper writes a state (0 value, 1 C++ exception, 2 anything else thrown) and in the same
room either the value, constructed in place, or the error: `char* text; size_t length`, a copy of `what()`, null for state 2 or without memory.
- The value belongs to the caller, who ends it with the wrapped destructor, only in state 0. It needs no default constructor. A type that can
  be neither copied nor moved is refused before C++17. A reference is stored as its address, and `void` has no value.
- A constructor returns nothing: it gets the address of the memory for the object, as `this` in its call plan, so it can fill a field or
  an element of an array. A destructor gets the address of the object.
- The text belongs to the file that made it, as each DLL can have a `malloc` of its own: `<unit>_free` frees it.
- `ResultLayout` is numbers: size, alignment, the places of state, value and error, the size of the state, and its three values. The caller may
  give their own. It is worth it: the text holds such numbers anyway, and a language's own result type is then filled without a copy.

**2. What can be wrapped.** Free, static and member functions, virtual calls, constructors, destructors, operators, conversions, the address of a
variable (also of a thread-local one), and one specialization of a template, all given as the `Function` or `Variable` of the model.
- In C, integers up to 64 bits, `float`, `double` and pointers stay as they are, an enum is its integer, and a reference is an address. All else goes by
  address: the wrapper moves from it, or copies if there is no move, and the caller still ends it.
- The text picks a function by its exact type (`static_cast` of its address), so a wrong overload or a wrong model does not compile. Conversion
  functions, too: `static_cast<X (C::*)() const>(&C::operator X)`. A class has only one destructor.
- **A constructor has no address.** It gets arguments of exactly the types and value categories of its parameters. If the class has the constructor
  that the model describes, nothing fits better: a template that fits as well loses, and any other that fits as well (`C(X)` beside
  `C(const X&)`, or one with a default argument) is an ambiguity, which does not compile. If the class has no such constructor, a `static_assert`
  says so wherever numbers, enumerations and pointers differ: it asks with arguments (`Exactly<int>`) that convert to that type alone, so
  `C(long)` is none for `int`. Of a constructor template it is the one that C++ picks for exactly these types, as nobody can write which one is meant.
  **Open:** for a reference or a class by value the assertion uses the arguments of the call itself, as cl refuses right constructors
  otherwise (one for `T&` beside one for `T&&`, and a class whose move is deleted). So one that takes something which these convert to, or a
  reference in place of a value, or has more parameters with defaults, passes for the one described.
- **A friend that only its class declares** (`friend bool operator==(const S&, const S&) { ... }`, `Function::friend_of`) has no address that C++ can
  say either. Every compiler finds it by its arguments, so the wrapper calls it as C++ programs do, `operator==(a, b)` or `compare(a, b)`
  without a scope, with arguments of exactly its parameters' types, and asks beforehand with `Exactly<T>` whether there is one with this result.
  What is open for a constructor is open here, too. cl without `/permissive-` would also give the address; there is no second way for it.
- Taking the address of a member of the standard library is not promised by the standard, though it works everywhere we look. The check wraps some
  members of `std::string` and `std::vector`.
- **A private or protected type in the signature of a public function** (`auto it = list.begin()` with a private iterator) has no name that C++ may
  write in the wrapper, though every program can hold one. Nobody asks for access in an explicit instantiation, and a friend with a deduced
  result carries the type out of it: `template struct Show<N, Outer::Private>;`, then `Hidden<N>` is the type. N is a hash of the type's text.
  This takes C++14, and Clang 8 or Apple's Clang 11; before, such a function is refused. Only types are named in this way: functions that are not public stay refused.
- Refused, with the reason: functions that are private, protected or deleted; making an abstract class; `...`; names in functions or unnamed namespaces;
  types without a name; parameters that can be neither moved nor copied; a friend that only its class declares if it is a template, takes neither
  the class, nor one derived from it, nor a class or enumeration inside it, or is to be implemented.

**3. Writing C++.** `src/spelling.cpp` (`Speller`) spells a type, a scope, template arguments and a function's name, and refuses what has no spelling.
`define()`, `declare()` and the preludes stay in `verify/emit.cpp` and use it. The aliases (`Id`, `Vec`, `MemberPtr`) and the macros for calling conventions
get a prefix from whoever writes the text around them. The user names the headers: the model does not know them.

**4. Symbols.** `extern "C"`, `<unit>_<name>_<16 hex digits>`: a hash of what is wrapped, as the text spells it, so it stays the same from run to run.
Two files collide only with the same `unit`, which the user picks; two equal hashes in one file are an error. `LINKRULE_EXPORT` is empty unless the user
defines it, for a DLL.

**5. The other way**, where C++ calls the language: [below](#the-other-way).

**6. Proof.** The check `wrappers`, see [verification.md](verification.md#wrappers).

**7. Left out at first.** Keeping the exception itself, the type of the exception, `...`, default arguments, calling a base's version of a virtual
function, coroutines, Windows' structured exceptions, and
cancelling a thread in a wrapper: glibc's `pthread_cancel` ends the program there, as the wrapper is `noexcept` and catches everything. The public
header says that, too.

## Example
`struct Shop { std::string name(int id) const; };` with a second `name(long)`, for libstdc++ and unit `shop`. Each file starts with the helpers:
`shop_free`, `shop_failed` (copies the text), `LINKRULE_TRY` and `LINKRULE_CATCH`, which are empty without exceptions, and the templates of
`linkrule_text`. Shortened: the type of the function is written out again where `Value` stands in it here.
```cpp
extern "C" LINKRULE_EXPORT void shop_name_5d1c0a97e2b4f683(void* out, ::Shop const* self, int a0) noexcept {
    typedef ::Shop lr_Self; // and an assertion for it as for Value, if Shop is complete
    typedef ::std::basic_string<char, ::std::char_traits<char>, ::std::allocator<char>> Value;
    static_assert(sizeof(Value) == 32 && sizeof(linkrule_text::Beside<Value>) == 40, "liblinkrule was asked about another library or compiler");
    char* const at = static_cast<char*>(out);
    unsigned int state = static_cast<unsigned int>(0ull);
    LINKRULE_TRY {
        ::new (static_cast<void*>(at + 8)) Value(((*self).*static_cast<linkrule_text::MemberPtr<linkrule_text::Id<Value (int) const>, ::Shop>>(&::Shop::name))(a0));
    }
    LINKRULE_CATCH(shop_failed, state, static_cast<unsigned int>(1ull), static_cast<unsigned int>(2ull), at + 8, at + 16) // where the text and its length go
    ::std::memcpy(at + 0, &state, sizeof state);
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

## Decided
**The C++ exception itself is not kept**, in neither direction: the text is enough to report, and that C++ calls the language, which calls C++, which throws,
and somebody outside catches by the exact type, is seldom. If it is ever wanted: a `std::exception_ptr` can stand in front of the text, in the
same memory, so that `ResultLayout` gets no new field and `<unit>_free` ends both. That worked with GCC 13, Clang 20 and cl 19.43 and 19.50 (30 Dec), but Microsoft's
runtime copies an exception to keep it. If its class has no copy constructor, it copies the bytes: one object was made and three were ended (both
cl, and Clang 20 for Windows), so an exception that owns memory frees it twice. GCC's runtime keeps the object itself.

## The other way
C++ calls a function that the language implements. **Mostly this needs no wrapper:** `symbol_name()`, `call_plan()` and `virtual_tables()` say under
which name, how, and from which table C++ calls it, and the language emits just that. Only an error that has to become a C++ exception needs C++
text, as the language throws nothing itself. So such an item always can throw; whatever cannot is left to the core.

It is one more kind of `WrapperItem`, in the same call and the same file. **The language implements exactly the C function that the first direction
would call:** the same parameters, `ResultLayout` and rule for the symbol, from the same code. The C++ function that the text defines calls it, and returns or throws.

**a. Which functions.** The body is always the same; the head is one of two:

| | Head | For |
|---|---|---|
| Declared by the headers | its own name, `Thing Shop::name(int a0, Thing a1) const` | free, static and member functions, operators, conversions, virtual functions of the library's own classes |
| Not declared there | a name of the text's own, free or in an empty class: `Thing shop_get_<hash>::call(...)` | callbacks (its address is the function pointer), and overriders in the language's own classes (its symbol goes into the slot) |

- The first head does not compile if the model is wrong, also about `noexcept`. In the global namespace, where GCC allows no `::k` in a definition, the
  text takes the address of `k` by its exact type first, as in 2. The second head has nothing to be compared with, except sizes.
- `this` arrives as the slot gives it. A thunk that adjusts `this` ends in a jump, so an exception can pass it. One that adjusts the result cannot be
  passed without unwind tables: for such a slot the item has the type of the overridden function, and the language returns the adjusted pointer.
- Left out: **constructors**, as C++ has made the bases and fields before the body begins, and would end them after a throw; `...`; templates; a
  callback's context (`std::function`), which is the language's own matter.

**b. The result.** The text gives memory on its stack and reads the `ResultLayout`. Every state but `value_state` is an error.
- Value: moved (or copied) out into C++'s result. A guard ends the one in the memory, also if the move throws; that exception then goes out. So a
  type with neither move nor copy is refused, here in C++17, too.
- Error: a guard frees the text, also if making the exception throws; then that one goes out (`std::bad_alloc`).
- Arguments: C++ ends its own, as always; the language may move from them.
- The language makes the text with `<unit>_alloc(length)`, the mirror of `<unit>_free`. If that gives null, it returns null.

**c. What is thrown.** Always one type, which the user names once per file (`error`, by default `std::runtime_error`), made from the text (`const char*`).
A state 2, something that was no `std::exception`, has no text; what is thrown then says so. So does an error whose text found no memory.
- **The exception never passes a frame of the language:** its C function has returned before anything is thrown.
- **`noexcept` functions and destructors are refused.** A wrapper could only end the program without a word. The language implements them directly,
  and says itself what went wrong before it stops. For the same reason a file with such items does not compile without exceptions (`#error`).

**d. Proof** (planned; until then only tried, see below). The cases of `wrappers` once more, turned round, in the same check. For each function `f` of the list
there is a `g` of the same type, which the language is to implement. **The language is played by `f`'s own wrapper**: it has the C signature that `g`
needs, and the check already calls it nine times: once whole, and with two kinds of exceptions at four points. C++ then calls `g`, and must not be able to tell it
from `f`, but for the type of the exception.
- The same seven comparisons, with "value or text" now value or the text of the exception. Both layouts, all types, all seeds. The first direction is checked
  against numbers of its own, so two equal mistakes cannot cancel out.
- By hand, as no wrapper of `f` can do it: an error of the language's own, a move that throws, an exception type that throws while it is made, no
  memory, a callback, and a slot of a real table that gets the symbol, called by C++.
- Planted: the value is not ended; it is ended before the move; the text is not freed; the wrong state counts as value; value or text is read from the
  wrong place; `this` is that of the slot's neighbour; two parameters are swapped. By the audit's mechanism, as all others.
- Refused texts: `g` declared with another parameter, result or `const`, and without `noexcept` where the header has it.

Tried (30 Dec) with the text of the library: 14 functions `f` with a `g` each (members, a static one, operators, namespaces, references, an array, classes with and
without a move, a callback, a slot of a table), exceptions at up to nine points, two layouts, plus five answers made by hand. All right with GCC 13 for
MinGW (C++11, 17), Clang 20 for Windows, cl 19.43 and 19.50 (C++14, 17), plain and optimized, without a warning from the text. Six faults planted in
the text by hand were seen; one of them, the text read from the wrong place, only as a crash: the check has to compare the address first, as `lr_malloc` allows.

**Used, not copied:** `Speller` for both heads, `ResultLayout` with `lay_out()`, the symbol rule and the C parameters of `src/wrappers.cpp`; the case list, both layouts and the
judge of `verify/wrappers.cpp`. New are the two heads, one body and the few lines about the original.

**`dllimport`.** A function that the headers declare with it cannot be implemented here. Every compiler takes the definition, with a warning (GCC 13 `-Wattributes`,
Clang 20 `-Winconsistent-dllimport`, cl 19.43 and 19.50 C4273), but it is then a function of this file, and whoever calls that of the DLL does not come here. If
the text is to be a part of that DLL, it is compiled as the DLL is, with the macro that makes its headers export.
