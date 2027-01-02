// The description of C and C++ declarations that every rule takes as input. Build it by hand, from a compiler's own
// symbols, or from headers with the headers module. It holds what was declared, never anything computed from a target.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "linkrule/result.hpp"

namespace linkrule {

struct Type;
struct FunctionType;
struct Record;
struct Enum;
struct Function;
struct Variable;

// Unaligned is Microsoft's __unaligned, on what a pointer or reference points to, a variable or a field. `int* __unaligned` is declined.
enum Quals : unsigned { QualNone = 0, QualConst = 1, QualVolatile = 2, QualRestrict = 4, QualUnaligned = 8 };

struct QualType {
    const Type* type;
    unsigned quals;
    QualType() : type(nullptr), quals(QualNone) {}
    QualType(const Type* t, unsigned q = QualNone) : type(t), quals(q) {}
    bool operator==(const QualType& o) const { return type == o.type && quals == o.quals; }
    bool operator!=(const QualType& o) const { return !(*this == o); }
};

enum class TypeKind {
    Void, Bool, Char, SChar, UChar, WChar, Char8, Char16, Char32,
    Short, UShort, Int, UInt, Long, ULong, LongLong, ULongLong, Int128, UInt128,
    Float16, Float, Double, LongDouble, Float128, NullPtr,
    LastScalar = NullPtr,
    Complex,       // element
    Atomic,        // element: `_Atomic(T)`, not `std::atomic<T>`, which is a class. In C++ only Clang has it. Its own quals stand around it
    Vector,        // element, count (in elements)
    Pointer,       // element
    LValueRef,     // element
    RValueRef,     // element
    Array,         // element, count; count 0 with unsized = true is T[]
    FunctionProto, // function
    MemberPointer, // member_of, element (a FunctionProto makes it a pointer to member function)
    Record,        // record
    Enum,          // enumeration
    TemplateParam, // count is the index; only inside Function::pattern, for mangling
    PackExpansion, // element: `Box<Ts>...`, as a parameter or a template argument; only inside Function::pattern
    Auto,          // a deduced result, `auto` or `auto*`; only inside Function::pattern
    DecltypeAuto,  // the same for `decltype(auto)`
};

// Interned by Context: a type written the same way twice is the same pointer. Two pointers can still be one type, since
// function types keep the qualifiers written on their parameters: compare with same_type().
struct Type {
    TypeKind kind;
    QualType element;
    uint64_t count;
    bool unsized;
    const FunctionType* function;
    const Record* member_of;
    const Record* record;
    const Enum* enumeration;
};

enum class CallConv { Default, Cdecl, Stdcall, Fastcall, Thiscall, Vectorcall, SysV64, Win64 };
enum class RefQual { None, LValue, RValue };

struct FunctionType {
    QualType result;
    // As written: Microsoft names tell `int* const` from `int*`, although it is the same function type. A parameter
    // written as an array is `T* const` here, one written as a function is a pointer to it.
    std::vector<QualType> params;
    bool variadic = false;
    bool is_noexcept = false;
    CallConv conv = CallConv::Default;
    unsigned this_quals = QualNone; // of a member function: const, volatile, restrict (`void f() __restrict`), unaligned
    RefQual ref_qual = RefQual::None;
};

enum class Tag { Struct, Class, Union };

struct TemplateArg {
    enum Kind {
        TypeArg, Integral, FunctionAddress, VariableAddress, NullPointer, Template, Pack,
        ParamValue, // the value of the function template's own parameter `value`: N in Array<T, N>; only in a pattern
    };
    Kind kind = TypeArg;
    // TypeArg: the type. A value: the type of the template's parameter, so a reference for `template <int& R>`.
    // Pack: null for a pack of types or templates, else the type of its values (it matters when the pack is empty).
    QualType type;
    // A value whose parameter is declared with `auto`, or an empty pack of such: some names say the type of the value then. With
    // unlike_param, if it is not `auto` alone: `auto*`, `auto&`, `decltype(auto)`, `C auto`.
    bool deduced_type = false;
    // Set where the argument does not show what its parameter is, and nothing else here says it: a type whose parameter has a
    // concept, `template <C T>`; a template whose own parameters are others than those asked for, V for `template <class...> class`
    // with `template <class T> struct V`; a value whose type depends on another parameter, `template <class T, T V>` or
    // `template <class T, enable_if_t<..., int> = 0>`; an empty pack of such values, of templates, or of types with a concept. Clang from 18 and GCC from 14 on write some of those parameters into the names of function templates,
    // which are then declined; GCC not those of values. Whoever fills in the model has to set it: without it those names are wrong, and nothing says so.
    bool unlike_param = false;
    // Integral: a value that `type` can have. One above the highest int64_t is stored with the same bits.
    // ParamValue: the index.
    int64_t value = 0;
    const Function* function = nullptr;
    const Variable* variable = nullptr;
    std::string name; // Template: the template's name, in `scope`
    const struct Scope* scope = nullptr;
    Tag tag = Tag::Struct; // Template: what it was declared as
    std::vector<std::string> abi_tags; // Template
    std::vector<TemplateArg> pack;
};

enum class ScopeKind { Namespace, InlineNamespace, Record, Enum, Function };

// Where a name lives. A null scope is the global namespace. An empty namespace name is an anonymous namespace.
// In a function: declared directly in its outermost block, and the first of its name there. The names of others hold a
// number that only the compiler knows.
struct Scope {
    ScopeKind kind = ScopeKind::Namespace;
    const Scope* parent = nullptr;
    std::string name;                // namespaces
    const Record* record = nullptr;  // ScopeKind::Record
    const Enum* enumeration = nullptr;
    const Function* function = nullptr;
    std::vector<std::string> abi_tags; // of an inline namespace, such as std::__cxx11
};

enum class Access { Public, Protected, Private };

enum class Operator {
    None, New, NewArray, Delete, DeleteArray, Plus, Minus, Star, Slash, Percent, Caret, Amp, Pipe, Tilde, Exclaim,
    Equal, Less, Greater, PlusEqual, MinusEqual, StarEqual, SlashEqual, PercentEqual, CaretEqual, AmpEqual, PipeEqual,
    LessLess, GreaterGreater, LessLessEqual, GreaterGreaterEqual, EqualEqual, ExclaimEqual, LessEqual, GreaterEqual,
    Spaceship, AmpAmp, PipePipe, PlusPlus, MinusMinus, Comma, ArrowStar, Arrow, Call, Subscript, Coawait,
};

enum class FunctionKind { Free, Method, StaticMethod, Constructor, Destructor, Conversion, Literal };

// Who has the symbol of a function or variable, as far as the headers say.
enum class Symbol {
    InLibrary,   // whoever made the library, so link with it: only declared here, instantiated by `extern template`, or dllimport
    InUsers,     // each source file that uses it makes its own, so a library need not have one: an inline function or a template with its
                 // body here, or a constant with its value in the class. To reach it, compile a wrapper
    InEverybody, // every source file that includes the headers has it: defined here and not inline
    InEachFile,  // every source file that includes the headers has one of its own, which no other can link with: `static`, in an unnamed
                 // namespace, a constant in a namespace that is not `extern`, or with a type in it that only this file has. Also if
                 // it is deleted. There is no answer to what its symbol is. A wrapper calls it, or gives the address of the one in the wrapper's own file
    InNobody,    // deleted, consteval, pure virtual without a body (the virtual table leads to what overrides it), or a template or inline
                 // function whose body is not here. A library can have instantiated such a template all the same
};

struct Function {
    std::string name; // Literal: the suffix. Empty for constructors, destructors, conversions and operators
    const Scope* scope = nullptr;
    FunctionKind kind = FunctionKind::Free;
    Operator op = Operator::None;
    const FunctionType* type = nullptr;
    bool extern_c = false;
    Access access = Access::Public;
    bool is_virtual = false; // also set when it only overrides a virtual function
    bool is_pure = false;
    bool is_deleted = false; // for a destructor Record::dtor says it, too
    bool is_final = false;
    bool is_inline = false;
    bool is_implicit = false; // the `operator==` that a virtual `operator<=>(const T&) const = default` brings, see Record::methods
    // The class that alone declares it, as its friend (`friend bool operator==(const S&, const S&) { ... }`), and null if a declaration
    // outside of classes does so as well. C++ finds such a function only by its arguments. No symbol depends on it, but how a wrapper calls it.
    const Record* friend_of = nullptr;
    bool is_template = false; // a specialization: template_args and pattern are set
    std::vector<TemplateArg> template_args;
    // The signature as the template declares it, with TemplateParam types. Null when the model cannot express it (an
    // array bound or decltype that depends on a parameter, constraints...): then only link_name gives a symbol, or a
    // Microsoft target, whose names contain nothing of it but a deduced result.
    // Not only for templates: with deduced_result it has the result as it is written.
    const FunctionType* pattern = nullptr;
    // The result is declared with auto or decltype(auto) and nothing after it says the type. `type` has the real one.
    // If that has ABI tags (std::string of libstdc++ has), the body decides whether names have them. Give the link_name of
    // functions and variables with a class of this function in their name or type, and for GCC of this function and its variables.
    // What compilers make by themselves (type info, tables, guards) has no link_name, and a guard does not follow that of its
    // variable: there is no answer unless the function gets a written result type.
    bool deduced_result = false;
    std::vector<std::string> abi_tags; // [[gnu::abi_tag]] on the declaration itself, never the ones its type implies
    std::string link_name; // an asm label, or the exact symbol when a front end already knows it
    Symbol symbol = Symbol::InLibrary; // names only ask whether it is InEachFile, and wrappers nothing
};

struct Variable {
    std::string name;
    const Scope* scope = nullptr;
    QualType type;
    bool extern_c = false;
    Access access = Access::Public;
    bool is_thread_local = false;
    bool no_thread_wrapper = false; // with it: __thread, __declspec(thread) or C's _Thread_local. No code sets it, so C++ makes no wrapper
    std::vector<std::string> abi_tags;
    std::string link_name;
    Symbol symbol = Symbol::InLibrary; // as in Function
};

struct Field {
    std::string name; // empty: an anonymous struct or union member, or an unnamed bit-field
    QualType type;
    Access access = Access::Public;
    bool is_bitfield = false;
    unsigned bit_width = 0;
    unsigned align = 0; // alignas, 0 for none
    bool no_unique_address = false; // the attribute the compiler acts on: [[msvc::no_unique_address]] for Microsoft.
                                    // Only a class can share its room, so on other types it changes little: docs/compilers.md
    bool has_initializer = false;   // = value or {value} where it is declared
};

struct Base {
    const Record* record = nullptr;
    bool is_virtual = false;
    Access access = Access::Public;
};

enum class Special {
    Implicit,     // not written; the language decides whether it exists and what it does
    Defaulted,    // = default on its first declaration
    UserProvided, // written by hand
    Deleted,      // = delete
};

// A constructor or assignment that takes an object of its own class T.
struct CopyFunction {
    enum Takes { ConstRef, Ref, VolatileRef, ConstVolatileRef, Value, MovedRef, ConstMovedRef }; // MovedRef is T&&
    Takes takes = ConstRef;
    Special written = Special::UserProvided;
    bool is_template = false; // a template gives it, so C++ does not call it a copy or a move, and still it may be chosen
    // Of a constructor: declared in front of `T(const T&)`. For cl the last copy constructor says how the class is passed.
    bool before_usual = false;
    bool is_explicit = false; // of a constructor, see Record::copy_ctor_explicit
    Access access = Access::Public;
};

// What the constructors behind Record::has_other_ctors are.
enum class OtherCtors {
    Written,          // at least one can be used
    Deleted,          // all of them are `= delete`, which some compilers take for having none
    DeletedTemplates, // the same, and one is a template
};

enum class MemberPointersNeeded {
    AfterClass,  // or never
    InsideClass, // between the braces, as by sizeof or a static array of them
    BeforeClass, // below `struct C;`, as in a field of another class, or /vmg
};

// #pragma vtordisp(n) in force at the class: in front of which virtual bases it has four bytes that adjust `this` during construction.
enum class Vtordisps {
    Default, // no pragma: as Needed
    None,    // 0: only those that a base has already
    Needed,  // 1: where the class overrides a function of the base and has a constructor or destructor
    All,     // 2: every one that has a table for virtual functions
};

// Something in a class that is no function of it, and has the name of a virtual function that is declared later: a function
// template, a `using`, a nested class or enumeration, also one that is only declared. For Microsoft's ABI the function then stands
// where that name is. Friends and what is in an anonymous union do not count. Of the templates of conversions only one to a type
// that does not depend on its parameters does, for the conversion to that type: `template <class U = int> operator int()`.
struct EarlierName {
    enum What {
        Declared,
        Mentioned, // `struct f *p;`, a field that is the first to say that there is a class f, which is then none of this class
        // `using B::t;` or `using enum E;`, where t is no function and no function template: a type, an enumerator, a data member.
        Used,
    };
    const Function* function = nullptr; // the first virtual one of that name
    size_t before = 0;                  // the name stands in front of methods[before]; methods.size() is the end
    What what = Declared;
};

struct Record {
    std::string name; // empty for an unnamed record
    const Scope* scope = nullptr;
    Access access = Access::Public; // in the class around it, if there is one. Only the text of a wrapper asks: it has to name the class
    Tag tag = Tag::Struct;
    bool complete = false; // it is defined, and `bases`, `fields`, `methods` and
                           // `earlier_names` say all that it has: answers rely on that
    bool is_template = false;
    std::vector<TemplateArg> template_args;
    std::vector<std::string> abi_tags;

    std::vector<Base> bases;
    std::vector<Field> fields;
    // In declaration order: the vtable order comes from it. A virtual destructor is listed too, unless nobody wrote it.
    // Microsoft's order also depends on where a name is declared first, so a function that is not virtual belongs here if a
    // later virtual one has its name; and what is no function at all belongs in `earlier_names`.
    // A virtual `operator<=>(const T&) const = default` brings a virtual `operator==`, unless the class declares any operator== of its
    // own, also as a friend. List that one, too: as the last one for every compiler, and with `is_implicit`.
    std::vector<const Function*> methods;
    std::vector<EarlierName> earlier_names; // in the order of the source. Only Microsoft's ABI asks

    Special default_ctor = Special::Implicit;
    Special copy_ctor = Special::Implicit;
    Special move_ctor = Special::Implicit;
    Special copy_assign = Special::Implicit;
    Special move_assign = Special::Implicit;
    Special dtor = Special::Implicit;
    // Who may use them. A front end fills these and `friends` only if one of the six, or a CopyFunction, is not public; for every
    // other class the defaults are right. A class that holds or derives from this one takes a function that it cannot reach for a
    // deleted one. Derived classes reach a protected one, friends all, and so do the classes inside this one or inside a friend, at
    // any depth and also in a function: their `scope` says so.
    Access default_ctor_access = Access::Public;
    Access copy_ctor_access = Access::Public;
    Access move_ctor_access = Access::Public;
    Access copy_assign_access = Access::Public;
    Access move_assign_access = Access::Public;
    Access dtor_access = Access::Public;
    // Classes only. A class inside a friend that is a function reaches everything, too, which this cannot say: a front end has to refuse
    // one that holds or derives from this class.
    std::vector<const Record*> friends;
    // Constructors that are none of those above and below; templates, too. One that can be called without an argument is the default
    // one, also if it is a template. Inherited ones are not this class's.
    bool has_other_ctors = false;
    OtherCtors other_ctors = OtherCtors::Written; // only with has_other_ctors
    // Any constructor at all is `explicit`, also a default, copy or move one, and also one that is defaulted or deleted.
    bool has_explicit_ctor = false;
    // `explicit T(const T&)`, `explicit T(T&&)`; not `explicit(false)`. Nothing is passed by one: it cannot make the argument of `T& operator=(T)`.
    bool copy_ctor_explicit = false;
    bool move_ctor_explicit = false;
    // All that copy_ctor to move_assign cannot say. Those four are about `const T&` and `T&&`; here are the functions that take a
    // T in another way, such as `operator=(const volatile T&) = delete`, and those that templates give. A class that holds this
    // one is copied by whichever C++ chooses among all of them. `template <class U> T& operator=(U&&)` gives three: for Ref,
    // MovedRef and ConstMovedRef; leave out one that its constraints forbid. Of several templates that take the same
    // the library cannot tell which is more specialized or more constrained: list the one that is chosen, and for a constructor left
    // out say has_other_ctors. If the chosen constructor is explicit and another that takes the same is not, making the argument of
    // `operator=(T)` takes the other: a front end has to refuse such a class. Two in the list are ambiguous. They change no other rule: a function here
    // that is no template still keeps the compiler from writing a copy or a move of its own.
    // What has no place here: `volatile T&&`, an assignment only for a temporary (`operator=(...) &&`), and copies of which a `requires`
    // clause rules out every one. A front end has to refuse such a class.
    // For cl before C++20 the answers are those with /Zc:referenceBinding, or `T&` would take a temporary, too.
    std::vector<CopyFunction> more_copy_ctors;
    std::vector<CopyFunction> more_assigns;
    // An assignment is itself `const` or `volatile`, as in C++23's std::pair. A class with a field of this one that is const or
    // volatile is then declined: only here it could be assigned.
    bool has_qualified_assign = false;

    bool is_final = false;
    bool packed = false;    // __attribute__((packed))
    unsigned pack = 0;      // #pragma pack(n) in force, 0 for none
    unsigned align = 0;     // alignas, 0 for none
    bool empty_bases = false; // __declspec(empty_bases)
    Vtordisps vtordisps = Vtordisps::Default; // only Microsoft's ABI asks
    // For Windows with Microsoft's ABI: where the source first needed the size of a pointer to a member of this class, which decides
    // how many bytes all of them have. A wrong value here gives wrong pointers without an error. A field that is one, or a field or
    // base that holds one, is seen here and need not be said, unless the holder is an explicit specialization in front of the class
    // (`template <> struct Hold<C> {...};`): say BeforeClass then.
    // Which other uses need the size depends on the version of the compiler; docs/compilers.md lists examples, not all. To find
    // out, ask that compiler for `sizeof(void (C::*)())` behind the class and take the value with which layout_of() says the same: on
    // x64, for the classes where it matters, 8 is InsideClass, 16 AfterClass and 24 BeforeClass.
    MemberPointersNeeded member_pointers_needed = MemberPointersNeeded::AfterClass;
    bool trivial_abi = false; // [[clang::trivial_abi]]
    // With trivial_abi: its own copy and move constructors get their body outside the class, but before the classes that
    // hold one. Clang then passes this class in registers and those holders by address (seen in 7, 13, 20 and 21).
    bool copies_defined_early = false;
};

struct Enum {
    std::string name;
    const Scope* scope = nullptr;
    Access access = Access::Public; // as in Record
    bool scoped = false;
    QualType underlying; // always filled in: the front end knows it
    std::vector<std::string> abi_tags;
};

// Whether two types are one type in C++. Classes and enumerations are the same only if they are the same object.
// Conventions and noexcept are compared as written, although some targets and standards give them no meaning.
bool same_type(QualType a, QualType b);
// Whether two functions take the same parameters, which is what overloading and overriding look at: qualifiers of a
// parameter itself do not count, also not in the function types it refers to [dcl.fct].
bool same_parameters(const FunctionType& a, const FunctionType& b);

// The type as C++ writes it, for messages and to find a type or an overload: `char const*`, `int (*)(ns::S&)`, `std::vector<int>`. Names
// are said from outside of everything, without `::` in front and without inline namespaces, as Declaration::name has them; what is in an
// unnamed namespace or a function, by its name alone, so there two types can have one text. same_type() compares types. Without an answer: a class or enumeration that has no name.
Result<std::string> type_name(QualType type);

// Owns everything a description points to. Not thread safe while being built; read-only afterwards.
class Context {
public:
    Context();
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    const Type* scalar(TypeKind kind);
    const Type* pointer(QualType to);
    const Type* lvalue_ref(QualType to);
    const Type* rvalue_ref(QualType to);
    const Type* array(QualType of, uint64_t count);
    const Type* unsized_array(QualType of);
    const Type* complex(QualType of);
    const Type* atomic(QualType of);
    const Type* vector(QualType of, uint64_t count);
    const Type* member_pointer(const Record* of, QualType to);
    const Type* function(const FunctionType& signature);
    const Type* record(const Record* r);
    const Type* enumeration(const Enum* e);
    const Type* template_param(unsigned index);
    const Type* pack_expansion(QualType of);

    // Declarations are filled in by the caller after they are made, so that they can refer to each other.
    Record* new_record();
    Enum* new_enum();
    Function* new_function();
    Variable* new_variable();
    Scope* new_scope();
    // The scope for the members of a record; the same pointer each time.
    const Scope* scope_of(const Record* r);
    // The class of this name there that is not made from a template, or null.
    const Record* find_record(const Scope* scope, const std::string& name) const;

private:
    struct Store;
    const Type* intern(const Type& type);
    std::unique_ptr<Store> store_;
};

} // namespace linkrule
