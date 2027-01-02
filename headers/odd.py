"""Small headers for check.py. ODD: what the reader or its comparison once got wrong, kept so that it stays right. SMALL: a header with
something of everything, in which the mistakes made on purpose are looked for."""
import collections
import pathlib

MICROSOFT, GNU, CLANG = "microsoft", "gnu", "llvm"  # places of check.py
BOTH = (MICROSOFT, GNU)
EVERY = (MICROSOFT, GNU, CLANG)

# places: where it is read, each by the compiler of that place. reasons: what has to be declined at a place, or on a Mac if "apple" is there; anything else has to be right.
# With a header of the standard library in it, check.py's DECLINED may be as well. flags: for the reader alone. refused: the whole request is, for this reason, or it is among its errors.
# target, version: others than those of the place, more: words for linkrule-headers-check; with any of them only Clang is asked.
# called: functions in the code of which the core has to say how they are called. needs: a processor or a compiler; only read where the place has it.
Odd = collections.namedtuple("Odd", "name places code std reasons flags refused target more version called needs values", defaults=(17, {}, (), None, None, (), None, (), None, None))


def reasons_for(odd, place, wanted, version):
    """The reasons that this row has to name: of `reasons` those for (GNU, 13) if it is read as for a GCC before 13, else for the place by its whole name, else for GNU."""
    before = [key for key in odd.reasons if isinstance(key, tuple) and key[0] == wanted and int(version.split(".")[0]) < key[1]]
    return odd.reasons[min(before, key=lambda key: key[1])] if before else odd.reasons.get(place, odd.reasons.get(wanted, ()))


UNLIKE = "a function template with an argument that does not show its parameter"
ITS_NAME = "its type depends on how the compiler writes __PRETTY_FUNCTION__ or __FUNCSIG__, and Clang writes another text than cl and GCC"
# As Qt has it: a name as long as the compiler's text. GCC's is longer than Clang's, which then finds a mistake in `late`; a mere message changes nothing.
NAMES = ("#ifdef _MSC_VER\n#define ME __FUNCSIG__\n#else\n#define ME __PRETTY_FUNCTION__\n#endif\nstruct S; template <int N> struct Name { char c[N]; }; void say(const char*);\n"
         "template <class T> constexpr auto name() { constexpr int n = sizeof(ME); return Name<n>(); } template <class T> struct Holds { static const decltype(name<T>()) own; int i; };\n"
         "inline auto first = name<S>(); inline auto second() { return name<S>(); } Holds<S> holds(); inline auto message() { say(ME); return Name<7>(); }\n"
         "#if defined(__GNUC__) && !defined(__clang__)\ntemplate <class T> constexpr auto late() { constexpr char c = ME[25]; return Name<(c > 0) + 1>(); } inline auto third() { return late<S>(); }\n#endif\n")
KEPT = "a class of a template with an aligned typedef as an argument, whose alignment cl keeps"
# A struct, a field, an enumeration and functions with it, and what has nothing to do with it. Nothing is lost inside of a body or on an enumerator.
NEW = ("struct NEW S { int i; }; struct H { S s; }; struct G { NEW int i; int j; }; enum NEW E { one }; NEW void f(); NEW extern int v; void takes(S); struct Fine { int i; }; struct Holds { Fine f; }; "
       "inline int body() { NEW int i = 1; return i; } template <class T> struct Never { NEW T t; };")
# The name of a section, which has two parts on a Mac.
SECTION = "#ifdef __APPLE__\n#define PLACE \"__DATA,x\"\n#else\n#define PLACE \"x\"\n#endif\n"
HARMLESS = SECTION + " ".join(
    [f"__attribute__(({a})) int* f{i}(unsigned long);" for i, a in enumerate("""pure const noinline always_inline flatten cold hot leaf nothrow malloc returns_nonnull warn_unused_result deprecated unused used
        no_instrument_function no_split_stack returns_twice noreturn weak constructor destructor retain noduplicate convergent minsize optnone disable_tail_calls not_tail_called nomerge nodebug
        no_stack_protector no_sanitize("address") assume_aligned(16) alloc_size(1) alloc_align(1) section(PLACE) visibility("hidden") visibility("default") no_profile_instrument_function
        force_align_arg_pointer patchable_function_entry(2) zero_call_used_regs("used") function_return("keep") exclude_from_explicit_instantiation no_thread_safety_analysis nouwtable
        xray_always_instrument speculative_load_hardening cfi_canonical_jump_table enforce_tcb("t")""".split())]
    + ["inline __attribute__((gnu_inline, artificial)) int* g(unsigned long) { return nullptr; }"]
    + [f"struct __attribute__(({a})) R{i} {{ char c; int i; virtual ~R{i}(); }}; struct H{i} : R{i} {{ char d; }}; R{i} r{i}(R{i}, H{i}*);" for i, a in enumerate("""deprecated unused may_alias visibility("hidden")
        visibility("default") type_visibility("default") lockable scoped_lockable consumable(unknown) warn_unused lto_visibility_public capability("mutex") standalone_debug coro_return_type
        coro_only_destroy_when_complete swift_name("S")""".split())]
    + [f"extern __attribute__(({a})) int v{i};" for i, a in enumerate('unused weak section(PLACE) visibility("hidden") nocommon deprecated no_destroy always_destroy selectany nodebug guarded_var'.split())]
    + ['extern thread_local __attribute__((tls_model("initial-exec"))) int tls;']
    + [f"enum __attribute__(({a})) E{i} {{ one{i} }}; void e{i}(E{i});" for i, a in enumerate('deprecated flag_enum enum_extensibility(open) unused visibility("hidden") type_visibility("default")'.split())])
ASSIGNS = "a virtual assignment operator that is overridden by one that nobody wrote"
# Fields with every kind of typedef that has an alignment.
def aligned(typedef, own, kinds):
    names = [(f"T{i}", base, n) for i, (base, n) in enumerate(kinds)]
    return ("struct C { int a; }; " + " ".join(typedef.format(base=base, n=n, name=name) for name, base, n in names) + " typedef T0 Arr[2]; "
            + " ".join(f"struct S{name} {{ char c; {name} x; }}; struct Sa{name} {{ char c; {own.format(16)} {name} x; }}; union Su{name} {{ char c; {name} x; }};" for name, _, _ in names)
            + " struct Sarr { char c; Arr x; const T0 y; volatile T1 z; };")


ALIGNED = {MICROSOFT: aligned("typedef __declspec(align({n})) {base} {name};", "__declspec(align({}))", [("int", 4), ("int", 8), ("int", 32), ("int", 2), ("double", 4), ("C", 4), ("C", 16), ("C", 2), ("int*", 8)]),
           GNU: aligned("typedef {base} {name} __attribute__((aligned({n})));", "__attribute__((aligned({})))", [("int", 4), ("int", 8), ("int", 32), ("C", 4), ("C", 16), ("int*", 8)])}
MATH_VECTOR = ("#define __vpcs __attribute__((__aarch64_vector_pcs__))\ntypedef __Float32x4_t __f32x4_t; typedef __Float64x2_t __f64x2_t; typedef __SVFloat32_t __sv_f32_t; typedef __SVBool_t __sv_bool_t;\n"
               "#ifdef __cplusplus\nextern \"C\" {\n#endif\n__vpcs __f32x4_t _ZGVnN4v_cosf(__f32x4_t); __vpcs __f64x2_t _ZGVnN2v_cos(__f64x2_t); __sv_f32_t _ZGVsMxv_cosf(__sv_f32_t, __sv_bool_t);\n"
               "#ifdef __cplusplus\n}\n#endif\n")
ARM64_VECTORS = ("__Int8x8_t __Int8x16_t __Int16x4_t __Int16x8_t __Int32x2_t __Int32x4_t __Int64x1_t __Int64x2_t __Uint8x8_t __Uint8x16_t __Uint16x4_t __Uint16x8_t __Uint32x2_t __Uint32x4_t "
                 "__Uint64x1_t __Uint64x2_t __Poly8x8_t __Poly8x16_t __Poly16x4_t __Poly16x8_t __Poly64x1_t __Poly64x2_t __Float16x4_t __Float16x8_t __Float32x2_t __Float32x4_t __Float64x1_t "
                 "__Float64x2_t __Bfloat16x4_t __Bfloat16x8_t").split()
TABLE_ORDER = (pathlib.Path(__file__).parent / "table_order.hpp").read_text(encoding="utf-8")
ORDER = "virtual void g(); virtual void f(int); virtual void h(); };"
ODD = [
    # LLVM's own headers ask so whether a class converts. Clang crashed, as it declares something for it when the file is over.
    Odd("made late, an object through ...", BOTH, "struct Odd { Odd(const Odd&); ~Odd(); int i; }; template <class T> struct Asks { static char any(...); static T& one(); typedef decltype(any(one())) Answer; Answer a; }; int asks(Asks<Odd>*); int all(Asks<Odd>);"),
    # cl says 199711 without /Zc:__cplusplus (yaml-cpp asks, for what takes a string_view).
    Odd("fields by __cplusplus", BOTH, "struct S { int a;\n#if __cplusplus >= 201103L\nlong long b;\n#endif\n}; S f(S);"),
    # Microsoft puts a virtual function where the class first declares anything of its name.
    Odd("order, a template first", BOTH, "struct S { template <class T> void f(T); " + ORDER),
    Odd("order, a static template first", BOTH, "struct S { template <class T> static void f(T); " + ORDER),
    Odd("order, a template first in a template", BOTH, "template <class U> struct S { template <class T> void f(T); " + ORDER + " void use(S<int>); template struct S<int>;"),
    Odd("order, using first", BOTH, "struct B { void f(); }; struct S : B { using B::f; " + ORDER),
    Odd("order, using a virtual one first", BOTH, "struct B { virtual void f(); }; struct S : B { using B::f; " + ORDER),
    Odd("order, a nested class first", BOTH, "struct S { struct f {}; " + ORDER),
    Odd("order, a nested class only declared first", BOTH, "struct S { struct f; " + ORDER),
    Odd("order, a nested enumeration first", BOTH, "struct S { enum class f { one }; " + ORDER),
    Odd("order, a template that is an operator first", BOTH, "struct S { template <class T> void operator+(T); virtual void g(); virtual void operator+(int); };"),
    Odd("order, a function that is not virtual first", BOTH, "struct S { void f(); " + ORDER),
    Odd("order, friends do not count", BOTH, "void f(int); struct S { friend void f(int); template <class T> friend void h(T); friend struct g; " + ORDER),
    Odd("order, a class that is only mentioned does not count", BOTH, "struct S { struct f *p; " + ORDER),
    Odd("order, a template to convert does not count", BOTH, "struct S { template <class T> operator T(); virtual void g(); virtual operator int(); virtual void h(); };"),
    Odd("order, a template to convert to a fixed type", BOTH, "struct S { template <class T> operator int(); virtual void g(); virtual operator int(); virtual void h(); };"),
    Odd("order, a template whose place changes nothing", BOTH, "struct S { virtual void f(int); template <class T> void f(T); virtual void g(); template <class T> void h(T); virtual void h(); };"),
    Odd("order, every class of table_order.hpp", BOTH, TABLE_ORDER, reasons=dict.fromkeys(EVERY, (ASSIGNS,))),
    Odd("order, every class of table_order.hpp in C++20", BOTH, TABLE_ORDER, 20, dict.fromkeys(EVERY, (ASSIGNS,))),
    Odd("a virtual <=> brings ==", BOTH, "#include <compare>\nstruct C { int a; virtual std::strong_ordering operator<=>(const C&) const = default; virtual void z(); };", 20),
    Odd("a virtual <=> beside another ==", BOTH, "#include <compare>\nstruct C { int a; bool operator==(int) const; virtual std::strong_ordering operator<=>(const C&) const = default; virtual void z(); };", 20),
    Odd("a virtual <=> beside a friend ==", BOTH, "#include <compare>\nstruct C { int a; friend bool operator==(const C&, const C&); virtual std::strong_ordering operator<=>(const C&) const = default; virtual void z(); };", 20),
    Odd("implicit functions that override", BOTH, "struct B { virtual ~B(); virtual B& operator=(const B&); }; struct D : B { virtual void z(); }; struct A { virtual A& operator=(const D&); }; struct E : D, A { virtual void y(); };"),

    # Qt's qRound on arm64: GCC works the value out, Clang does not.
    Odd("constexpr by a builtin that only GCC works out", GNU, "constexpr int rounded(double d) { return int(__builtin_round(d)); }\nstruct R { int n; }; R around(double);", called=("around",), needs="gcc"),

    Odd("types as long as a function's own name", EVERY, NAMES, called=("holds", "message"), reasons={MICROSOFT: (ITS_NAME,), GNU: (ITS_NAME, "Clang found a mistake in it")}),

    Odd("pure and deleted destructors in tables", BOTH, "struct A { virtual ~A() = 0; virtual void f() = 0; }; struct B { virtual ~B() = delete; virtual void g() = delete; }; struct C : A { ~C(); void f(); };"),

    # libc++'s has an array without elements inside, and the core once declined it for that.
    Odd("std::string by value", EVERY, "#include <string>\nstd::string given(std::string); void taken(int, std::string);", called=("given", "taken")),

    # Every way to take an object of the class, also as a field, a base and through a private one.
    Odd("copies, not const", EVERY, "struct X { X(); X(X&); X& operator=(X&); }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, not const but defaulted", EVERY, "struct X { X(); X(X&) = default; X& operator=(X&) = default; int i; }; struct HX { X x; }; struct DX : X {}; void f(X); void g(HX);"),
    Odd("copies, both", EVERY, "struct X { X(); X(X&); X(const X&); X& operator=(X&) = delete; X& operator=(const X&) = default; }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, volatile", EVERY, "struct X { X(); X(const volatile X&) = delete; X& operator=(const volatile X&) = delete; int i; }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, a constant that is moved", EVERY, "struct X { X(); X(const X&&); X& operator=(const X&&); int i; }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, assigned by value", EVERY, "struct X { X(); X(const X&); X& operator=(X); }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, a template that takes all", EVERY, "struct X { X(); template <class U> X(U&&); template <class U> X& operator=(U&&); }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, a deleted template", EVERY, "struct X { X(); template <class U> X(U&&) = delete; template <class U> X& operator=(U&&) = delete; int i; }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, only deleted constructors", EVERY, "struct X { X(); X(int) = delete; X(const char*) = delete; int i; }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, explicit ones", EVERY, "struct X { X(); explicit X(const X&) = default; explicit X(int); X& operator=(const X&) = default; int i; }; struct HX { X x; }; struct DX : X {};"),
    Odd("copies, only for some templates", EVERY, "#include <type_traits>\nstruct X { X(); template <class U, class = typename std::enable_if<!std::is_const<typename std::remove_reference<U>::type>::value>::type> X& operator=(U&&); const int &r; }; struct H { X x; };"),
    Odd("copies, behind the parameters", EVERY, "struct X { X& operator=(const X&) & = default; X& operator=(const X&) && = default; int i; }; struct H { X x; }; struct Y { Y& operator=(const Y&) & = default; int i; }; struct HY { Y y; };", reasons=dict.fromkeys(EVERY, ("an assignment that only temporaries have",))),
    # Listed as a plain deleted one, it would compete for objects that it never takes.
    Odd("copies, deleted for temporaries", EVERY, "struct X { X& operator=(const X&) & = default; X& operator=(const X&) && = delete; int i; }; struct H { X x; };", reasons=dict.fromkeys(EVERY, ("an assignment that only temporaries have",))),
    Odd("copies, an assignment that is const", EVERY, "struct X { const X& operator=(const X&) const; int i; }; struct H { X x; }; struct F { const X x; }; struct Y { const Y& operator=(const Y&) const = delete; int i; };", reasons=dict.fromkeys(EVERY, ("a const or volatile field of a class with an assignment that is itself const or volatile",))),
    Odd("copies, assignments for both, as std::pair has them", EVERY, "struct X { X(const X&) = default; X& operator=(const X&); X& operator=(X&&); const X& operator=(const X&) const; const X& operator=(X&&) const; int i; }; struct H { X x; };"),
    Odd("copies, a const assignment with code beside one without", EVERY, "struct X { X& operator=(const X&) = default; const X& operator=(const X&) const; int i; }; struct H { X x; };", reasons=dict.fromkeys(EVERY, ("an assignment that is itself const or volatile and has code, beside others without",))),
    Odd("copies, a const assignment beside another", EVERY, "struct X { X& operator=(const X&); const X& operator=(X&&) const; int i; }; struct M { const M& operator=(M&&) const; int i; };", reasons=dict.fromkeys(EVERY, ("an assignment that is itself const or volatile beside others that are not",))),
    Odd("copies that are explicit", EVERY, "struct V { explicit V(const V&) = default; explicit V(V&&); V& operator=(V); int i; }; struct H { V v; }; struct O { explicit O(O&); O(const O&); O& operator=(O); int i; }; struct P { O o; }; struct T { template <class U> explicit T(U&&); T& operator=(T); int i; }; struct Q { T t; };"),
    Odd("copies that explicit(false) leaves alone", EVERY, "struct V { explicit(false) V(const V&); explicit(sizeof(int) == 4) V(V&&); V& operator=(V); int i; }; struct H { V v; };", 20),
    Odd("copies by templates of which only some are explicit", EVERY, "struct X { template <class U> explicit X(U&); template <class U> X(U&&); int i; }; struct H { X x; }; struct Z { template <class U> explicit Z(U&&); template <class U> Z(const U&); int i; }; struct Y { template <class U> explicit Y(U&&); Y(int); int i; };", reasons=dict.fromkeys(EVERY, ("templates of constructors that take the class, of which only some are explicit",))),
    Odd("copies in a class inside a friend function", (GNU, CLANG), "class P { P(const P&) = default; int i; friend inline auto f(); friend void g(); public: P(); }; inline auto f() { struct L { P p; }; return (L*)0; } inline auto h() { struct L { P p; }; return (L*)0; } template <class T> struct R; template <class T> struct R<T*> { T t; }; typedef R<decltype(f())> F; typedef R<decltype(h())> H; void a(F); void b(H);", 14, dict.fromkeys((GNU, CLANG), ("a class inside a function that is a friend of a class in it",))),
    Odd("a default constructor by a template", EVERY, "struct A { template <class U = int> A(); int i; }; struct B { template <class... U> B(U...); int i; }; struct C { template <class U> C(U); int i; }; struct D { template <class U = int> D() = delete; }; struct HA { A a; }; struct HB { B b; }; struct HC { C c; }; struct HD { D d; };"),
    Odd("copies, a volatile T&&", EVERY, "struct X { X(); X(volatile X&&); int i; }; struct H { X x; };", reasons=dict.fromkeys(EVERY, ("a copy or a move that takes a volatile T&&",))),
    Odd("copies, ruled out by requires", EVERY, "template <class T> struct X { X(); X(const X&) requires (sizeof(T) > 4); T t; }; struct No { X<char> x; }; struct Yes { X<double> x; };", 20, dict.fromkeys(EVERY, ("a class whose copies or moves `requires` rules out", "a function with a `requires` of its own"))),
    Odd("copies, only moves ruled out by requires", EVERY, "template <class T> struct X { X(); X(const X&) = default; X(X&&) = default; X& operator=(const X&) = delete; X& operator=(const X&) requires (sizeof(T) > 4); X& operator=(X&&) requires (sizeof(T) > 4); T t; }; struct No { X<char> x; }; struct Yes { X<double> x; }; void take(X<char>, No); extern X<char> c; extern X<double> d;", 20, {**dict.fromkeys(EVERY, ("a function with a `requires` of its own",)), (GNU, 13): ("a class whose copies or moves `requires` rules out", "a function with a `requires` of its own")}),
    Odd("copies, a move ruled out and nothing written", EVERY, "template <class T> struct X { X(); X(X&&) requires (sizeof(T) > 4); T t; }; struct No { X<char> x; }; struct Yes { X<double> x; }; void take(X<char>, No); extern X<char> c; extern X<double> d;", 20, dict.fromkeys(EVERY, ("a class whose copies or moves `requires` rules out", "a function with a `requires` of its own"))),
    Odd("copies, a move assignment ruled out and nothing written", EVERY, "template <class T> struct X { X(); X& operator=(X&&) requires (sizeof(T) > 4); T t; }; struct No { X<char> x; }; struct Yes { X<double> x; }; void take(X<char>, No); extern X<char> c; extern X<double> d;", 20, dict.fromkeys(EVERY, ("a class whose copies or moves `requires` rules out", "a function with a `requires` of its own"))),
    Odd("copies, a move ruled out beside a written copy", EVERY, "template <class T> struct X { X(); X(const X&) = default; X(X&&) requires (sizeof(T) > 4); T t; }; struct No { X<char> x; }; struct Yes { X<double> x; }; void take(X<char>, No); extern X<char> c; extern X<double> d;", 20, dict.fromkeys(EVERY, ("a class whose copies or moves `requires` rules out", "a function with a `requires` of its own"))),
    Odd("copies, private ones in a nested class", EVERY, "class P { P(const P&) = default; P& operator=(const P&) = default; int i; public: P(); struct N; }; struct P::N { P p; struct M { P p; }; }; struct O { P p; };"),
    Odd("copies that are not public", EVERY, "class P { P(const P&) = default; P& operator=(const P&) = default; int i; friend struct F; template <class T> friend struct G; public: P(); }; struct F { P p; }; struct N { P p; }; template <class T> struct G { P p; }; void f(G<int>*); template struct G<int>; class Q { protected: Q(const Q&) = default; ~Q() = default; }; struct D : Q { int i; }; struct E { E(); Q *q; };"),
    Odd("copies that are volatile", EVERY, "struct A { A& operator=(const A&) = delete; A& operator=(const A&) volatile = delete; int i; }; struct H { A a; }; struct V { V(const V&) = default; int i; }; struct W { volatile V v; }; struct U { U& operator=(const U&) volatile; int i; }; struct K { volatile U u; };", reasons=dict.fromkeys(EVERY, ("a const or volatile field of a class with an assignment that is itself const or volatile",))),
    Odd("copies in an anonymous union", EVERY, "struct M { M(M&&); M& operator=(M&&); int i; }; struct A { union { M m; int j; }; A(); ~A(); }; struct B { union U { M m; int j; U(); ~U(); } u; };"),

    Odd("vtordisp, every pragma", MICROSOFT, "struct A { virtual void f(); int a; }; struct N : virtual A { int n; };\n#pragma vtordisp(push, 2)\nstruct T : virtual A { int t; }; template <class X> struct M : virtual A { X x; };\n#pragma vtordisp(pop)\n#pragma vtordisp(push, 0)\nstruct Z : virtual A { Z(); void f(); int z; };\n#pragma vtordisp(pop)\nstruct Y : virtual A { Y(); void f(); int y; }; template struct M<int>; struct L : T { L(); void f(); };"),

    # An alignment that is written counts under #pragma pack for Microsoft's ABI, also one that the type has anyway.
    *(Odd(f"aligned typedefs, {pack or 'no'} pack", places, (f"#pragma pack({pack})\n" if pack else "") + ALIGNED[places[0]], reasons=dict.fromkeys(places, ("a typedef with an alignment of its own",)))
      for pack in ("", 1, 2, 4, 8, 16) for places in ((MICROSOFT,), (GNU, CLANG))),
    Odd("aligned typedefs, packed", (GNU, CLANG), ALIGNED[GNU].replace("struct S", "struct __attribute__((packed)) S"), reasons=dict.fromkeys((GNU, CLANG), ("a typedef with an alignment of its own",))),
    # As in Eigen, where that has no end.
    Odd("classes that only classes of calls need", EVERY, "template <class T, int N> struct Later { T t; }; template <class T> struct Has { " + " ".join(f"Later<T, {i}> f{i}();" for i in range(1002)) + " }; Has<int> make();",
        reasons=dict.fromkeys(EVERY, ("one of more than 1000 classes that only functions of such classes need",))),
    Odd("aligned typedefs of aligned typedefs", MICROSOFT, "typedef __declspec(align(32)) int A; typedef __declspec(align(8)) A B; typedef B C; struct S { char c; B b; }; struct T { char c; C b; };", reasons={MICROSOFT: ("typedefs of typedefs with alignments", "a typedef with an alignment of its own")}),
    Odd("aligned typedefs behind decltype", MICROSOFT, "typedef __declspec(align(8)) int A; extern A a; struct S { char c; decltype(a) x; };", reasons={MICROSOFT: ("a typedef with an alignment behind decltype", "a typedef with an alignment of its own")}),
    Odd("aligned typedefs in a template", MICROSOFT, "typedef __declspec(align(32)) int A; template <class T> struct Has { T t; }; struct S { Has<A> h; }; struct U { Has<int> *p; }; struct V { Has<char> h; };", reasons={MICROSOFT: ("a class of a template with an aligned typedef", "a typedef with an alignment of its own")}),
    Odd("internal_linkage", (GNU, CLANG), "struct __attribute__((internal_linkage)) A { virtual void f(); struct N { virtual void n(); }; }; template <class T> struct Box { virtual void b(); }; struct HasBox { Box<A> *p; }; struct HasA { A a; }; struct Own { virtual void f() __attribute__((internal_linkage)); virtual void g(); }; struct Fine { int i; };",
        reasons=dict.fromkeys((GNU, CLANG), ("a class with internal_linkage", "a virtual function with internal_linkage", "something that each source file has for itself, and that the headers never define"))),
    Odd("aligned arguments of templates", MICROSOFT, "typedef __declspec(align(16)) int A; template <class T> struct X { char c; T x; }; " + "".join(f"struct S{i} {{ {t} x; }}; " for i, t in enumerate(["X<A>", "X<int>", "X<char>"])), reasons={MICROSOFT: (KEPT, "a typedef with an alignment of its own")}),
    *(Odd(f"aligned arguments of templates, {how}", MICROSOFT, "typedef __declspec(align(16)) int A; template <class T> struct X { char c; T x; }; " + code + " struct S { X<int> x; }; struct Fine { X<char> x; };", reasons={MICROSOFT: (KEPT, "a typedef with an alignment of its own")})
      for how, code in (("by another template", "template <class T> struct Y { X<T> x; }; struct R { Y<A> y; };"), ("made at once", "template struct X<A>;"), ("by a default", "template <class T = A> struct D { char c; T x; }; struct R { D<> d; };"),
                        ("by a second default", "template <class T, class U = A> struct D { T t; U u; }; struct R { D<char> d; };"), ("by the default of an alias", "template <class T = A> using L = X<T>; struct R { L<> d; };"),
                        ("by a member", "template <class T> struct M { typedef __declspec(align(16)) T type; }; template <class T> struct W { X<typename M<T>::type> x; }; struct R { W<int> w; };"),
                        ("behind a pointer", "template <class T> struct P; template <class T> struct P<T*> { char c; T x; }; struct R { P<A*> p; };"), ("behind a function", "template <class T> struct P; template <class T> struct P<T()> { char c; T x; }; struct R { P<A()> p; };"),
                        ("by a call", "template <class T> X<T> make(T); extern A v; struct R { decltype(make(v)) m; };"))),
    Odd("an attribute that only GCC knows", GNU, 'struct __attribute__((scalar_storage_order("big-endian"))) S { unsigned int x; }; struct H { struct S s; }; struct T { int i; } __attribute__((__packed__, __scalar_storage_order__("big-endian"))); struct F { int i; }; typedef struct { int i; } __attribute__((scalar_storage_order("big-endian"))) U;', "c", reasons=dict.fromkeys((GNU, "apple"), ("the attribute scalar_storage_order, which the Clang of the reader does not know",)), flags=("-w",)),
    *(Odd(f"an attribute that nobody has looked at, {how}", places, NEW.replace("NEW", text), flags=("-w",), version="19.43" if places == MICROSOFT else None,
          reasons={**dict.fromkeys((GNU, MICROSOFT), (f"the attribute {name}, which the Clang of the reader does not know",)), "apple": (f"the attribute {name}, which the Clang of the reader does not know",), CLANG: ("packed on a field alone",) if "packed" in text else ()})
      for how, places, text, name in (("GNU's way", (GNU, CLANG), "__attribute__((packed, __brand_new__(1, 2)))", "brand_new"), ("in brackets", (GNU, CLANG), "[[deprecated, vendor::brand_new(1, 2)]]", "vendor::brand_new"),
                                      ("in brackets with using", (GNU, CLANG), "[[using gnu: packed, brand_new]]", "gnu::brand_new"), ("Microsoft's way", MICROSOFT, "__declspec(deprecated brand_new(1))", "brand_new"))),
    Odd("an attribute on what is no declaration", GNU, "namespace N __attribute__((brand_new)) { struct S { int i; }; }", refused="the Clang of the reader does not know the attribute brand_new", flags=("-w",), needs="gcc"),
    Odd("an attribute that a newer Clang may know", CLANG, NEW.replace("NEW", "[[clang::brand_new]]"), reasons={CLANG: ("the attribute clang::brand_new, which the Clang of the reader does not know",)}, flags=("-w",), version="99.1"),
    # The size asks the compiler itself whether it knows the two.
    Odd("what only GCC could know, for Clang", CLANG, "struct S { char known[1 + __has_attribute(brand_new) + 2 * __has_attribute(scalar_storage_order)]; };\n#pragma scalar_storage_order big-endian\nstruct B { unsigned int x; };", flags=("-w",)),
    Odd("harmless attributes, each alone", (GNU, CLANG), HARMLESS, 20),
    Odd("builtins that Clang has under another name", GNU, "inline int f(float v) { return __builtin_isnanf(v) + __builtin_isinff(v); } inline int g(long double v) { return __builtin_isnanl(v) + __builtin_isinfl(v); }", needs="gcc"),
    # GCC is asked the sizes, and Clang the same by the assertions, where there is no GCC.
    Odd("builtins that convert what they get", GNU, 'static_assert(__builtin_isinff(1e100) == 1 && __builtin_isinff(-1e100) == -1 && !__builtin_isinf(1e100) && __builtin_isinf(-__builtin_inf()) == -1 && !__builtin_isinfl(1e100) && __builtin_isnanf(__builtin_nan("")) && !__builtin_isnanl(1), ""); extern char a[3 + __builtin_isinff(1e100)], b[3 + __builtin_isinff(-1e100)], c[3 + __builtin_isinf(-__builtin_inf())], d[3 + __builtin_isinfl(1e100)], e[3 + !!__builtin_isnanf(__builtin_nan(""))], f[3 + __builtin_isnanl(1)];', needs="gcc"),
    # What the preprocessor could show of names that Clang does not have.
    *(Odd("names that only GCC has are no macros", GNU, "#if defined(__builtin_isinff) || defined(__builtin_isnanl) || defined(__assume__) || defined(_Float32) || defined(_Float64x)\n#error\n#endif\n#undef __builtin_isnanf\n"
           "#define PASTE1(t) t ## _vector\n#define PASTE(t) PASTE1(t)\n#define STR1(x) #x\n#define STR(x) STR1(x)\nstruct PASTE(_Float32) { float elements[4]; }; struct PASTE(__builtin_isinfl) { int i; }; struct PASTE(__assume__) { char c; };\n"
           "void scale(struct PASTE(_Float32)*, struct PASTE(__builtin_isinfl)*, struct PASTE(__assume__)*); void a(char (*)[sizeof(STR(__builtin_isinff(0)))]); void b(char (*)[sizeof(STR(_Float64x))]); void c(char (*)[sizeof(STR(__assume__(0)))]);\n"
           f"{word}(sizeof(STR(__builtin_isinff(0))) == 20 && sizeof(STR(_Float64x)) == 10 && sizeof(STR(__assume__(0))) == 14, \"\"); void __assume__(int); void d(int (__assume__(int)));", std, needs="gcc") for std, word in ((14, "static_assert"), ("c", "_Static_assert"))),
    Odd("a builtin in parentheses", GNU, 'void f(char (*)[3 + (__builtin_isinff)(-1e100)]); static_assert(sizeof(char[3 + (__builtin_isinff)(-1e100)]) == 2, "");', 14, needs="gcc"),
    Odd("a builtin without a value", GNU, "extern char a[3 + __builtin_isinff(1.0f)];", "c", refused="array", needs="gcc"),
    # glibc's bits/math-vector.h, which every <math.h> includes, and then every type of the kind.
    *(Odd(f"vectors that GCC for arm64 has built in{how}", GNU, MATH_VECTOR + "void one(__Float32x4_t); void other(const __Float64x2_t*); " + " ".join(f"struct S{i} {{ char c; {name} v; {name} two[2]; }}; struct S{i} f{i}(struct S{i});" for i, name in enumerate(ARM64_VECTORS)), std,
          {GNU: ("the model has no type like", "the calling convention aarch64_vector_pcs")}, target="aarch64-linux-gnu", version="13.0", needs="gcc") for how, std in (("", 17), (" in C", "c"))),
    Odd("words of GCC in C", GNU, "extern _Float32 a; _Float64 b(_Float32x); _Complex _Float64x c(_Float64x*, _Complex _Float32); struct S { _Float128 q; const _Float64x x; unsigned char c; }; typedef _Float64x X; X d(X, _Float128);", "c", needs="gcc"),
    Odd("a question that tells _Float32 from float", GNU, "extern char a[_Generic((_Float32)0, float: 4, default: 2)];", "c", refused="types of their own for GCC", needs="gcc"),
    Odd("a question that tells _Float32 from float, by a typedef", GNU, "typedef _Float32 F; struct S { unsigned b : __builtin_types_compatible_p(F, float) ? 4 : 2; };", "c", refused="types of their own for GCC", needs="gcc"),
    Odd("the same question in a body", GNU, "typedef _Float32 F; static inline int f(F x) { return _Generic(x, float: 4, default: 2); } extern char a[_Generic(1, int: 3)];", "c", refused="types of their own for GCC", needs="gcc"),
    Odd("a question in a body alone", GNU, "static inline int f(_Float32 x) { return _Generic(x, float: 4, default: 2); } struct S { _Float32 x; };", "c", needs="gcc"),
    # -1 for GCC. By the assertions, for Clang would agree with itself.
    *(Odd("minus infinity", GNU, "#ifdef __builtin_isinf\n#error\n#endif\n" + " ".join(f"void f{i}(char (*)[3 + {call}]); {word}(sizeof(char[3 + {call}]) == {size}, \"\");" for i, (call, size) in enumerate((
        ("__builtin_isinf(-__builtin_inf())", 2), ("(__builtin_isinf)(-__builtin_inf())", 2), ("(__builtin_isinf)(__builtin_inff())", 4), ("__builtin_isinf(1.0)", 3)))), std, needs="gcc")
      for std, word in ((14, "static_assert"), ("c", "_Static_assert"))),
    Odd("builtins that GCC says it has", GNU, "#if !__has_builtin(__builtin_isinff) || !__has_builtin(__builtin_isnanl) || !__has_builtin(__builtin_isinf)\n#error\n#endif\nstruct S { int i; };", version="13.0", needs="gcc"),
    Odd("macros of GCC where every warning is an error", GNU, "extern int x;", 23, flags=("-Werror", "-Wall", "-Wextra", "-Wpedantic"), needs="gcc"),
    Odd("nothing of the reader has a warning, not even with all of Clang's", EVERY, "extern int x;", 17, flags=("-Werror", "-Weverything")),
    Odd("nothing of the reader has a warning, not even with all of Clang's", EVERY, "extern int x;", "c", flags=("-Werror", "-Weverything")),
    Odd("an attribute that Clang reads in another way", GNU, "inline void f(int i) { __attribute__((__assume__(i < 4))); __attribute__((assume(i > 0), __assume__(i != 2))); }", flags=("-Werror", "-Wall"), version="13.0", needs="gcc"),
    Odd("a delete that is told the size", GNU, "#ifndef __cpp_sized_deallocation\n#error\n#endif\ninline void f(int* p) { __builtin_operator_delete(p, sizeof(int)); }", 14, version="15.0", needs="gcc"),
    Odd("a class that depends on whether delete is told the size", EVERY, "#include <cstddef>\n#ifdef __cpp_sized_deallocation\nstruct S { explicit S(std::size_t); std::size_t size; };\n#else\nstruct S { explicit S(std::size_t); };\n#endif\nstruct H { char c; S s; }; S f(S, H);", 17),
    Odd("a builtin that only GCC has", GNU, "inline void* f() { return __builtin_apply_args(); }", refused="use of undeclared identifier '__builtin_apply_args'"),
    Odd("a pragma that only GCC knows", GNU, "#pragma scalar_storage_order big-endian\nstruct S { unsigned int x; };", "c", refused="Clang skips #pragma scalar_storage_order", flags=("-w",), needs="gcc"),
    Odd("attributes that Clang skips and nobody misses", GNU, "void f(const char*) __attribute__((__access__(__read_only__, 1), noipa)); int g(int) __attribute__((optimize(2))); enum [[gnu::flag_enum]] E { e = 1 }; void u(E); struct [[gnu::designated_init, nodiscard]] S { int i; }; inline int l(int i) { int a[2] = {1, 2}; int b[2] = {0, 1}; return a[b[i]]; }", flags=("-Wall",)),
    Odd("attributes that Clang skips and nobody misses, Microsoft's", MICROSOFT, "struct __declspec(no_init_all) S { S(); char c; double d; }; struct H { char c; S s; }; S f(S, H*); __declspec(noalias) int g(int*); __declspec(safebuffers) int h(S); __declspec(spectre(nomitigation)) int i(H);", flags=("-w",)),
    # Clang from 18 on writes their parameters into the names; the empty pack of numbers is the one that the core can write, too.
    Odd("arguments that do not show their parameter", EVERY, "template <class T> struct V {}; template <class... T> struct M {}; template <template <class...> class T> void a(); extern template void a<V>(); extern template void a<M>(); "
        "template <class T, T... N> void b(T); extern template void b(int); extern template void b<int, 1>(int); template <template <class> class... T> void c(); extern template void c<>(); extern template void c<V>(); "
        "template <auto... N> void d(); extern template void d<>(); template <int... N> void e(); extern template void e<>(); extern template void e<1, 2>(); template <class... T> void g(T...); extern template void g(); extern template void g(int); "
        "template <class T, T... N> struct Seq { T t; }; void h(Seq<int>); template <class T, T N> struct Is { T t; }; void i(Is<bool, true>, Is<const int*, nullptr>); "
        "template <bool, class T> struct If { typedef T type; }; template <class T, typename If<sizeof(T) == 4, int>::type = 0> void j(T); extern template void j(int);", reasons=dict.fromkeys((GNU, CLANG), (UNLIKE,))),
    Odd("types as C++ writes them", EVERY, "struct S { int i; }; namespace n { enum class E : char { a, b }; template <class T, int N> struct A { T t; }; template <bool B, E W, unsigned long long U> struct V {}; } template <auto... N> struct Au {}; "
        "typedef int (*T0)(char, const S&); typedef const char* const (*T1)[3]; typedef int S::*T2; typedef void (S::*T3)(int) const; typedef int (*(*T4)(int (*)(char), ...))[2][3]; typedef int T5(char); typedef int* (**const T6)(); "
        "typedef n::A<int (*)(S*), -2> T7; typedef n::V<true, n::E::b, ~0ull> T8; typedef void (*T9)() noexcept; typedef const volatile int* const* T10; typedef Au<5, 6u, n::E::b, true> T11; typedef int (S::*const* T12)[4]; typedef const S T13[2]; "
        "typedef n::A<const S&, 1>* (*T14)(n::A<int[2], 3>&&); typedef n::A<int(char), 0>* T15; typedef decltype(nullptr) T16; typedef int* S::* const T17; typedef const int (&(*T18)())[2]; void use(T0, T1, T2, T3, T4, T5*, T6, T7, T8, T9, T10);"),
    Odd("parameters declared with auto", EVERY, "extern int x; void f(int); struct S { void m(); int i; }; enum class E : char { a, b }; template <auto N> struct An { int i; }; void a(An<5>, An<5u>, An<E::b>, An<&x>, An<&f>, An<&S::m>, An<nullptr>, An<5>); "
        "template <auto N> void b(); extern template void b<5>(); extern template void b<&x>(); extern template void b<true>(); template <auto... N> struct Ap { int i; }; void c(Ap<>, Ap<1, 2u>);"),
    Odd("an alias that drops its arguments", EVERY, "template <class...> using Void = void; struct S { typedef int a; typedef int b; }; template <class T> void f(Void<typename T::a>*, Void<typename T::b>*); extern template void f<S>(void*, void*); "
        "template <class T> Void<typename T::a> g(T*, void*, void*); extern template void g(S*, void*, void*); template <class T> void h(Void<int>*, Void<int>*, T); extern template void h(void*, void*, S);",
        reasons=dict.fromkeys((GNU, CLANG), ("the signature of this function cannot be expressed as it is written",))),
    Odd("arguments with a concept", (GNU, CLANG), "template <class T> concept C = sizeof(T) > 0; template <C T> void a(T); extern template void a(int); template <C... T> void b(T...); extern template void b(); extern template void b(int); template <class T> void c(T); extern template void c(int);", 20,
        reasons=dict.fromkeys((GNU, CLANG), ("the signature of this function cannot be expressed as it is written",))),
    Odd("who has the symbol", EVERY, "int lib(int); inline int own(int) { return 1; } constexpr int con(int i) { return i; } int all(int) { return 2; } inline int nowhere(); void gone() = delete; struct S { S(); S(const S&) = default; ~S(); void lib(); void own() {} void out(); static int count; static const int value = 3; virtual void pure() = 0; void all(); }; inline void S::out() {} void S::all() {} "
        "template <class T> struct V { void own() {} void out(); void lost(); static int n; }; template <class T> void V<T>::out() {} template <class T> int V<T>::n = 1; template <class T> T made(T t) { return t; } template <class T> T lost(T); extern template struct V<char>; template struct V<short>; "
        "inline void use(V<int>& v) { v.own(); v.out(); v.lost(); made(1); lost(1); ++v.n; } extern int there; int here = 1; const int mine = 1; extern const int far;"),
    Odd("who has the symbol", EVERY, "int lib(int); int all(int i) { return i; } extern int there; int here = 1; int maybe; static int mine(void) { return 1; }", "c"),
    Odd("who has the symbol, inline", GNU, "inline int far(int i) { return i; } extern inline int all(int i) { return i; } inline int late(int i) { return i; } int late(int); extern inline __attribute__((gnu_inline)) int gnu(int i) { return i; } inline __attribute__((gnu_inline)) int kept(int i) { return i; } "
        "extern inline __attribute__((gnu_inline)) int before(int i) { return i; } int before(int); int around(int); extern inline __attribute__((gnu_inline)) int around(int i) { return i; } int around(int);", "c"),
    # As Apple's <_ctype.h>: Clang and GCC know isalnum without a declaration, and only GCC counts that as one.
    Odd("who has the symbol, inline and known to the compiler", (GNU, CLANG), "inline int isalnum(int c) { return c; } inline int toupper(int c) { return c; } inline int unknown(int c) { return c; } inline __SIZE_TYPE__ strlcpy(char* a, const char* b, __SIZE_TYPE__ n) { return n; } int isdigit(int); inline int isdigit(int c) { return c; }", "c"),
    Odd("who has the symbol, inline", MICROSOFT, "inline int own(int i) { return i; } __inline int older(int i) { return i; }", "c"),
    # What each file has for itself: no name to link with, and a wrapper where it can be written.
    Odd("who has the symbol, each file", EVERY, "struct P { int x; }; static bool operator==(const P& a, const P& b) { return a.x == b.x; } static inline P operator+(P a, P b) { return P{a.x + b.x}; } template <class T> static T twice(T t) { return t + t; } inline int use() { return twice(2); } "
        "const P red{1}; static P many{2}; const int plain = 3; extern const P far; static thread_local int each = 4; static int never(); extern \"C\" { static int c(int i) { return i; } } static void f() {} "
        "namespace n { namespace { int hidden(int i) { return i; } const P spot{5}; struct Own { int i; void m() {} virtual void v() {} static int count; }; void takes(Own*) {} namespace deep { inline P made() { return P{6}; } } } inline void with(Own*) {} } "
        "template <void (*F)()> struct T { void m() {} virtual void v() {} }; T<&f> of_static; template <class X> struct V { void m() {} }; template struct V<n::Own>;",
        reasons=dict.fromkeys(EVERY, ("something that each source file has for itself, and that the headers never define",))),
    # What the core makes itself has to be marked, too, and what is in a function that each file has for itself has no name.
    Odd("who has the symbol, what nobody wrote", EVERY, "struct H { H(); ~H(); int i; }; struct Base { virtual ~Base(); }; struct D : Base { int i; }; struct Plain { H h; }; static void f() {} static inline auto in_static() { struct L { int i; }; return L{}; } "
        "inline auto in_inline() { struct L { int i; }; return L{}; } template <class T> struct Holder { H h; T t; }; template <void (*F)()> struct Fn : Base { H h; }; namespace n { namespace { struct Own { H h; }; struct OwnD : Base { H h; }; } struct Not { H h; }; } "
        "const int sizes = sizeof(Holder<decltype(in_static())>) + sizeof(Holder<decltype(in_inline())>) + sizeof(Fn<&f>) + sizeof(Holder<n::Own>) + sizeof(Holder<int>);", 17, {MICROSOFT: ("something in a block inside of a function, or not the first of its name there",)}),
    Odd("who has the symbol, what nobody wrote for a type without a name", BOTH, "enum { bit = 1 }; template <class T> struct Is { int i; }; typedef Is<decltype(bit)> Made; inline namespace v1 { enum { third = 3 }; } typedef Is<decltype(third)> Inner; struct In { enum { other = 2 }; struct { int i; } member; }; typedef Is<decltype(In::other)> Shared; struct Has { Made made; Inner inner; Shared shared; };"),
    Odd("who has the symbol, what nobody wrote in a dllimport class", MICROSOFT, "struct Base { virtual ~Base(); }; struct __declspec(dllimport) D : Base { int i; };"),
    Odd("who has the symbol, inline variables", EVERY, "inline int own = 1; struct S { static constexpr int value = 1; static inline int n; }; constexpr int mine = 2; extern const int all; const int all = 3;", 17),
    Odd("values of defaults and constants", EVERY, "enum E { one = 1 }; struct P { P(int); }; const int N = 4; void f(int a, unsigned b = -1, double c = .5, const char* d = \"x y\", E e = one, const int& g = N + 1, void* h = 0, P p = 3); void f(int a = 2, unsigned, double, const char*, E, const int&, void*, P); "
        "struct S { static const long long big = -5; static constexpr bool yes = true; void m(int i = N); }; template <class T> struct V { void m(T t = T(7)); static const int two = 2; }; void use(V<int>& v, V<int*>&); const float third = 0.25f; const char* const name = \"n\"; extern const int far; int changes = 1;",
        values={"f 0": "int32 2 from 2", "f 1": "uint32 4294967295 from -1", "f 2": "float64 5.000000e-01 from .5", "f 3": 'string8 x y from "x y"', "f 4": "INT32 1 from one", "f 5": "int32 5 from N + 1",
                "f 6": "address 0 from 0", "f 7": "unknown from 3", "S::m 0": "int32 4 from N", "N": "int32 4", "S::big": "int64 -5", "S::yes": "uint8 1", "third": "float32 2.500000e-01", "name": "string8 n"}),
    *(Odd("values of macros", EVERY, "#define A 0x20u\n#define B (A | 1)\n#define C \"1.\" \"3\"\n#define D (-1)\n#define E 1.5f\n#define F(x) (x)\n#define G F(3) + 1\n#define H extern\n#define I {\n#define J I\n#define K )\n#define L ((void*)-1)\n#define M\n"
          "#define N 1\n#undef N\n#define N 2\n#define O ~0ull\n#define P P\n#define Q later\n#define R sizeof(void*)\n#define S 1; struct Bad {}\n#define T 1, 2\n#define U T\n#define V(...) __VA_ARGS__\n#define W V(3, 4)\n#define X (5, 6)\n#define Y T + 1\nenum { later = 9 }; int fine;", std,
          values={"#A": "uint32 32 from 0x20u", "#B": "uint32 33 from (A | 1)", "#C": 'string8 1.3 from "1." "3"', "#D": "int32 -1 from (-1)", "#E": "float32 1.500000e+00 from 1.5f", "#G": "int32 4 from F(3) + 1", "#H": "unknown from extern",
                  "#I": "unknown from {", "#J": "unknown from I", "#K": "unknown from )", "#L": "address ffffffffffffffff from ((void*)-1)", "#N": "int32 2 from 2", "#O": "uint64 18446744073709551615 from ~0ull", "#P": "unknown from P",
                  "#Q": "INT32 9 from later", "#R": "uint64 8 from sizeof(void*)", "#S": "unknown from 1; struct Bad {}",
                  "#T": "unknown from 1, 2", "#U": "unknown from T", "#W": "unknown from V(3, 4)", "#X": "int32 6 from (5, 6)", "#Y": "unknown from T + 1"}) for std in (17, "c")),
    Odd("values of enumerators", EVERY, "enum A { a = -1, b, c = 7 }; enum class B : unsigned char { d = 255, e = 0 }; enum C : unsigned long long { f = ~0ULL, g = 1 }; enum D : long long { h = -9223372036854775807LL - 1 }; struct S { enum { i = 3 }; enum E { j = 4 }; }; template <int N> struct T { enum F { k = N }; }; void t(T<5>::F); enum class G : bool { l = true };"),
    Odd("values of enumerators", EVERY, "enum a { b = -1, c, d = 7 }; typedef enum { e = 5 } f; enum { g = 6 };", "c"),
    Odd("__restrict behind a function", EVERY, "struct S { void r() __restrict; void c() const __restrict; void v() volatile __restrict; void l() __restrict &; void m() const __restrict &&; virtual void w() __restrict; }; struct D : S { void w(); };"),
    Odd("__restrict as a macro behind the header, as in Apple's sys/cdefs.h", EVERY, "struct S { void r() __restrict; void c() const __restrict; virtual void w() __restrict; };\n#define __restrict"),
    Odd("__restrict in a type", EVERY, "struct S; void f(void (S::*)() __restrict); void g(void (S::*)() const __restrict);", reasons={p: ("a type of a member function, or a template of one, with __restrict",) if p == MICROSOFT else ("a type of a member function with __restrict",) for p in BOTH}),
    Odd("a class that only using names", EVERY, "using X = struct { int a; }; void f(X*); using E = enum { e }; void g(E); typedef struct { int a; } Y; void h(Y*); struct O { using I = struct { int b; }; void m(I*); void n(); I i; }; void k(O);", reasons={GNU: ("the name of something that has none",)}),
    Odd("__has_attribute, as nlohmann/json asks for no_unique_address", (GNU, CLANG), "#if __has_attribute(no_unique_address)\n#define EMPTY [[no_unique_address]]\n#else\n#define EMPTY\n#endif\n#if __has_attribute(trivial_abi)\n"
        "#define TRIVIAL __attribute__((trivial_abi))\n#else\n#define TRIVIAL\n#endif\n#if __has_attribute(packed) && __has_attribute(__aligned__)\n#define PACKED __attribute__((packed, aligned(2)))\n#endif\n"
        "struct E {}; struct S { int* p; EMPTY E e; }; struct TRIVIAL T { int i; ~T(); }; struct PACKED P { char c; int i; }; void f(S, T, P);"),
    Odd("__has_attribute, where there may be none", EVERY, "#ifdef __has_attribute\n#define HAS(x) __has_attribute(x)\n#else\n#define HAS(x) 0\n#endif\n#if HAS(trivial_abi)\n#define TRIVIAL __attribute__((trivial_abi))\n#else\n#define TRIVIAL\n#endif\n"
        "#if HAS(aligned)\n#define WIDE __attribute__((aligned(16)))\n#else\n#define WIDE\n#endif\nstruct TRIVIAL T { int i; ~T(); }; struct WIDE W { int i; }; void f(T, W); struct H { char c; W w; };"),
    Odd("what is private of templates", EVERY, "class C { template <class T> class B { public: void m(); int i; }; template <class T> static void f(T); struct P { void p(); }; "
        "public: struct D : B<int> { void d(); }; template <class T> struct Q { void q(); }; Q<int> o; protected: template <class T> struct R { void r(); }; R<int> x; }; template <> void C::f<int>(int);",
        values={f"not public: C::{name}": "yes" for name in "B B<int> B<int>::m P P::p R R<int> R<int>::r f f<int>".split()}),

    # Clang writes noescape into the names of types, but not for the parameters of the function that is named.
    Odd("noescape, parameters of functions", (GNU, CLANG), "void f(int *p __attribute__((noescape))); extern \"C\" void g(int *p __attribute__((noescape))); struct S { virtual void m(int *p __attribute__((noescape))); static void s(int *p __attribute__((noescape))); }; template <class T> void t(T *p __attribute__((noescape))) {} template void t<int>(int *p __attribute__((noescape))); template <void (*)(int*)> struct A { int a; }; void h(A<&g>);"),
    Odd("noescape, in a type", (GNU, CLANG), "void f(void (*p)(int *q __attribute__((noescape)))); struct S { void (*p)(int *q __attribute__((noescape))); }; void g(S*); template <class T> struct X { T *p; }; void h(X<void(int *q __attribute__((noescape)))>);", reasons=dict.fromkeys((GNU, CLANG), ("a function type with a noescape parameter",))),
    Odd("noescape, in C", (GNU, CLANG), "void f(int *p __attribute__((noescape))); void g(void (*p)(int *q __attribute__((noescape)))); struct S { void (*p)(int *q __attribute__((noescape))); };", "c"),

    # The definition says whether a name has the tag of a class or a struct; without one, look at what cl does.
    Odd("tag, first a class", BOTH, "class X; struct X { int a; }; void f(X*);"),
    Odd("tag, first a struct", BOTH, "struct X; class X { int a; }; void f(X*);"),
    Odd("tag, a function before the definition", BOTH, "class X; void f(X*); struct X { int a; }; void g(X*);"),
    Odd("tag, never defined", BOTH, "class X; struct X; void f(X*); struct Y; class Y; void f(Y*);"),
    Odd("tag, only used", BOTH, "void f(class X*); void g(struct X*);"),
    Odd("tag, a template", BOTH, "template <class T> class X; template <class T> struct X { T a; }; void f(X<int>*); void f(X<int>);"),
    Odd("tag, a template that is never made", BOTH, "template <class T> class X; void f(X<int>*); template <class T> struct X { T a; }; template <class T> class Y; void f(Y<int>*); template <class T> struct Y;", reasons={MICROSOFT: ("a class of a template that is never defined",)}),
    Odd("tag, a partial specialization", BOTH, "template <class T> class X { T a; }; template <class T> struct X<T*> { T b; }; void f(X<int*>*); void f(X<int>*);"),
    Odd("tag, a specialization", BOTH, "template <class T> class X { T a; }; template <> struct X<int> { int b; }; void f(X<int>*); void f(X<char>*);"),
    Odd("tag, a template that is an argument", BOTH, "template <class T> class Ft; template <class T> struct Ft { T a; }; template <template <class> class T> struct Tt { int a; }; void f(Tt<Ft>*);", reasons={MICROSOFT: ("a template argument that is a template, once declared as class and once as struct",)}),
    Odd("tag, a template in a deduced result", BOTH, "template <class T> class X; template <class T> struct X { T a; }; template <class T> X<T> made(T); template <> X<int> made(int);"),
    Odd("enumerations declared first", BOTH, "enum class E : char; void f(E); enum class E : char { one }; enum U : unsigned; void f(U); enum U : unsigned { two };"),

    Odd("enumerations in a template", BOTH, "template <class T> struct S { enum E { one, two }; enum F { low = -1 }; enum G : unsigned char { byte }; E e; F f; G g; int bits : 3; E in : 2; }; void f(S<int>); void g(S<int>::E);"),

    # How large a pointer to a member is.
    Odd("member pointers, pragma multiple", MICROSOFT, "#pragma pointers_to_members(full_generality, multiple_inheritance)\nstruct C; typedef void (C::*P)(); struct H { P p; }; struct C { int a; }; void f(P);", reasons={MICROSOFT: ("a class whose pointers to members have a form", "a pointer to a member whose form")}),
    Odd("member pointers, pragma virtual", MICROSOFT, "#pragma pointers_to_members(full_generality, virtual_inheritance)\nstruct C; typedef void (C::*P)(); struct H { P p; }; struct C { int a; }; void f(P);", reasons={MICROSOFT: ("a class whose pointers to members have a form", "a pointer to a member whose form")}),
    Odd("member pointers, pragma single", MICROSOFT, "#pragma pointers_to_members(full_generality, single_inheritance)\nstruct C; typedef void (C::*P)(); struct H { P p; }; struct C { int a; }; void f(P);"),
    Odd("member pointers, before the class", MICROSOFT, "struct C; struct H { void (C::*p)(); }; struct C { int a; }; void f(void (C::*)());"),
    Odd("member pointers, a keyword", MICROSOFT, "struct __multiple_inheritance C; struct H { void (C::*p)(); }; struct A {}; struct B {}; struct C : A, B { int a; }; void f(void (C::*)());"),
    Odd("member pointers, a keyword on a class without a definition", MICROSOFT, "struct __single_inheritance C; struct H { void (C::*p)(); }; void f(void (C::*)());", reasons={MICROSOFT: ("a pointer to a member whose form",)}),

    # noexcept is in the name of a function type inside of a signature, also where it depends.
    Odd("noexcept that is a parameter", BOTH, "template <bool B> void dep(void (*)() noexcept(B)); extern template void dep<true>(void (*)() noexcept);", reasons={GNU: ("the signature of this function cannot be expressed as it is written",), CLANG: ("the signature of this function cannot be expressed as it is written",)}),
    Odd("noexcept worked out from a parameter", BOTH, "template <class T> void dep(void (*)(T) noexcept(sizeof(T) == 4)); extern template void dep<int>(void (*)(int) noexcept);", reasons={GNU: ("the signature of this function cannot be expressed as it is written",), CLANG: ("the signature of this function cannot be expressed as it is written",)}),
    Odd("noexcept of the template itself", BOTH, "template <bool B> void dep(int) noexcept(B); extern template void dep<true>(int) noexcept;"),

    Odd("a vector of bool", CLANG, "typedef bool BV __attribute__((ext_vector_type(8))); struct S { BV v; }; void f(BV);", reasons={CLANG: ("the model has no type like",)}),
    # Clang's own header has more names than GCC's, so GCC is only given the type.
    Odd("__m64", CLANG, "#include <mmintrin.h>\nvoid f(__m64);", needs="x86_64"),
    Odd("__m64", GNU, "typedef long long M __attribute__((__vector_size__(8), __aligned__(8))); void f(M); struct S { int a; };", reasons={GNU: ("the model has no type like",)}),
    Odd("types that only GCC 13 has", GNU, "extern _Float32 a(const char*, char**); extern _Float64 b(_Float64); _Float128 c(); void d(_Float32x*); struct S { _Float64x x; }; template <class T> struct B {}; void e(B<_Float32>); inline bool f(_Float128 x) { return x == 0; } void g(int); namespace n { inline void h() { extern void i(); i(); } }",
        reasons={GNU: ("the model has no type like",)}, version="13.0", needs="gcc"),
    Odd("no_unique_address on what is no class", BOTH, "enum class U : unsigned {}; struct S { int a; [[no_unique_address]] int b; }; struct T { char a; [[no_unique_address]] U b; [[no_unique_address]] char c[2]; }; void f(S, T);"),
    Odd("abstract", MICROSOFT, "struct X abstract { int a; }; struct Y abstract { virtual void f(); }; struct Z : X { int b; };", reasons={MICROSOFT: ("`abstract` behind the name of a class",)}),
    Odd("__thread", (GNU, CLANG), "extern __thread int x; extern thread_local int y;"),
    Odd("__declspec(thread)", MICROSOFT, "extern __declspec(thread) int x; extern thread_local int y;"),
    Odd("conventions of 32 bits", MICROSOFT, "struct S { void a(); void __cdecl b(int); void c(int, ...); void __stdcall d(); static void e(); static void __stdcall f(); virtual void __cdecl g(); }; void h(); void __fastcall i(int); void k(void (__cdecl S::*)()); void l(void (S::*)());", target="i686-windows-msvc", reasons={MICROSOFT: ("were never confirmed",)}),
    Odd("conventions of 32 bits for GNU", GNU, "struct S { void a(); void __attribute__((stdcall)) d(); }; void h(); void __attribute__((fastcall)) i(int);", target="i686-linux-gnu", reasons={GNU: ("were never confirmed",), CLANG: ("were never confirmed",)}, needs="gcc"),

    # An attribute that attributes.hpp does not list is a reason, wherever it stands.
    Odd("attributes, a transparent union", (GNU, CLANG), "typedef struct __attribute__((aligned(8))) { float a, b; } P; typedef union { P s; long l; } U __attribute__((transparent_union)); void f(U); void g(U*); void h(P);", "c", dict.fromkeys((GNU, CLANG), ("the attribute transparent_union",))),
    Odd("attributes, one of a parameter that adds another", CLANG, "void f(void *const p __attribute__((pass_object_size(0)))); void g(void*);", reasons={CLANG: ("the attribute pass_object_size",)}),
    Odd("attributes, of a function and of a field", CLANG, "struct F; void f(F*) __attribute__((annotate(\"x\"), interrupt)); struct S { void (*p)() __attribute__((no_caller_saved_registers)); }; void g(S*);", reasons={CLANG: ("the attribute interrupt", "the attribute no_caller_saved_registers")}, needs="x86_64"),
    Odd("attributes that change nothing", (GNU, CLANG), SECTION + "struct [[deprecated]] D; struct __attribute__((visibility(\"default\"), may_alias)) S { int a [[maybe_unused]]; }; enum class [[nodiscard]] E { one [[deprecated]] }; typedef int I __attribute__((unused)); __attribute__((pure, nothrow, warn_unused_result, nonnull(1))) int f(const char*, I); [[noreturn]] void g(E) __attribute__((cold, noinline)); extern int v __attribute__((weak, section(PLACE))); void h(const char*, ...) __attribute__((format(printf, 1, 2)));"),
    Odd("attributes that change nothing for cl", MICROSOFT, "struct __declspec(novtable) __declspec(uuid(\"00000000-0000-0000-C000-000000000046\")) S { virtual void a(); }; __declspec(noalias) __declspec(restrict) void* f(int); __declspec(noreturn) void g(); __declspec(deprecated) int h(S*); extern __declspec(selectany) int v = 1;"),
    Odd("attributes, constinit", (GNU, CLANG), "extern constinit thread_local int x; extern constinit int y;", 20, dict.fromkeys((GNU, CLANG), ("a thread_local variable with constinit",))),
    Odd("attributes, long vectors for another processor", (GNU, CLANG), "typedef float V __attribute__((vector_size(32))); __attribute__((target(\"avx\"))) void f(V); __attribute__((target(\"avx\"))) void g(V*, int);", reasons=dict.fromkeys((GNU, CLANG), ("a function for another processor",)), needs="x86_64"),
    Odd("a variable of an aligned typedef", (GNU, CLANG), "typedef int A __attribute__((aligned(16))); extern A v; extern int w; typedef struct { int a; } C; typedef C D __attribute__((aligned(32))); extern D d;", reasons=dict.fromkeys((GNU, CLANG), ("a variable of a typedef with an alignment", "a typedef with an alignment of its own"))),
    Odd("a variable of an aligned typedef for cl", MICROSOFT, "typedef __declspec(align(16)) int A; extern A v; extern int w;", reasons={MICROSOFT: ("a variable of a typedef with an alignment", "a typedef with an alignment of its own")}),
    Odd("a class without a name behind const and in an array", EVERY, "typedef const struct { int c; } CX; void i(CX*); typedef struct { int a; } Ar[2]; void k(Ar); extern CX x; static void s(CX*);", reasons={MICROSOFT: ("something with a class without a name in its type", "something that each source file has for itself, and that the headers never define"), **dict.fromkeys((GNU, CLANG), ("something that each source file has for itself, and that the headers never define",))}),
    Odd("__interface", MICROSOFT, "__interface I { void f(); int g(int); }; struct S : I { void f(); int g(int); int i; }; void h(I*, S);"),

    # Clang sees these differently from the compiler of the headers.
    Odd("pack inside of a class", EVERY, "struct S { char c;\n#pragma pack(push, 1)\nint x;\n#pragma pack(pop)\n}; struct T {\n#pragma pack(push, 1)\nchar c; int x; };\n#pragma pack(pop)\nstruct U { char c; int x; };", reasons={MICROSOFT: ("#pragma pack between the braces",), GNU: ("#pragma pack between the braces",)}),
    Odd("align on a declaration in front", MICROSOFT, "struct __declspec(align(16)) X; struct X { int a; };", reasons={MICROSOFT: ("an alignment on a declaration in front",)}),
    Odd("aligned on a declaration in front", (GNU, CLANG), "struct __attribute__((aligned(16))) X; struct X { int a; };"),
    Odd("an aligned alias template", (GNU, CLANG), "template <class T> using Al __attribute__((aligned(16))) = T; struct S { char c; Al<int> x; };", reasons={GNU: ("an alias template with an alignment",)}),
    Odd("an aligned alias template for cl", MICROSOFT, "template <class T> using Al = __declspec(align(16)) T; struct S { char c; Al<int> x; };"),
    Odd("an aligned typedef", BOTH, "struct alignas(16) Q { int a; }; typedef Q R; struct S { char c; R x; };"),

    Odd("arrays without elements in unions", BOTH, "struct A { int n; union { int x; char v[0]; }; }; union B { char c; double d[0]; };"),

    # C
    Odd("C, tags and typedefs", BOTH, "struct s { int a; }; typedef struct s s; typedef struct { char b[3]; } t; union u { int i; double d; }; enum e { one, two }; typedef enum { three } g; int f(struct s*, t, enum e, g); extern s v; typedef int (*cb)(const char*, void (*)(int)); void h(cb, int[4]);", "c"),
    Odd("C, any parameters", BOTH, "int f(); int g(void);", "c", {GNU: ("a C function declared without its parameters",), CLANG: ("a C function declared without its parameters",), MICROSOFT: ("a C function declared without its parameters",)}),
    Odd("C of 2023, no parameters", CLANG, "int f(); int g(void); bool h(bool);", "c", more=("--c-std", "23")),
    Odd("C, declared twice", BOTH, "int f(); int f(int a); int g(const int a); int g(int a);", "c"),
]

# Flags that would change what the core has to answer, or that Target says already.
for flag, places in (("-mms-bitfields", (GNU, CLANG)), ("-mno-ms-bitfields", (MICROSOFT,)), ("-Xclang -vtordisp-mode=2", (MICROSOFT,)), ("/vd2", (MICROSOFT,)), ("/vmg", (MICROSOFT,)),
                     ("-fms-memptr-rep=virtual", (MICROSOFT,)), ("-mlong-double-128", (GNU, CLANG)), ("-std=c++11", EVERY), ("--target=aarch64-linux-gnu", EVERY),
                     ("-target aarch64-linux-gnu", EVERY), ("-m32", EVERY), ("-fexperimental-relative-c++-abi-vtables", (GNU, CLANG)), ("-fshort-enums", EVERY), ("-fshort-wchar", (GNU, CLANG)),
                     ("-funsigned-char", EVERY), ("-fpack-struct=1", EVERY), ("-fno-rtti", EVERY), ("-mavx512f", EVERY), ("-Wl,-x", EVERY), ("-xc", EVERY), ("other.h", EVERY), ("@file", EVERY)):
    ODD.append(Odd(f"flag {flag}", places, "struct S { int a; }; void f(S);", 17, {}, tuple(flag.split()), flag.split()[0]))

_CXX = """struct Ec { explicit Ec(const Ec&); int i; }; struct Qa { Qa& operator=(const Qa&) volatile; int i; };
struct V { virtual void a(); virtual int b(int); virtual ~V(); int x; protected: int y; };
struct W : virtual V { int z; V v[2]; virtual void w(); };
class K : V { public: K(); K(const K&); ~K(); virtual void p() = 0; int q() const; unsigned bits : 3; alignas(16) int al; private: static int s(int); };
struct Del { Del(const Del&) = delete; void no() = delete; };
#pragma pack(push, 1)
struct P { char c; int i; };
#pragma pack(pop)
enum E { e1, e2 }; enum U : unsigned { u1 }; typedef int Int; typedef void (*Fn)(int) noexcept; typedef E Again;
int f(int) noexcept; extern "C" int cf(int, char); void takes(Fn); unsigned takes_enum(E, U);
namespace n { int g(); } extern thread_local int tl; extern int ntl;
template <class A, class B> struct T2 { A a; B b; }; void t(T2<int, char>); inline int in() { return 1; }
struct Em {}; struct N { NO_ADDRESS Em e; int i; };
class Pr { Pr(const Pr&) = default; Pr& operator=(const Pr&) = default; int i; friend struct Fr; public: Pr(); explicit Pr(int); }; struct Fr { Pr p; }; struct Np { Pr p; };
struct Mu { int i; Mu& operator=(const volatile Mu&) = delete; }; struct Hm { Mu m; }; struct Fo { int i; friend bool operator==(const Fo& a, const Fo& b) { return a.i == b.i; } friend void both(Fo); }; void both(Fo);
struct Or { template <class T> void f(T); virtual void g(); virtual void f(int); };
struct Rq { void l() &; void r() &&; }; struct Re { void r() __restrict; }; struct Fi final { int i; }; struct Fv { virtual void f() final; virtual void g(); }; int va(const char*, ...);
class Hd { struct Pc { int i; }; template <class T> struct Pt { T t; }; protected: enum Pe { pe }; public: Pc a(Pe); Pt<int> b(); }; struct In { int a = 1; int b; }; struct Mv { Mv(); Mv(Mv&&); int i; }; inline namespace ni { int ig(int); } struct Ar { int m[2][3]; };
template <int N> struct Tv { int a; }; void tv(Tv<-3>); template <auto N> void da(); extern template void da<5>();
"""
_C = """struct s { int a; char b; unsigned bits : 3; }; typedef struct s s; typedef struct { char b[3]; int i; } t;
#pragma pack(push, 1)
struct p { char c; int i; };
#pragma pack(pop)
union u { int i; double d; }; enum e { one, two }; typedef int (*cb)(const char*, void (*)(int));
int f(struct s*, t, enum e); void g(cb, int[4]); extern int v; extern s w;
"""
SMALL = [
    Odd("small", MICROSOFT, _CXX.replace("NO_ADDRESS", "[[msvc::no_unique_address]]") + "struct Vo { virtual void f(); int i; };\n#pragma vtordisp(push, 2)\nstruct Vt : virtual Vo { int j; };\n#pragma vtordisp(pop)\ntypedef __declspec(align(4)) int A4;\n#pragma pack(push, 1)\nstruct Pa { char c; A4 x; };\n#pragma pack(pop)\nstruct E2 {}; struct __declspec(empty_bases) Eb : Em, E2 { int i; };\nint __vectorcall vc(int); __declspec(dllimport) int im(int); extern __declspec(thread) int th;", reasons={MICROSOFT: ("a typedef with an alignment of its own",)}),
    Odd("small", GNU, _CXX.replace("NO_ADDRESS", "[[no_unique_address]]") + 'struct __attribute__((abi_tag("q"))) Tg {}; Tg tagged(); extern int __attribute__((ms_abi)) ma(int); extern __thread int th; int lb(int) __asm__("other"); struct __attribute__((packed)) Pa { char c; int x __attribute__((aligned(4))); }; template <class T> struct Vu {}; template <template <class...> class T> void ua(); extern template void ua<Vu>();', reasons=dict.fromkeys((GNU, CLANG), (UNLIKE,))),
    Odd("small for Windows", GNU, "struct S { int i; }; __declspec(dllimport) int im(S);", target="x86_64-windows-gnu", needs="gcc"),
    Odd("small", BOTH, _C, "c"),
    Odd("small, GCC's words", GNU, "struct q { _Float32 f; _Float64 *p; }; _Float64x h(_Float32, struct q);", "c", needs="gcc"),
]
