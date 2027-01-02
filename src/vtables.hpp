// Internal: what the virtual tables of both ABIs are made from. Which function overrides which is in overriders.hpp.
#pragma once
#include <deque>
#include <map>
#include <memory>

#include "overriders.hpp"

namespace linkrule {

// How far a base is from a class around it: `offset` bytes from the class, or from the start of the virtual base where the
// way leads through one (the last one counts), since only the object knows where that is.
struct Shift {
    const Record* virtual_base = nullptr;
    int64_t offset = 0;
    bool empty() const { return !virtual_base && !offset; }
};

// Everything one question about virtual tables works with. A class whose layout or traits are not known, and what no rule is
// known for, is remembered in `error`; the first one wins, and what comes out after it does not matter.
class TableContext {
public:
    explicit TableContext(Records& all) : records(all), abi(all.abi()), owned(new Owned()) {}

    Records& records;
    const Abi& abi;
    bool failed = false;
    Error error = Error();

    const AbiFacts& facts() const { return abi.facts; }
    int64_t pointer() const { return abi.facts.pointer_size; }
    void fail(const Error& e) {
        if (!failed) error = e;
        failed = true;
    }
    const ClassLayout& layout(const Record& r);

    // The virtual functions of a class in declaration order. If its destructor is virtual and nobody wrote it, it is the
    // last: it is made here.
    const std::vector<const Function*>& functions(const Record& r);
    std::shared_ptr<const void> made() const { return owned; }
    bool has_made(const Function& f) const; // one of those, which is gone after the question unless the answer has made()
    QualType type_of(const Record& r); // the same
    // A class of the C++ runtime, of which nothing but the name is known.
    const Record& runtime_class(const char* space, const char* name);
    const Type* function_type(const FunctionType& f);
    std::deque<Type>& made_types() { return owned->types; }

    // The one function of `r` that has this signature, or null.
    const Function* same_in(const Record& r, const Function& f);
    bool is_deleted(const Record& r, const Function& f);

    // Between the classes that two functions return pointers or references to; empty if the pointer stays as it is.
    Shift result_shift(const Function& from, const Function& to);

private:
    struct Owned {
        std::deque<Function> functions;
        std::deque<FunctionType> signatures;
        std::deque<Scope> scopes;
        std::deque<Type> types;
        std::deque<Record> classes;
    };
    std::shared_ptr<Owned> owned;
    ClassLayout nothing_;
    std::map<const Record*, std::vector<const Function*>> functions_;
};

// The subobjects of a class with their places, in an object of that class or of one derived from it (`whole`), which
// decides where the virtual bases are.
struct PlacedSubobjects : Subobjects {
    // With `unmoved`, the places before empty bases were moved inside (ClassLayout::unmoved_base_offsets).
    PlacedSubobjects(TableContext& context, const Record& r, int64_t offset, const Record& whole, bool unmoved = false);

    std::vector<int64_t> offsets;

    const Record& record(size_t node) const { return *nodes[node].record; }
    size_t virtual_around(size_t node) const; // the nearest virtual base it is in, itself or another; 0 for none
    size_t primary_of(TableContext& context, size_t node) const; // the base whose vtable pointer the class at `node` shares, 0 for none
    // From a node to a base in it, whichever way.
    Shift shift(size_t from, size_t to) const;
    // Of a function of the class at `node`. For a destructor it is that of the whole class.
    Overrider overrider(TableContext& context, size_t node, const Function& f) const;
};

PointerStep add(int64_t offset);
PointerStep add_loaded(int64_t offset, unsigned size);
void append(PointerWay& way, int64_t offset); // an Add, if there is something to add

// Where the offset of a virtual base is. Itanium: in the vtable, from the address point. Microsoft: in the vbtable.
int64_t vbase_offset_place(TableContext& context, const Record& record, const Record& base);
int64_t vbtable_offset(TableContext& context, const Record& record, const Record* base);
// Microsoft: where the first entry of the vbtable leads, from the start of `record`: to the base that brought the pointer.
int64_t vbtable_start(TableContext& context, const Record& record);

// How to call `function` of `record` or a base of it. What is wrong is in the context's error. Any table that has the function will
// do for a call; `for_pointer` wants the one that C++'s pointer to member names, and fails if that is not known.
VirtualCall call_of(TableContext& context, const Record& record, const Function& function,
                    StructorVariant variant = StructorVariant::Complete, bool for_pointer = false);

// What virtual_call() answers, for rules that need it themselves.
Result<VirtualCall> way_to_call(Records& all, const Record& record, const Function* function, StructorVariant variant);

// One per ABI. `record` has virtual functions or bases, and its layout is known.
VirtualTables itanium_tables(TableContext& context, const Record& record);
VirtualTables microsoft_tables(TableContext& context, const Record& record);
// For call_of(): `node` of `all` is the class that `function` belongs to.
VirtualCall itanium_call(TableContext& context, const PlacedSubobjects& all, size_t node, const Function& function, StructorVariant variant);
VirtualCall microsoft_call(TableContext& context, const PlacedSubobjects& all, size_t node, const Function& function, StructorVariant variant,
                           bool for_pointer);

} // namespace linkrule
