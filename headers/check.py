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
import glob
import json
import os
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "verify"))
import run  # noqa: E402  how compilers are found

OUT = run.OUT / "headers"
OUT.mkdir(parents=True, exist_ok=True)

# Why something may have no answer: by the reader, or by the core about what the reader gave it.
DECLINED = [
    "a variable made from a template",
    "a template parameter declared auto, or whose type depends on another",
    "the model has no type like",
    "a template argument that is",
    "a template argument of more than 64 bits",
    "#pragma vtordisp",
    "this deduced result",
    "a typedef that lowers the alignment",
    "a function with a `requires` of its own",
    "a function with enable_if",
    "a consteval function",
    "Clang found a mistake in it",
    "Clang finds a mistake when it works out",
    "the signature of this function cannot be expressed as it is written",
    "the name of something that has none",
    "something in a block inside of a function",
    "a deduced result",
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

Row = collections.namedtuple("Row", "name target compiler version std headers code paths")


def linux_headers():
    """/usr/include of the WSL distribution, or of this Linux."""
    if not run.WINDOWS:
        return pathlib.Path("/usr/include")
    there = OUT / "linux"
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


# Differences whose reason is known: (what it says, where, why, how many at most in one row). Not hidden: every run counts them.
KNOWN = [
    ("trivially copyable: the library says 1, Clang says 0", r"^std::sub_match<|_ResultHolder<std::pair<", "a base or field like Microsoft's "
     "std::pair is copied with an operator= that is a template, because its real one takes const volatile&: Record::copy_assign cannot say it", 6),
]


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


def rows():
    """What can be read here, and the names of what is missing."""
    found, missing = [], []

    def add(name, where, std, headers, code="", more=()):
        target, compiler, version, paths = where
        found.append(Row(f"{name} {target} {compiler} {version} C{'' if std == 'c' else '++' + str(std)}", target, compiler, version, std,
                         headers, code, [*more, *paths]))

    places = {}  # name of the standard library -> where
    for _, version, env in run.msvc_toolchains() if run.WINDOWS else []:
        if env and version < "19.50":  # Microsoft's library from there on refuses Clang 18
            paths = [a for p in env["INCLUDE"].split(";") if p for a in ("--system", p)]
            places[f"microsoft-{version}"] = ("x86_64-windows-msvc", "msvc", version, paths)
        elif env:
            missing.append(f"microsoft-{version} (its library needs a newer Clang than the one this is built with)")
    linux = linux_headers()
    gnu = sorted(p.name for p in (linux / "c++").iterdir()) if linux and (linux / "c++").exists() else []
    if gnu:
        cxx = [linux / "c++" / gnu[-1], linux / "x86_64-linux-gnu" / "c++" / gnu[-1]]
        system = ["--system", str(linux / "x86_64-linux-gnu"), "--system", str(linux)]
        places["gnu"] = ("x86_64-linux-gnu", "gcc", f"{gnu[-1]}.0", [a for p in cxx for a in ("--cxx-library", str(p))] + system)
        libcxx = libcxx_headers()
        if libcxx:
            places["llvm"] = ("x86_64-linux-gnu", "clang", "18.1", [a for p in libcxx for a in ("--cxx-library", p)] + system)
        else:
            missing.append("LLVM's standard library")
    else:
        missing.append("GNU's standard library")

    for name, where in places.items():
        for std, headers, code in ((14, STL, USES), (17, STL17, USES17), (20, STL20, USES17)):
            add(f"std-{name}", where, std, headers, code)
        add(f"c-{name}", where, "c", C_LIBRARY)

    def library(name, place, folder, std, headers, code="", more=()):
        if place not in places:
            return
        if (folder / headers[0]).exists():
            add(name, places[place], std, headers, code, ["--include", str(folder), *more])
        else:
            missing.append(f"{name} for {place}")

    if linux:
        library("fmt", "gnu", linux, 17, ["fmt/format.h", "fmt/chrono.h", "fmt/ostream.h", "fmt/ranges.h"], "template class fmt::basic_memory_buffer<char, 100>;")
        library("sdl", "gnu", linux / "SDL2", 17, ["SDL.h"], more=["--include", str(linux / "x86_64-linux-gnu")])
        library("sdl", "gnu", linux / "SDL2", "c", ["SDL.h"], more=["--include", str(linux / "x86_64-linux-gnu")])
        library("spdlog", "gnu", linux, 17, ["spdlog/spdlog.h", "spdlog/sinks/basic_file_sink.h"])
        library("bullet", "gnu", linux / "bullet", 14, ["btBulletDynamicsCommon.h"])
        library("eigen", "gnu", linux / "eigen3", 14, ["Eigen/Dense"], "template class Eigen::Matrix<float, 4, 4>; typedef Eigen::MatrixXd M1; typedef Eigen::Quaternionf M2;")
        library("opencv", "gnu", linux / "opencv4", 14, ["opencv2/core.hpp", "opencv2/imgproc.hpp"])
        library("gtest", "gnu", linux, 14, ["gtest/gtest.h"])
    if run.WINDOWS:
        vcpkg = pathlib.Path("C:/tools/vcpkg/installed/x64-windows/include")
        for place in [p for p in places if p.startswith("microsoft")][-1:]:
            library("sfml", place, vcpkg, 17, ["SFML/Audio.hpp", "SFML/Graphics.hpp", "SFML/Network.hpp", "SFML/System.hpp", "SFML/Window.hpp"])
            library("clang", place, vcpkg, 17, ["clang/AST/ASTContext.h", "clang/AST/DeclCXX.h", "clang/AST/ExprCXX.h", "clang/Sema/Sema.h", "clang/Frontend/CompilerInstance.h"])
            library("windows", place, pathlib.Path(next(p for p in places[place][3] if p.endswith("um"))), 17, ["windows.h"])
    return found, missing


def read(tool, row, mistake=None):
    command = [str(tool), "--target", row.target, "--compiler", row.compiler, "--version", row.version, *row.paths, "--code", row.code]
    command += ["--c"] if row.std == "c" else ["--std", str(row.std)]
    command += [a for h in row.headers for a in ("--header", h)] + (["--mistake", mistake] if mistake else [])
    try:
        done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8", errors="replace", timeout=120)
    except subprocess.TimeoutExpired:
        return None, "no end after two minutes"
    try:
        return json.loads(done.stdout), done.stderr
    except ValueError:
        return None, (done.stderr or "").strip() or f"exit code {done.returncode & 0xffffffff:#x}"


def wrong_with(answer, said):
    """Why this row fails, or nothing."""
    if answer is None:
        return [f"no answer: {said[-600:]}"]
    problems = [f"Clang: {e}" for e in answer["errors"][:5]]
    for kind in ("classes", "functions", "variables"):
        c = answer[kind]
        fresh = list(c["differences"])
        for what, where, _, most in KNOWN:
            same = [d for d in fresh if what in d and re.search(where, d)]
            if len(same) <= most:
                fresh = [d for d in fresh if d not in same]
                c["known"] = c.get("known", 0) + len(same)
        problems += fresh
        if c["compared"] - c["equal"] != c.get("known", 0) and not fresh:
            problems.append(f"{c['compared'] - c['equal']} {kind} differ")
        if c["compared"] + c["declined"] + c["unlinked"] + c["unseen"] != c["there"]:
            problems.append(f"{c['there']} {kind} are there, but {c['compared']} compared, {c['declined']} declined, {c['unlinked']} with nothing to link to, {c['unseen']} unseen")
        problems += [f"declined for a reason that is not expected: {n} {kind}, {c['examples'][reason]}" for reason, n in c["reasons"].items()
                     if not any(reason.startswith(("'...' ", "")) and known in reason for known in DECLINED)]
    if not answer["functions"]["compared"]:
        problems.append("nothing was compared")
    return problems


def self_test(tool, wanted):
    """Every mistake is made in a row that has something of that kind, and the comparison has to notice."""
    chosen = {row.name.split()[0]: row for row in wanted}
    mistakes = re.findall(r'^\s*\{"(lost_\w+)"', (ROOT / "headers" / "check.cpp").read_text(), re.M)
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        jobs = {(m, name): pool.submit(read, tool, row, m) for m in mistakes for name, row in chosen.items()}
        for mistake in mistakes:
            noticed = []
            for name in chosen:
                answer, said = jobs[mistake, name].result()
                made = re.search(r"(\d+) times", said or "")
                if made and int(made[1]) and (answer is None or any(answer[k]["compared"] != answer[k]["equal"] for k in ("classes", "functions", "variables"))):
                    noticed.append(name)
            print(f"{'noticed' if noticed else 'MISSED ':8} {mistake:24} {', '.join(noticed)}", flush=True)
            failed += not noticed
    return failed


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tool", default=None, help="linkrule-headers-check; found in build*/ otherwise")
    parser.add_argument("--only", default="")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--skip", default=None, help="and not this")
    parser.add_argument("--problems", type=int, default=25, help="how many of them to print for each row")
    parser.add_argument("--jobs", type=int, default=6)
    options = parser.parse_args()
    tool = options.tool or next(iter(glob.glob(str(ROOT / "build*" / "**" / "linkrule-headers-check*"), recursive=True)), None)
    if not tool:
        sys.exit("build linkrule-headers-check first: cmake with -DLINKRULE_HEADERS=ON")
    found, missing = rows()
    wanted = [row for row in found if options.only in row.name and not (options.skip and options.skip in row.name)]
    if not wanted:
        sys.exit("nothing to read here has such a name")
    if options.self_test:
        sys.exit(1 if self_test(tool, wanted) else 0)
    failed, total = 0, {kind: collections.Counter() for kind in ("classes", "functions", "variables")}
    reasons, examples = collections.defaultdict(collections.Counter), {}

    def numbers(kind, c):
        return (f"{kind}: {c['there']} there, {c['equal']} of {c['compared']} equal ({c['answers']} answers{', ' + str(c['known']) + ' known to differ' if c.get('known') else ''}), {c['declined']} declined, "
                f"{c['unlinked']} with nothing to link to, {c['unseen']} not looked at")

    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        for at, (row, (answer, said)) in enumerate(zip(wanted, pool.map(lambda r: read(tool, r), wanted))):
            problems = wrong_with(answer, said)
            failed += bool(problems)
            print(f"{'FAILED' if problems else 'passed'} {row.name}" + (f"; the core answers as for {answer['core']}" if answer else ""))
            for kind in total if answer else ():
                c = answer[kind]
                total[kind].update({k: n for k, n in c.items() if isinstance(n, int)})
                print("       " + numbers(kind, c))
                for reason, n in sorted(c["reasons"].items(), key=lambda r: -r[1]):
                    print(f"           {n:6} {reason}")
                    reasons[row.name.split()[0]][reason] += n
                    examples.setdefault((row.name.split()[0], reason), c["examples"][reason])
            for p in problems[:options.problems]:
                print(f"       ! {p[:700]}")
            print(json.dumps({"done": at + 1, "total": len(wanted)}), flush=True)
    for library, all_of_it in reasons.items():
        print(f"declined in {library}, all rows together:")
        for reason, n in all_of_it.most_common():
            print(f"    {n:6} {reason}   e.g. {examples[library, reason][:200]}")
    for kind, c in total.items():
        print("all " + numbers(kind, c))
    for name in missing:
        print(f"not here: {name}")
    print(f"{len(wanted) - failed} of {len(wanted)} rows passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
