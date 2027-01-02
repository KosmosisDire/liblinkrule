# Bindings ahead of time

For the author of a language. Your package tool reads a C++ library's headers once, with Clang on board. Your compiler or VM then uses the library on
computers that have neither the headers nor a C++ compiler, and is itself built without Clang: `linkrule::linkrule` or `linkrule::c` is enough.

## What to make, for each target
A target is the system and who compiled the library: compiler, its version, C++ standard, flags. Another one is another model.

One command makes all of it. It is built and installed with the headers module (`LINKRULE_HEADERS`), and needs the library's headers, its compiler and what was built:
```
linkrule-bind --out out/re2 --header re2/re2.h --library lib/re2.lib --library lib/absl_strings.lib -- cl /MD /EHsc /std:c++17 /I include
```
Behind `--` stands the compiler as a program that uses the library calls it. `linkrule-bind --help` has the other words. In the folder are then:

| File | What it is |
|---|---|
| `wrappers.model` | the **model**: what the headers declare |
| `wrappers.dll`, `libwrappers.so`, `libwrappers.dylib` | for a language that loads at run time: all wrappers, and everything of a static library that can be asked for by its symbol. The library goes on with its own inline functions, not with the wrappers'. Its table `lr_addresses` also has the C++ run time's names that a client needs, `operator new` and what type info begins with. |
| `wrappers-static.lib`, `libwrappers-static.a` | the wrappers alone, for a compiler that links. A linker takes only the functions that the program uses |
| `list.txt` | every declaration of the library, how it is reached, and if it is not, why |
| `work/` | what makes the next run quick. Not to be shipped |

**Ship** the model, one of the two files with wrappers, and the library.

It ends with an error if the headers have errors, if a header is not one of the library's own, if a flag would change the library's interface in a way that the reader cannot be told, or if something fails twice that says nothing of a single function: no memory, a full disk, a compiler that was ended.
Then none of these files is there, also none of an earlier run.
Called again with nothing changed it does nothing.

### Who derives a class at run time
The type info of a class of the client's own begins with the address of a table in the C++ run time (`_ZTVN10__cxxabiv120__si_class_type_infoE`). Take it from `lr_addresses` of `libwrappers.so`, never by `dlsym()`. A process can have two
C++ libraries, as when a program built with GNU's loads wrappers built with LLVM's. The wrappers then use whichever the loader gave them, which is the program's own, loaded first, and not the one that they were linked with. `dlsym()` on
them finds the other, and the next `dynamic_cast` in the library crashes, as in JUCE. Only an address that the `.so` itself holds is the right one.

With MinGW and without `-static`, these names are in `libstdc++-6.dll` and not in `wrappers.dll`: load that as well.

### What gets a wrapper
What has no symbol in the library (templates, inline functions, and what a header defines [for each file](wrappers.md#what-each-file-has-for-itself)), and what can throw, as no exception may pass a frame of the language. Besides the library's own declarations also:
- `thread_local` variables, whose symbol is no address: the wrapper returns that of the calling thread;
- constructors and destructors that nobody wrote, where C++ makes some that do something;
- constructors and destructors for a part, of classes with virtual functions: a class of the language that derives from one calls these;
- classes from elsewhere that the library's functions and variables name (`std::string`, `std::vector<int>*`), with their members: who calls the function has to make one.

The wrappers are compiled for size, unless a flag behind `--` says something of optimization.

The library's compiler is the judge. What it refuses in a file of its own, with a complaint at a place in the code or twice with an error of the compiler's own, is left out with its message from there, and so is what the linker finds nowhere.

A library with C headers (`--c`) can be written in C++: if a static one has or needs names of C++, its compiler's C++ library is linked, too, and with it the one for mathematics, as `g++` does. It is LLVM's if the names in the library are (`std::__1`).

### `list.txt`
Columns with a tab between them, and their names in the first line:

| Column | |
|---|---|
| `declaration` | its place among the declarations of the model |
| `kind` | `function`, `variable`, `class`, `enumeration`, `typedef`, `template`; with more words for what is listed besides: `unwritten constructor`, `destructor for a part`, `function from elsewhere` |
| `how` | `symbol`, `wrapper`, `table` (pure virtual: through the virtual table), `value` (a constant that the model has), `answered` (classes and types), `template` (not made with any types) |
| | not reached: `private` (or protected: a `symbol` is then there for classes of the language that derive; or deleted, which its reason says), `incomplete`, `declined` (this library has no answer), `does not compile`, `not in the library`, `does not link` |
| `symbol`, `wrapper` | the names for a linker. What has a wrapper besides a symbol or a place in the table can be called either way; only the wrapper catches exceptions |
| `name`, `at`, `why` | the C++ name, file and line, and the reason if it is not reached |

### What stays your choice
- **Which templates with which types.** What a signature or a class of the library names (`std::vector<Shop>`), by value, behind pointers and references or in the type of a function that is called back, comes by itself. What no header mentions has to be said: `--code "template class Array<MyType>;"`. A class that stays `incomplete`, or cannot be made, has the reason in `why`.
- **`--link`**: what the library needs of the system, as for any program that links with it.
- **`--own`**, if other headers than the library's stand in the folders of `-I`, or the library's own do not, as in `/usr/include`. Each has to be a part of the path of a file that was read.
- **`--unit`**, for several libraries in one program: two with the same unit have some names twice.
- **`--harmless FLAG`** for a flag that the command does not know and that you do.

`write_wrappers()` offers more to a host that calls it, which this command does not: a `ResultLayout` and a `way` of your own. Then the steps are `read_headers()`, `save_model()`, and the wrappers compiled by you.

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
For a wrapped function ask `lr_write_wrappers()` again, with the same `unit` (`lr`, if you gave `linkrule-bind` none), and forget the text: the answer has the wrapper's symbol, how to call it and where its result is. It can be asked for one function at a time,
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
