# C API: a proposal

For hosts that are not written in C++: `include/linkrule/linkrule.h`, plain C11, in a static or shared library. Nothing of it exists yet. It is
one thin layer over the public C++ headers: it asks their functions, shows their answers, and decides nothing.

## What a host calls
In the order of `headers/client.cpp`, `headers/real.cpp` and the README's example:

```c
// 1. Who built the library, and what its headers declare
lr_status lr_parse_target(const char* name, lr_target* out);       // the host adds compiler, version and standard
lr_status lr_open(const lr_target*, lr_session** out);             // an Abi, a Context and a Session in one
void      lr_close(lr_session*);
lr_status lr_read_headers(lr_session*, const lr_header_request*, const char* saved, const lr_headers** out);

// 2. The declarations; the same for variables, enumerations, scopes and the types of functions
const lr_type_view*     lr_type(lr_session*, const lr_type_id*);         // kind, element, count, record...
const lr_function_view* lr_function(lr_session*, const lr_function_id*); // name, kind, type, scope, is_virtual...
const lr_record_view*   lr_record(lr_session*, const lr_record_id*);     // fields, bases, methods...

// 3. The questions, for example
lr_status lr_function_symbol(lr_session*, const lr_function_id*, lr_structor_variant, const char** out);
lr_status lr_function_call_plan(lr_session*, const lr_function_id*, lr_structor_variant, const lr_qual_type* variadic, size_t count,
                                const lr_call_plan** out);

// 4. What needs a C++ compiler
lr_status lr_write_wrappers(lr_session*, const lr_wrapper_request*, const lr_wrappers** out);
```

| Public C++ | C |
|---|---|
| `layout_of`, `record_layout`, `record_traits`, `type_info_of`, `virtual_tables`, `virtual_call` | one each |
| `call_plan` (two), `llvm_call` | one each |
| `symbol_name` (six) | for a function, a variable, and for what an answer names itself (tables and their entries, type info, pointers to members) |
| `structor_call`, `array_cookie`, `allocation` | one each |
| `member_pointer_layout`, `_use`, `_to` (two), `_conversion` | one each |
| `how_seen`, `confirmed`, `question_name`, `target_name` | one each |
| `Context`: scalars, pointers, references, arrays, function types | one each, for variadic arguments and callbacks |
| `read_headers`, `write_wrappers` | one each. Built without Clang, `lr_read_headers` answers `LR_UNSUPPORTED` |

**Left out:** describing classes by hand, until a host without headers asks for it; it can be added without changing the rest. And `AbiFacts`, for
good: they change with every release.

**Missing in C++ too:** a type as C++ writes it. `client.cpp` takes the internal `Speller` for that, to find the types and overloads that its steps
name. Proposed: a small public `type_name()` that asks `Speller`, and `lr_type_name` for it.

## Who owns memory
- The session owns all it gives out. It is `const` and stays where it is until `lr_close()`; the host frees nothing else. `lr_forget(session)` ends
  the answers earlier, for a host that asks for a whole library, and keeps what was read from headers.
- What the host gives in is copied before the call returns.
- Lists are an address and a count. Strings end with a zero; where one can contain a zero, its length is beside it.
- One thread at a time for each session, as in C++.

## How errors come back
What can fail returns an `lr_status` and writes `*out` only with `LR_OK`. The others are `LR_UNSUPPORTED`, `LR_UNVERIFIED` and `LR_INVALID_INPUT`, as in
`Errc`, and `LR_NO_MEMORY` and `LR_INTERNAL`. `lr_message(session)` is the reason, until the next call; `lr_message(NULL)` is that of `lr_open` and
`lr_parse_target`, for each thread. A declaration or wrapper without an answer carries its own status and message, so it stops no other. One
place catches every exception: none leaves the library.

## How it stays thin
- **Handles are the C++ objects.** An `lr_function_id*` is a `const linkrule::Function*`, cast and not copied: one class has one address everywhere.
- **The session keeps the C++ answer.** The C struct beside it has the same field names and points into it for strings and numbers. Each struct has one
  function that fills it.
- **Two files:** `src/c_api.cpp`, and `headers/c_api.cpp` for the reader. Each function calls one public C++ function. An `if` about a target, a compiler or
  a kind of type is a mistake there.
- **Enumerations** have the C++ values, each held by a `static_assert`.
- **Header and library belong together.** Until 1.0 a host is compiled with the header of its library, and no struct promises to stay. `LR_TARGET_INIT` has
  `LR_VERSION` of the header, and `lr_open` refuses another number than its own with the reason. So bindings written by hand get an error, and never wrong
  places.

**Checked** by moving `headers/client.cpp`, the largest host there is, to this API alone: then every library of `headers/real.py` that has a client runs
through it and has to print the same. A small check compares the names in the C++ headers with `linkrule.h` and fails for one that is missing without a
reason. The header is compiled as C11 and C++11 with cl, GCC and Clang.

## Example
Every function that the library has a symbol for, and the register of its first argument. Written for this page, not compiled:

```c
lr_target target = LR_TARGET_INIT;
lr_session* session;
if (lr_parse_target("x86_64-linux-gnu", &target) != LR_OK) return puts(lr_message(NULL)), 1;
target.compiler = LR_GCC;
target.compiler_major = 13;
if (lr_open(&target, &session) != LR_OK) return puts(lr_message(NULL)), 1;

const char* names[] = {"shop.hpp"};
lr_header_request request = LR_HEADER_REQUEST_INIT; // read for the session's target
request.headers = names;
request.header_count = 1;
const lr_headers* headers;
if (lr_read_headers(session, &request, "shop.model", &headers) != LR_OK) return puts(lr_message(session)), lr_close(session), 1;

for (size_t i = 0; i < headers->declaration_count; ++i) {
    const lr_declaration* d = &headers->declarations[i];
    const char* symbol;
    const lr_call_plan* plan;
    if (d->kind != LR_DECLARATION_FUNCTION || d->symbol != LR_IN_LIBRARY) continue;
    if (d->status != LR_OK) printf("%s: %s\n", d->name, d->message);
    else if (lr_function_symbol(session, d->function, LR_COMPLETE, &symbol) != LR_OK ||
             lr_function_call_plan(session, d->function, LR_COMPLETE, NULL, 0, &plan) != LR_OK) printf("%s: %s\n", d->name, lr_message(session));
    else if (plan->arg_count && plan->args[0].part_count && plan->args[0].parts[0].place == LR_IN_REGISTER)
        printf("%s: register %u\n", symbol, plan->args[0].parts[0].reg);
    else printf("%s\n", symbol);
}
lr_close(session); // and all of the above with it
```

## To decide
1. **Structs or getters?** Proposed: structs that the host reads. Getters would need a function for every field, to write, to bind and to call; the
   version makes structs safe enough.
2. **`type_name()` in the C++ API?** Proposed: yes, first, as a commit of its own.
3. **Order:** then the calls shown above with `client.cpp` on them, then the remaining questions. Each step passes alone.
