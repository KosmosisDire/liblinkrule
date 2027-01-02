# The C interface

For hosts that are not written in C++: [`include/linkrule/linkrule.h`](../include/linkrule/linkrule.h), plain C, in the CMake target `linkrule::c`, a
static library or, with `LINKRULE_C_LIBRARY=SHARED`, one to load. It is one thin layer over the public C++ headers: it asks their functions, shows
their answers, and decides nothing. An example is in the [README](../README.md); the largest hosts are `headers/client.cpp`, which compiles calls, and `headers/vm.cpp`, which makes them while it runs.

## What is there
| Public C++ | C |
|---|---|
| `parse_target`, `make_abi` with a `Context` and a `Session` | `lr_parse_target`, `lr_open` |
| `read_headers`, `write_wrappers` | `lr_read_headers`, which says `LR_UNSUPPORTED` if the library was built without Clang, and `lr_write_wrappers` |
| `save_model`, `model_target`, `open_model` | `lr_save_model`, `lr_model_target`, `lr_open_model`: [Bindings ahead of time](ahead-of-time.md) |
| `Record`, `Function`, `Type`... | `lr_record`, `lr_function`, `lr_type`...: what there is to say of a declaration |
| `Context`: types that no header wrote | `lr_scalar_type`, `lr_pointer_type`, `lr_array_type`, `lr_function_type_of`..., for variadic arguments and callbacks |
| `type_name` | `lr_type_name` |
| `layout_of`, `record_layout`, `record_traits` | `lr_layout_of`, `lr_record_layout_of`, `lr_record_traits_of` |
| `call_plan` (two), `llvm_call` | `lr_function_call_plan`, `lr_type_call_plan`, `lr_llvm_call_of` |
| `symbol_name` (five) | `lr_function_symbol`, `lr_variable_symbol`, `lr_special_symbol_name`, `lr_vtable_entry_symbol`, `lr_member_pointer_symbol` |
| `virtual_tables`, `virtual_call`, `derived_class` | `lr_virtual_tables_of`, `lr_virtual_call_of`, `lr_derived_class_of` |
| `structor_call`, `unwritten_structor` | `lr_structor_call_of`, `lr_unwritten_structor` |
| `array_cookie`, `allocation` | `lr_array_cookie_of`, `lr_allocation_of` |
| `member_pointer_layout`, `_use`, `_to` (two), `_conversion` | `lr_member_pointer_layout_of`, `lr_member_pointer_use_of`, `lr_member_pointer_to_function`, `lr_member_pointer_to_field`, `lr_member_pointer_conversion_of` |
| `type_info_of` | `lr_type_info_of` |
| `confirmed`, `how_seen`, `question_name`, `target_name` | `lr_confirmed_rows`, and the others for the target of the session |
| `AbiFacts::char_signed` | `lr_char_is_signed` |

**Left out:** describing classes by hand, until a host without headers asks for it; it can be added without changing the rest. The one exception is a class
of the host's own, which implements a C++ interface: `lr_derived_class_of` takes a base and the functions to override, and nothing else can be set.
For good: the other `AbiFacts`, which change with every release, and the fields of a declaration that only the rules read.

## Who owns memory
- The session owns all it gives out. It is `const` and stays where it is until `lr_close()`; the host frees nothing else. `lr_forget(session)` ends
  the answers earlier, for a host that asks for a whole library, and keeps what was read from headers.
- What the host gives in is copied before the call returns.
- Lists are an address and a count. Strings end with a zero; where one can contain a zero, its length is beside it.
- One thread at a time for each session, as in C++.

## A host with a library inside that it also loads
A host can be linked with LLVM itself and load a library that holds another copy of it. On Linux the host's symbols come first, so the two copies mix, and LLVM
aborts because its options are registered twice: link what you load with `-Wl,-Bsymbolic` and a version script that gives out only what you look up
(`Gnu::link` in `headers/bind_compiler.cpp`). Windows keeps the two apart by itself; macOS was not tried.

## A static library whose symbols are hidden
Skia and OpenCV are compiled with `-fvisibility=hidden`. A program links with such a static library as with any other, but a `.so` or `.dylib` made of it
gives none of its symbols out, whatever the linker is told, so `dlsym()` finds none. A language that loads its libraries links a table of its own into
the `.so`: the names it will ask for, each with its address, under one visible symbol. The names of the C++ run time that it needs belong there, too ([why](ahead-of-time.md#who-derives-a-class-at-run-time)). Code in the same link may name what is hidden
(`linkrule-bind` writes the table, `symbol()` in `headers/vm.cpp` reads it). On Windows a `.def` file with the names is enough, up to the 65535 that a DLL can
give out. In a larger one the wrappers are in such a table, too, `lr_addresses`, and the library's own symbols are not.

## How errors come back
What can fail returns an `lr_status` and writes `*out` only with `LR_OK`. The others are `LR_UNSUPPORTED`, `LR_UNVERIFIED` and `LR_INVALID_INPUT`, as in
`Errc`, and `LR_NO_MEMORY` and `LR_INTERNAL`. `lr_message(session)` is the reason, until the next call; `lr_message(NULL)` is that of `lr_open` and
`lr_parse_target`, for each thread. What returns an address returns null instead. A declaration or wrapper without an answer carries its own status and
message, so it stops no other. One place, `guarded()`, catches every exception: none leaves the library.

## How it stays thin
- **Handles are the C++ objects.** An `lr_function_id*` is a `const linkrule::Function*`, cast and not copied. Two addresses can be one
  type, as in C++: `lr_same_type()` compares. A second `lr_read_headers()` or `lr_open_model()` in a session gives the same class another address.
- **The session keeps the C++ answer.** The C struct beside it has the same field names and points into it for strings and numbers. Each struct has one
  function that fills it, `view()`.
- **Two files:** `src/c_api.cpp`, and `headers/c_api.cpp` for what needs Clang. Each function calls one public C++ function. An `if` about a target, a compiler or
  a kind of type is a mistake there: it belongs into the C++ function, where C++ hosts get it, too.
- **Enumerations** have the C++ values, each held by a `static_assert`.
- **Header and library belong together.** Until 1.0 a host is compiled with the header of its library, and no struct promises to stay. `LR_TARGET_INIT` has
  `LR_VERSION` of the header, and `lr_open` refuses another number than its own with the reason. So bindings written by hand get an error, and never wrong
  places. Whoever changes `linkrule.h` adds one to it.

## How it is checked
- `headers/client.cpp` and `headers/vm.cpp` use this interface alone: every library of `headers/real.py` that has a client runs through them and has to
  print the same as C++. The first writes its LLVM IR with `add_llvm()` of the llvm check, whose C++ structs it fills from those of C, field by field: one that is missing would show.
- `verify/c_names.py` reads the public C++ headers and fails for every field, enumerator and function that these two files do not pass on, unless
  `LEFT_OUT` in it says why. So a new field in C++ is not forgotten in C. For the shared library it also compares the names that it gives out with
  `linkrule.h`.
- `verify/c_api.c` (target `linkrule-c-check`) is a host in C11 that asks every function wrongly and looks at status and reason.
- The header is compiled as C11 and as C++11 with all warnings as errors, and the README's example by a C compiler (target `linkrule-readme`).
