"""Compares what the core says about real headers with what Clang says about them. See docs/verification.md, "The headers module".

    python headers/check.py                       every library that is on this computer
    python headers/check.py --only fmt            rows whose name contains this
    python headers/check.py --self-test           mistakes made on purpose in the reader: each must be noticed

Every row reads some headers for one target and says how many classes, functions and variables they have, how many the core and
Clang agree about, how many it declines (and why), and how many the reader did not mention. A difference, a declaration that was not
looked at, a reason that is not in DECLINED, an error of Clang's and a row that compared nothing all fail.
Nothing of the libraries is run. Those of Linux are copied out of WSL once, into out/headers.
"""
import argparse
import collections
import concurrent.futures
import ctypes
import glob
import json
import os
import pathlib
import platform
import re
import shutil
import struct
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "verify"))
import run  # noqa: E402  how compilers are found
from libraries import LIBRARIES, headers_of  # noqa: E402
from odd import CLANG, GNU, ODD, SMALL, reasons_for  # noqa: E402  beside this file

OUT = run.OUT / "headers"
OUT.mkdir(parents=True, exist_ok=True)
WORK = [OUT]  # main() gives each version of Clang a folder of its own, so that two can run at once

KINDS = ("classes", "functions", "variables", "typedefs", "enumerations", "tables")  # what check_clang.cpp counts; tables: virtual ones
ASKED = ("types", "slots", "functions")  # what check_compilers.cpp has questions about; slots: of virtual tables
# Private typedefs of LLVM's library that stand for what a builtin of the reading Clang says; its next version may say another thing.
BY_VERSION = re.compile(r"::__trivially_relocatable$")
# Why something may have no answer: by the reader, or by the core about what the reader gave it.
DECLINED = [
    "one of more than 1000 classes that only functions of such classes need",
    "a function template with an argument that does not show its parameter",
    "a variable made from a template",
    "a template parameter declared with auto",
    "the model has no type like",
    "a template argument that is",
    "a template argument of more than 64 bits",
    "this deduced result",
    "a typedef that lowers the alignment",
    "a typedef with an alignment of its own",
    "a function with a `requires` of its own",
    "a function with enable_if",
    "an operator declared extern",
    "a consteval function",
    "Clang found a mistake in it",
    "Clang finds a mistake when it works out",
    "the signature of this function cannot be expressed as it is written",
    "the name of something that has none",
    "something in a block inside of a function",
    "a deduced result",
    "a function for another processor that may take vectors in other registers",
    "something that each source file has for itself, and that the headers never define",
]

STL = ["algorithm", "array", "atomic", "bitset", "chrono", "complex", "condition_variable", "deque", "exception", "forward_list", "fstream",
       "functional", "future", "iomanip", "iostream", "iterator", "limits", "list", "locale", "map", "memory", "mutex", "new", "numeric",
       "queue", "random", "ratio", "regex", "set", "sstream", "stack", "stdexcept", "streambuf", "string", "system_error", "thread",
       "tuple", "type_traits", "typeinfo", "unordered_map", "unordered_set", "utility", "valarray", "vector"]
STL17 = [*STL, "any", "charconv", "filesystem", "memory_resource", "optional", "string_view", "variant"]
STL20 = [*STL17, "barrier", "bit", "compare", "concepts", "coroutine", "latch", "numbers", "ranges", "semaphore", "span", "stop_token"]
USES = """
#include <string>
struct Own { virtual ~Own(); std::string name; };
bool operator==(const Own&, const Own&); bool operator<(const Own&, const Own&);
template class std::vector<int>; template class std::vector<bool>; template class std::vector<std::string>;
template class std::map<int, std::string>; template class std::set<std::string>; template class std::deque<double>;
template class std::list<Own>; template class std::unordered_map<std::string, int>; template class std::basic_string<char>;
template class std::shared_ptr<Own>; template class std::unique_ptr<Own>; template class std::weak_ptr<Own>;
template class std::function<int(const std::string&, Own*)>; 
typedef std::pair<const char*, std::string> A1; typedef std::tuple<int, Own, std::string&> A2; typedef std::future<int> A3; typedef std::valarray<int> A6;
"""
USES17 = USES + """
template class std::optional<std::string>; template class std::optional<int>;
typedef std::variant<int, std::string, Own> A4; typedef std::optional<Own> A5;
"""
C_LIBRARY = ["assert.h", "ctype.h", "errno.h", "fenv.h", "float.h", "inttypes.h", "limits.h", "locale.h", "math.h", "setjmp.h", "signal.h",
             "stdarg.h", "stdbool.h", "stddef.h", "stdint.h", "stdio.h", "stdlib.h", "string.h", "time.h", "wchar.h", "wctype.h"]

# reasons: in place of DECLINED, exactly these. refused: the reader has to refuse everything, and say this. small: for the self-test alone.
# real: the compiler itself is asked too.
Row = collections.namedtuple("Row", "name target compiler version std headers code paths reasons refused small real called values", defaults=(None, None, False, True, (), None))


def linux_headers():
    """/usr/include of the WSL distribution, or of this Linux."""
    if sys.platform == "darwin":
        return None
    if not run.WINDOWS:
        return pathlib.Path("/usr/include")
    there = OUT / "linux"
    if on_linux("echo", "here", timeout=30) != "here":  # a WSL that hangs says nothing at all: then its rows are missing, and the others run
        return None
    if not (there / "done").exists():
        there.mkdir(parents=True, exist_ok=True)
        wanted = (r"[a-z_0-9-]+\.h|c\+\+|asm-generic|linux|x86_64-linux-gnu|fmt|SDL2|spdlog|bullet|eigen3|opencv4|gtest")
        # Files of these folders that nothing here includes, and whose names Windows takes for one.
        script = (f"cd /usr/include && ls | grep -xE '{wanted}' > /tmp/linkrule-headers && "
                  "tar -ch --exclude='linux/netfilter*' -T /tmp/linkrule-headers; rm /tmp/linkrule-headers")
        packed = subprocess.run(["wsl.exe", "-d", "Ubuntu-22.04", "-e", "sh", "-c", script], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        subprocess.run([r"C:\Windows\System32\tar.exe", "-x", "-C", str(there)], input=packed.stdout, stderr=subprocess.DEVNULL)
        if not (there / "stdio.h").exists():
            return None
        (there / "done").touch()
    return there


def on_linux(*command, **kw):
    """What a command says where the GNU compiler and its headers are; nothing if it fails."""
    code, said = wsl().execute(list(command), **kw)
    return said.strip() if code == 0 else ""


def wsl():
    return run.Wsl("Ubuntu-22.04") if run.WINDOWS else run.Here()


def gnu_place():
    """What the reader is told about that compiler: target, compiler, version, paths. None if it is not here."""
    linux = linux_headers()
    triple = "x86_64-linux-gnu" if run.WINDOWS else f"{platform.machine()}-linux-gnu"
    gnu = on_linux("g++", "-dumpversion").split(".")[0] if linux else ""  # others can be installed: these are the headers that it reads
    if not gnu or not (linux / "c++" / gnu).exists():
        return None
    cxx = [linux / "c++" / gnu, linux / triple / "c++" / gnu]
    return triple, "gcc", f"{gnu}.0", [*(a for p in cxx for a in ("--cxx-library", str(p))), "--system", str(linux / triple), "--system", str(linux)]


def with_libcxx(libcxx, gnu):
    """The paths of gnu_place() with LLVM's standard library in place of GNU's."""
    return [*(a for p in libcxx for a in ("--cxx-library", p)), *gnu[3][-4:]]


def apple_place():
    """The same for Apple's Clang, its SDK and its libc++. None if this is no Mac, or has none."""
    if sys.platform != "darwin":
        return None
    sdk = pathlib.Path(run.output_of(["xcrun", "--show-sdk-path"])[1].strip())
    apple = re.search(r"Apple clang version (\d+\.\d+)", run.output_of(["xcrun", "clang++", "--version"])[1])
    if not apple or not (sdk / "usr" / "include" / "c++" / "v1").exists():
        return None
    arch = {"arm64": "aarch64"}.get(platform.machine(), platform.machine())
    return f"{arch}-macos", "appleclang", apple[1], ["--cxx-library", str(sdk / "usr" / "include" / "c++" / "v1"), "--system", str(sdk / "usr" / "include")]


def apple_triple(target):
    """With the system version that parse.cpp gives Clang."""
    return f"{target.split('-')[0].replace('aarch64', 'arm64')}-apple-macos12"


def libcxx_headers():
    """LLVM's standard library: its folder, with a __config_site as it is for an ordinary Linux in front."""
    found = sorted(glob.glob("/usr/lib/llvm-*/include/c++/v1"))
    if found:
        return [found[-1]]
    found = glob.glob(os.path.expanduser("~/AppData/Local/emsdk/upstream/emscripten/system/lib/libcxx/include"))
    if not found:
        return None
    site = OUT / "libcxx-site"
    site.mkdir(parents=True, exist_ok=True)
    # Emscripten's says "with musl" and "ABI 2". These are the defaults of LLVM's own CMake files.
    (site / "__config_site").write_text("""#pragma once
#define _LIBCPP_ABI_VERSION 1
#define _LIBCPP_ABI_NAMESPACE __1
#define _LIBCPP_HAS_NO_VENDOR_AVAILABILITY_ANNOTATIONS
#define _LIBCPP_PSTL_BACKEND_STD_THREAD
#define _LIBCPP_HARDENING_MODE_DEFAULT _LIBCPP_HARDENING_MODE_NONE
#define _LIBCPP_HAS_NO_TIME_ZONE_DATABASE
""")
    return [str(site), found[0]]


def rows(clang):
    """What can be read here with this version of Clang, and the names of what is missing."""
    found, missing = [], []

    def add(name, where, std, headers, code="", more=()):
        target, compiler, version, paths = where
        found.append(Row(f"{name} {target} {compiler} {version} C{'' if std == 'c' else '++' + str(std)}", target, compiler, version, std,
                         headers, code, [*more, *paths]))

    places = {}  # name of the standard library -> where
    for _, version, env in run.msvc_toolchains() if run.WINDOWS else []:
        if env and (version < "19.50" or int(clang.split(".")[0]) >= 19):  # Microsoft's library asks for Clang 19 from there on
            # As with /MD, or the headers do not say what the library exports.
            paths = [*(a for p in env["INCLUDE"].split(";") if p for a in ("--system", p)), "--define", "_DLL", "--define", "_MT"]
            places[f"microsoft-{version}"] = ("x86_64-windows-msvc", "msvc", version, paths)
        elif env:
            missing.append(f"microsoft-{version} (its library needs a newer Clang than the one this is built with)")
    gnu = gnu_place()
    if gnu:
        places["gnu"] = gnu
        libcxx = libcxx_headers()
        if libcxx:
            places["llvm"] = (gnu[0], "clang", clang, with_libcxx(libcxx, gnu))
        else:
            missing.append("LLVM's standard library")
    elif sys.platform == "darwin":
        if apple := apple_place():
            places["apple"] = apple
        else:
            missing.append("Apple's SDK")
    else:
        missing.append("GNU's standard library")

    for odd in [*ODD, *SMALL]:
        # On a Mac there is only Apple's Clang: it reads what is for GNU's compiler or for Clang, and has to answer like Clang.
        kinds = [(k, max((p for p in places if p.startswith(k)), default=None)) for k in (odd.places if isinstance(odd.places, tuple) else (odd.places,))]
        if "apple" in places and {GNU, CLANG} & {k for k, _ in kinds}:
            kinds = [(CLANG, "apple")]
        for wanted, place in kinds:
            if not place:
                continue
            target, compiler, version, paths = places[place]
            if odd.needs and odd.needs not in (target.split("-")[0], compiler):
                missing.append(f"odd {odd.name}, {place} (it needs {odd.needs})")
                continue
            small = odd in SMALL
            found.append(Row(f"{'' if small else 'odd '}{odd.name}{' C' if odd.std == 'c' else ''}, {place}", odd.target or target, compiler, odd.version or version, odd.std, [], odd.code,
                             [*paths, *(a for f in odd.flags for a in ("--flag", f)), *odd.more], reasons_for(odd, place, wanted, odd.version or version), odd.refused, small,
                             not (odd.target or odd.version or odd.more), odd.called, odd.values))

    for name, where in places.items():
        for std, headers, code in ((14, STL, USES), (17, STL17, USES17), (20, STL20, USES17)):
            add(f"std-{name}", where, std, headers, code)
        add(f"c-{name}", where, "c", C_LIBRARY)

    vcpkg = pathlib.Path("C:/tools/vcpkg/installed/x64-windows/include")
    microsoft = max((p for p in places if p.startswith("microsoft")), default=None)
    for lib in LIBRARIES:
        if lib.place in ("source", "ours", "prebuilt"):  # built and read by headers/real.py
            continue
        place, root = ("gnu", linux_headers()) if lib.place == "gnu" else (microsoft, vcpkg)
        if place not in places:
            continue
        folder = root / lib.folder
        headers = headers_of(lib, folder)
        if headers:
            add(lib.name, places[place], lib.std, headers, lib.code, ["--include", str(folder), *(a for m in lib.more for a in ("--include", str(root / m)))])
        else:
            missing.append(f"{lib.name} for {place}")
    if microsoft:
        add("windows", places[microsoft], 17, ["windows.h"])
    return found, missing


# In front of the numbers about each class in the object file. Nothing of the libraries is run: only this is read.
MARK = struct.pack("<2Q", 0x6c696e6b72756c65, 0x6865616465727321)
PART = 2000  # questions in one file for the real compiler
COMPILES = concurrent.futures.ThreadPoolExecutor(6)


def real_compiler(row):
    """The compiler that the headers of this row were read for: (place, command, how to say where the object file goes), or nothing."""
    folders = [p for flag, p in zip(row.paths, row.paths[1:]) if flag == "--include"]
    if row.compiler == "msvc":
        cl, env = next((cl, env) for cl, version, env in run.msvc_toolchains() if version == row.version)
        command = [cl, "/nologo", "/c", "/w", "/MD", "/EHsc", "/bigobj", "/std:c11" if row.std == "c" else f"/std:c++{row.std}", *(f"/I{p}" for p in folders)]
        return lambda source, out: run.output_of([*command, f"/Fo{out}", *([f"/Fa{out}.asm"] if "-slots-" in out.name else []), str(source)], env=env)
    if row.compiler == "gcc":
        place = run.Wsl("Ubuntu-22.04") if run.WINDOWS else run.Here()
        root = str(linux_headers())  # a copy of what this compiler has itself
        command = [*(["gcc", "-std=gnu17"] if row.std == "c" else ["g++", f"-std=c++{row.std}"]), "-c", "-w", *(f"-I{p.replace(root, '/usr/include')}".replace("\\", "/") for p in folders)]
        return lambda source, out: place.execute([*command, "-o", place.path(out), place.path(source)])
    if row.compiler == "appleclang":
        command = ["xcrun", *(["clang", "-std=gnu17"] if row.std == "c" else ["clang++", f"-std=c++{row.std}"]), "-c", "-w", "-ferror-limit=0", "-target", apple_triple(row.target),
                   *(f"-I{p}" for p in folders)]
        return lambda source, out: run.output_of([*command, "-o", str(out), str(source)])
    return None


def ask_compiler(row, sample, stem):
    """What cl or GCC says to the questions of check_compilers.cpp. What it refuses is left out and counted, as Clang's side of
    `#ifdef __clang__`."""
    compile_file = real_compiler(row)
    # In front of the headers is nothing of ours: they are to be read as the library's users read them.
    c = row.std == "c"
    ours = ["#include <stddef.h>", "void lr_use(void*);"] if c else ["#include <cstddef>", "#include <type_traits>", "template <class T> void lr_use(T);"]
    # Apple's <sys/cdefs.h> has `#define __restrict` with nothing behind it for C++: the questions need the word itself.
    head = [*(f"#include <{h}>" for h in row.headers), *row.code.splitlines(), *ours, "#undef __restrict", *sample["prelude"].splitlines()]
    result = {"skipped": sample["skipped"], "differences": []}

    def compile_part(name, wanted, text_of, before, behind):
        """One file of questions, again without what is refused until the compiler takes it: (what it took, object file, refused, the compiler's words for that, why not)."""
        source, out, refused = WORK[0] / f"{name}.{'c' if c else 'cpp'}", WORK[0] / f"{name}.obj", []
        said = []
        lines = [*head, *before]
        while True:  # each round leaves at least one out
            source.write_text("\n".join([*lines, *map(text_of, wanted), *behind]) + "\n", encoding="utf-8")
            code, text = compile_file(source, out)
            if code == 0:
                return wanted, out, refused, said, None
            # Where the errors are; or, if they are all inside of a template, who used it. GCC also mentions lines that are only similar.
            for at_line in (r"[:(](\d+)[:)][\d: ]*(?:fatal )?error", r"[:(](\d+)"):
                bad = {int(n) - len(lines) - 1 for n in re.findall(re.escape(source.name) + at_line, text)} & set(range(len(wanted)))
                if bad:
                    break
            if not bad:
                return [], None, refused, said, f"{source.name} does not compile: {run.why_not(code, text)[:900]}"
            told = [line.strip() for line in text.splitlines() if re.search(re.escape(source.name) + at_line, line)]
            refused += [wanted[i]["name"] for i in sorted(bad)]
            said += told[:1]
            wanted = [w for i, w in enumerate(wanted) if i not in bad]

    def compiled(kind, wanted, text_of, before, behind):
        """In parts, side by side: a compiler tells of a broken template only at its first use, so what is refused comes out in many
        rounds, and those should repeat a small file."""
        parts = [COMPILES.submit(compile_part, f"{stem}-{kind}-{at // PART}", wanted[at:at + PART], text_of, before, behind) for at in range(0, len(wanted), PART)]
        asked, outs, refused, said = [], [], [], []
        for took, out, without, words, why_not in (part.result() for part in parts):
            asked += took
            outs += [out] if out else []
            refused += without
            said += words
            result["differences"] += [why_not] if why_not else []
        result[kind] = {"asked": len(asked), "refused": len(refused), "why": refused[:5], "said": said[:3]}
        return asked, outs

    marks = "0x6c696e6b72756c65, 0x6865616465727321"

    def marked(outs):
        """What stands behind each mark in the object files: number of the question -> (file, where)."""
        found = {}
        for out in outs:
            data = out.read_bytes()
            at = data.find(MARK)
            while at >= 0:
                found[struct.unpack_from("<Q", data, at + 16)[0]] = (data, at + 24)
                at = data.find(MARK, at + 16)
        return found

    def question(t):
        if c:
            return (f"typedef {t['type']} LrT_{t['at']}; extern const unsigned long long lr_{t['at']}[]; const unsigned long long lr_{t['at']}[] = "
                    f"{{ {marks}, {t['at']}, {', '.join(t['asked'])} }};").replace("LrT)", f"LrT_{t['at']})").replace("(LrT*", f"(LrT_{t['at']}*").replace("(LrT,", f"(LrT_{t['at']},")
        return (f"namespace lr_{t['at']} {{ typedef {t['type']} LrT; extern const unsigned long long is[]; "
                f"const unsigned long long is[] = {{ {marks}, {t['at']}, {', '.join(t['asked'])} }}; }}")

    if row.compiler in ("clang", "appleclang"):
        sample["types"] = [t for t in sample["types"] if not BY_VERSION.search(t["name"])]
    for kind in ("types", "slots"):
        for i, t in enumerate(sample[kind]):
            t["at"] = i
    numbers = 0
    asked, outs = compiled("types", sample["types"], question, [], [])
    found = {at: struct.unpack_from(f"<{len(sample['types'][at]['asked'])}Q", *where) for at, where in marked(outs).items()}
    equal = 0
    for t in asked:
        theirs = found.get(t["at"])
        if theirs is None:
            result["differences"].append(f"{t['name']}: its numbers are not in the object file")
            continue
        numbers += len(theirs)
        wrong = [f"{what.replace('LrT', t['name'])}: the library says {ours}, the compiler {their}" for what, ours, their in zip(t["asked"], t["answers"], theirs) if ours != their]
        equal += not wrong
        result["differences"] += wrong
    result["types"].update(equal=equal, numbers=numbers)

    # A pointer to a virtual function has its place in the table: GCC stores it, cl in the name of the function that it points to.
    asked, outs = compiled("slots", sample["slots"], lambda t: (
        f"namespace lr_{t['at']} {{ struct LrS {{ unsigned long long mark[3]; {t['type']} is; }}; extern const LrS is; "
        f"const LrS is = {{ {{ {marks}, {t['at']} }}, {t['text']} }}; }}"), [], [])
    found, thunks, by_code = marked(outs), {}, set()
    if row.compiler == "msvc":
        for out in outs:
            listing = pathlib.Path(f"{out}.asm").read_text(errors="replace")
            thunks.update({int(at): name for at, name in re.findall(r"^\?is@lr_(\d+)@@\S+ [^?]*?FLAT:(\?\S+)", listing, re.M)})
            # With several bases it is code that puts the numbers there: then only the name is compared.
            stored = [(int(at), name) for at, name in re.findall(r"^\?\?__Eis@lr_(\d+)@@\S+ PROC(?:(?!ENDP).)*?FLAT:(\?\S+\$B\S+)", listing, re.M | re.S)]
            thunks.update(stored)
            by_code.update(at for at, _ in stored)
    equal = 0
    for t in asked:
        if t["at"] not in found:
            result["differences"].append(f"{t['name']}: the pointer to it is not in the object file")
            continue
        data, at = found[t["at"]]
        theirs = [int.from_bytes(data[at + offset:at + offset + size], "little", signed=True) for offset, size, _ in t["fields"]]
        wrong = (t["at"] not in by_code and [n for _, _, n in t["fields"]] != theirs) or t["symbol"] != thunks.get(t["at"], "")
        if wrong:
            result["differences"].append(f"a pointer to {t['name']}: the library says {t['symbol']} {[n for _, _, n in t['fields']]}, the compiler {thunks.get(t['at'], '')} {theirs}")
        equal += not wrong
    result["slots"].update(equal=equal, numbers=len(asked))

    asked, outs = compiled("functions", sample["functions"], lambda f: f"lr_use({f['text']});", ["void lr_all() {"], ["}"])
    # U, and w or v for a weak one: only asked for. Any other letter: this file has it.
    symbols = {name: letter for out in outs for letter, name in re.findall(r"(\w) (\S+)$", run.output_of([shutil.which("llvm-nm") or "nm", str(out)])[1], re.M)}
    missing = [f for f in asked if f["symbol"] not in symbols]  # cl asks for __imp_... exactly where the headers say dllimport
    result["differences"] += [f"{f['name']}: the library says {f['symbol']}, which the compiler does not use" for f in missing]
    others = [f for f in asked if f["symbol"] in symbols and (symbols[f["symbol"]] not in "Uwv") != f["here"]]
    result["differences"] += [f"{f['name']}: the library says that {'this file' if f['here'] else 'a library'} has its symbol, the compiler not" for f in others]
    result["functions"].update(equal=len(asked) - len(missing) - len(others), numbers=2 * len(asked))
    return result


def open_model(tool, model, *more):
    """What a program without Clang says is wrong with a model that was written by one with it: see verify/open_model.cpp."""
    code, said = run.output_of([str(tool.with_name("linkrule-open-model" + tool.suffix)), str(model), *more])[:2]
    return said.splitlines() or [f"exit code {code & 0xffffffff:#x}"] if code else []


def opened_alike(tool, model):
    """The same for the answers that were written beside it: from the model they have to be those from the headers."""
    answers = pathlib.Path(str(model) + ".txt")
    wrong = open_model(tool, model, str(answers))
    if not wrong:
        answers.unlink()  # some ten times as large as the model
    return wrong


def read(tool, row, mistake=None):
    stem = re.sub(r"[^a-zA-Z0-9.=+]+", "-", f"{row.name} {mistake or ''}").strip("-")
    sample = None if row.compiler == "clang" or row.refused or not row.real else WORK[0] / f"{stem}.json"
    command = [str(tool), "--target", row.target, "--compiler", row.compiler, "--version", row.version, *row.paths, "--code", row.code]
    command += ["--macros"] if row.values else []
    command += ["--c"] if row.std == "c" else ["--std", str(row.std)]
    command += [a for h in row.headers for a in ("--header", h)] + (["--mistake", mistake] if mistake else [])
    command += ["--sample", str(sample)] if sample else []
    model = None if mistake or row.refused else WORK[0] / f"{stem}.model"
    command += ["--model", str(model)] if model else []
    try:
        done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8", errors="replace", timeout=120)
    except subprocess.TimeoutExpired:
        return None, "no end after two minutes"
    try:
        answer = json.loads(done.stdout)
        if model:
            answer["opened"] = opened_alike(tool, model)
        if sample:
            answer["sample"] = ask_compiler(row, json.loads(sample.read_text(encoding="utf-8")), stem)
        return answer, done.stderr
    except ValueError:
        return None, (done.stderr or "").strip() or f"exit code {done.returncode & 0xffffffff:#x}"


def wrong_with(row, answer, said):
    """Why this row fails, or nothing."""
    if row.refused:
        return [] if (row.refused in said if answer is None else any(row.refused in e for e in answer["errors"])) else [f"it has to be refused, and the message to name {row.refused}: {'it was read' if answer else said[-300:]}"]
    library = row.reasons is None or "#include" in row.code  # or a few lines of ours
    if answer is None:
        return [f"no answer: {said[-600:]}"]
    # The core answers here as for the Clang that reads, and for one before 20 it knows no names with `auto` in Microsoft's way. cl's own are asked of cl.
    unseen = ["for a compiler of which no such name was seen"] if re.match(r"Clang 1\d\..*msvc", answer["core"]) else []
    problems = [f"Clang: {e}" for e in answer["errors"][:5]] + [f"opened without Clang: {p}" for p in answer["opened"]]
    for kind in KINDS:
        c = answer[kind]
        problems += c["differences"]
        if c["compared"] != c["equal"] and not c["differences"]:
            problems.append(f"{c['compared'] - c['equal']} {kind} differ")
        if c["compared"] + c["declined"] + c["left_out"] + c["unseen"] != c["there"]:
            problems.append(f"{c['there']} {kind} are there, but {c['compared']} compared, {c['declined']} declined, {c['left_out']} left out, {c['unseen']} unseen")
        problems += [f"declined for a reason that is not expected: {n} {kind}, {c['examples'][reason]}" for reason, n in c["reasons"].items()
                     if not any(reason.startswith(("'...' ", "")) and known in reason for known in [*(row.reasons or ()), *unseen, *(DECLINED if library else ())])]
    # The core answers here as for Clang; what it declines for the compiler of the row is with what that one is asked.
    given = [*(r for k in KINDS for r in answer[k]["reasons"]), *answer.get("sample", {}).get("skipped", {})]
    problems += [f"not declined: {reason}" for reason in row.reasons or () if not any(reason in r for r in given)]
    for name in row.called:
        if name not in answer["calls"]["in_code"]:
            problems.append(f"the core does not say how {name} is called: {'; '.join(answer['calls']['refused_in_code'])[:300]}")
    if row.values:
        # Whether an enumeration that says nothing of its type is signed is up to the compiler.
        read_values = answer["values"]
        for name, value in row.values.items():
            if read_values.get(name) not in (value, value.replace("INT32", "int32"), value.replace("INT32", "uint32")):
                problems.append(f"the value of {name} is {read_values.get(name)}, and it has to be {value}")
        problems += [f"the value of {name} is {value}, and nothing says what it has to be" for name, value in read_values.items() if name not in row.values and not name.startswith("V<")]
    if "sample" in answer:
        problems += ["the real compiler: " + d for d in answer["sample"]["differences"]]
        for kind in ASKED:  # intrinsics, and members that cannot be instantiated: a tenth at most so far; of a header of ours nothing
            c = answer["sample"][kind]
            if c["refused"] * 5 > c["asked"] or (c["refused"] and not library):
                problems.append(f"the real compiler does not take {c['refused']} {kind}, and takes only {c['asked']}, as {'; '.join(c['why'])[:200]}: {' | '.join(c['said'])[:900]}")
        if not answer["sample"]["types"]["numbers"] and row.reasons is None:
            problems.append("the real compiler was asked nothing")
    if not row.reasons and not any(answer[k]["compared"] for k in KINDS):
        problems.append("nothing was compared")
    return problems


# One of each thing that a model can have, in few bytes: each is changed.
FOR_DAMAGE = """struct B { long long a; char c : 3; virtual ~B(); virtual int f(int) const; B(const volatile B&); };
struct V : virtual B { int f(int) const override; }; template <class T, int N = 3> struct Box { T t[N]; Box(const Box&); };
enum class E : short { A, Bb = 5 }; typedef int B::*Member; typedef int Arr[3]; inline namespace n { Box<B*> f(const B&, int (*)(E), ...);
inline int g(double d = 1.5, const char* s = "x") { return 1; } extern const int k; template <class... T> void h(T...); extern template void h(int, V*); }"""
# What the libraries of Clang 18 and 20 ask the environment for (the names were searched for in them), and what Microsoft's tools set.
SURROUNDINGS = ["CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH", "OBJCPLUS_INCLUDE_PATH", "NCC_C_INCLUDE_PATH", "NCC_CPLUS_INCLUDE_PATH",
                "XCC_C_INCLUDE_PATH", "XCC_CPLUS_INCLUDE_PATH", "INCLUDE", "EXTERNAL_INCLUDE", "LIBRARY_PATH", "COMPILER_PATH", "SDKROOT", "VCToolsInstallDir", "VCINSTALLDIR",
                "WindowsSdkDir", "UniversalCRTSdkPath", "SCE_ORBIS_SDK_DIR", "SCE_PROSPERO_SDK_DIR", "ROCM_PATH", "HIP_PATH", "CLANG_MODULE_CACHE_PATH", "CLANG_CONFIG_FILE_USER_DIR"]
VERSIONS = {name: "14.0" for name in ("MACOSX_DEPLOYMENT_TARGET", "IPHONEOS_DEPLOYMENT_TARGET", "TVOS_DEPLOYMENT_TARGET", "WATCHOS_DEPLOYMENT_TARGET", "DRIVERKIT_DEPLOYMENT_TARGET")}


def by_surroundings(tool):
    """Whether something of the environment or of the current folder gets in: what is wrong."""
    there = WORK[0] / "surroundings"
    for folder in (there, there / "include", there / "usr" / "include"):
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "lr_around.h").write_text("extern int around;\n")
    code = """#if __has_include(<lr_around.h>) || __has_include("lr_around.h") || __has_include_next(<lr_around.h>)
extern int found;
#endif
#if defined(__ENVIRONMENT_OS_VERSION_MIN_REQUIRED__) && __ENVIRONMENT_OS_VERSION_MIN_REQUIRED__ >= 160000
extern int version;
#endif
extern char date[__DATE__[7] == '1' ? 2 : 1];
extern int here;
"""
    env = {**os.environ, **{name: str(there) for name in SURROUNDINGS}, **VERSIONS, "SOURCE_DATE_EPOCH": "1"}
    problems = []
    for target, compiler, version in (("x86_64-linux-gnu", "gcc", "11.0"), ("x86_64-windows-msvc", "msvc", "19.43"), ("aarch64-macos", "clang", "18.0"), ("aarch64-ios", "clang", "18.0")):
        for words in ((), ("--c",)):
            command = [str(tool), "--target", target, "--compiler", compiler, "--version", version, *words, "--code", code]
            done = subprocess.run(command, cwd=there, env=env, capture_output=True, text=True)
            read = json.loads(done.stdout)["read"] if done.returncode == 0 else done.stderr[:300]
            if read != {"variables": 2}:
                problems.append(f"{target} {' '.join(words)}: of `date` and `here` alone it says {read}")
            for name in ('"lr_around.h"', "lr_around.h"):
                done = subprocess.run([*command, "--header", name], cwd=there, env=env, capture_output=True, text=True)
                if "file not found" not in done.stdout + done.stderr:
                    problems.append(f"{target} {' '.join(words)}: #include {name} is found")
    return problems


def by_macros(tool, gcc, triple):
    """Whether a header read for GCC sees the macros of GCC, and none of Clang: what is wrong, and how many were asked about. gcc: runs it."""
    known = {name if name[0] == "_" else f"__cpp_{name}" for name in re.findall(r'\{"(\w+)", \d', (ROOT / "headers" / "gcc_macros.hpp").read_text(encoding="utf-8"))}
    version = gcc("-dumpversion").split(".")[0]
    problems, asked = [], 0
    for std in (11, 14, 17, 20, 23):
        real = dict(re.findall(r"^#define (__cpp_\w+|__GXX_ABI_VERSION|__GNUC__|__GNUG__|__cplusplus) (\w+)\s*$", gcc(f"-std=c++{std}", "-dM", "-E", "-x", "c++", "-"), re.M))
        if not real:
            continue  # it does not know this standard yet
        code = "".join(f"#if !defined({name}) || {name} != {value}\n#error {name} is {value} for GCC\n#endif\n" for name, value in real.items())
        code += "".join(f"#ifdef {name}\n#error {name} is not defined by GCC\n#endif\n" for name in sorted((known | {"__clang__", "__clang_major__", "__llvm__"}) - set(real)))
        code += "extern int here;\n"
        said = subprocess.run([str(tool), "--target", triple, "--compiler", "gcc", "--version", f"{version}.0", "--std", str(std), "--code", code], capture_output=True, text=True)
        try:
            problems += [f"C++{std}: {e}" for e in json.loads(said.stdout)["errors"]]
        except ValueError:
            problems.append(f"C++{std}: no answer: {said.stderr[-300:]}")
        asked += len(real)
    return problems + ([] if asked else ["GCC said nothing"]), f"{asked} seen as GCC {version} has them"


SHOP = """
#ifdef MAKING_THE_DLL
#define SHOP __declspec(dllexport)
#else
#define SHOP __declspec(dllimport)
#endif
namespace shop {
extern SHOP int count;
SHOP int add(int a, int b);
struct SHOP Till { Till(); virtual ~Till(); int sum(int more) const; static int open; static int opened(); int total; };
struct Half { SHOP int one() const; int other() const; SHOP static int many; };
template <class T> struct Box { T get() const; static T last; T value; };
extern template struct SHOP Box<int>;
int here(int a);
extern int here_too;
}
extern "C" { extern SHOP int c_count; SHOP int c_add(int a, int b); int c_here(int a); }
"""
SHOP_COUNTS = (13, 5, 4)  # imported, variables among them, not imported
SHOP_MADE = """
#include "shop.h"
#include <cstring>
template <class T> T shop::Box<T>::get() const { return value; }
template <class T> T shop::Box<T>::last = 7;
template struct __declspec(dllexport) shop::Box<int>;
int shop::count = 1; int shop::Till::open = 2; int shop::Half::many = 3; int c_count = 4;
int shop::add(int a, int b) { return a + b; }
shop::Till::Till() : total(5) {} shop::Till::~Till() {} int shop::Till::sum(int more) const { return total + more; } int shop::Till::opened() { return open; }
int shop::Half::one() const { return 1; }
int c_add(int a, int b) { return a - b; }
template <class T> const void* at(T what) { const void* p; std::memcpy(&p, &what, sizeof p); return p; }
extern "C" __declspec(dllexport) const void* where(int n) {
    switch (n) { WHERE }
    return nullptr;
}
"""
SHOP_HERE = """
#include "shop.h"
int shop::here(int a) { return a; } int shop::here_too = 6; int shop::Half::other() const { return 2; } int c_here(int a) { return a; }
"""


def link_with_a_dll(tool, version):
    """Links a program with a DLL as another language would: by the symbols and `dll_import` alone, without the headers. The DLL says where
    each thing really is. What is wrong, as lines, and how many names were linked."""
    cl, env = next((cl, env) for cl, v, env in run.msvc_toolchains() if v == version)
    there = WORK[0] / f"dll-{version}"
    there.mkdir(parents=True, exist_ok=True)
    (there / "shop.h").write_text(SHOP)
    done = subprocess.run([str(tool), "--target", "x86_64-windows-msvc", "--compiler", "msvc", "--version", version, "--include", str(there), "--header", "shop.h",
                           "--sample", str(there / "read.json")], capture_output=True, text=True)
    if done.returncode:
        return [f"not read: {done.stderr[-300:]}"], "nothing"
    names = json.loads((there / "read.json").read_text(encoding="utf-8"))["linked"]
    imported = [n for n in names if n["dll_import"]]
    # A constructor or destructor has no address in C++: those are only linked.
    known = [n for n in imported if not re.search(r"::(~?Till|operator=)$", n["name"])]
    where = " ".join(f"case {i}: return {'&' if n['variable'] else 'at(&'}{n['name']}{'' if n['variable'] else ')'};" for i, n in enumerate(known))
    (there / "shop.cpp").write_text(SHOP_MADE.replace("WHERE", where))
    (there / "here.cpp").write_text(SHOP_HERE)

    def program(file, linked):
        """Links each symbol, under a name lr_N that C can write, and checks what is said about it."""
        lines = ["#include <cstdio>", 'extern "C" const void* where(int);']
        for i, (symbol, _) in enumerate(linked):
            lines += [f'#pragma comment(linker, "/include:{symbol}")', f'#pragma comment(linker, "/alternatename:lr_{i}={symbol}")', f'extern "C" const void* lr_{i};']
        lines += ["int main() { int bad = 0;"]
        lines += [f'if (!({right.replace("LR", f"lr_{i}")})) {{ ++bad; std::printf("%s\\n", R"({symbol} leads somewhere else)"); }}' for i, (symbol, right) in enumerate(linked) if right]
        (there / file).write_text("\n".join([*lines, "return bad; }"]) + "\n")

    program("good.cpp", [("__imp_" + n["symbol"], f"LR == where({known.index(n)})" if n in known else None) for n in imported])
    # The stub of a function, and what is not in the DLL, by the symbol itself.
    program("plain.cpp", [(n["symbol"], "reinterpret_cast<int (*)(int, int)>(&LR)(2, 3) == 5" if n["name"] == "shop::add" else None)
                          for n in names if not n["dll_import"] or not n["variable"]])
    variables = [n["symbol"] for n in imported if n["variable"]]
    program("bad.cpp", [(s, None) for s in variables])

    def build(*command):
        return run.output_of([cl, "/nologo", "/W3", "/EHsc", "/MD", *command], env=env, cwd=there)
    problems = []
    for command in (["/LD", "/DMAKING_THE_DLL", "shop.cpp"], ["/c", "here.cpp"], ["good.cpp", "shop.lib"], ["plain.cpp", "here.obj", "shop.lib"]):
        code, text = build(*command)
        if code:
            return [f"{' '.join(command)}: {text[-900:]}"], "nothing"
    for exe in ("good.exe", "plain.exe"):
        code, text = run.output_of([str(there / exe)], cwd=there)
        if code:
            problems.append(f"{exe}: exit code {code}: {text[-400:]}")
    code, text = build("bad.cpp", "shop.lib")
    problems += [f"{s}: a variable of the DLL was linked by its own symbol, which `dll_import` says cannot be" for s in variables if not re.search(r"unresolved external symbol .*" + re.escape(s), text)]
    counts = (len(imported), len(variables), len(names) - len(imported))
    if counts != SHOP_COUNTS:
        problems.append(f"imported, variables among them, and the others: {counts} instead of {SHOP_COUNTS}")
    return problems, f"{len(names)} names linked with a DLL and an object file"


def reader_hash(root):
    """What the key of a saved model says for these sources: the build makes it by the same file."""
    return run.output_of(["cmake", f"-DROOT={root.as_posix()}", "-P", str(ROOT / "headers" / "reader_hash.cmake")])[1].strip()


def forgotten_sources():
    """Sources of the reader that can change one word, and the key stays. The ones of this check may: no model depends on them."""
    there = WORK[0] / "reader"
    files = [f.relative_to(ROOT) for folder in ("headers", "include/linkrule", "src") for f in sorted((ROOT / folder).glob("*.[ch]pp"))]
    for file in files:
        (there / file).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / file, there / file)
    used, left = set(), [pathlib.Path(f"headers/{name}.cpp") for name in ("parse", "reader", "values", "saved")] + [pathlib.Path(f"src/{name}.cpp") for name in ("model", "saved_model", "target")]
    while left:  # what these include, and what that includes
        file = left.pop()
        used.add(file)
        for name in re.findall(r'^#include "([^"]+)"', (ROOT / file).read_text(encoding="utf-8"), re.M):
            left += [f for f in (pathlib.Path(name), "include" / pathlib.Path(name), file.parent / name) if f in files and f not in used]
    before, forgotten = reader_hash(there), []
    for file in sorted(used):
        text = (there / file).read_bytes()
        (there / file).write_bytes(text + b"// changed\n")
        forgotten += [file.as_posix()] * (reader_hash(there) == before)
        (there / file).write_bytes(text)
    return forgotten, len(used), len(before) == 64 and reader_hash(there) == before


def saved_model(tool, mistake=None):
    """What is wrong with a saved model when headers, the request or the file change."""
    folder = WORK[0] / f"saved-{mistake or 'model'}"
    folder.mkdir(exist_ok=True)
    code, said = run.output_of([str(tool), "--files-change", str(folder), "--reader", reader_hash(ROOT), *(["--mistake", mistake] if mistake else [])])[:2]
    return said.split("\n")[:-1] or ([f"exit code {code}"] if code else [])


def saved_model_mistakes(tool):
    """Mistakes in when a saved file is taken, and a field that a struct gets and its list does not: the build has to stop."""
    failed = 0
    for mistake in ("forgotten_headers", "forgotten_places", "forgotten_request", "forgotten_reader"):
        problems = saved_model(tool, mistake)
        noticed = bool(problems) and not problems[0].startswith("exit code")
        failed += not noticed
        print(f"{'noticed' if noticed else 'MISSED ':8} {mistake:32} by {problems[0][:120] if problems else 'nothing'}")
    forgotten, sources, sane = forgotten_sources()
    failed += bool(forgotten) or not sane
    print(f"one word more in each of {sources} sources of the reader: " + ("no saved model is taken" if sane and not forgotten else f"MISSED {forgotten or 'there is no hash'}"))
    compiler = next((c for c in ("clang++", "clang++-20", "clang++-18", "g++") if shutil.which(c)), None)
    if not compiler:
        print("not here: a compiler for a new field in the model")
        return failed + 1
    public = {file: (ROOT / "include" / "linkrule" / file).read_text(encoding="utf-8") for file in ("model.hpp", "declarations.hpp", "headers.hpp", "target.hpp", "result.hpp")}
    lists = [(ROOT / file).read_text(encoding="utf-8") for file in ("src/fields.hpp", "headers/saved.hpp")]
    listed = re.findall(r"^LINKRULE_FIELDS\((\w+(?:::\w+)?),", "".join(lists), re.M)

    def compiles(struct):
        folder = WORK[0] / "fields" / struct.replace("::", "-")
        (folder / "linkrule").mkdir(parents=True, exist_ok=True)
        planted = 0
        for file, text in public.items():
            text, n = re.subn(rf"^( *struct {struct.split('::')[-1]} \{{)", r"\1 int planted;", text, flags=re.M)
            planted += n
            (folder / "linkrule" / file).write_text(text, encoding="utf-8")
        assert planted == (struct != "nothing"), f"{struct} is defined {planted} times"
        (folder / "fields.cpp").write_text('#include "headers/saved.hpp"\n', encoding="utf-8")
        code, said = run.output_of([compiler, "-std=c++17", "-fsyntax-only", "-I", str(folder), "-I", str(ROOT), str(folder / "fields.cpp")])
        return code == 0, said

    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for struct, (fine, said) in zip(["nothing", *listed], pool.map(compiles, ["nothing", *listed])):
            noticed = fine if struct == "nothing" else not fine and "decomposes into" in said
            failed += not noticed
            if not noticed:
                print(f"MISSED   a new field in {struct}: {said[:300]}")
    print(f"a new field in each of {len(listed)} structs, one at a time: {'the build stops' if not failed else 'see above'}")
    return failed


def damaged_models(tool, wanted):
    """Every length, every byte, and with a head that fits to them, for the small headers of each place; and the mistakes of the program that looks."""
    failed = 0
    for row in {(row.target, row.compiler): row for row in wanted}.values():
        model = WORK[0] / f"damaged {row.name}.model".replace(" ", "-").replace(",", "")
        command = [str(tool), "--target", row.target, "--compiler", row.compiler, "--version", row.version, "--std", str(row.std if row.std != "c" else 17), "--code", FOR_DAMAGE, "--model", str(model)]
        code, said = run.output_of(command)[:2]
        problems = [said[-300:]] if code else [*open_model(tool, model, str(model) + ".txt"), *open_model(tool, model, "--damage")]
        failed += bool(problems)
        print(f"{'FAILED' if problems else 'passed'} a model of {model.stat().st_size if model.exists() else 0} bytes, damaged: {row.name} {' '.join(problems)[:600]}", flush=True)
        for mistake, words in {"lost_field": (str(model) + ".txt",), "unchecked": ("--damage",), "deeper": ("--damage",), "whole": ("--damage",)}.items():
            noticed = [p for p in open_model(tool, model, *words, mistake) if not p.startswith("exit code")]
            failed += not noticed
            print(f"{'noticed' if noticed else 'MISSED ':8} {mistake:32} by {noticed[0][:120] if noticed else 'nothing'}", flush=True)
    return failed or not wanted


def self_test(tool, wanted):
    """Every mistake is made in the small headers, and the comparison with Clang has to notice it by a difference: neither a crash nor what
    is known to be wrong without the mistake counts. The real compilers are asked with the mistake as well; there what they refuse, and
    take without it, counts too. One is "not here" only if every row says that its ABI does not ask for such a thing; one that found nothing to change is missed."""
    mistakes = re.findall(r'^\s*\{"(\w+)", \[', (ROOT / "headers" / "check.cpp").read_text(), re.M)
    failed = by_real = 0
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for row, (answer, said) in zip(wanted, pool.map(lambda r: read(tool, r), wanted)):
            for p in wrong_with(row, answer, said):
                failed += 1
                print(f"FAILED without a mistake: {row.name}: {p[:300]}")
        jobs = {(m, row.name): pool.submit(read, tool, row, m) for m in mistakes for row in wanted}
        for at, mistake in enumerate(mistakes):
            clang, real, here = {}, {}, False
            for row in wanted:
                answer, said = jobs[mistake, row.name].result()
                here |= f"not for this target: {mistake}" not in (said or "")
                made = re.search(r"(\d+) times", said or "")
                if not (made and int(made[1]) and answer):
                    continue
                name = row.name.split(", ")[-1] + (" C" if row.std == "c" else "")
                kinds = [k for k in KINDS if answer[k]["compared"] > answer[k]["equal"]]
                clang.update({name: kinds} if kinds else {})
                sample = answer.get("sample")
                kinds = [k for k in ASKED if sample[k]["refused"] or sample[k]["equal"] < sample[k]["asked"]] if sample else []
                real.update({name: kinds} if kinds else {})
            say = lambda who: "; ".join(f"{name}: {', '.join(kinds)}" for name, kinds in who.items()) or "nothing"  # noqa: E731
            print(f"{'noticed' if clang else 'not here' if not here else 'MISSED ':8} {mistake:32} beside Clang by {say(clang)}\n{'':41} by the compiler itself: {say(real)}", flush=True)
            print(json.dumps({"done": at + 1, "total": len(mistakes)}), flush=True)
            failed += here and not clang
            by_real += bool(real)
    print(f"{len(mistakes)} mistakes, {failed} problems; the real compilers notice {by_real} of them, too")
    return failed


def main():
    if run.WINDOWS:  # a compiler that crashes only gives its exit code: no window on somebody's screen. What it starts inherits this
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    parser = argparse.ArgumentParser()
    parser.add_argument("--tool", default=None, help="linkrule-headers-check; found in build*/ otherwise")
    parser.add_argument("--only", default="")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--problems", type=int, default=25, help="how many of them to print for each row")
    parser.add_argument("--jobs", type=int, default=6)
    options = parser.parse_args()
    tool = options.tool or next((f for f in glob.glob(str(ROOT / "build*" / "**" / "linkrule-headers-check*"), recursive=True) if pathlib.Path(f).suffix in ("", ".exe") and os.path.isfile(f)), None)
    if not tool:
        sys.exit("build linkrule-headers-check first: cmake with -DLINKRULE_HEADERS=ON")
    tool = pathlib.Path(tool).resolve()
    clang = run.output_of([str(tool), "--clang-version"])[1].strip()
    WORK[0] = OUT / f"clang-{clang}"
    WORK[0].mkdir(exist_ok=True)
    found, missing = rows(clang)
    wanted = [row for row in found if row.small == options.self_test and options.only in row.name]
    gnu = next((row for row in found if row.compiler == "gcc"), None)
    # The rows that are more than reading headers: each answers with its problems and what it looked at.
    more = {"saved model": lambda: (saved_model(tool), "taken from its file as long as it holds"),
            "surroundings": lambda: (by_surroundings(tool), "nothing of the environment or the current folder is read")}
    if gnu:
        more["macros of GCC"] = lambda: by_macros(tool, lambda *words: on_linux("g++", *words), gnu.target)
    for version in sorted({row.version for row in found if row.compiler == "msvc"}):
        more[f"dll {version}"] = lambda version=version: link_with_a_dll(tool, version)
    more = {name: ask for name, ask in more.items() if options.only in name}
    if not wanted and (options.self_test or not more):
        sys.exit("nothing to read here has such a name")
    if options.self_test:
        sys.exit(1 if self_test(tool, wanted) + saved_model_mistakes(tool) + damaged_models(tool, wanted) else 0)
    more_failed = 0
    for name, ask in more.items():
        problems, words = ask()
        more_failed += bool(problems)
        print(f"{'FAILED' if problems else 'passed'} {name}: {words}")
        for p in problems[:options.problems]:
            print(f"       ! {p}")
    failed, total = 0, {kind: collections.Counter() for kind in KINDS}
    real = {kind: collections.Counter() for kind in ASKED}
    reasons, examples = collections.defaultdict(collections.Counter), {}
    missed = collections.defaultdict(set)  # names, as a library is read more than once

    def numbers(kind, c):
        return (f"{kind}: {c['there']} there, {c['equal']} of {c['compared']} equal ({c['answers']} answers), {c['declined']} declined, "
                f"{c['left_out']} left out with their class, {c['unseen']} not looked at")

    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        for at, (row, (answer, said)) in enumerate(zip(wanted, pool.map(lambda r: read(tool, r), wanted))):
            problems = wrong_with(row, answer, said)
            failed += bool(problems)
            print(f"{'FAILED' if problems else 'passed'} {row.name}" + (f"; the core answers as for {answer['core']}" if answer else ""))
            for kind in total if answer else ():
                c = answer[kind]
                total[kind].update({k: n for k, n in c.items() if isinstance(n, int)})
                print("       " + numbers(kind, c))
                for reason, n in sorted(c["reasons"].items(), key=lambda r: -r[1]):
                    print(f"           {n:6} {reason}")
                    reasons[row.name.split()[0]][reason] += n
                    missed[row.name.split()[0], reason].update(c["missed"].get(reason, ()))
                    examples.setdefault((row.name.split()[0], reason), c["examples"][reason])
            if answer:
                calls = answer["calls"]
                print(f"       calls: {calls['answered']} functions with an answer" + "".join(f"\n           {n:6} without: {why}" for why, n in sorted(calls["refused"].items(), key=lambda r: -r[1])))
                print("".join(f"       {n} classes or enumerations without a name for others: {why}\n" for why, n in sorted(answer["not_named"].items(), key=lambda r: -r[1])), end="")
            if answer and "sample" in answer:
                sample = answer["sample"]
                for kind in ASKED:
                    c = sample[kind]
                    real[kind].update({k: c[k] for k in ("asked", "equal", "refused", "numbers")})
                    print(f"       {row.compiler} {row.version} itself, {kind}: {c['equal']} of {c['asked']} equal ({c['numbers']} answers); {c['refused']} it does not take"
                          + (f", as {'; '.join(c['why'][:3])[:200]}" if c["why"] else ""))
                print("       no program can name: " + ", ".join(f"{n} {why}" for why, n in sorted(sample["skipped"].items(), key=lambda s: -s[1])))
            for p in problems[:options.problems]:
                print(f"       ! {p[:700]}")
            print(json.dumps({"done": at + 1, "total": len(wanted)}), flush=True)
    for library, all_of_it in reasons.items():
        print(f"declined in {library}, all rows together:")
        for reason, n in all_of_it.most_common():
            print(f"    {n:6} {reason}   e.g. {examples[library, reason][:200]}")
    print("of these, what a library can have a symbol for (dllimport, extern template, or no body in the headers):")
    for (library, reason), names in sorted(missed.items()):
        hollow = {n for n in names if "(a template without a body, " in n}
        names -= hollow
        if hollow:
            print(f"    {len(hollow):6} {library}: templates without a body, as {min(hollow, key=len)[:100]}: {reason}")
        if names:
            print(f"    {len(names):6} {library}: {reason}")
            for name in sorted(names)[:options.problems]:
                print(f"               {name[:260]}")
    for kind, c in total.items():
        print("all " + numbers(kind, c))
    for kind, c in real.items():
        print(f"all {kind} asked of the real compiler: {c['equal']} of {c['asked']} equal ({c['numbers']} answers), {c['refused']} it does not take")
    for name in missing:
        print(f"not here: {name}")
    failed += more_failed
    if not more and not any(c["compared"] for c in total.values()) and not all(row.reasons is not None for row in wanted):
        sys.exit("nothing was compared")
    print(f"{len(wanted) + len(more) - failed} of {len(wanted) + len(more)} rows passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
