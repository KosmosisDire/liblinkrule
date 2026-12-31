// Classes whose virtual functions cl puts in another order than they are declared in, beside those that look alike and keep it.
// headers/odd.py reads this file, so what the reader says of each class is compared with Clang and with cl's own calls.
//
// The rule of cl: a virtual function stands where its name is first declared in the class, by a function, a function template,
// `using`, or a nested class or enumeration, also one that is only declared. Friends, templates of conversions and
// what stands in an anonymous union do not count. Everywhere else the order is that of the declarations.
//
// Asked of cl 19.43 (/d1reportAllClassLayout), Clang 20.1.8 for x86_64-pc-windows-msvc (-fdump-vtable-layouts) and GCC 11
// (-fdump-lang-class). Behind each class: "keeps" where all have the declared order, otherwise cl's order.
// GCC keeps the declared order everywhere, and so does Clang outside of Windows; for the operator== that <=> brings see below.
// Clang for Windows does as cl but in the two classes that say so.

#ifndef LINKRULE_TABLE_ORDER
#define LINKRULE_TABLE_ORDER

struct B { void f(); struct t {}; template <class T> void q(T); operator int(); void operator+(int); };
struct Lr_plain { virtual void g(); virtual void f(int); virtual void h(); }; // keeps
struct Lr_template { template <class T> void f(T); virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_static_template { template <class T> static void f(T); virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_using : B { using B::f; virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_using_template : B { using B::q; virtual void g(); virtual void q(int); virtual void h(); }; // q g h
struct Lr_using_type : B { using B::t; virtual void g(); virtual void t(int); virtual void h(); }; // g h: cl loses t(int); Clang: t g h
struct Lr_nested { struct f {}; virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_nested_only_declared { struct f; virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_nested_behind_word { struct f *p; virtual void g(); virtual void f(int); virtual void h(); }; // keeps; Clang for Windows: f g h
struct Lr_enum { enum f { one }; virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_enum_class { enum class f { one }; virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_friend { friend void f(int); virtual void g(); virtual void f(int); virtual void h(); }; // keeps
struct Lr_friend_template { template <class T> friend void ft(T); virtual void g(); virtual void ft(int); virtual void h(); }; // keeps
struct Lr_friend_operator { friend void operator+(Lr_friend_operator, int); virtual void g(); virtual void operator+(int); virtual void h(); }; // keeps
struct Lr_friend_body { friend void f(int, Lr_friend_body) {} virtual void g(); virtual void f(int); virtual void h(); }; // keeps
struct Lr_friend_class { friend struct f; virtual void g(); virtual void f(int); virtual void h(); }; // keeps
struct Lr_static { static void f(); virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_deleted { void f() = delete; virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct Lr_conversion_template { template <class T> operator T(); virtual void g(); virtual operator int(); virtual void h(); }; // keeps
struct Lr_conversion_other { operator long(); virtual void g(); virtual operator int(); virtual void h(); }; // keeps
struct Lr_conversion_same { operator int() const; virtual void g(); virtual operator int(); virtual void h(); }; // operator int, g, h
struct Lr_conversion_using : B { using B::operator int; virtual void g(); virtual operator int() const; virtual void h(); }; // operator int, g, h
struct Lr_operator_template { template <class T> void operator+(T); virtual void g(); virtual void operator+(int); virtual void h(); }; // operator+, g, h
struct Lr_operator_using : B { using B::operator+; virtual void g(); virtual void operator+(long); virtual void h(); }; // operator+, g, h
struct Lr_in_union { union { struct { int f1; }; }; virtual void g(); virtual void f(int); virtual void h(); }; // keeps
#ifdef _MSC_VER
struct Lr_specialization { template <class T> void f(T); template <> void f(char); virtual void g(); virtual void f(int); virtual void h(); }; // f g h
#endif
template <class T> struct Lr_made { template <class U> void f(U); virtual void g(); virtual void f(int); virtual void h(); }; // f g h
struct V { virtual void f(); virtual void f(int); }; // f(int) f(): overloads stand in reverse
struct Lr_using_virtual : V { using V::f; virtual void g(); virtual void f(long); virtual void h(); }; // f(int) f() of V, then f(long) g h
struct Lr_using_pack_two : B { using B::f; template <class T> void h(T); virtual void g(); virtual void f(int); virtual void h(); }; // f h g
struct Lr_mixed { template <class T> void f(T); virtual void f(long); virtual void g(); virtual void f(int); virtual void h(); }; // f(int) f(long) g h
#ifdef __cpp_impl_three_way_comparison
#include <compare>
struct Lr_three_way { int a; virtual std::strong_ordering operator<=>(const Lr_three_way&) const = default; virtual void z(); }; // <=> z ==; Clang the same, everywhere; GCC: == <=> z
struct Lr_three_way_eq { int a; bool operator==(int) const; virtual void y(); virtual std::strong_ordering operator<=>(const Lr_three_way_eq&) const = default; virtual void z(); }; // y <=> z for all: an operator== of the class, so <=> brings none
struct Lr_three_way_two { int a; virtual std::strong_ordering operator<=>(const Lr_three_way_two&) const = default; virtual void z(); virtual bool operator==(int) const; virtual void w(); }; // <=> z == w for all
struct Lr_nested_requires { template <class T> requires (sizeof(T) > 1) void f(T); virtual void g(); virtual void f(int); }; // f g
#endif
struct Lr_dtor_below { virtual ~Lr_dtor_below(); };
struct Lr_dtor_implicit : Lr_dtor_below { virtual void z(); }; // keeps
struct Lr_assign_below { virtual Lr_assign_below& operator=(const Lr_assign_below&); };
struct Lr_assign_implicit : Lr_assign_below { virtual void z(); }; // keeps
struct D2; struct Lr_assign_odd { virtual Lr_assign_odd& operator=(const D2&); };
struct D2 : Lr_assign_odd { virtual void z(); }; // keeps
#endif
