# Bindings ahead of time

For the author of a language. Your package tool reads a C++ library's headers once, with Clang on board. Your compiler or VM then uses the library on
computers that have neither the headers nor a C++ compiler, and is itself built without Clang: `linkrule::linkrule` or `linkrule::c` is enough.

## What to make, for each target
A target is the system and who compiled the library: compiler, its version, C++ standard, flags. Another one is another model.

1. Read the headers: `read_headers()` or `lr_read_headers()`.
2. Write the **model**: `save_model()` or `lr_save_model()` gives bytes, for a file or for your own package format.
3. Write the wrappers with `write_wrappers()` for what has no symbol in the library or can throw, and compile the text with the library's compiler and flags.
   See [Wrappers](wrappers.md).

**Ship** the model, the compiled wrappers and the library. Nothing has to be written down about the wrappers but which functions you wrapped, if you do not decide that by a rule, and what you gave
`write_wrappers()` beside them: `unit`, and a `ResultLayout` or `way` of your own.

## What to open
```c
lr_target target;
lr_session* session;
const lr_headers* headers;
if (lr_model_target(bytes, size, &target) != LR_OK) return fail(lr_message(NULL)); /* who built the library */
if (lr_open(&target, &session) != LR_OK) return fail(lr_message(NULL));
if (lr_open_model(session, bytes, size, &headers) != LR_OK) return fail(lr_message(session));
```
In C++ `model_target()`, `make_abi()` and `open_model()`. From here on everything is as after `lr_read_headers()`: symbols, layouts, call plans, LLVM views, virtual tables, classes of your own, type info.
For a wrapped function ask `lr_write_wrappers()` again, with the same `unit`, and forget the text: the answer has the wrapper's symbol, how to call it and where its result is. It can be asked for one function at a time,
when that is first needed: no wrapper depends on the others.

`headers/vm.cpp` is such a program. It knows a library by its model alone, and runs the scenarios of every [real library](verification.md#real-libraries).

## When to make it anew
- The library, its compiler, a compiler flag or a define has changed. **Nothing tells you:** the model knows neither the headers nor the library. (The file that `read_headers()` itself can keep does look at the headers each time.
  It is a cache for the computer that it was made on, and another file than this.)
- liblinkrule has another version of the format: `LR_UNSUPPORTED`, with both numbers in the message. That is when the fields of the model change, or what a wrapper expects of its caller. Releases that change neither open older models.
- A newer liblinkrule reads something that an older one declined. What had a reason instead of an answer keeps it in the model.

## What is refused
- A model for another target than the session's. All of `Target` counts but `accept_unverified`, which stays a decision of the program that asks.
- Types that are nested very deep, by `save_model()` already: names of types more than 100, classes in or below each other more than 200. Of Qt, JUCE, Skia, LLVM, SFML and the other libraries here
  the deepest has 33 and 55. Everything that passes can be asked about on a stack of 512 KB, also in a build without optimization.
- Long texts that are in a model again and again, by `save_model()` already: all texts together may be 50 times as long as the model, as each is in the file once and in memory every time. Real models have up to 4 times.
- A model made by hand in which something is missing, by `save_model()`: a field or a function without a type, for example.
- Bytes that are cut or damaged: the head has the length and a checksum. Whatever the bytes are, opening them does not crash, read outside of them or go on without end.

The checksum is against accidents. Somebody who means it can write a model that opens and says what is not so, or one whose answers take very long, just as they can write a library that does harm: take both from where you would take a program.
The names of files in `Declaration::file`, in macros and in messages are those of the computer that read the headers.

## Why there are three functions
- **Bytes, no file names:** a package is often one file with all in it, every language can read a file, and a name would need a rule for what is not ASCII on Windows.
- **The target is asked for apart**, since a session has to be there before anything can be opened in it, and a host would otherwise have to keep those ten fields beside the model.
- **Writing is a function of its own** and no option of reading: what the cache keeps is good for one computer, this for all.
