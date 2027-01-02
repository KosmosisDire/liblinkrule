// The compiler of the library, as its user starts it: what its words mean to the reader of headers, and how it compiles, links and complains.
#include "headers/bind.hpp"

#include <algorithm>
#include <cstdlib>

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Process.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

#include "headers/saved.hpp"

namespace linkrule {
namespace bind {

using llvm::StringRef;

Said run(const std::vector<std::string>& words, unsigned seconds) {
    const auto program = llvm::sys::findProgramByName(words[0]);
    if (!program) return {-1, words[0] + " was not found"};
    llvm::SmallString<128> out;
    if (llvm::sys::fs::createTemporaryFile("linkrule-bind", "txt", out)) return {-1, "no temporary file can be made"};
    const std::vector<StringRef> all(words.begin(), words.end());
    const std::optional<StringRef> redirects[] = {StringRef(""), StringRef(out), StringRef(out)};
    std::string wrong;
    Said said{llvm::sys::ExecuteAndWait(*program, all, std::nullopt, redirects, seconds, 0, &wrong), ""};
    if (const auto text = llvm::MemoryBuffer::getFile(out, /*IsText=*/true)) said.text = (*text)->getBuffer().str();
    llvm::sys::fs::remove(out);
    said.text.erase(std::remove(said.text.begin(), said.text.end(), '\r'), said.text.end());
    if (!wrong.empty()) said.text += "\n" + words[0] + ": " + wrong;
    return said;
}

namespace {
const char kSorry[] = "sorry, unimplemented"; // GCC's other word for an error: its makers have not written that yet

// "/lib/a.h:3:5: error: ..." or "C:\\lib\\a.h(3): error C2065: ...": where it goes on behind the place in the code, or npos.
size_t behind_place(StringRef line) {
    const auto digits = [&](size_t at) { return line.find_first_not_of("0123456789", at); };
    for (size_t at = line.find_first_of(":("); at != StringRef::npos; at = line.find_first_of(":(", at + 1)) {
        const bool like_cl = line[at] == '(';
        size_t end = digits(at + 1);
        if (end == at + 1 || end == StringRef::npos) continue;
        const size_t more = line[end] == (like_cl ? ',' : ':') ? digits(end + 1) : end; // the column
        if (more != end && more != end + 1 && more != StringRef::npos) end = more;
        if (like_cl) {
            if (line[end] != ')') continue;
            end = line.find_first_not_of(' ', end + 1);
            if (end == StringRef::npos) continue;
        }
        if (line[end] == ':') return line.find_first_not_of(' ', end + 1);
    }
    return StringRef::npos;
}

// An error, or what one of the compiler's programs says of itself. Left out is what names or quotes code, which can have any words in it: notes,
// for which use of a template it is, lines of the source.
struct Complaint {
    StringRef text;
    bool in_code; // it is about a place there
};
std::vector<Complaint> complaints_in(StringRef text) {
    std::vector<Complaint> all;
    llvm::SmallVector<StringRef, 64> lines;
    text.split(lines, '\n');
    for (const StringRef line : lines) {
        if (line.empty() || ((line[0] == ' ' || line[0] == '\t') && !line.ltrim().starts_with("what():"))) continue;
        const size_t place = behind_place(line);
        if (place != StringRef::npos) {
            const StringRef said = line.drop_front(place);
            for (const char* one : {"error", "fatal error", "internal compiler error", kSorry})
                if (said.starts_with_insensitive(one)) all.push_back({said, true});
        } else if (!line.contains(": In ") && !line.starts_with("In file included")) {
            all.push_back({line, false});
        }
    }
    return all;
}
} // namespace

std::string computer_failed(const Said& said) {
    if (said.code == 0) return "";
    // Fatal errors that are about the code all the same: limits of the language's nesting, too many errors, #error. Any other fatal one is not.
    static const char* const of_code[] = {"C1003", "C1004", "C1009", "C1010", "C1012", "C1016", "C1017", "C1019", "C1020", "C1021", "C1026", "C1054", "C1055", "C1057", "C1061", "C1063", "C1064", "C1067", "C1070", "C1071", "C1073", "C1075",
                                          "C1091", "C1126", "C1128", "C1189", "C1201", "C1202", "C1903", "C1001", "template instantiation", "maximum depth", "too many errors", "recursion"};
    static const char* const of_computer[] = {"No space left on device", "not enough space on the disk", "out of memory", "virtual memory exhausted", "annot allocate memory", "bad_alloc", "Killed signal", "Killed (program", "Terminated signal", "Terminated (program", "unable to open output file", "ould not write", "error writing to",
                                              "error: unable to rename temporary", "Permission denied", "Input/output error", "error creating or communicating with child process", "Disk quota exceeded"};
    static const char* const of_crash[] = {"Segmentation fault", "Abort", "Illegal instruction", "Bus error", "Floating point exception", "Trace"};
    bool any_error = false;
    for (const Complaint& c : complaints_in(said.text)) {
        any_error |= c.in_code || c.text.contains_insensitive("error");
        // Clang about a program that it started: one that crashed has the code to thank for it, and what else ends it or keeps it from starting is not the code.
        const StringRef ended = c.in_code ? StringRef() : c.text.split("unable to execute command: ").second;
        if (!ended.empty() && std::none_of(std::begin(of_crash), std::end(of_crash), [&](const char* one) { return ended.starts_with(one); })) return c.text.trim().str();
        for (const char* one : {"error C2471:", "error C3859:"}) // of its own files, also at a place in the code
            if (c.text.contains(one)) return c.text.trim().str();
        for (const char* one : of_computer)
            if (!c.in_code && c.text.contains(one)) return c.text.trim().str();
        const size_t fatal = c.in_code && !c.text.starts_with_insensitive("fatal error") ? StringRef::npos : c.text.find_insensitive("fatal error");
        if (fatal != StringRef::npos && std::none_of(std::begin(of_code), std::end(of_code), [&](const char* one) { return c.text.drop_front(fatal).contains(one); })) return c.text.trim().str();
    }
    const StringRef text(said.text);
    if (!any_error) return "the compiler ended with " + std::to_string(said.code) + " and no error" + (text.trim().empty() ? "" : ": " + text.trim().substr(0, 300).str());
    return "";
}

bool compiler_broke(const Said& said) {
    const auto all = complaints_in(said.text);
    return said.code && std::any_of(all.begin(), all.end(), [](const Complaint& c) {
        return c.in_code ? c.text.starts_with_insensitive("internal compiler error") || c.text.starts_with("fatal error C1001")
                         : c.text.contains_insensitive("internal compiler error") || c.text.contains("fatal error C1001") || c.text.contains("frontend command failed");
    });
}

bool is_within(const std::string& file, const std::string& folder) {
    const auto parts = [](StringRef path, bool real) {
        llvm::SmallString<256> whole(path);
        if (!real || llvm::sys::fs::real_path(path, whole)) whole = path, (void)llvm::sys::fs::make_absolute(whole);
        llvm::sys::path::remove_dots(whole, /*remove_dot_dot=*/true);
        std::vector<std::string> all;
        for (auto i = llvm::sys::path::begin(whole); i != llvm::sys::path::end(whole); ++i) {
            if (llvm::sys::path::is_separator((*i)[0]) || *i == ".") continue;
#ifdef _WIN32
            all.push_back(i->lower());
#else
            all.push_back(i->str());
#endif
        }
        return all;
    };
    if (folder.empty()) return false;
    for (const bool real : {false, true}) { // as written first: a folder can hold links to files that are elsewhere
        const auto f = parts(file, real), d = parts(folder, real);
        if (f.size() > d.size() && std::equal(d.begin(), d.end(), f.begin())) return true;
    }
    return false;
}

Result<bool> take_away(const std::vector<std::string>& files) {
    for (const std::string& f : files)
        if (const std::error_code wrong = llvm::sys::fs::remove(f)) return invalid("cannot take away the old " + f + ": " + wrong.message());
    return true;
}

namespace {
bool write(const std::string& file, const std::string& text) {
    std::error_code wrong;
    llvm::raw_fd_ostream out(file, wrong);
    if (!wrong) out << text;
    return !wrong;
}

// What a word of the command line is to us.
struct Word {
    enum Kind {
        Include, // a folder
        Define, Undefine, Before, // as -D, -U and -include
        Inside,  // hands -D and -U on to the preprocessor, with commas between: -Wp,-DX,-UY
        Fine,    // changes nothing of the interface, or the compiler itself says what follows from it (macros, folders)
        Changes, // the interface, and Target has no place for it
    } kind;
    const char* text;   // the word, without - or /; * stands for anything behind it
    bool has_value;     // and may have it in the next word
    const char* why;
};
const char* const kProcessor = "the reader cannot be told what the processor can do, and classes, calls and macros depend on it";
const char* const kPointers = "it changes the size of pointers to members, and Target has no place for that";
const char* const kChar = "it changes the type of characters or their sign, and Target has no place for that";
const char* const kNew = "it changes which operator new and delete is called, and Target has no place for that";
const char* const kPacked = "it changes the places of fields, and Target has no place for that";
const char* const kNoCode = "its object files are not machine code, and what is in them cannot be read";

const Word kClWords[] = {
    {Word::Include, "I", true, ""}, {Word::Include, "external:I", true, ""}, {Word::Define, "D", true, ""}, {Word::Undefine, "U", true, ""}, {Word::Before, "FI", true, ""},
    {Word::Changes, "Zp*", false, kPacked}, {Word::Changes, "vm*", false, kPointers}, {Word::Changes, "vd*", false, "it changes the fields that a class has for its virtual bases, and Target has no place for that"},
    {Word::Changes, "J", false, kChar}, {Word::Changes, "Gv", false, "it changes how functions are called, and Target has no place for that"}, {Word::Changes, "Gr", false, "it changes how functions are called, and Target has no place for that"}, {Word::Changes, "Gz", false, "it changes how functions are called, and Target has no place for that"},
    {Word::Changes, "arch:*", false, kProcessor}, {Word::Changes, "GL", false, kNoCode}, {Word::Changes, "Zc:wchar_t-", false, kChar}, {Word::Changes, "Zc:char8_t*", false, kChar},
    {Word::Changes, "Zc:alignedNew*", false, kNew}, {Word::Changes, "Zc:sizedDealloc*", false, kNew}, {Word::Changes, "Zc:referenceBinding*", false, "it changes which conversions there are, and with them the traits of classes, and Target has no place for that"},
    {Word::Changes, "fsanitize*", false, "the standard library has other classes then"}, {Word::Changes, "m*", false, kProcessor}, {Word::Changes, "flto*", false, kNoCode},
    {Word::Inside, "Wp,*", false, ""}, {Word::Inside, "clang:-Wp,*", false, ""}, {Word::Define, "clang:-D*", false, ""}, {Word::Undefine, "clang:-U*", false, ""},
    {Word::Changes, "clang:*", false, "what is behind it is for another command line, which is not looked at here"}, {Word::Changes, "Xclang", false, "what is behind it is for another command line, which is not looked at here"},
    {Word::Fine, "nologo", false, ""}, {Word::Fine, "O*", false, ""}, {Word::Fine, "W*", false, ""}, {Word::Fine, "w*", false, ""}, {Word::Fine, "external:W*", false, ""}, {Word::Fine, "external:anglebrackets", false, ""},
    {Word::Fine, "MD", false, ""}, {Word::Fine, "MT", false, ""}, {Word::Fine, "MDd", false, ""}, {Word::Fine, "MTd", false, ""}, {Word::Fine, "EH*", false, ""}, {Word::Fine, "GR*", false, ""},
    {Word::Fine, "Z7", false, ""}, {Word::Fine, "Zi", false, ""}, {Word::Fine, "ZI", false, ""}, {Word::Fine, "FS", false, ""}, {Word::Fine, "MP*", false, ""}, {Word::Fine, "bigobj", false, ""}, {Word::Fine, "utf-8", false, ""},
    {Word::Fine, "std:*", false, ""}, {Word::Fine, "permissive*", false, ""}, {Word::Fine, "Zc:__cplusplus", false, ""}, {Word::Fine, "Zc:preprocessor", false, ""}, {Word::Fine, "Zc:inline*", false, ""},
    {Word::Fine, "Zc:throwingNew", false, ""}, {Word::Fine, "Zc:rvalueCast", false, ""}, {Word::Fine, "Zc:strictStrings", false, ""}, {Word::Fine, "Zc:forScope", false, ""}, {Word::Fine, "Zc:ternary", false, ""},
    {Word::Fine, "Gy*", false, ""}, {Word::Fine, "Gw*", false, ""}, {Word::Fine, "GS*", false, ""}, {Word::Fine, "GF", false, ""}, {Word::Fine, "Gd", false, ""}, {Word::Fine, "Gm-", false, ""}, {Word::Fine, "sdl*", false, ""},
    {Word::Fine, "RTC*", false, ""}, {Word::Fine, "fp:*", false, ""}, {Word::Fine, "guard:*", false, ""}, {Word::Fine, "Qspectre", false, ""}, {Word::Fine, "diagnostics:*", false, ""}, {Word::Fine, "errorReport:*", false, ""},
    {Word::Fine, "Zc:wchar_t", false, ""}, {Word::Fine, "Zc:lambda", false, ""}, {Word::Fine, "Zc:externC", false, ""}, {Word::Fine, "Zc:enumTypes", false, ""}, {Word::Fine, "Zc:templateScope", false, ""}, {Word::Fine, "Zc:gotoScope", false, ""}, {Word::Fine, "Zc:checkGwOdr", false, ""}, {Word::Fine, "FC", false, ""}, {Word::Fine, "Zo", false, ""}, {Word::Fine, "Zf", false, ""}, {Word::Fine, "validate-charset*", false, ""},
    {Word::Fine, "JMC*", false, ""}, {Word::Fine, "TP", false, ""}, {Word::Fine, "TC", false, ""}, {Word::Fine, "m64", false, ""}, {Word::Fine, "-target=*", false, ""},
};
const Word kGnuWords[] = {
    {Word::Include, "I", true, ""}, {Word::Include, "isystem", true, ""}, {Word::Define, "D", true, ""}, {Word::Undefine, "U", true, ""}, {Word::Before, "include", true, ""},
    {Word::Fine, "m64", false, ""}, {Word::Fine, "mmacosx-version-min=*", false, ""}, // in front of m*
    {Word::Changes, "m*", false, kProcessor}, {Word::Changes, "fpack-struct*", false, kPacked}, {Word::Changes, "fshort-enums", false, "it changes the size of enumerations, and Target has no place for that"}, {Word::Changes, "fshort-wchar", false, kChar},
    {Word::Changes, "fsigned-char", false, kChar}, {Word::Changes, "funsigned-char", false, kChar}, {Word::Changes, "fchar8_t", false, kChar}, {Word::Changes, "fno-char8_t", false, kChar},
    {Word::Changes, "fabi-version*", false, "names and places are then those of another version of the compiler"}, {Word::Changes, "fclang-abi-compat*", false, "names and places are then those of another version of the compiler"},
    {Word::Changes, "fabi-compat-version*", false, "names are then those of another version of the compiler"}, {Word::Changes, "fsized-deallocation", false, kNew}, {Word::Changes, "fno-sized-deallocation", false, kNew},
    {Word::Changes, "faligned-*", false, kNew}, {Word::Changes, "flto*", false, kNoCode}, {Word::Changes, "fsanitize*", false, "the standard library has other classes then"},
    {Word::Inside, "Wp,*", false, ""}, {Word::Changes, "Wl,*", false, "it is for the linker, so give it with --link"},
    {Word::Fine, "O*", false, ""}, {Word::Fine, "g*", false, ""}, {Word::Fine, "W*", false, ""}, {Word::Fine, "w", false, ""}, {Word::Fine, "std=*", false, ""}, {Word::Fine, "pthread", false, ""}, {Word::Fine, "pipe", false, ""},
    {Word::Fine, "pedantic*", false, ""}, {Word::Fine, "fPIC", false, ""}, {Word::Fine, "fpic", false, ""}, {Word::Fine, "fPIE", false, ""}, {Word::Fine, "fpie", false, ""}, {Word::Fine, "fvisibility*", false, ""},
    {Word::Fine, "fexceptions", false, ""}, {Word::Fine, "fno-exceptions", false, ""}, {Word::Fine, "frtti", false, ""}, {Word::Fine, "fno-rtti", false, ""}, {Word::Fine, "ffunction-sections", false, ""}, {Word::Fine, "fdata-sections", false, ""},
    {Word::Fine, "fno-plt", false, ""}, {Word::Fine, "fstack-*", false, ""}, {Word::Fine, "fno-stack-*", false, ""}, {Word::Fine, "fcf-protection*", false, ""}, {Word::Fine, "fomit-frame-pointer", false, ""},
    {Word::Fine, "fno-omit-frame-pointer", false, ""}, {Word::Fine, "fstrict-aliasing", false, ""}, {Word::Fine, "fno-strict-aliasing", false, ""}, {Word::Fine, "fwrapv", false, ""}, {Word::Fine, "fno-math-errno", false, ""},
    {Word::Fine, "fno-semantic-interposition", false, ""}, {Word::Fine, "fmax-errors*", false, ""}, {Word::Fine, "fdiagnostics*", false, ""}, {Word::Fine, "fcolor-diagnostics", false, ""},
    {Word::Fine, "fasynchronous-unwind-tables", false, ""}, {Word::Fine, "fno-asynchronous-unwind-tables", false, ""}, {Word::Fine, "funwind-tables", false, ""}, {Word::Fine, "fno-common", false, ""}, {Word::Fine, "ffile-prefix-map=*", false, ""}, {Word::Fine, "fdebug-prefix-map=*", false, ""}, {Word::Fine, "fmacro-prefix-map=*", false, ""}, {Word::Fine, "fmessage-length=*", false, ""},
    {Word::Fine, "fmacro-backtrace-limit=*", false, ""}, {Word::Fine, "ftemplate-backtrace-limit=*", false, ""}, {Word::Fine, "ftemplate-depth=*", false, ""}, {Word::Fine, "fconstexpr-steps=*", false, ""}, {Word::Fine, "fconstexpr-ops-limit=*", false, ""}, {Word::Fine, "fconstexpr-depth=*", false, ""}, {Word::Fine, "fno-strict-overflow", false, ""}, {Word::Fine, "fno-trapping-math", false, ""}, {Word::Fine, "ffp-contract=*", false, ""}, {Word::Fine, "ffp-model=*", false, ""}, {Word::Fine, "ffast-math", false, ""}, {Word::Fine, "fno-signed-zeros", false, ""}, {Word::Fine, "ffinite-math-only", false, ""}, {Word::Fine, "fassociative-math", false, ""}, {Word::Fine, "freciprocal-math", false, ""}, {Word::Fine, "funsafe-math-optimizations", false, ""}, {Word::Fine, "fno-color-diagnostics", false, ""},
    {Word::Fine, "fpascal-strings", false, ""}, {Word::Fine, "fasm-blocks", false, ""}, {Word::Fine, "fno-delete-null-pointer-checks", false, ""}, {Word::Fine, "fzero-call-used-regs=*", false, ""}, {Word::Fine, "ftrivial-auto-var-init=*", false, ""}, {Word::Fine, "fno-ident", false, ""}, {Word::Fine, "fmerge-all-constants", false, ""}, {Word::Fine, "mtune=*", false, ""},
    {Word::Fine, "stdlib=*", false, ""}, {Word::Fine, "target", true, ""}, {Word::Fine, "-target=*", false, ""}, {Word::Fine, "arch", true, ""}, {Word::Fine, "isysroot", true, ""}, {Word::Fine, "-sysroot", true, ""},
};

// The macros that say what the reader's Clang cannot know of itself: who compiles and for whom, and what words such as /MD and -O2 set.
const char* const kAsked[] = {"_MSC_VER", "_MSVC_LANG", "__cplusplus", "__STDC_VERSION__", "__clang_major__", "__clang_minor__", "__apple_build_version__", "__GNUC__", "__GNUC_MINOR__", "_M_X64", "_M_ARM64", "_M_IX86",
                              "__x86_64__", "__aarch64__", "__i386__", "__arm__", "__riscv", "_WIN32", "__APPLE__", "__ANDROID__", "__linux__"};
const char* const kOfClWords[] = {"_MT", "_DLL", "_DEBUG", "_CPPUNWIND", "_CPPRTTI"};
const char* const kOfGnuWords[] = {"__EXCEPTIONS", "__cpp_exceptions", "__GXX_RTTI", "__cpp_rtti", "__OPTIMIZE__", "__OPTIMIZE_SIZE__", "__NO_INLINE__", "_REENTRANT", "_FORTIFY_SOURCE", "__STRICT_ANSI__", "linux", "unix", "_GNU_SOURCE",
                                   "__PIC__", "__pic__", "__PIE__", "__pie__", "__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__"};

int as_number(const std::map<std::string, std::string>& macros, const char* name) {
    const auto found = macros.find(name);
    return found == macros.end() ? 0 : std::atoi(found->second.c_str());
}

// "x: error C2065: 'y'" or "fatal error:": where that begins, or npos.
size_t error_in(StringRef line) {
    if (const size_t place = behind_place(line); place != StringRef::npos && line.drop_front(place).starts_with(kSorry)) return place;
    for (size_t at = line.find("error"); at != StringRef::npos; at = line.find("error", at + 1)) {
        StringRef behind = line.drop_front(at + 5);
        if (behind.consume_front(" C") || behind.consume_front(" LNK")) behind = behind.ltrim("0123456789");
        if (behind.starts_with(":")) return at >= 6 && line.substr(at - 6, 6) == "fatal " ? at - 6 : at;
    }
    return StringRef::npos;
}
// The line N of `name:N` or `name(N`, 0 without one.
unsigned line_in(StringRef text, StringRef name) {
    for (size_t at = text.find(name); at != StringRef::npos; at = text.find(name, at + 1)) {
        StringRef behind = text.drop_front(at + name.size());
        unsigned line = 0;
        if ((behind.consume_front(":") || behind.consume_front("(")) && !behind.consumeInteger(10, line)) return line;
    }
    return 0;
}
// An error, and the lines that say for which use it is, the surest first.
Refusal refusal(StringRef line, const std::vector<StringRef>& about, StringRef source) {
    Refusal r;
    const size_t at = error_in(line);
    r.error = line.drop_front(at).str();
    r.in_source = line.take_front(at).contains(source);
    for (const StringRef one : about)
        if (!r.line) r.line = line_in(one, source);
    return r;
}
std::vector<StringRef> lines_of(StringRef text) {
    std::vector<StringRef> lines;
    for (auto both = text.split('\n'); !both.first.empty() || !both.second.empty(); both = both.second.split('\n')) lines.push_back(both.first);
    return lines;
}
} // namespace

std::vector<Refusal> refusals_of(Style style, const std::string& text, const std::string& source) {
    std::vector<Refusal> all;
    std::vector<StringRef> surest, about;
    StringRef error;
    const auto end = [&] {
        surest.insert(surest.end(), about.begin(), about.end());
        if (!error.empty()) all.push_back(refusal(error, surest, source));
        surest.clear(), about.clear(), error = StringRef();
    };
    for (const StringRef line : lines_of(text)) {
        const bool is_error = error_in(line) != StringRef::npos;
        if (style == Style::NotesInFront) {
            if (is_error || !line.contains(" note: ")) about.push_back(line);
            if (is_error) error = line, end();
            continue;
        }
        if (is_error) {
            end();
            error = line;
        }
        // For a member of a class template cl names two: who used the class first, and behind that who used this member, which is the one.
        (line.contains("see the first reference to") ? surest : about).push_back(line);
    }
    end();
    return all;
}

std::vector<std::string> missing_in(const std::string& text) {
    std::vector<std::string> all;
    for (const StringRef line : lines_of(text)) {
        const size_t apple = line.find("\", referenced from:"); // `  "_f", referenced from:`
        if (apple != StringRef::npos) all.push_back(line.take_front(apple).ltrim(" \t\"").str());
        for (const char* said : {"unresolved external symbol ", "undefined reference to ", "undefined references to ", "undefined symbol: ", "annot export "}) { // link.exe's, GNU's, LLVM's, and GNU's about a .def file
            const size_t at = line.find(said);
            if (at == StringRef::npos) continue;
            StringRef name = line.drop_front(at + StringRef(said).size()).ltrim("`'");
            const size_t meaning = name.starts_with("\"") ? name.find("\" (") : StringRef::npos; // what it means, and the name in ()
            if (meaning != StringRef::npos) name = name.drop_front(meaning + 3);
            all.push_back(name.take_until([](char c) { return c == '\'' || c == ' ' || c == ')'; }).rtrim(':').str());
            break;
        }
    }
    return all;
}

namespace {
// Every call of the compiler for an object file: with a second try if it broke, as it may do better then.
Said compiled(const std::vector<std::string>& words) {
    const Said said = run(words, 3600);
    return compiler_broke(said) ? run(words, 3600) : said;
}

// The source of a table `lr_addresses` with these names and their addresses, for what a DLL or .so cannot give out by name.
std::string table_of(const std::vector<std::string>& symbols, const std::string& visible, bool any_name) {
    std::string text, rows;
    for (size_t i = 0; i < symbols.size(); ++i) {
        const std::string own = any_name ? "s" + std::to_string(i) : symbols[i];
        text += "extern \"C\" char " + own + "[]" + (any_name ? " __asm__(\"" + symbols[i] + "\")" : "") + ";\n";
        rows += "    {\"" + symbols[i] + "\", " + own + "},\n";
    }
    return text + "extern \"C\" " + visible + " const struct { const char* name; void* address; } lr_addresses[] = {\n" + rows + "    {0, 0}};\n";
}
constexpr size_t kMostExports = 65535; // of a DLL: they have numbers of 16 bits

class Cl : public Compiler {
    static bool is_wrapper(const std::string& symbol) { // NAME_ and 16 digits: C++ can write it
        return symbol.size() > 17 && symbol[symbol.size() - 17] == '_' && symbol.find_first_of("?@") == std::string::npos && symbol.find_first_not_of("0123456789abcdef", symbol.size() - 16) == std::string::npos;
    }

public:
    std::vector<std::string> first_objects(const std::string& first) const override { return {first + ".obj"}; }
    Said precompile(const std::string& first) override {
        const std::string source = first + ".cc", object = first + ".obj";
        if (!write(source, "")) return {-1, "cannot write " + source};
        return start(source, object, {"/FI" + first, "/Yc" + first, "/Fp" + llvm::sys::path::parent_path(first).str() + "/headers.pch"});
    }
    Said compile(const std::string& source, const std::string& object, const std::string& first) override {
        return start(source, object, first.empty() ? std::vector<std::string>() : std::vector<std::string>{"/FI" + first, "/Yu" + first, "/Fp" + llvm::sys::path::parent_path(first).str() + "/headers.pch"});
    }
    std::vector<Refusal> refusals(const std::string& text, const std::string& source) const override { return refusals_of(Style::NotesBehind, text, source); }

    Said link(const std::vector<std::string>& objects, const std::vector<std::string>& libraries, const std::vector<std::string>& more, const std::string& out, const std::vector<std::string>& symbols) override {
        std::string def = "EXPORTS\n", files;
        std::vector<std::string> in_table;
        for (const std::string& s : symbols)
            if (symbols.size() > kMostExports && is_wrapper(s)) in_table.push_back(s);
            else def += "  " + s + "\n";
        if (!in_table.empty()) {
            const std::string table = out + ".table.cc", object = out + ".table.obj";
            if (!write(table, table_of(in_table, "__declspec(dllexport)", false))) return {-1, "cannot write beside " + out};
            std::vector<std::string> words = words_;
            words.insert(words.end(), {"/nologo", "/c", "/w", "/TP", "/Fo" + object, table});
            const Said made = compiled(words);
            if (made.code) return made;
            files += "\"" + object + "\" ";
        }
        for (const auto* list : {&objects, &libraries})
            for (const std::string& f : *list) files += "\"" + f + "\" ";
        // UTF-16: cl reads any other as of the computer's own code page. Without line ends, which LLVM's function would write as single bytes.
        if (!write(out + ".def", def) || llvm::sys::writeFileWithEncoding(out + ".rsp", files, llvm::sys::WEM_UTF16)) return {-1, "cannot write beside " + out};
        std::vector<std::string> words = words_;
        // Windows reads no manifest beside a DLL, and some libraries ask for a version of comctl32 in it: embedded.
        for (const std::string& w : {std::string("/nologo"), std::string("/LD"), "/Fe" + out, "@" + out + ".rsp", std::string("/link"), std::string("/NOLOGO"), std::string("/INCREMENTAL:NO"), std::string("/MANIFEST:EMBED"),
                                     std::string("/IGNORE:4099,4102,4197,4217,4286"), "/DEF:" + out + ".def"})
            words.push_back(w);
        words.insert(words.end(), more.begin(), more.end());
        return run(words, 3600);
    }
    std::string loadable(const std::string& name) const override { return name + ".dll"; }
    std::string archive(const std::string& name) const override { return name + ".lib"; }

private:
    Said start(const std::string& source, const std::string& object, const std::vector<std::string>& first) {
        std::vector<std::string> words = words_;
        words.insert(words.end(), first.begin(), first.end());
        for (const std::string& w : {std::string("/nologo"), std::string("/c"), std::string("/w"), std::string(c_ ? "/TC" : "/TP"), std::string("/Gy"), std::string("/bigobj"), std::string("/FS"),
                                     "/Fd" + llvm::sys::path::parent_path(object).str() + "/objects.pdb", "/Fo" + object, source})
            words.push_back(w);
        if (!has_word({"O", "RTC"})) words.push_back("/O1");
        if (request_.target.compiler == linkrule::Compiler::Clang) words.insert(words.begin() + 1, {"/clang:-ferror-limit=0", "/clang:-ftemplate-backtrace-limit=0", "/clang:-fno-caret-diagnostics"});
        words.push_back("/diagnostics:classic"); // no lines of the source
        return compiled(words);
    }
};

class Gnu : public Compiler {
    static std::string escaped(const std::string& word) { // in a file of words, \ makes the next character plain
        std::string s;
        for (const char c : word) s += c == '\\' || c == '"' ? std::string("\\") + c : std::string(1, c);
        return s;
    }

public:
    std::vector<std::string> first_objects(const std::string&) const override { return {}; }
    Said precompile(const std::string& first) override { return start(first, first + ".gch", "", c_ ? "-xc-header" : "-xc++-header"); }
    Said compile(const std::string& source, const std::string& object, const std::string& first) override { return start(source, object, first, c_ ? "-xc" : "-xc++"); }
    std::vector<Refusal> refusals(const std::string& text, const std::string& source) const override {
        return refusals_of(request_.target.compiler == linkrule::Compiler::Gcc ? Style::NotesInFront : Style::NotesBehind, text, source);
    }

    Said link(const std::vector<std::string>& objects, const std::vector<std::string>& libraries, const std::vector<std::string>& more, const std::string& out, const std::vector<std::string>& symbols) override {
        const OS os = request_.target.os;
        std::vector<std::string> own;
        std::string files;
        const auto quoted = [](const std::string& f) { return "\"" + llvm::sys::path::convert_to_slash(f) + "\"\n"; };
        for (const std::string& o : objects) files += quoted(o);
        if (os == OS::Windows) {
            std::string def = "EXPORTS\n";
            for (const std::string& s : symbols) def += "  " + s + "\n", files += "-Wl,-u," + s + "\n"; // it takes from a static library only what somebody asks for
            if (!write(out + ".def", def)) return {-1, "cannot write beside " + out};
            files += quoted(out + ".def");
        } else {
            // What its makers hid (-fvisibility=hidden) no word for the linker gives out, but what is linked with it can name it: a table of all names and addresses.
            const std::string table = out + ".table.cc", object = out + ".table.o", map = out + ".map";
            if (!write(table, table_of(symbols, "__attribute__((visibility(\"default\")))", true)) || !write(map, "{ global: lr_addresses; local: *; };\n")) return {-1, "cannot write beside " + out};
            std::vector<std::string> words = words_;
            words.insert(words.end(), {"-w", "-fPIC", "-xc++", "-c", table, "-o", object});
            const Said made = compiled(words);
            if (made.code) return made;
            files += quoted(object);
            // And it uses its own: a program can have another copy of the same library inside, and what a program has comes first.
            if (os != OS::MacOS && os != OS::IOS) own = {"-Wl,-z,defs", "-Wl,-Bsymbolic", "-Wl,--version-script=" + map};
        }
        const bool groups = os != OS::MacOS && os != OS::IOS;
        if (groups) files += "-Wl,--start-group\n";
        for (const std::string& l : libraries) files += quoted(l);
        for (const std::string& m : more) files += "\"" + escaped(m) + "\"\n";
        if (groups) files += "-Wl,--end-group\n";
        own.push_back("-Wl,--no-demangle"); // for Apple's linker, which has no such word, Clang takes it itself
        if (!write(out + ".rsp", files)) return {-1, "cannot write beside " + out};
        std::vector<std::string> words = words_;
        words.insert(words.end(), {"-shared", "-o", out, "@" + out + ".rsp"});
        words.insert(words.end(), own.begin(), own.end());
        return run(words, 3600);
    }
    std::string loadable(const std::string& name) const override {
        const OS os = request_.target.os;
        return os == OS::Windows ? name + ".dll" : "lib" + name + (os == OS::MacOS || os == OS::IOS ? ".dylib" : ".so");
    }
    std::string archive(const std::string& name) const override { return "lib" + name + ".a"; }
    std::vector<std::string> run_time() const override {
        std::vector<std::string> files;
        if (request_.target.os == OS::Windows && !c_)
            for (const char* name : {"libstdc++.a", "libc++.a"}) {
                const std::string file = StringRef(run({words_[0], std::string("-print-file-name=") + name}, 60).text).trim().str();
                if (llvm::sys::path::is_absolute(file) && llvm::sys::fs::exists(file)) files.push_back(file); // only the name comes back if there is none
            }
        return files;
    }

private:
    Said start(const std::string& source, const std::string& object, const std::string& first, const std::string& language) {
        std::vector<std::string> words = words_;
        if (request_.target.os == OS::Windows) words.push_back("-Wa,-mbig-obj");
        else words.push_back("-fPIC");
        if (request_.target.compiler != linkrule::Compiler::Gcc) words.insert(words.end(), {"-ftemplate-backtrace-limit=0", "-fno-caret-diagnostics"});
        else words.push_back("-fno-diagnostics-show-caret");
        words.push_back("-fdiagnostics-color=never"); // its marks would stand between the words
        if (!has_word({"O"})) words.push_back("-Os");
        words.insert(words.end(), {"-w", "-fmax-errors=0", "-ffunction-sections", "-fdata-sections", language});
        if (!first.empty()) words.insert(words.end(), {"-include", first});
        words.insert(words.end(), {"-c", source, "-o", object});
        return compiled(words);
    }
};
} // namespace

Result<bool> read_words(const std::vector<std::string>& words, bool like_cl, const std::vector<std::string>& harmless, HeaderRequest& request, std::vector<std::string>& other) {
    for (size_t i = 1; i < words.size(); ++i) {
        const StringRef word(words[i]);
        if (word.size() < 2 || (word[0] != '-' && !(like_cl && word[0] == '/'))) return invalid("'" + words[i] + "' is no flag: behind -- stands the compiler with its flags alone. Headers go to --header, libraries to --library and --link");
        const StringRef bare = word.drop_front();
        const Word* found = nullptr;
        StringRef value;
        bool next = false;
        for (const Word& w : like_cl ? llvm::ArrayRef<Word>(kClWords) : llvm::ArrayRef<Word>(kGnuWords)) {
            StringRef text(w.text), rest = bare;
            const bool open = text.consume_back("*");
            if (!rest.consume_front(text) || (!open && !w.has_value && !rest.empty())) continue;
            if (w.has_value && w.kind == Word::Fine && !rest.empty() && !rest.starts_with("=")) continue;
            if (found && StringRef(found->text).size() >= StringRef(w.text).size()) continue; // the longest: -include is not -I
            found = &w;
            value = rest;
            next = w.has_value && rest.empty();
        }
        if (std::find(harmless.begin(), harmless.end(), words[i]) != harmless.end()) {
            other.push_back(words[i]);
            continue;
        }
        if (!found) return unsupported("the flag '" + words[i] + "' is not known here. If it changes nothing in the interface of the library (sizes, names, calls), say so: --harmless " + words[i]);
        if (found->kind == Word::Changes) return unsupported("the flag '" + words[i] + "' is not taken: " + found->why);
        if (next && ++i == words.size()) return invalid("the flag '" + words[i - 1] + "' needs a word behind it");
        if (next) value = words[i];
        switch (found->kind) {
        case Word::Include: request.include_paths.push_back(value.str()); break;
        case Word::Define: request.flags.push_back("-D" + (like_cl && !value.contains('=') && value.contains('#') ? value.split('#').first.str() + "=" + value.split('#').second.str() : value.str())); break;
        case Word::Undefine: request.flags.push_back("-U" + value.str()); break;
        case Word::Before: request.flags.insert(request.flags.end(), {"-include", value.str()}); break;
        case Word::Inside: {
            llvm::SmallVector<StringRef, 8> parts;
            value.split(parts, ',', -1, /*KeepEmpty=*/false);
            for (size_t p = 0; p < parts.size(); ++p) {
                StringRef one = parts[p];
                const bool defines = one.consume_front("-D");
                if (!defines && !one.consume_front("-U")) return unsupported("the flag '" + words[i] + "' is not taken: of what it hands on, only -D and -U are known here, and not '" + parts[p].str() + "'");
                if (one.empty() && ++p < parts.size()) one = parts[p];
                if (one.empty()) return invalid("the flag '" + words[i] + "' has a -D or -U without a name");
                request.flags.push_back((defines ? "-D" : "-U") + one.str());
            }
            break;
        }
        default:
            if (next) other.push_back(words[i - 1]);
            other.push_back(words[i]);
        }
    }
    return true;
}

Result<std::unique_ptr<Compiler>> Compiler::ask(const std::vector<std::string>& words, const std::string& folder, bool c, const std::vector<std::string>& harmless) {
    const auto path = llvm::sys::findProgramByName(words[0]);
    if (!path) return invalid("the compiler " + words[0] + " was not found");
    const std::string name = llvm::sys::path::stem(words[0]).lower();
    const bool like_cl = name == "cl" || name == "clang-cl";
    if (like_cl)
        for (const char* more : {"CL", "_CL_"})
            if (llvm::sys::Process::GetEnv(more)) return invalid(std::string("the environment variable ") + more + " gives cl more words: put them behind -- and take it away");
    std::unique_ptr<Compiler> out;
    if (like_cl) out.reset(new Cl);
    else out.reset(new Gnu);
    HeaderRequest& request = out->request_;
    out->words_ = words;
    out->c_ = request.c = c;
    request.target.cxx_std = 17;

    std::vector<std::string> asking{words[0]}; // without folders, defines and files in front
    if (const auto taken = read_words(words, like_cl, harmless, request, asking); !taken) return taken.error();

    const std::string file = folder + "/who" + (c ? ".c" : ".cc");
    std::string text;
    std::vector<const char*> names(std::begin(kAsked), std::end(kAsked));
    const auto of_words = like_cl ? llvm::ArrayRef<const char*>(kOfClWords) : llvm::ArrayRef<const char*>(kOfGnuWords);
    names.insert(names.end(), of_words.begin(), of_words.end());
    for (const char* n : names) text += std::string("lr_ask \"") + n + "\" " + n + "\n";
    if (!write(file, text)) return invalid("cannot write " + file);
    std::vector<std::string> preprocess = asking;
    if (like_cl) preprocess.insert(preprocess.end(), {"/nologo", c ? "/TC" : "/TP", "/EP", file});
    else preprocess.insert(preprocess.end(), {"-E", "-v", c ? "-xc" : "-xc++", file});
    const Said said = run(preprocess, 120);
    if (said.code) return invalid(words[0] + " does not start with these flags: " + said.text.substr(0, 600));
    std::map<std::string, std::string> macros;
    for (StringRef line : lines_of(said.text)) {
        if (!line.consume_front("lr_ask \"")) continue;
        const auto both = line.split('"');
        if (both.second.trim() != both.first) macros[both.first.str()] = both.second.trim().str();
    }
    const auto is = [&](const char* n) { return macros.count(n) != 0; };
    if (!is("__GNUC__") && !is("_MSC_VER")) return unsupported(words[0] + ": neither cl, nor GCC, nor Clang");

    Target& t = request.target;
    t.arch = is("_M_X64") || is("__x86_64__") ? Arch::X86_64 : is("_M_ARM64") || is("__aarch64__") ? Arch::AArch64 : is("_M_IX86") || is("__i386__") ? Arch::X86 : is("__arm__") ? Arch::Arm : is("__riscv") ? Arch::RiscV64 : Arch::Wasm32;
    t.os = is("_WIN32") ? OS::Windows : is("__APPLE__") ? OS::MacOS : is("__ANDROID__") ? OS::Android : is("__linux__") ? OS::Linux : OS::Wasi;
    t.env = t.os == OS::Windows ? is("_MSC_VER") ? Env::Msvc : Env::Gnu : t.os == OS::Linux ? StringRef(said.text).contains("-musl") ? Env::Musl : Env::Gnu : Env::None;
    t.compiler = is("__clang_major__") ? is("__apple_build_version__") ? linkrule::Compiler::AppleClang : linkrule::Compiler::Clang : is("_MSC_VER") ? linkrule::Compiler::Msvc : linkrule::Compiler::Gcc;
    const int cl = as_number(macros, "_MSC_VER");
    t.compiler_major = is("__clang_major__") ? as_number(macros, "__clang_major__") : cl ? cl / 100 : as_number(macros, "__GNUC__");
    t.compiler_minor = is("__clang_major__") ? as_number(macros, "__clang_minor__") : cl ? cl % 100 : as_number(macros, "__GNUC_MINOR__");
    if (c) {
        const int year = as_number(macros, "__STDC_VERSION__");
        request.c_std = !year || year > 201112 ? year > 201710 ? 23 : 17 : year > 199901 ? 11 : 99;
    } else {
        const int year = std::max(as_number(macros, "_MSVC_LANG"), as_number(macros, "__cplusplus"));
        t.cxx_std = year <= 201103 ? 11 : year <= 201402 ? 14 : year <= 201703 ? 17 : year <= 202002 ? 20 : year <= 202302 ? 23 : 26;
        if (t.compiler == linkrule::Compiler::Msvc && macros["__cplusplus"] != "199711L") request.flags.push_back("-D__cplusplus=" + macros["__cplusplus"]);
    }
    for (const std::string& w : asking) {
        if (t.compiler == linkrule::Compiler::Msvc && StringRef(w).drop_front() == "permissive-") t.flags.permissive = Flag::Off;
        if (t.compiler == linkrule::Compiler::Msvc && StringRef(w).drop_front() == "permissive") t.flags.permissive = Flag::On;
    }
    std::vector<std::string> given; // in front of the user's own
    for (const char* n : of_words) given.push_back(is(n) ? std::string("-D") + n + "=" + macros[n] : std::string("-U") + n);
    given.insert(given.end(), {"-Wno-builtin-macro-redefined", "-Wno-macro-redefined"}); // the reader's Clang has some of them already
    request.flags.insert(request.flags.begin(), given.begin(), given.end());

    if (like_cl) {
        const std::optional<std::string> folders = llvm::sys::Process::GetEnv("INCLUDE");
        if (!folders) return invalid("the environment variable INCLUDE is not set: start this in a developer prompt of Visual Studio, as cl itself");
        llvm::SmallVector<StringRef, 16> all;
        StringRef(*folders).split(all, ';', -1, /*KeepEmpty=*/false);
        for (const StringRef f : all) request.system_include_paths.push_back(f.str());
    } else {
        bool listed = false;
        for (StringRef line : lines_of(said.text)) {
            line = line.trim();
            if (line.ends_with("search starts here:")) listed = true;
            else if (line == "End of search list.") listed = false;
            else if (listed && !line.ends_with("(framework directory)")) {
                llvm::SmallString<256> real(line);
                llvm::sys::path::remove_dots(real, /*remove_dot_dot=*/true);
                bool of_library = false, of_compiler = false; // its own <stddef.h> and so on: the reader has those that belong to its Clang
                for (const StringRef part : llvm::make_range(llvm::sys::path::begin(real), llvm::sys::path::end(real))) of_library |= part == "c++", of_compiler |= part == "gcc" || part == "clang";
                if (of_library) request.cxx_library_paths.push_back(real.str().str());
                else if (!of_compiler) request.system_include_paths.push_back(real.str().str());
            }
        }
    }

    llvm::sys::fs::file_status status;
    out->identity_ = *path;
    if (!llvm::sys::fs::status(*path, status)) out->identity_ += " " + std::to_string(status.getSize()) + " " + std::to_string(status.getLastModificationTime().time_since_epoch().count());
    for (const std::string& w : words) out->identity_ += "\n" + w;
    for (const auto& m : macros) out->identity_ += "\n" + m.first + " " + m.second;
    return std::move(out);
}

} // namespace bind
} // namespace linkrule
