# Wrappers

`write_wrappers()` ([`wrappers.hpp`](../include/linkrule/wrappers.hpp)) writes one C++ source file, which you compile with the compiler and flags of the library. For each function or
variable that you name it has an `extern "C"` function, for what has no symbol of its own (templates, inline functions) and for what can throw. It answers with the text, and for each item with the wrapper as a `Function`,
which `symbol_name()`, `call_plan()` and `llvm_call()` take like any other, and its `ResultLayout`. The [README](../README.md#from-a-header-to-a-call) has an example that runs.

For `struct Shop { std::string name(int id) const; };`, libstdc++ and unit `shop`, shortened:
```cpp
extern "C" LINKRULE_EXPORT void shop_name_5d1c0a97e2b4f683(void* out, ::Shop const* self, int a0) noexcept {
    typedef ::std::basic_string<char, ::std::char_traits<char>, ::std::allocator<char>> Value;
    static_assert(sizeof(Value) == 32 && sizeof(linkrule_text::Beside<Value>) == 40, "liblinkrule was asked about another library or compiler");
    char* const at = static_cast<char*>(out);
    unsigned int state = static_cast<unsigned int>(0ull);
    LINKRULE_TRY {
        ::new (static_cast<void*>(at + 8)) Value(((*self).*static_cast<...>(&::Shop::name))(a0));
    }
    LINKRULE_CATCH(shop_failed, state, static_cast<unsigned int>(1ull), static_cast<unsigned int>(2ull), at + 8, at + 16) // where the text and its length go
    ::std::memcpy(at + 0, &state, sizeof state);
}
```
```c
struct { int state, unused; union { double align; char value[32]; struct { char* text; size_t length; } error; } u; } r;
shop_name_5d1c0a97e2b4f683(&r, shop, 3); /* state 0: end r.u.value with the wrapped destructor; else shop_free(r.u.error.text) */
```

Whoever calls `write_wrappers()` alone has to expect wrappers that do not compile: a member of a class template can have a body that its type does not allow, and only the library's compiler finds that.
[`linkrule-bind`](ahead-of-time.md#what-to-make-for-each-target) sorts them out.

## What each file has for itself
Functions and constants that a header defines as `static`, in an unnamed namespace, or as a constant in a namespace (`Symbol::InEachFile` in `Function::symbol` and `Variable::symbol`): `cv::operator+` of two points, `juce::Colours::red`. They have no
symbol to link with, and `symbol_name()` says so. A wrapper is a part of a C++ file that includes the header, so it calls or reads that file's own one.
- **Of a variable the wrapper gives the address of the one in the wrappers' file**, which is another than that of the library's files or of another file with wrappers (each `part` of `linkrule-bind` is one). For a constant that makes no
  difference, unless somebody compares addresses. A variable that is `static` and changes has another value in each file, as in C++.
- One that is made at run time (no `constexpr`) is ready once the library with the wrappers is loaded or, if they are linked in, when the program's C++ globals have been made. Before that it is all zeros.
- The same goes for a `static` variable inside a `static` function.
- A type in an unnamed namespace is another type in each file, so nobody else can have an object of it: refused.

## Results and parameters
- The caller gives memory. The wrapper writes a state (0 value, 1 C++ exception, 2 anything else thrown) and in the same room either the value, made in place, or a copy of `what()` and its length: null for state 2 or
  without memory. `ResultLayout` has the places, and the caller may choose them, and the three states, to fit a result type of their own.
- The value belongs to the caller, who ends it with the wrapped destructor, only in state 0. A reference is stored as its address. The text is freed with `<unit>_free`, as each DLL can have a `malloc` of its own.
- A constructor gets the address of the memory for the object as `this`, so it can fill a field or an element of an array. A destructor gets the address of the object.
- Integers up to 64 bits, `float`, `double` and pointers stay as they are, an enumeration is its integer, a reference an address. All else goes by address: the wrapper moves from it, or copies if there is
  no move, and the caller still ends it.
- The exception itself is not kept, in neither direction, only its text.
- Symbols are `<unit>_<name>_<16 hex digits>`, a hash of what is wrapped, the same from run to run. Two files in one program need two units. Define `LINKRULE_EXPORT` for a DLL.

## What the compiler notices, and what not
- The text picks a function by its exact type (`static_cast` of its address), so a wrong overload or a wrong model does not compile. It also compares the sizes of classes.
- **A constructor has no address.** It gets arguments of exactly the types and value categories of its parameters, so an overload that fits as well is an ambiguity and does not compile, and a wrong number, enumeration
  or pointer does not either. **Open:** one that takes something which a described class or reference converts to, or a reference in place of a value, or has more parameters with defaults, passes for
  the one described. Of a constructor template it is the one that C++ picks for these types.
- **A friend that only its class declares** (`Function::friend_of`) has no address either. The wrapper calls it as C++ programs do, `compare(a, b)` without a scope, and the same is open.
- **A private or protected type in a public signature** (`auto it = list.begin()`) is named by a detour: an explicit instantiation asks for no access, and a friend with a deduced result carries the type out of it. This
  takes C++14, and Clang 8 or Apple's Clang 11; before, such a function is refused.
- The standard does not promise the address of a member of the standard library; it works everywhere we look.

Refused, with the reason: functions that are private, protected or deleted; making an abstract class; `...`; names in functions; types without a name or in an unnamed namespace, and with them every function that has one in its signature or is its member; parameters that can be neither
moved nor copied, and before C++17 such results; a friend that only its class declares if it is a template or takes neither the class, nor one derived from it, nor a class or enumeration inside it. Left out: default arguments, a base's version of a
virtual function, coroutines, Windows' structured exceptions. A thread that is cancelled in a wrapper (`pthread_cancel`) ends the program with glibc.

A library without type info, as LLVM's own build: GCC and Clang need `-fno-rtti` for its wrappers, as for any C++ that uses it, or the linker misses the type info of bases. cl needs nothing.

## The other way
C++ calls a function that the language implements. **Mostly this needs no wrapper:** `symbol_name()`, `call_plan()` and `virtual_tables()` say under which name, how, and from which table C++ calls it, and the language emits
just that. Only an error that has to become a C++ exception needs C++ text. For such an item (`WrapperItem::Way`) the text defines the C++ function, and the language implements exactly the C function that the first
direction would call, with the same parameters, `ResultLayout` and symbol.

| | Head in the text | For |
|---|---|---|
| `Defines` | its own name, `Thing Shop::name(int a0, Thing a1) const` | what the headers declare: free, static and member functions, operators, conversions, virtual functions of the library's own classes |
| `DefinesOwn` | a name of the text's own, free or in an empty class: `Thing shop_get_<hash>::call(...)` | callbacks (its address is the function pointer), and overriders in the language's own classes (its symbol goes into the slot) |

- What each file has for itself cannot be implemented from outside: refused for `Defines`.
- The first head does not compile if the model is wrong, also about `noexcept`. The second has nothing to be compared with, except sizes.
- C++ moves or copies the value out and ends it. Every other state throws one type, which the user names once per file (`error`, by default `std::runtime_error`), made from the text, which the language
  makes with `<unit>_alloc(length)`. The C function has returned before anything is thrown, so **the exception never passes a frame of the language.**
- `this` arrives as the slot gives it. A thunk that adjusts the result cannot be passed by an exception: for such a slot the item has the type of the overridden function, and the language returns the adjusted pointer.
- Refused: `noexcept` functions and destructors, which cannot throw, so the language implements them directly; constructors; `...`; templates; results with neither move nor copy. Such a file does not compile without exceptions.
- A function that the headers declare with `dllimport` cannot be implemented here: every compiler takes the definition with a warning, but it is then one of this file, and whoever calls that of the DLL does
  not come here. If the text is to be a part of that DLL, compile it as the DLL is.

**This direction is not in a check yet.** It was tried once by hand, with GCC 13 for MinGW, Clang 20 for Windows, cl 19.43 and 19.50: 14 functions of different kinds, exceptions at up to nine points, two layouts, plain and
optimized. What a check needs: every function `f` of the case list in `verify/wrappers.cpp` gets a `g` of the same type, which `f`'s own wrapper plays, and C++ must not be able to tell them apart but for the type of the exception.

How the first direction is checked: [verification.md](verification.md#wrappers).
