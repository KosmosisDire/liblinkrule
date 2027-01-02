#include "evidence.hpp"
#include "names.hpp"
#include "records.hpp"

namespace linkrule {

namespace {
uint32_t rotate_left(uint32_t x, unsigned n) { return (x << n) | (x >> (32 - n)); }

// RFC 1321, as lowercase hexadecimal.
std::string md5(std::string data) {
    static const uint32_t kAdd[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const unsigned kShift[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};

    const uint64_t bits = static_cast<uint64_t>(data.size()) * 8;
    data += '\x80';
    while (data.size() % 64 != 56) data += '\0';
    for (unsigned i = 0; i < 8; ++i) data += static_cast<char>((bits >> (8 * i)) & 0xff);

    uint32_t state[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    for (size_t block = 0; block < data.size(); block += 64) {
        uint32_t word[16];
        for (unsigned i = 0; i < 16; ++i) {
            word[i] = 0;
            for (unsigned b = 0; b < 4; ++b)
                word[i] |= static_cast<uint32_t>(static_cast<unsigned char>(data[block + i * 4 + b])) << (8 * b);
        }
        uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
        for (unsigned i = 0; i < 64; ++i) {
            const unsigned round = i / 16;
            const uint32_t mix = round == 0   ? (b & c) | (~b & d)
                                 : round == 1 ? (d & b) | (~d & c)
                                 : round == 2 ? b ^ c ^ d
                                              : c ^ (b | ~d);
            const unsigned from = round == 0 ? i : round == 1 ? 5 * i + 1 : round == 2 ? 3 * i + 5 : 7 * i;
            const uint32_t next = b + rotate_left(a + mix + kAdd[i] + word[from % 16], kShift[round][i % 4]);
            a = d;
            d = c;
            c = b;
            b = next;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
    }
    std::string hex;
    for (uint32_t s : state)
        for (unsigned i = 0; i < 4; ++i) {
            hex += "0123456789abcdef"[(s >> (8 * i + 4)) & 15];
            hex += "0123456789abcdef"[(s >> (8 * i)) & 15];
        }
    return hex;
}


// The C name of a __vectorcall function is f@@N, N being the bytes of its arguments in whole words.
Result<std::string> vectorcall_c_name(Records& all, const Function& f) {
    uint64_t bytes = 0;
    for (QualType p : f.type->params) {
        Result<SizeAlign> layout = all.size_of(p);
        if (!layout) return layout.error();
        bytes += round_up(layout->size, all.facts().pointer_size);
    }
    return f.name + "@@" + std::to_string(bytes);
}
} // namespace

Error only_in_its_file() { return unsupported("each source file has this for itself, so it has no symbol to link with: only a wrapper can reach it"); }

std::string with_prefix(const Abi& abi, const std::string& symbol) {
    return abi.facts.underscore_prefix ? "_" + symbol : symbol;
}

bool has_plain_name(const AbiFacts& facts, const Function& f) {
    if (f.extern_c) return true;
    if (f.scope || f.kind != FunctionKind::Free || f.op != Operator::None || f.is_template) return false;
    if (f.name == "main") return true;
    return facts.windows_entry_points &&
           (f.name == "wmain" || f.name == "WinMain" || f.name == "wWinMain" || f.name == "DllMain");
}

Result<bool> check_thread_local(const Abi& abi, const Variable& v) {
    if (!v.is_thread_local || !abi.facts.thread_locals_emulated) return true;
    return unsupported("a thread_local variable where the compiler may emulate them, which changes its symbol");
}

Result<bool> check_integral(Records& all, const TemplateArg& a) {
    const Type* t = a.type.type;
    if (t && t->kind == TypeKind::Enum) t = t->enumeration->underlying.type;
    if (!t) return invalid("a template argument or its enumeration has no type");
    Result<SizeAlign> layout = all.size_of(QualType(t));
    if (!layout) return layout.error();
    bool is_signed = false;
    switch (t->kind) {
    case TypeKind::SChar:
    case TypeKind::Short:
    case TypeKind::Int:
    case TypeKind::Long:
    case TypeKind::LongLong:
    case TypeKind::Int128: is_signed = true; break;
    case TypeKind::Char: is_signed = all.facts().char_signed; break;
    case TypeKind::WChar: is_signed = all.facts().wchar_signed; break;
    default: break;
    }
    const uint64_t bits = t->kind == TypeKind::Bool ? 1 : layout->size * 8;
    if (bits == 64 || (bits > 64 && (is_signed || a.value >= 0))) return true;
    const int64_t end = bits > 64 ? 0 : static_cast<int64_t>(1) << (is_signed ? bits - 1 : bits);
    if (a.value >= end || a.value < (is_signed ? -end : 0)) return invalid("a template argument that its type cannot hold");
    return true;
}

Result<std::string> symbol_of(Records& all, const std::vector<NamePiece>& pieces) {
    const Abi& abi = all.abi();
    if (abi.facts.cxx_abi == CxxAbi::Itanium) {
        Result<std::string> name = itanium_name(all, pieces);
        return name ? Result<std::string>(with_prefix(abi, "_Z" + *name)) : name;
    }
    if (abi.facts.pointer_size != 8) return unsupported("Microsoft names for 32-bit targets");
    Result<std::string> name = microsoft_name(all, pieces);
    if (!name) return name;
    const std::string symbol = "?" + *name;
    return symbol.size() <= abi.facts.longest_name ? symbol : microsoft_hash(symbol);
}
std::string microsoft_hash(const std::string& name) { return "??@" + md5(name) + "@"; }

Result<std::string> name_of(Records& all, const Function& f, StructorVariant variant) {
    const Abi& abi = all.abi();
    if (f.symbol == Symbol::InEachFile) return f.is_deleted ? unsupported("each source file has this for itself, and it is deleted") : only_in_its_file();
    if (!f.link_name.empty()) return f.link_name;
    if (!f.type) return invalid("the function has no type");
    const bool plain = has_plain_name(abi.facts, f);
    const bool is_named = f.op == Operator::None && f.kind != FunctionKind::Constructor && f.kind != FunctionKind::Destructor && f.kind != FunctionKind::Conversion;
    if (f.name.empty() && (plain || is_named)) return invalid("the function has no name");
    if (plain) {
        if (f.type->conv == CallConv::Vectorcall) {
            if (abi.facts.cxx_abi != CxxAbi::Microsoft || !abi.facts.has_vectorcall)
                return unsupported("__vectorcall for this target");
            return vectorcall_c_name(all, f);
        }
        if (abi.facts.pointer_size == 4 && f.type->conv != CallConv::Default && f.type->conv != CallConv::Cdecl)
            return unsupported("C names of 32-bit calling conventions");
        return with_prefix(abi, f.name);
    }
    if (f.kind == FunctionKind::Constructor && (variant == StructorVariant::Deleting || variant == StructorVariant::VectorDeleting))
        return invalid("a constructor has no deleting variant");
    return symbol_of(all, {NamePiece(NamePiece::Function, f, variant)});
}

Result<std::string> symbol_name(const Session& session, const Function& f, StructorVariant variant) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::Names)) return unverified(abi.target, Question::Names);
    return name_of(session.records(), f, variant);
}

Result<std::string> symbol_name(const Session& session, const Variable& v) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::Names)) return unverified(abi.target, Question::Names);
    if (v.symbol == Symbol::InEachFile) return only_in_its_file();
    if (!v.link_name.empty()) return v.link_name;
    if (v.name.empty()) return invalid("the variable has no name");
    const Result<bool> known = check_thread_local(abi, v);
    if (!known) return known.error();
    if (v.extern_c) return with_prefix(abi, v.name);
    if (!v.scope && abi.facts.cxx_abi == CxxAbi::Itanium) {
        // A global variable is its own symbol, unless ABI tags have to be part of the name.
        Result<std::string> name = itanium_name(session.records(), {NamePiece(v)});
        if (!name) return name;
        if (*name == std::to_string(v.name.size()) + v.name) return with_prefix(abi, v.name);
    }
    return symbol_of(session.records(), {NamePiece(v)});
}

} // namespace linkrule
