# C API: a proposal

For hosts that are not written in C++: `include/linkrule/linkrule.h`, plain C11, as a static or a shared library. Nothing of this exists yet.
It is one thin layer over the public C++ headers. It asks their functions and shows their answers, and decides nothing.

## What a host calls
From what `headers/client.cpp`, `headers/real.cpp` and the README's example do, in their order:

```c
// 1. Who built the library, and what its headers declare
lr_status lr_open(const lr_target* target, lr_session** out);      // make_abi(), a Context and a Session in one
void      lr_close(lr_session*);
lr_status lr_parse_target(const char* name, lr_target* out);       // arch, os and env; the host sets compiler, version and standard
lr_status lr_read_headers(lr_session*, const lr_header_request*, const char* saved, const lr_headers** out);

// 2. The declarations: views of what the model holds
const lr_type_view*     lr_type(const lr_type_id*);                // kind, element, count, record...
const lr_function_view* lr_function(const lr_function_id*);        // name, kind, type, scope, is_virtual...
const lr_record_view*   lr_record(const lr_record_id*);            // fields, bases, methods
// the same for a variable, an enumeration, a scope and a function's type
lr_status lr_scalar_type(lr_session*, lr_type_kind, lr_qual_type* out);  // and pointer, reference, array, function: for variadic
                                                                         // arguments, and callbacks with a type of the host's own
// 3. The questions, one function for each public one
lr_status lr_function_symbol(lr_session*, const lr_function_id*, lr_structor_variant, const char** out);
lr_status lr_function_call_plan(lr_session*, const lr_function_id*, lr_structor_variant, const lr_qual_type* variadic, size_t count,
                                const lr_call_plan** out);
lr_status lr_llvm_call(lr_session*, const lr_function_type_id*, const lr_call_plan*, const lr_llvm_call_view** out);
lr_status lr_record_layout(lr_session*, const lr_record_id*, const lr_record_layout_view** out);

// 4. What needs a C++ compiler
lr_status lr_write_wrappers(lr_session*, const lr_wrapper_request*, const lr_wrappers** out);
```

| C++ | C |
|---|---|
| `layout_of`, `record_layout`, `record_traits` | one each |
| `call_plan` (two), `llvm_call` | `lr_function_call_plan`, `lr_type_call_plan`, `lr_llvm_call` |
| `symbol_name` (six) | `lr_function_symbol`, `lr_variable_symbol`, and `lr_special_symbol` for what an answer names itself: tables, their entries, type info, pointers to members |
| `virtual_tables`, `virtual_call` | one each |
| `structor_call`, `array_cookie`, `allocation` | one each |
| `member_pointer_layout`, `_use`, `_to` (two), `_conversion` | one each |
| `type_info_of` | one |
| `how_seen`, `confirmed`, `question_name`, `target_name` | one each |
| `read_headers`, `write_wrappers` | one each |

About 45 functions, half of them questions. `lr_read_headers` is always there: in a library built without Clang it answers `LR_UNSUPPORTED`.

**Left out at first:** describing classes and functions by hand. Every host we have seen reads headers. It can come later as setters, without changing
anything above. The facts of a target (`AbiFacts`) stay inside for good: they change with every release.

## Who owns memory
- The session owns everything it gives out: declarations, views, answers, strings. The host frees nothing but the session.
- What is given out is `const` and stays where it is until `lr_close()`. `lr_forget(session)` frees the answers before that, for a host that asks
  for a whole library; what was read from headers stays.
- What the host gives in is copied before the call returns.
- Lists are an address and a count, strings end with a zero and have their length beside them where they can contain one.
- One thread at a time for each session, as in C++. Two sessions have nothing in common.

## How errors come back
Every function that can fail returns an `lr_status`, and writes `*out` only with `LR_OK`:

`LR_OK`, `LR_UNSUPPORTED`, `LR_UNVERIFIED`, `LR_INVALID_INPUT` (the three of `Errc`), `LR_NO_MEMORY`, `LR_INTERNAL`.

`lr_message(session)` is the reason of the last one that failed, until the next call. Before there is a session, `lr_open_message()` has it, for each
thread. A declaration or a wrapper that has no answer alone carries its own status and message, so one of them never stops the others. No exception
leaves the library: one place catches them all and makes the last two statuses of them.

## How it stays thin
- **Handles are the C++ objects.** `lr_function_id*` is a `const linkrule::Function*`, cast and never copied. So the same class is the same address in
  every answer, and can be compared.
- **Answers keep the C++ value.** The session holds the `RecordLayout` or `CallPlan` itself. The C struct beside it has the same field names, and its
  lists and strings point into that value where the elements are numbers or text. Lists of structs are filled by one function for each struct.
- **One file for each side:** `src/c_api.cpp` for the core, `headers/c_api.cpp` for the reader. A function there calls one public C++ function.
  An `if` about a target, a compiler or a type in them is a mistake, and review treats it as one.
- **Enumerations** have the C++ values, held by a `static_assert` for each.
- **It can grow.** The library makes all outputs, so new fields go at the end of a struct and old hosts do not notice. Inputs begin with their own
  size, which their `..._INIT` macro sets.

**How it is checked.** `headers/client.cpp` is moved to this API alone. It is the largest host there is (today it also uses `src/records.hpp`, which then goes), and then every real library in
`headers/real.py` runs through it: what it prints must stay the same. A small check compares the names of functions, fields and enumerators in the C++
headers with those in `linkrule.h`, and fails for one that is missing without being on a short list. The header is also compiled as C11 and C++11
with cl, GCC and Clang, all warnings on.

## Example
Every function that the library has a symbol for, and the register of its first argument. Written for this page, not compiled:

```c
#include <stdio.h>
#include "linkrule/linkrule.h"

int main(void) {
    lr_target target = LR_TARGET_INIT;
    lr_parse_target("x86_64-linux-gnu", &target);
    target.compiler = LR_GCC;
    target.compiler_major = 13;

    lr_session* session;
    if (lr_open(&target, &session) != LR_OK) return puts(lr_open_message()), 1;

    const char* names[] = {"shop.hpp"};
    lr_header_request request = LR_HEADER_REQUEST_INIT;
    request.headers = names;
    request.header_count = 1;
    const lr_headers* headers;
    if (lr_read_headers(session, &request, "shop.model", &headers) != LR_OK) return puts(lr_message(session)), lr_close(session), 1;

    for (size_t i = 0; i < headers->declaration_count; ++i) {
        const lr_declaration* d = &headers->declarations[i];
        if (d->kind != LR_DECLARATION_FUNCTION || d->symbol != LR_IN_LIBRARY) continue;
        const char* symbol;
        const lr_call_plan* plan;
        if (d->status != LR_OK) printf("%s: %s\n", d->name, d->message);
        else if (lr_function_symbol(session, d->function, LR_COMPLETE, &symbol) != LR_OK ||
                 lr_function_call_plan(session, d->function, LR_COMPLETE, NULL, 0, &plan) != LR_OK)
            printf("%s: %s\n", d->name, lr_message(session));
        else if (plan->arg_count && plan->args[0].part_count && plan->args[0].parts[0].place == LR_IN_REGISTER)
            printf("%s: register %u\n", symbol, plan->args[0].parts[0].reg);
        else
            printf("%s\n", symbol);
    }
    lr_close(session); // and everything above with it
    return 0;
}
```

## To decide
1. **Structs or getters?** Proposed: structs that the host reads directly. Getters would hide the layout, but there are about 200 fields, and each
   would be a function to write, to bind and to call. The rules above for growing make structs safe enough.
2. **Classes by hand later?** Proposed: yes, when a host without headers asks.
3. **Order:** first steps 1 to 4 above with `client.cpp` on them, then the remaining questions. Each is a commit that passes alone.
