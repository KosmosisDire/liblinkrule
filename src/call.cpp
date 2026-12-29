#include "linkrule/abi.hpp"

namespace linkrule {

Result<CallPlan> call_plan(const Abi&, const FunctionType&, const Record*, const std::vector<QualType>&) {
    return unsupported("call plans are not implemented yet");
}

} // namespace linkrule
