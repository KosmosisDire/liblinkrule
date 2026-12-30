// Internal: pointers to members, for the questions in abi.hpp and for the names of template arguments. Which form a class
// has is member_pointer_form() in records.hpp.
#pragma once
#include "vtables.hpp"

namespace linkrule {

// The fields of a pointer to a data member of `of` or, with `function`, to a member function.
Result<std::vector<MemberPointerField>> member_pointer_fields(Records& all, const Record& of, bool function);
SizeAlign size_of_member_pointer(const std::vector<MemberPointerField>& fields);

// What is wrong is also in the context's error. `of` is the class in the type, the member's class is that or a base.
Result<MemberPointerValue> member_pointer_value(TableContext& context, const Record& of, const Function& function);
Result<MemberPointerValue> member_pointer_value(TableContext& context, const Record& of, const Record& in, uint64_t offset);

} // namespace linkrule
