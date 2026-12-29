// Internal: everything the rules work out about classes. One Records object lives for one query and works out each class
// once, however often the type being asked about uses it. Layouts are in layout*.cpp, traits in traits.cpp.
#pragma once
#include <map>
#include <memory>
#include <set>

#include "linkrule/abi.hpp"

namespace linkrule {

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
