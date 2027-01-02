#include "evidence.hpp"

#include <algorithm>
#include <map>

namespace linkrule {

namespace {
std::string compiler_text(Compiler c) {
    switch (c) {
    case Compiler::Msvc: return "MSVC";
    case Compiler::Clang: return "Clang";
    case Compiler::Gcc: return "GCC";
    case Compiler::AppleClang: return "Apple's Clang";
    }
    return "";
}

// A release is a major version, for MSVC a minor one.
int release_of(const Target& t) {
    return t.compiler == Compiler::Msvc ? t.compiler_major * 100 + t.compiler_minor : t.compiler_major;
}
std::string release_text(Compiler c, int release) {
    if (c != Compiler::Msvc) return std::to_string(release);
    return std::to_string(release / 100) + "." + (release % 100 < 10 ? "0" : "") + std::to_string(release % 100);
}

std::string mode_text(const Flags& flags) {
    return flags.permissive == Flag::Default ? "" : flags.permissive == Flag::On ? " with /permissive" : " with /permissive-";
}

std::string listed(const std::vector<std::string>& items) {
    std::string s;
    for (size_t i = 0; i < items.size(); ++i) s += (!i ? "" : i + 1 < items.size() ? ", " : " and ") + items[i];
    return s;
}

template <class T> bool has(const std::vector<T>& all, const T& one) { return std::find(all.begin(), all.end(), one) != all.end(); }
bool same_mode(const Confirmed& row, const Target& t, int cxx_std) { return is_permissive(row.flags, cxx_std) == is_permissive(t.flags, cxx_std); }
bool answers(const Confirmed& row, Question q) { return has(row.ran, q) || has(row.compiled, q); }

// "5 to 9, 11 and 12"
std::string releases(Compiler c, std::vector<std::pair<int, int>> ranges) {
    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<int, int>> joined;
    for (const std::pair<int, int>& r : ranges) {
        if (!joined.empty() && r.first <= joined.back().second + 1) joined.back().second = std::max(joined.back().second, r.second);
        else joined.push_back(r);
    }
    std::vector<std::string> texts;
    for (const std::pair<int, int>& r : joined)
        texts.push_back(release_text(c, r.first) +
                        (r.first == r.second ? "" : (r.second == r.first + 1 ? " and " : " to ") + release_text(c, r.second)));
    return listed(texts);
}
} // namespace

// Every release and every standard in a row was seen; what was not is in no row. Only cl 19.35, 37, 39 and 41 were not: both
// neighbours of each were, and give the same answers for them. The rows are checked against what the runs
// covered (verify/covered.txt), and a row that claims more fails.
const std::vector<Confirmed>& confirmed() {
    // What each kind of answer needs from the checks is `ANSWERS` in verify/run.py.
    const std::vector<Question> kNothing;
    const std::vector<Question> kPrograms = {Question::Scalars,      Question::Layout,   Question::Calls, Question::VirtualTables,
                                             Question::VirtualCalls, Question::TypeInfo};
    const std::vector<Question> kSymbols = {Question::Names, Question::SpecialNames}; // nothing about them could run
    // Of a target whose programs run nowhere here.
    const std::vector<Question> kCompiled = {Question::Scalars,      Question::Layout,        Question::Names,
                                             Question::SpecialNames, Question::VirtualTables, Question::TypeInfo};
    const std::vector<Question> kLlvm = {Question::LlvmViews}; // in rows of its own: it needs LLVM as well as the compiler
    const std::vector<Question> kMemberConstants = {Question::MemberPointers}; // how one is used takes a program
    const std::vector<Question> kObjects = {Question::Lifetime, Question::MemberPointers, Question::MemberPointerUse};
    // Of cl with the setting of /permissive that it does not have by itself.
    std::vector<Question> with_flag = kPrograms;
    with_flag.insert(with_flag.end(), kObjects.begin(), kObjects.end());
    with_flag.insert(with_flag.end(), kLlvm.begin(), kLlvm.end());
    Flags strict, permissive;
    strict.permissive = Flag::Off;
    permissive.permissive = Flag::On;
    static const std::vector<Confirmed> table = {
        {"x86_64-windows-msvc", Compiler::Msvc, 1943, 1944, {14, 17}, with_flag, kSymbols, strict},
        {"x86_64-windows-msvc", Compiler::Msvc, 1950, 1950, {14, 17}, with_flag, kSymbols, strict},
        {"x86_64-windows-msvc", Compiler::Msvc, 1952, 1952, {14, 17}, with_flag, kSymbols, strict},
        {"x86_64-windows-msvc", Compiler::Msvc, 1943, 1944, {20}, with_flag, kSymbols, permissive},
        {"x86_64-windows-msvc", Compiler::Msvc, 1950, 1950, {20}, with_flag, kSymbols, permissive},
        {"x86_64-windows-msvc", Compiler::Msvc, 1952, 1952, {20}, with_flag, kSymbols, permissive},
        {"x86_64-windows-msvc", Compiler::Msvc, 1929, 1929, {14, 17, 20}, kPrograms, kSymbols},
        {"x86_64-windows-msvc", Compiler::Msvc, 1930, 1942, {14, 17, 20}, kPrograms, kSymbols},
        {"x86_64-windows-msvc", Compiler::Msvc, 1943, 1944, {14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-windows-msvc", Compiler::Msvc, 1950, 1950, {14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-windows-msvc", Compiler::Msvc, 1952, 1952, {14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-windows-msvc", Compiler::Clang, 7, 9, {11, 14, 17}, kNothing, kCompiled},
        {"x86_64-windows-msvc", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kNothing, kCompiled},
        {"x86_64-windows-msvc", Compiler::Clang, 13, 19, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-windows-msvc", Compiler::Clang, 20, 20, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-windows-msvc", Compiler::Clang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-windows-msvc", Compiler::Clang, 22, 22, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-windows-gnu", Compiler::Gcc, 13, 13, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-windows-gnu", Compiler::Gcc, 15, 15, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-windows-gnu", Compiler::Clang, 7, 9, {11, 14, 17}, kNothing, kCompiled},
        {"x86_64-windows-gnu", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kNothing, kCompiled},
        {"x86_64-windows-gnu", Compiler::Clang, 13, 19, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-windows-gnu", Compiler::Clang, 20, 20, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-windows-gnu", Compiler::Clang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-windows-gnu", Compiler::Clang, 22, 22, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-linux-gnu", Compiler::Gcc, 5, 6, {11, 14}, kPrograms, kSymbols},
        {"x86_64-linux-gnu", Compiler::Gcc, 7, 9, {11, 14, 17}, kPrograms, kSymbols},
        {"x86_64-linux-gnu", Compiler::Gcc, 10, 10, {11, 14, 17, 20}, kPrograms, kSymbols},
        {"x86_64-linux-gnu", Compiler::Gcc, 11, 16, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-linux-gnu", Compiler::Clang, 7, 9, {11, 14, 17}, kPrograms, kSymbols},
        {"x86_64-linux-gnu", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kPrograms, kSymbols},
        {"x86_64-linux-gnu", Compiler::Clang, 13, 22, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"aarch64-linux-gnu", Compiler::Gcc, 7, 9, {11, 14, 17}, kPrograms, kSymbols},
        {"aarch64-linux-gnu", Compiler::Gcc, 10, 10, {11, 14, 17, 20}, kPrograms, kSymbols},
        {"aarch64-linux-gnu", Compiler::Gcc, 11, 16, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"aarch64-linux-gnu", Compiler::Clang, 11, 12, {11, 14, 17, 20}, kPrograms, kSymbols},
        {"aarch64-linux-gnu", Compiler::Clang, 13, 22, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-linux-musl", Compiler::Gcc, 14, 14, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"aarch64-macos", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-macos", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-macos", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-macos", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-macos", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-macos", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-macos", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"x86_64-macos", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-android", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-android", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-ios", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-ios", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-ios", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-ios", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-linux-musl", Compiler::Gcc, 14, 14, {11, 14, 17, 20, 23}, kPrograms, kSymbols},
        {"aarch64-windows-msvc", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"aarch64-windows-msvc", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-android", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-android", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kCompiled},
        {"x86_64-windows-msvc", Compiler::Msvc, 1929, 1929, {14, 17, 20}, kLlvm, kNothing},
        {"x86_64-windows-msvc", Compiler::Msvc, 1930, 1942, {14, 17, 20}, kLlvm, kNothing},
        {"x86_64-windows-msvc", Compiler::Msvc, 1943, 1944, {14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-windows-msvc", Compiler::Msvc, 1950, 1950, {14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-windows-msvc", Compiler::Msvc, 1952, 1952, {14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-windows-msvc", Compiler::Clang, 7, 9, {11, 14, 17}, kNothing, kLlvm},
        {"x86_64-windows-msvc", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kNothing, kLlvm},
        {"x86_64-windows-msvc", Compiler::Clang, 13, 19, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"x86_64-windows-msvc", Compiler::Clang, 20, 20, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-windows-msvc", Compiler::Clang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"x86_64-windows-msvc", Compiler::Clang, 22, 22, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-windows-gnu", Compiler::Gcc, 13, 13, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-windows-gnu", Compiler::Gcc, 15, 15, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-windows-gnu", Compiler::Clang, 7, 9, {11, 14, 17}, kNothing, kLlvm},
        {"x86_64-windows-gnu", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kNothing, kLlvm},
        {"x86_64-windows-gnu", Compiler::Clang, 13, 19, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"x86_64-windows-gnu", Compiler::Clang, 20, 20, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-windows-gnu", Compiler::Clang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"x86_64-windows-gnu", Compiler::Clang, 22, 22, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-linux-gnu", Compiler::Gcc, 5, 6, {11, 14}, kLlvm, kNothing},
        {"x86_64-linux-gnu", Compiler::Gcc, 7, 9, {11, 14, 17}, kLlvm, kNothing},
        {"x86_64-linux-gnu", Compiler::Gcc, 10, 10, {11, 14, 17, 20}, kLlvm, kNothing},
        {"x86_64-linux-gnu", Compiler::Gcc, 11, 16, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-linux-gnu", Compiler::Clang, 7, 9, {11, 14, 17}, kLlvm, kNothing},
        {"x86_64-linux-gnu", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kLlvm, kNothing},
        {"x86_64-linux-gnu", Compiler::Clang, 13, 22, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"aarch64-linux-gnu", Compiler::Gcc, 7, 9, {11, 14, 17}, kLlvm, kNothing},
        {"aarch64-linux-gnu", Compiler::Gcc, 10, 10, {11, 14, 17, 20}, kLlvm, kNothing},
        {"aarch64-linux-gnu", Compiler::Gcc, 11, 16, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"aarch64-linux-gnu", Compiler::Clang, 11, 12, {11, 14, 17, 20}, kLlvm, kNothing},
        {"aarch64-linux-gnu", Compiler::Clang, 13, 22, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-linux-musl", Compiler::Gcc, 14, 14, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"aarch64-macos", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-macos", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-macos", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-macos", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-macos", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"x86_64-macos", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"x86_64-macos", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-macos", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-android", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-android", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-ios", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-ios", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-ios", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-ios", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"aarch64-linux-musl", Compiler::Gcc, 14, 14, {11, 14, 17, 20, 23}, kLlvm, kNothing},
        {"x86_64-android", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"x86_64-android", Compiler::Clang, 20, 22, {11, 14, 17, 20, 23}, kNothing, kLlvm},
        {"x86_64-windows-msvc", Compiler::Clang, 7, 9, {11, 14, 17}, kNothing, kMemberConstants},
        {"x86_64-windows-msvc", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kNothing, kMemberConstants},
        {"x86_64-windows-msvc", Compiler::Clang, 13, 19, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-windows-msvc", Compiler::Clang, 21, 22, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-windows-gnu", Compiler::Clang, 7, 9, {11, 14, 17}, kNothing, kMemberConstants},
        {"x86_64-windows-gnu", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kNothing, kMemberConstants},
        {"x86_64-windows-gnu", Compiler::Clang, 13, 19, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-windows-gnu", Compiler::Clang, 21, 22, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-macos", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-macos", Compiler::Clang, 20, 21, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-macos", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-macos", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-macos", Compiler::Clang, 20, 21, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-macos", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-android", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-android", Compiler::Clang, 20, 21, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-android", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-android", Compiler::Clang, 20, 21, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-ios", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-ios", Compiler::Clang, 20, 21, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-ios", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-ios", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-windows-msvc", Compiler::Clang, 18, 18, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"aarch64-windows-msvc", Compiler::Clang, 20, 21, {11, 14, 17, 20, 23}, kNothing, kMemberConstants},
        {"x86_64-windows-msvc", Compiler::Msvc, 1929, 1929, {14, 17, 20}, kObjects, kNothing},
        {"x86_64-windows-msvc", Compiler::Msvc, 1930, 1942, {14, 17, 20}, kObjects, kNothing},
        {"x86_64-windows-msvc", Compiler::Msvc, 1943, 1944, {14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-windows-msvc", Compiler::Msvc, 1950, 1950, {14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-windows-msvc", Compiler::Msvc, 1952, 1952, {14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-windows-msvc", Compiler::Clang, 20, 20, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-windows-gnu", Compiler::Gcc, 13, 13, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-windows-gnu", Compiler::Gcc, 15, 15, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-windows-gnu", Compiler::Clang, 20, 20, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-linux-gnu", Compiler::Gcc, 5, 6, {11, 14}, kObjects, kNothing},
        {"x86_64-linux-gnu", Compiler::Gcc, 7, 9, {11, 14, 17}, kObjects, kNothing},
        {"x86_64-linux-gnu", Compiler::Gcc, 10, 10, {11, 14, 17, 20}, kObjects, kNothing},
        {"x86_64-linux-gnu", Compiler::Gcc, 11, 16, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-linux-gnu", Compiler::Clang, 7, 9, {11, 14, 17}, kObjects, kNothing},
        {"x86_64-linux-gnu", Compiler::Clang, 10, 12, {11, 14, 17, 20}, kObjects, kNothing},
        {"x86_64-linux-gnu", Compiler::Clang, 13, 22, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"aarch64-linux-gnu", Compiler::Gcc, 7, 9, {11, 14, 17}, kObjects, kNothing},
        {"aarch64-linux-gnu", Compiler::Gcc, 10, 10, {11, 14, 17, 20}, kObjects, kNothing},
        {"aarch64-linux-gnu", Compiler::Gcc, 11, 16, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"aarch64-linux-gnu", Compiler::Clang, 11, 12, {11, 14, 17, 20}, kObjects, kNothing},
        {"aarch64-linux-gnu", Compiler::Clang, 13, 22, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-linux-musl", Compiler::Gcc, 14, 14, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"aarch64-linux-musl", Compiler::Gcc, 14, 14, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"aarch64-macos", Compiler::AppleClang, 21, 21, {11, 14, 17, 20, 23}, kObjects, kNothing},
        {"x86_64-macos", Compiler::AppleClang, 17, 17, {11, 14, 17, 20, 23}, kObjects, kNothing},
    };
    return table;
}

const char* question_name(Question question) {
    switch (question) {
    case Question::Scalars: return "built-in types";
    case Question::Layout: return "class layout";
    case Question::Calls: return "function calls";
    case Question::Lifetime: return "constructors, destructors and arrays";
    case Question::LlvmViews: return "LLVM views";
    case Question::Names: return "symbol names";
    case Question::SpecialNames: return "names of compiler-made symbols";
    case Question::VirtualTables: return "virtual tables";
    case Question::VirtualCalls: return "calls of virtual functions";
    case Question::TypeInfo: return "type info";
    case Question::MemberPointers: return "pointers to members";
    case Question::MemberPointerUse: return "uses of pointers to members";
    }
    return "";
}

bool is_permissive(const Flags& flags, int cxx_std) { return flags.permissive == Flag::Default ? cxx_std < 20 : flags.permissive == Flag::On; }

Seen how_seen(const std::vector<Confirmed>& table, const Target& target, Question question) {
    const std::string name = target_name(target);
    const int release = release_of(target);
    for (const Confirmed& row : table)
        if (row.compiler == target.compiler && row.first <= release && release <= row.last && has(row.standards, target.cxx_std) &&
            same_mode(row, target, target.cxx_std) && answers(row, question) && name == row.target)
            return has(row.ran, question) ? Seen::Ran : Seen::Compiled;
    return Seen::Never;
}
Seen how_seen(const Target& target, Question question) { return how_seen(confirmed(), target, question); }

namespace {
std::string built_with(const Target& t, const std::string& release) {
    return compiler_text(t.compiler) + " " + release + " on " + target_name(t) + " in C++" + std::to_string(t.cxx_std) + mode_text(t.flags);
}
} // namespace

std::string who_built(const Target& t) {
    return built_with(t, t.compiler == Compiler::Msvc ? release_text(t.compiler, release_of(t)) : std::to_string(t.compiler_major) + "." + std::to_string(t.compiler_minor));
}

Error unverified(const Target& t, Question question) {
    const std::string name = target_name(t);
    const int release = release_of(t);
    std::map<int, bool> standards; // in order
    std::map<Compiler, std::vector<std::pair<int, int>>> here, here_so; // in any standard, and in this one
    std::vector<std::string> elsewhere;
    for (const Confirmed& row : confirmed()) {
        if (!answers(row, question)) continue;
        if (name != row.target) {
            if (row.compiler == t.compiler && !has(elsewhere, std::string(row.target))) elsewhere.push_back(row.target);
            continue;
        }
        here[row.compiler].push_back(std::make_pair(row.first, row.last));
        if (has(row.standards, t.cxx_std) && same_mode(row, t, t.cxx_std)) here_so[row.compiler].push_back(std::make_pair(row.first, row.last));
        if (row.compiler == t.compiler && row.first <= release && release <= row.last)
            for (int std : row.standards)
                if (same_mode(row, t, std)) standards[std] = true;
    }
    std::vector<std::string> seen;
    if (!standards.empty()) {
        for (const std::pair<const int, bool>& s : standards) seen.push_back(std::to_string(s.first));
        seen = {"in C++" + listed(seen)};
    } else if (here.count(t.compiler)) {
        const bool so = here_so.count(t.compiler) != 0;
        seen = {"with " + releases(t.compiler, (so ? here_so : here)[t.compiler]) + (so ? "" : t.flags.permissive == Flag::Default ? " in other standards" : " without that flag")};
    } else if (!here.empty()) {
        for (const std::pair<const Compiler, std::vector<std::pair<int, int>>>& c : here)
            seen.push_back("with " + compiler_text(c.first) + " " + releases(c.first, c.second));
    } else if (!elsewhere.empty()) {
        seen = {"on " + listed(elsewhere)};
    }
    return Error{Errc::Unverified, std::string(question_name(question)) + " for " + built_with(t, release_text(t.compiler, release)) +
                                       " were never confirmed: " + (seen.empty() ? "no compiler was asked" : "seen " + listed(seen)) +
                                       " (Target::accept_unverified skips this check)"};
}

} // namespace linkrule
