#include "linkrule/abi.hpp"

namespace linkrule {

Result<std::string> symbol_name(const Abi&, const Function&, StructorVariant) {
    return unsupported("symbol names are not implemented yet");
}

Result<std::string> symbol_name(const Abi&, const Variable&) {
    return unsupported("symbol names are not implemented yet");
}

} // namespace linkrule
