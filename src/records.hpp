// Internal: everything the rules work out about classes. One Records object lives for one query and works out each class
// once, however often the type being asked about uses it. Layouts are in layout*.cpp, traits in traits.cpp.
#pragma once
#include <map>
#include <memory>
#include <set>

#include "linkrule/abi.hpp"

namespace linkrule {

// What a class inherits, which decides how Microsoft represents and names pointers to its members: the value is also the
// number of extra 4-byte offsets in a pointer to a member function. Unknown is a class that is not complete.
enum class Inheritance { Single, Multiple, Virtual, Unknown };
Inheritance inheritance_of(const Record& record);
bool has_virtual_bases(const Record& record);     // also those of its bases
bool has_virtual_functions(const Record& record); // the same
// Adds the class and all its bases; false when one was there already.
bool collect_bases(const Record& record, std::set<const Record*>& out);

// The class behind a type, through any arrays; null for everything else.
const Record* record_of(QualType type);

class Records {
public:
    explicit Records(const Abi& abi) : abi_(abi), facts_(abi.facts) {}

    const Abi& abi() const { return abi_; }
    const AbiFacts& facts() const { return facts_; }

    Result<SizeAlign> size_of(QualType type);
    const Result<RecordLayout>& layout(const Record& record);
    const Result<RecordTraits>& traits(const Record& record);

private:
    Result<RecordLayout> work_out_layout(const Record& record);
    Result<RecordTraits> work_out_traits(const Record& record);

    const Abi& abi_;
    const AbiFacts& facts_;
    std::map<const Record*, std::unique_ptr<Result<RecordLayout>>> layouts_; // null while being worked out
    std::map<const Record*, std::unique_ptr<Result<RecordTraits>>> traits_;
};

} // namespace linkrule
