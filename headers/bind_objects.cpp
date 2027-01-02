// What is in object files and libraries: which symbols a linker finds there, and which function needs which.
#include <algorithm>
#include <functional>
#include <optional>

#include <llvm/Object/Archive.h>
#include <llvm/Object/ArchiveWriter.h>
#include <llvm/Object/COFF.h>
#include <llvm/Object/COFFImportFile.h>
#include <llvm/Object/ELFObjectFile.h>
#include <llvm/Object/MachO.h>
#include <llvm/Object/MachOUniversal.h>
#include <llvm/Object/ObjectFile.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>

#include "headers/bind.hpp"

namespace linkrule {
namespace bind {

namespace object = llvm::object;

namespace {
Error refused(const std::string& file, llvm::Error why) { return unsupported(file + ": " + llvm::toString(std::move(why))); }

template <class T> std::optional<T> value(llvm::Expected<T> from) {
    if (from) return std::move(*from);
    llvm::consumeError(from.takeError());
    return std::nullopt;
}

// Calls `look` for the object in a file, or for each in a static library.
Result<bool> each_object(const std::string& file, const std::function<void(const object::Binary&, const std::string&)>& look) {
    auto read = llvm::MemoryBuffer::getFile(file, /*IsText=*/false, /*RequiresNullTerminator=*/false);
    if (!read) return invalid(file + ": " + read.getError().message());
    auto binary = object::createBinary((*read)->getMemBufferRef());
    if (!binary) return refused(file, binary.takeError());
    const auto* const archive = llvm::dyn_cast<object::Archive>(binary->get());
    if (!archive) return look(**binary, file), true;
    llvm::Error wrong = llvm::Error::success();
    size_t number = 0;
    for (const auto& child : archive->children(wrong)) {
        auto member = child.getAsBinary();
        if (member) look(**member, file + "#" + std::to_string(number++));
        else llvm::consumeError(member.takeError()); // a list of names, or what another tool keeps there
    }
    if (wrong) return refused(file, std::move(wrong));
    return true;
}
} // namespace

// One function of a DLL, in an import library. Microsoft's have a format of their own for it, GNU's are made of plain object files, with a jump and the address.
static bool is_import(const object::SymbolicFile& member) {
    if (llvm::isa<object::COFFImportFile>(member)) return true;
    if (!llvm::isa<object::COFFObjectFile>(member)) return false;
    for (const auto& s : member.symbols()) {
        const std::optional<uint32_t> flags = value(s.getFlags());
        std::string name;
        llvm::raw_string_ostream out(name);
        if (llvm::Error wrong = s.printName(out)) llvm::consumeError(std::move(wrong));
        out.flush();
        if (flags && !(*flags & object::BasicSymbolRef::SF_Undefined) && llvm::StringRef(name).starts_with("__imp_")) return true;
    }
    return false;
}

Result<bool> add_symbols(const std::string& file, Symbols& to) {
    auto read = llvm::MemoryBuffer::getFile(file, false, false);
    if (!read) return invalid(file + ": " + read.getError().message());
    auto binary = object::createBinary((*read)->getMemBufferRef());
    if (!binary) return refused(file, binary.takeError());
    const auto take = [&](const object::SymbolicFile& from, bool shared) {
        const auto* const elf = llvm::dyn_cast<object::ELFObjectFileBase>(&from);
        const auto add = [&](const object::BasicSymbolRef& s) {
            const std::optional<uint32_t> flags = value(s.getFlags());
            if (!flags || !(*flags & (object::BasicSymbolRef::SF_Global | object::BasicSymbolRef::SF_Undefined))) return;
            std::string name;
            llvm::raw_string_ostream out(name);
            if (llvm::Error wrong = s.printName(out)) return llvm::consumeError(std::move(wrong));
            out.flush();
            if (!shared && (name.compare(0, 2, "_Z") == 0 || name.compare(0, 3, "__Z") == 0)) to.cxx = std::max(to.cxx, name.find("St3__1") == std::string::npos ? Cxx::Some : Cxx::Llvms);
            if (*flags & object::BasicSymbolRef::SF_Undefined || !(*flags & object::BasicSymbolRef::SF_Global)) return;
            (shared ? to.in_shared : to.in_static).insert(elf && shared ? name.substr(0, name.find('@')) : name);
        };
        if (elf && shared)
            for (const auto& s : elf->getDynamicSymbolIterators()) add(s);
        else
            for (const auto& s : from.symbols()) add(s);
    };
    if (const auto* const archive = llvm::dyn_cast<object::Archive>(binary->get())) {
        llvm::Error wrong = llvm::Error::success();
        for (const auto& child : archive->children(wrong)) {
            auto member = child.getAsBinary();
            if (!member) {
                llvm::consumeError(member.takeError());
                continue;
            }
            if (const auto* const one = llvm::dyn_cast<object::SymbolicFile>(member->get())) take(*one, is_import(*one));
        }
        if (wrong) return refused(file, std::move(wrong));
        return true;
    }
    if (const auto* const both = llvm::dyn_cast<object::MachOUniversalBinary>(binary->get())) {
        for (const auto& one : both->objects())
            if (auto slice = one.getAsObjectFile()) take(**slice, true);
            else return refused(file, slice.takeError());
        return true;
    }
    const auto* const one = llvm::dyn_cast<object::ObjectFile>(binary->get());
    if (!one) return unsupported(file + ": neither an object file nor a library");
    if (llvm::isa<object::COFFObjectFile>(one) && !one->isRelocatableObject()) return unsupported(file + ": a DLL. What a linker takes is its import library");
    take(*one, !one->isRelocatableObject());
    return true;
}

// Cuts an object file into its functions. Compilers that are told so (/Gy, -ffunction-sections) give each a section of its own; on a Mac, and in a library that
// was built without, several share one, and the next name begins the next function.
struct PartReader {
    const object::ObjectFile& from;
    const std::string file;
    std::vector<Uses::Part> parts;

    struct Section {
        std::map<uint64_t, size_t> starts; // the part that begins there
        std::string name;
        int parent = -1; // the section of the function that this belongs to, by its index
    };
    std::map<uint64_t, Section> sections;

    // cl's funclets and its names for places inside of a function are no functions of their own.
    static bool is_place(llvm::StringRef name) { return name.empty() || name[0] == '$' || name[0] == '.' || name.starts_with("?catch$") || name.starts_with("?dtor$") || name.starts_with("?filt$") || name.starts_with("?fin$"); }
    static bool matters(llvm::StringRef name) { return !name.starts_with(".debug") && !name.starts_with(".eh_frame") && !name.starts_with("__debug") && name != "__eh_frame" && name != "__compact_unwind" && name != ".llvm_addrsig"; }
    std::string place(uint64_t section, uint64_t part) const { return file + " " + std::to_string(section) + "+" + std::to_string(part); } // for what has no name

    static std::string behind(llvm::StringRef name) { // `X` of .text.X, .gcc_except_table.X, .xdata$X
        const size_t at = name.find_first_of(".$", 1);
        return at == llvm::StringRef::npos ? "" : name.substr(at + 1).str();
    }

    std::vector<Uses::Part> read() {
        const auto* const coff = llvm::dyn_cast<object::COFFObjectFile>(&from);
        for (const object::SectionRef& s : from.sections()) sections[s.getIndex()].name = value(s.getName()).value_or("").str();
        std::map<uint64_t, std::map<uint64_t, std::vector<std::string>>> names;
        for (const object::SymbolRef& s : from.symbols()) {
            const auto in = value(s.getSection());
            if (!in || *in == from.section_end()) continue;
            const uint64_t at = (*in)->getIndex();
            if (coff) {
                const object::COFFSymbolRef symbol = coff->getCOFFSymbol(s);
                const object::coff_aux_section_definition* const about = symbol.getSectionDefinition();
                if (about && about->Selection == llvm::COFF::IMAGE_COMDAT_SELECT_ASSOCIATIVE) sections[at].parent = about->getNumber(symbol.isBigObj()) - 1; // in the file the first is 1, and for LLVM 0
                if (about) continue;
            }
            const auto name = value(s.getName());
            const auto address = value(s.getAddress());
            if (!name || !address || is_place(*name)) continue;
            names[at][*address - (*in)->getAddress()].push_back(name->str());
        }
        std::map<std::string, int> functions; // by what stands behind .text
        for (auto& one : sections) {
            if (names.count(one.first) && llvm::StringRef(one.second.name).starts_with(".text")) functions.emplace(behind(one.second.name), static_cast<int>(one.first));
            auto& here = names[one.first];
            if (!here.count(0)) here[0]; // what is in front of the first name
            for (auto& start : here) {
                one.second.starts[start.first] = parts.size();
                start.second.push_back(place(one.first, start.first));
                parts.push_back({start.second, {}});
            }
        }
        for (auto& one : sections) {
            if (one.second.parent >= 0 || names[one.first].size() > 1 || names[one.first][0].size() > 1) continue;
            const auto owner = functions.find(behind(one.second.name));
            if (owner != functions.end() && !owner->first.empty()) one.second.parent = owner->second;
        }
        for (const object::SectionRef& s : from.sections()) {
            object::SectionRef about = s;
            if (const auto other = value(s.getRelocatedSection()); other && *other != from.section_end()) about = **other; // ELF keeps them apart
            const Section& section = sections[about.getIndex()];
            if (!matters(section.name)) continue;
            for (const object::RelocationRef& r : s.relocations()) uses_at(section, r);
        }
        return std::move(parts);
    }

    size_t part_at(const Section& section, uint64_t offset) const { return std::prev(section.starts.upper_bound(offset))->second; }

    void uses_at(const Section& section, const object::RelocationRef& r) {
        const auto parent = section.parent >= 0 ? sections.find(static_cast<uint64_t>(section.parent)) : sections.end();
        Uses::Part& user = parts[parent != sections.end() ? part_at(parent->second, 0) : part_at(section, r.getOffset())];
        const object::symbol_iterator symbol = r.getSymbol();
        if (symbol == from.symbol_end()) return;
        const auto name = value(symbol->getName());
        const auto in = value(symbol->getSection());
        const bool here = in && *in != from.section_end();
        if (name && !is_place(*name) && !(here && value((*in)->getName()) == *name)) user.uses.insert(name->str());
        else if (here) { // the section, or a place in it: how far is not said alike by all
            const auto found = sections.find((*in)->getIndex());
            if (found != sections.end()) for (const auto& start : found->second.starts) user.uses.insert(place(found->first, start.first));
        }
    }
};

Result<bool> Uses::add(const std::string& file) {
    files_.erase(file);
    std::vector<Part> all;
    const Result<bool> read = each_object(file, [&](const object::Binary& b, const std::string& name) {
        const auto* const o = llvm::dyn_cast<object::ObjectFile>(&b);
        if (!o) return;
        for (Part& p : PartReader{*o, name, {}, {}}.read()) all.push_back(std::move(p));
    });
    if (!read) return read;
    files_[file] = std::move(all);
    return true;
}

std::set<std::string> Uses::leading_to(const std::string& symbol, bool direct) const {
    std::map<std::string, std::vector<const Part*>> users;
    for (const auto& file : files_)
        for (const Part& p : file.second)
            for (const std::string& s : p.uses) users[s].push_back(&p);
    std::set<std::string> found;
    std::vector<std::string> left{symbol};
    for (const auto& file : files_) // one function can have several names: GCC on Linux calls a constructor C1, and the same code is C2 for the linker
        for (const Part& p : file.second)
            if (std::find(p.names.begin(), p.names.end(), symbol) != p.names.end()) left.insert(left.end(), p.names.begin(), p.names.end());
    while (!left.empty()) {
        const auto by = users.find(left.back());
        left.pop_back();
        if (by == users.end()) continue;
        for (const Part* p : by->second)
            for (const std::string& name : p->names)
                if (found.insert(name).second && !direct) left.push_back(name);
    }
    return found;
}

std::set<std::string> Uses::lacking() const {
    std::set<std::string> all;
    for (const auto& file : files_)
        for (const Part& p : file.second) all.insert(p.uses.begin(), p.uses.end());
    for (const auto& file : files_)
        for (const Part& p : file.second)
            for (const std::string& name : p.names) all.erase(name);
    return all;
}

Result<bool> write_archive(const std::string& file, const std::vector<std::string>& objects) {
    std::vector<llvm::NewArchiveMember> members;
    for (const std::string& o : objects) {
        auto member = llvm::NewArchiveMember::getFile(o, /*Deterministic=*/true);
        if (!member) return refused(o, member.takeError());
        member->MemberName = llvm::sys::path::filename(member->MemberName);
        members.push_back(std::move(*member));
    }
    const object::Archive::Kind kind = members.empty() ? object::Archive::K_GNU : members.front().detectKindFromObject();
    if (llvm::Error wrong = llvm::writeArchive(file, members, llvm::SymtabWritingMode::NormalSymtab, kind, /*Deterministic=*/true, /*Thin=*/false)) return refused(file, std::move(wrong));
    return true;
}

} // namespace bind
} // namespace linkrule
