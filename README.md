# liblinkrule

The rules for linking with C and C++ code, as a library: sizes and layouts, symbol names, where each argument and
return value travels, vtables, and object lifetime. It is for compilers and runtimes that want to call C and C++, or be
called by them. It answers questions; it never makes a call or reads a binary itself.

- C++11, no dependencies.
- You describe declarations and a target (processor, system, compiler, version, C++ standard). You get the answer, or
  the reason there is none. It never guesses.
- For templates, inline functions and exceptions it writes C++ functions that anybody can call as C: see [Wrappers](docs/wrappers.md).
- Every rule is checked against the real compilers: see [How it is checked](docs/verification.md).

## What it is sure of
By default you only get answers of a kind that a real compiler confirmed for exactly your target: processor, system, compiler,
version and C++ standard. Anything else is `Errc::Unverified`, and the message names the nearest that was seen. To get the answer
anyway, for a compiler newer than this library for example, set `Target::accept_unverified`: then it is your risk. What is known
to be wrong stays declined. `how_seen(target, question)` tells whether programs ran or were only compiled, and `confirmed()` has
the whole table.

**Status: early.** Layouts, calls, symbol names, virtual tables and type info work; the interface may still change. [PLAN.md](PLAN.md) has the order of work.

## Ask

    #include "linkrule/abi.hpp"
    using namespace linkrule;

    Context c;                                   // struct Shape { virtual void draw(); int id; };
    Record* shape = c.new_record();
    shape->name = "Shape";
    shape->complete = true;
    FunctionType draws;
    draws.result = c.scalar(TypeKind::Void);
    Function* draw = c.new_function();
    draw->name = "draw";
    draw->kind = FunctionKind::Method;
    draw->scope = c.scope_of(shape);
    draw->type = c.function(draws)->function;
    draw->is_virtual = true;
    shape->methods.push_back(draw);
    Field id;
    id.name = "id";
    id.type = c.scalar(TypeKind::Int);
    shape->fields.push_back(id);

    Target target = *parse_target("x86_64-linux-gnu");
    target.compiler = Compiler::Gcc;
    target.compiler_major = 13;

    const Session session(*make_abi(target));    // keep it as long as the classes: it remembers what it worked out
    record_layout(session, *shape)->size;        // 16
    *symbol_name(session, *draw, StructorVariant::Complete);   // _ZN5Shape4drawEv
    virtual_call(session, *shape, draw)->slot;   // 0
    call_plan(session, *draw, StructorVariant::Complete, {});  // where `this` travels

Every answer is a `Result`: check it before you use it, `error().message` says why there is none. A class may not change once a
`Session` was asked about it, and one thread at a time may ask. For a single question, pass the `Abi` itself.

## Build

    cmake -S . -B build -G Ninja
    cmake --build build
    python verify/run.py              # check the rules against every compiler on this machine
    python verify/run.py --self-test  # break rules on purpose: every check must notice
