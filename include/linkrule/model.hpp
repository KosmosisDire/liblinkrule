// The description of C and C++ declarations that every rule takes as input. Build it by hand, from a compiler's own
// symbols, or from headers with the headers module. It holds what was declared, never anything computed from a target.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace linkrule {

struct Type;
struct FunctionType;
struct Record;
struct Enum;
struct Function;
struct Variable;

enum Quals : unsigned { QualNone = 0, QualConst = 1, QualVolatile = 2, QualRestrict = 4 };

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
};

// Interned by Context: two equal types are the same pointer.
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
    std::vector<QualType> params;
    bool variadic = false;
    bool is_noexcept = false;
    CallConv conv = CallConv::Default;
    unsigned this_quals = QualNone; // of a member function: const, volatile
    RefQual ref_qual = RefQual::None;
};

struct TemplateArg {
    enum Kind { TypeArg, Integral, FunctionAddress, VariableAddress, NullPointer, Template, Pack };
    Kind kind = TypeArg;
    QualType type;      // TypeArg: the type. Integral: the type of the value
    int64_t value = 0;  // Integral; an unsigned value is stored with the same bits
    const Function* function = nullptr;
    const Variable* variable = nullptr;
    std::string name; // Template: the template's name, in `scope`
    const struct Scope* scope = nullptr;
    std::vector<TemplateArg> pack;
};

enum class ScopeKind { Namespace, InlineNamespace, Record, Enum, Function };

// Where a name lives. A null scope is the global namespace. An empty namespace name is an anonymous namespace.
struct Scope {
    ScopeKind kind = ScopeKind::Namespace;
    const Scope* parent = nullptr;
    std::string name;                // namespaces
    const Record* record = nullptr;  // ScopeKind::Record
    const Enum* enumeration = nullptr;
    const Function* function = nullptr;
};

enum class Access { Public, Protected, Private };

enum class Operator {
    None, New, NewArray, Delete, DeleteArray, Plus, Minus, Star, Slash, Percent, Caret, Amp, Pipe, Tilde, Exclaim,
    Equal, Less, Greater, PlusEqual, MinusEqual, StarEqual, SlashEqual, PercentEqual, CaretEqual, AmpEqual, PipeEqual,
    LessLess, GreaterGreater, LessLessEqual, GreaterGreaterEqual, EqualEqual, ExclaimEqual, LessEqual, GreaterEqual,
    Spaceship, AmpAmp, PipePipe, PlusPlus, MinusMinus, Comma, ArrowStar, Arrow, Call, Subscript, Coawait,
};

enum class FunctionKind { Free, Method, StaticMethod, Constructor, Destructor, Conversion, Literal };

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
    bool is_final = false;
    bool is_inline = false;
    bool is_template = false; // a specialization: template_args and pattern are set
    std::vector<TemplateArg> template_args;
    const FunctionType* pattern = nullptr; // the signature as the template declares it, with TemplateParam types
    std::string link_name; // an asm label, or the exact symbol when a front end already knows it
};

struct Variable {
    std::string name;
    const Scope* scope = nullptr;
    QualType type;
    bool extern_c = false;
    Access access = Access::Public;
    bool is_thread_local = false;
    std::string link_name;
};

struct Field {
    std::string name; // empty: an anonymous struct or union member, or an unnamed bit-field
    QualType type;
    Access access = Access::Public;
    bool is_bitfield = false;
    unsigned bit_width = 0;
    unsigned align = 0; // alignas, 0 for none
<<<<<<< HEAD
    bool no_unique_address = false;
=======
    bool no_unique_address = false; // the attribute the compiler acts on: [[msvc::no_unique_address]] for Microsoft
    bool has_initializer = false;   // = value or {value} where it is declared
>>>>>>> origin/main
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

enum class Tag { Struct, Class, Union };

struct Record {
    std::string name; // empty for an unnamed record
    const Scope* scope = nullptr;
    Tag tag = Tag::Struct;
    bool complete = false;
    bool is_template = false;
    std::vector<TemplateArg> template_args;

    std::vector<Base> bases;
    std::vector<Field> fields;
<<<<<<< HEAD
    std::vector<const Function*> methods; // in declaration order: the vtable order comes from it
=======
    // In declaration order: the vtable order comes from it. A virtual destructor is listed too.
    std::vector<const Function*> methods;
>>>>>>> origin/main

    Special default_ctor = Special::Implicit;
    Special copy_ctor = Special::Implicit;
    Special move_ctor = Special::Implicit;
    Special copy_assign = Special::Implicit;
    Special move_assign = Special::Implicit;
    Special dtor = Special::Implicit;
    bool has_other_ctors = false;

    bool is_final = false;
    bool packed = false;    // __attribute__((packed))
    unsigned pack = 0;      // #pragma pack(n) in force, 0 for none
    unsigned align = 0;     // alignas, 0 for none
    bool trivial_abi = false; // [[clang::trivial_abi]]
};

struct Enum {
    std::string name;
    const Scope* scope = nullptr;
    bool scoped = false;
    QualType underlying; // always filled in: the front end knows it
};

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
    const Type* vector(QualType of, uint64_t count);
    const Type* member_pointer(const Record* of, QualType to);
    const Type* function(const FunctionType& signature);
    const Type* record(const Record* r);
    const Type* enumeration(const Enum* e);
    const Type* template_param(unsigned index);

    // Declarations are filled in by the caller after they are made, so that they can refer to each other.
    Record* new_record();
    Enum* new_enum();
    Function* new_function();
    Variable* new_variable();
    Scope* new_scope();
    // The scope for the members of a record; the same pointer each time.
    const Scope* scope_of(const Record* r);

private:
    struct Store;
    const Type* intern(const Type& type);
    std::unique_ptr<Store> store_;
};

} // namespace linkrule
