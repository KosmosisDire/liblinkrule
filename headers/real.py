"""Makes the bindings of real libraries with linkrule-bind, and uses them.

    python headers/real.py                 every library of headers/libraries.py that is built here
    python headers/real.py --only sfml     rows whose name contains this
    python headers/real.py --compiler MinGW     only with this compiler: a part of its name, as in the rows

linkrule-bind gets what any user has: headers, folders, defines, the compiler and the built library. Its list says what every public function and variable
became, the largest reasons first. Then a client that knows no C++ uses the library by what was made alone, and has to print what a C++ program prints.
"""
import argparse
import collections
import csv
import ctypes
import json
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "verify"))
import run  # noqa: E402  how compilers are found
import check  # noqa: E402  beside this file: where Linux and its headers are
import build  # noqa: E402  beside this file
from libraries import LIBRARIES, Library, headers_of, prebuilt  # noqa: E402  beside this file

OUT = run.OUT / "real"
VCPKG = pathlib.Path("C:/tools/vcpkg/installed/x64-windows")


def own_llvm():
    """The LLVM that linkrule-bind is built with, and whether that has the static runtime of cl."""
    for cache in ROOT.glob("build*/CMakeCache.txt"):
        kept = dict(re.findall(r"^(\w+):\w+=(.*)$", cache.read_text(encoding="utf-8", errors="replace"), re.M))
        if "LLVM_DIR" in kept and next(cache.parent.glob("linkrule-bind*"), None):
            # Resolved: Ubuntu has llvm-18/cmake, a link to llvm-18/lib/cmake/llvm, and CMake finds that first.
            above = pathlib.Path(kept["LLVM_DIR"]).resolve().parents  # lib/cmake/llvm, or share/llvm of vcpkg
            return next((f for f in above if (f / "include/llvm").is_dir()), pathlib.Path("no LLVM")), kept.get("CMAKE_MSVC_RUNTIME_LIBRARY") == "MultiThreaded"
    return pathlib.Path("no LLVM"), False


class Compiler:
    """Has `name`, `env`, `cmake` (words that name it), `prefix` and `suffix` of a static library's file, `triple` for LLVM."""
    prefix = ""
    no_object = "-fsyntax-only"  # the flag to compile and write nothing
    builder = None  # another Compiler, whose libraries this one's wrappers and clients are to work with
    library_of = ""  # for the folder of what it builds: whose C++ library that uses, if its name does not say so
    packages = False  # whether the system has libraries of its own that a row's needs name, as words for the linker (-lNAME)

    def at(self, lib):
        """The folder with its include, lib and bin."""
        if lib.place == "prebuilt":
            return build.unpacked(lib.archive or lib.name, self.triple, run.OUT)
        return VCPKG if lib.place == "microsoft" else own_llvm()[0] if lib.place == "ours" else self.built(lib.name)

    def packaged(self, lib):
        """Whether it is the package of a Linux distribution."""
        return False

    def archive(self, lib):
        """That of its makers for this compiler, if there is one."""
        return prebuilt(lib).archives.get(self.triple) if lib.place == "prebuilt" and not self.packaged(lib) else None

    def row_of(self, lib):
        """Its row with what the archive for this compiler says besides."""
        archive = self.archive(lib)
        return lib._replace(defines=[*lib.defines, *archive.defines], needs=[*lib.needs, *archive.system], words=[*lib.words, *archive.words]) if archive else lib

    def built(self, name):
        if self.builder:
            return self.builder.built(name)
        return build.built(name, (self.name + self.library_of).replace(" ", "-"), self.cmake, {**os.environ, **self.env}, run.OUT)

    def others(self, lib):
        """What it needs of SOURCES, which is built with it."""
        return [self.built(n) for n in build.SOURCES[lib.name].after] if lib.place == "source" and self.at(lib) else []

    def folder(self, lib):
        at, include = self.at(lib) or pathlib.Path("/nowhere"), prebuilt(lib).include if lib.place == "prebuilt" else "include"
        return (next(at.glob(include), at / "nowhere") if "*" in include else at / include) / lib.folder

    def files(self, lib):
        """What it was built to, and what else it needs."""
        if lib.place == "microsoft":
            return sorted({f for pattern in lib.libs for f in (VCPKG / "lib").glob(pattern)}), [VCPKG / "lib" / n for n in lib.needs]

        def find(folder, patterns, lib="lib"):
            return {f for pattern in patterns for f in folder.glob(f"{lib}/{self.prefix}{pattern}{self.suffix}")}
        if lib.place == "prebuilt":
            return sorted(find(self.at(lib), lib.libs, prebuilt(lib).lib)), [pathlib.Path(n) for n in lib.needs]
        system = [pathlib.Path(n) for n in lib.needs if n.startswith("-l") and self.packages]  # words for the linker, which a list of files takes, too
        return sorted(find(self.at(lib), lib.libs)), sorted({f for o in self.others(lib) for f in find(o, lib.needs)}) + system

    def loaded(self, lib):
        """The DLLs that belong to import libraries among files()."""
        if lib.place == "prebuilt":
            return [] if prebuilt(lib).static else [self.at(lib) / "bin" / f"{name}.dll" for name in lib.libs]
        return sorted({f for pattern in lib.libs for f in (VCPKG / "bin").glob(pattern.removesuffix(".lib").rstrip("*") + "*.dll")}) if lib.place == "microsoft" else []

    def includes(self, lib):
        return [self.folder(lib), *(o / "include" for o in self.others(lib))]

    def run(self, lib, exe, *words):
        """Its exit code, what it prints, and apart from that what it or the library says on stderr."""
        done = subprocess.run([str(exe), *map(str, words)], env=self.surroundings(lib), stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
        return done.returncode, *(text.decode("utf-8", "replace") for text in (done.stdout, done.stderr))

    def surroundings(self, lib):
        return {**self.env, "PATH": f"{self.at(lib) / 'bin'};{self.env.get('PATH', self.env.get('Path', ''))}"}

class Cl(Compiler):
    """cl with the libraries that vcpkg built. Or, with `clang`, its path and version, Clang with cl's command line, library and linker."""
    no_object = "/Zs"
    suffix, triple = ".lib", "x86_64-pc-windows-msvc"
    SYSTEM = [f"{n}.lib" for n in "user32 gdi32 advapi32 comdlg32 shell32 ole32 oleaut32 uuid ws2_32 version ntdll psapi".split()]

    def __init__(self, version, cl, env, debug=False, clang=None, builder=None, static=False):
        self.name, self.cl, self.env, self.debug, self.builder, self.static = f"cl {version}{' debug' if debug else ''}", cl, env, debug, builder, static
        if clang:
            self.cl, number = clang
            self.name = f"Clang {number} for Windows"
            self.library_of = f" cl {version}"
        cl = self.cl
        d = "d" * debug
        self.runtime = ["libcmt.lib", "libcpmt.lib", "libvcruntime.lib", "libucrt.lib", "kernel32.lib"] if static else [f"msvcrt{d}.lib", f"msvcprt{d}.lib", f"vcruntime{d}.lib", f"ucrt{d}.lib", "kernel32.lib"]
        if builder:
            self.name += f", libraries of {builder.name}"
        if static:
            self.name += " static"
        self.cmake = [f"-DCMAKE_{language}_COMPILER={pathlib.Path(cl).as_posix()}" for language in ("CXX", "C")] + ["-DCMAKE_BUILD_TYPE=Debug"] * debug

    def command(self, lib, c=False):
        """The compiler with the flags that a program has which uses this library."""
        return [self.cl, "/MDd" if self.debug else "/MT" if self.static else "/MD", "/EHsc", "/utf-8", *([] if c else [f"/std:c++{17 if lib.std == 'c' else lib.std}"]), *["/Zc:__cplusplus", "/permissive-"] * lib.strict,
                *(f"/I{i}" for i in self.includes(lib)), *(f"/D{d}" for d in lib.defines)]

    def compile(self, lib, source, out):
        return run.output_of([*self.command(lib), "/nologo", "/c", "/w", "/bigobj", f"/Fo{out}", str(source)], env=self.env, timeout=1500)

    def program(self, lib, objects, files, out):
        """An .exe, or why not. vcpkg's libraries for this are DLLs, which run() finds."""
        if self.debug:  # what the debug runtime finds wrong is said on stderr and ends the program, not a window on somebody's screen
            quiet = out.with_name("quiet.cpp")
            quiet.write_text("#include <crtdbg.h>\n#include <stdlib.h>\nstatic int quiet() {\n    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);\n"
                             "    for (int i = 0; i < _CRT_ERRCNT; ++i) { _CrtSetReportMode(i, _CRTDBG_MODE_FILE); _CrtSetReportFile(i, _CRTDBG_FILE_STDERR); }\n    return 0;\n}\nint lr_quiet = quiet();\n", encoding="utf-8")
            code, text = self.compile(lib, quiet, quiet.with_suffix(".obj"))
            if code:
                return text[-900:]
            objects = [quiet.with_suffix(".obj"), *objects]
        listed = out.with_suffix(".rsp")
        listed.write_text("\n".join(f'"{f}"' for f in [*objects, *files, *self.runtime, *self.SYSTEM, "legacy_stdio_definitions.lib"]), encoding="utf-8")
        code, text = run.output_of([self.cl, "/nologo", *self.command(lib)[1:2], f"/Fe{out}", f"@{listed}", "/link", "/SUBSYSTEM:CONSOLE"], env=self.env, timeout=300)
        return "" if code == 0 else text[-900:]


class Gnu(Compiler):
    """MinGW's g++ in the PATH, with the libraries that are built here."""
    words = []
    prefix, suffix, triple = "lib", ".a", "x86_64-w64-windows-gnu"
    group = "-Wl,--start-group", "-Wl,--end-group"
    cxx, cc, library = "g++", "gcc", []  # library: the words for another standard library than the compiler's own
    SYSTEM = ["-lws2_32", "-luser32", "-ladvapi32", "-lshell32", "-lole32", "-luuid", "-lbcrypt", "-ldbghelp", "-static"]

    def __init__(self, version):
        self.name, self.env = f"MinGW GCC {version}", dict(os.environ)
        self.cmake = ["-DCMAKE_CXX_COMPILER=g++", "-DCMAKE_C_COMPILER=gcc"]

    def command(self, lib, c=False):
        return [self.cc if c else self.cxx, *([] if c else self.library), *([] if c else [f"-std=c++{17 if lib.std == 'c' else lib.std}"]), *self.words, *lib.words, *(f"-I{i.as_posix()}" for i in self.includes(lib)), *(f"-D{d}" for d in lib.defines)]

    def compile(self, lib, source, out):
        return run.output_of([*self.command(lib), "-w", "-c", source.as_posix(), "-o", out.as_posix()], timeout=1500)

    def program(self, lib, objects, files, out):
        words = [*map(pathlib.Path.as_posix, objects), self.group[0], *(f if f.startswith("-") else pathlib.Path(f).as_posix() for f in map(str, files)), self.group[1]]
        code, text = run.output_of([self.cxx, *self.library, *self.words, "-o", out.as_posix(), *(w for w in words if w), *self.SYSTEM], timeout=1500)
        return "" if code == 0 else text[-900:]


class LinuxGnu(Gnu):
    """The g++ or clang++ of this Linux. `libcxx`: with LLVM's library."""
    triple, words, SYSTEM = f"{platform.machine()}-unknown-linux-gnu", ["-fPIC"], ["-pthread"]
    packages = True

    def __init__(self, compiler, version, libcxx=False):
        self.name, self.env = f"Linux {'Clang' if compiler == 'clang' else 'GCC'} {version}{' libc++' * libcxx}", {}
        if compiler == "clang":
            self.cxx, self.cc = "clang++", "clang"
        self.cmake = [f"-DCMAKE_CXX_COMPILER={self.cxx}", f"-DCMAKE_C_COMPILER={self.cc}", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON"]
        if libcxx:
            self.library = ["-stdlib=libc++"]
            self.cmake.append("-DCMAKE_CXX_FLAGS=-stdlib=libc++")

    def packaged(self, lib):
        return lib.place == "prebuilt" and bool(prebuilt(lib).linux)

    def at(self, lib):
        return pathlib.Path("/usr") if self.packaged(lib) else super().at(lib)

    def folder(self, lib):
        return next(iter(pathlib.Path("/usr/include").glob(prebuilt(lib).linux)), pathlib.Path("/nowhere")) if self.packaged(lib) else super().folder(lib)

    def files(self, lib):
        return super().files(lib) if not self.packaged(lib) else ([f for name in lib.libs for f in pathlib.Path("/usr/lib").glob(f"*/lib{name}.so")], [])

    def loaded(self, lib):
        return self.files(lib)[0] if self.packaged(lib) else super().loaded(lib)

    def surroundings(self, lib):
        return None  # those of this program


class Apple(LinuxGnu):
    """Apple's Clang and libc++. Not the clang++ in the PATH, which is LLVM's, for the client's IR."""
    cxx, cc, group, packages = "/usr/bin/clang++", "/usr/bin/clang", ("", ""), False
    SYSTEM = [w for f in "CoreFoundation Cocoa IOKit Security QuartzCore Metal MetalKit Accelerate CoreAudio CoreMIDI AudioToolbox".split() for w in ("-framework", f)]

    def __init__(self, target, version):
        super().__init__("appleclang", version)
        self.name, self.triple = f"Apple Clang {version} {platform.machine()}", check.apple_triple(target)
        self.words = ["-target", self.triple]
        self.cmake.append("-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0")


# What no C++ program can use either: the library's own doing, or the language's. A class that the headers only declare may be in one
# that was not read; a template's that they do not define (cl: undefined type 'convert<T>') is for its user to define.
NOBODY = re.compile(r"the library does not have the symbol|is abstract: it is only a base|in the library's headers: (?!.*undefined type '[^'<]*')")


def short(why):
    """A reason without the names in it, so that the same ones count together."""
    return re.sub(r"\d+", "N", re.sub(r"'[^']*'|\"[^\"]*\"", "'...'", why))[:200]


class Failed(Exception):
    pass


def place_of(compiler, lib):
    return OUT / f"{lib.name}-{compiler.name.replace(' ', '-')}"


def bind(compiler, lib, jobs, where=None, flags=(), more=()):
    """linkrule-bind for this row: the lines of its list. None if the library is not here. `flags` and `more` are for planted mistakes."""
    headers = headers_of(lib, compiler.folder(lib))
    files, needs = compiler.files(lib) if headers else ([], [])
    if not headers or (lib.libs and not files):
        return None
    where = where or place_of(compiler, lib)
    words = [("--header", h) for h in headers] + [("--own", o) for o in lib.own] + [("--library", f) for f in files] + [("--link", w) for w in [*needs, *compiler.SYSTEM]]
    command = [str(program("bind")), "--out", str(where), "--code", lib.code, "--jobs", str(jobs), *["--c"] * (lib.std == "c"), *(str(w) for pair in words for w in pair), *more, "--", *compiler.command(lib, lib.std == "c"), *flags]
    with tempfile.TemporaryFile() as said:
        started = subprocess.Popen(command, env={**os.environ, **compiler.env}, stdout=subprocess.PIPE, stderr=said)
        for line in started.stdout:
            if step := re.match(rb"\[(\d+)/(\d+)\]", line):
                print(json.dumps({"done": int(step[1]), "total": int(step[2])}), flush=True)
        if code := started.wait():
            said.seek(0)
            raise Failed(f"linkrule-bind: exit code {code & 0xffffffff:#x}: {said.read().decode('utf-8', 'replace').strip()[-900:]}")
    with open(where / "list.txt", encoding="utf-8", newline="") as listed:
        return list(csv.DictReader(listed, delimiter="\t", quoting=csv.QUOTE_NONE))


def program(name):
    return next(f for f in ROOT.glob("build*/*") if f.name in (f"linkrule-{name}", f"linkrule-{name}.exe"))


NOT_HERE = 77  # the exit code of a NAME.cpp that lacks something of this computer, as a graphics processor. Its last line says what: that row is no success
SCENARIOS = pathlib.Path(__file__).resolve().parent / "scenarios"


# Planted in the row of a library: what the command is given besides, and what it has to say. The second one makes no object file, and says that all went well: None stands for the compiler's flag for that.
WRONG_ROWS = [("re2", "a library that is not there", (), ("--link", "planted.lib"), "do not link"),
              ("re2", "no object file", (None,), ("--harmless", None), "cannot write|does not take its headers")]
# cl says an error inside a template once in a file, and then names whoever used the class first. Three of these classes lack what some of their constructors
# want: those are refused, and not the others that stand beside them.
SHARED = """#include <initializer_list>
template <typename T, int n> class Row {
public:
    enum { channels = n };
    Row(); Row(T a, T b); Row(T a, T b, T c); explicit Row(const T* all);
    T at[n];
};
template <typename T, int n> class Named : public Row<T, n> {
public:
    Named();
    Named(T a, T b);
    Named(T a, T b, T c);
    explicit Named(const T* all);
    Named(std::initializer_list<T>);
    Named(const Named<T, n>& o);
};
Named<float, 2> sum(const Named<double, 2>& a, const Named<int, 1>& b, const Named<double, 3>& c);
template <typename T, int n> inline Row<T, n>::Row() { for (int i = 0; i < n; ++i) at[i] = T(0); }
template <typename T, int n> inline Row<T, n>::Row(T a, T b) { static_assert(channels >= 2, "a row of two"); at[0] = a; at[1] = b; }
template <typename T, int n> inline Row<T, n>::Row(T a, T b, T c) { static_assert(channels >= 3, "a row of three"); at[0] = a; at[1] = b; at[2] = c; }
template <typename T, int n> inline Row<T, n>::Row(const T* all) { for (int i = 0; i < n; ++i) at[i] = all[i]; }
template <typename T, int n> inline Named<T, n>::Named() {}
template <typename T, int n> inline Named<T, n>::Named(T a, T b) : Row<T, n>(a, b) {}
template <typename T, int n> inline Named<T, n>::Named(T a, T b, T c) : Row<T, n>(a, b, c) {}
template <typename T, int n> inline Named<T, n>::Named(const T* all) : Row<T, n>(all) {}
template <typename T, int n> inline Named<T, n>::Named(std::initializer_list<T> all) : Row<T, n>(all.begin()) {}
template <typename T, int n> inline Named<T, n>::Named(const Named<T, n>& o) : Row<T, n>(o.at) {}
"""
# make() throws what a compiler without memory would name, and does not compile for NoDefault. Each go() compiles, but not both in one file. Only who is called back gets a Sent<short>.
# GCC has no name for quiet(), and says "sorry, unimplemented" in place of "error" for go() of its user alone.
ODD = """#include <new>
struct NoDefault { explicit NoDefault(int a) : at(a) {} int at; };
template <typename T> struct Pool { T* make() { T* p = new (std::nothrow) T(); if (!p) throw std::bad_alloc(); return p; } };
template <typename T> struct Once { friend int only_one(int) { return sizeof(T); } };
template <typename T> struct User { int go() { return sizeof(Once<T>); } };
template <typename T> struct Sent { T at; T get() const { return at; } };
inline int use(Pool<NoDefault>* a, User<char>* b, User<int>* c) { return a && b && c; }
inline void listen(void (*back)(const Sent<short>& sent)) { (void)back; }
template <typename T, bool fine> struct Pick { typedef int type; };
template <typename T> typename Pick<T, noexcept(T())>::type quiet(T) { return 1; }
struct Plain { int at; };
template <typename T> struct Holder { int go() { return quiet(T()); } int good() { return 2; } };
inline int hold(Holder<Plain>* a) { return a != 0; }
"""
# Stands in front of the compiler, under its name: for each file of wrappers it says LR_SAYS, LR_TIMES times, and then hands on to LR_COMPILER.
STAND_IN = r"""#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const size_t size = strlen(argv[i]);
        if (argv[i][0] == '/' && argv[i][1] == 'F') continue;
        if (!strstr(argv[i], "part-") || size < 3 || strcmp(argv[i] + size - 3, ".cc") || size > 900) continue;
        char mark[1000];
        int times = 0;
        sprintf(mark, "%s.broke", argv[i]);
        if (FILE* there = fopen(mark, "r")) { while (fgetc(there) != EOF) ++times; fclose(there); }
        if (times >= atoi(getenv("LR_TIMES"))) continue;
        FILE* const more = fopen(mark, "a");
        fputc('.', more);
        fclose(more);
        puts(getenv("LR_SAYS"));
        return 1;
    }
#ifdef _WIN32
    STARTUPINFOA start = {sizeof(start)};
    PROCESS_INFORMATION made;
    const char* rest = GetCommandLineA(); // behind the name: GCC looks for its other programs beside that
    for (bool quoted = false; *rest && (quoted || *rest != ' '); ++rest) quoted ^= *rest == '"';
    char* const words = (char*)malloc(strlen(rest) + 1000);
    sprintf(words, "\"%s\"%s", getenv("LR_COMPILER"), rest);
    if (!CreateProcessA(getenv("LR_COMPILER"), words, 0, 0, TRUE, 0, 0, 0, &start, &made)) return 99;
    WaitForSingleObject(made.hProcess, INFINITE);
    DWORD code = 98;
    GetExitCodeProcess(made.hProcess, &code);
    return (int)code;
#else
    argv[0] = getenv("LR_COMPILER");
    execv(argv[0], argv);
    return 99;
#endif
}
"""
GOOD = "inline int one(int a) { return a + 1; }\ninline int two(int a) { return a + 2; }\ninline int three(int a) { return a + 3; }\n"


def breaks_once(compiler, jobs):
    """Whether all wrappers stay if the compiler has an error of its own once for each file, or is ended once, and the command ends without a list if it always is: what is wrong, or nothing."""
    where, lib = OUT / "stand-in", Library("rows", "microsoft", 17, [])
    shutil.rmtree(where, ignore_errors=True)
    where.mkdir(parents=True)
    (where / "good.hpp").write_text(GOOD, encoding="utf-8")
    (where / "front.cpp").write_text(STAND_IN, encoding="utf-8")
    command = compiler.command(lib)
    real = shutil.which(command[0], path=compiler.env.get("PATH", compiler.env.get("Path")))
    front = where / pathlib.Path(real).name
    code, text = compiler.compile(lib, where / "front.cpp", where / "front.obj")
    if why := text[-600:] if code else compiler.program(lib, [where / "front.obj"], [], front):
        return f"the program in front of the compiler: {why}"
    like_cl = isinstance(compiler, Cl)
    ended = "clang-20: error: unable to execute command: Killed"
    for says, times, good in ((r"C:\lib\good.hpp(1): fatal error C1001: Internal compiler error." if like_cl else "g++: internal compiler error: Segmentation fault signal terminated program cc1plus", 1, True), (ended, 1, True), (ended, 99, False)):
        made = where / f"made-{times}{'-ended' * (says == ended)}"
        done = subprocess.run([str(program("bind")), "--out", str(made), "--header", "good.hpp", "--jobs", str(jobs), "--", str(front), *command[1:], f"{'/I' if like_cl else '-I'}{where}/"],
                              env={**os.environ, **compiler.env, "LR_SAYS": says, "LR_TIMES": str(times), "LR_COMPILER": real}, capture_output=True, text=True, errors="replace", timeout=300)
        if not list((made / "work").glob("*.broke")):
            return f"nothing was said in front of the compiler: {done.stderr[-600:]}"
        if good and (done.returncode or (made / "list.txt").read_text(encoding="utf-8").count("\twrapper\t") != 3 + 1):  # and the line with the names of the columns
            return f"{says}, once: exit code {done.returncode}: {done.stderr[-600:]}"
        if not good and (not done.returncode or (made / "list.txt").exists() or "Killed" not in done.stderr):
            return f"a compiler that was ended: exit code {done.returncode}: {done.stderr[-600:]}"
    return ""


def small_library(compiler, jobs, name, header, source, std=17):
    """linkrule-bind for a static library of one header and one file in C++: the folder of what it made, and what is wrong, or nothing."""
    where, lib = OUT / name, Library("rows", "microsoft", 17, [])
    shutil.rmtree(where, ignore_errors=True)
    where.mkdir(parents=True)
    (where / "small.h").write_text(header, encoding="utf-8")
    (where / "small.cpp").write_text('#include "small.h"\n' + source, encoding="utf-8")
    code, text = compiler.compile(lib, where / "small.cpp", where / "small.o")
    tool = shutil.which("llvm-ar") or shutil.which("ar")
    if code or subprocess.run([tool, "rcs", str(where / "libsmall.a"), str(where / "small.o")]).returncode:
        return where, f"the library: {text[-600:]}"
    done = subprocess.run([str(program("bind")), "--out", str(where / "made"), *["--c"] * (std == "c"), "--header", "small.h", "--library", str(where / "libsmall.a"), "--jobs", str(jobs), "--",
                           *compiler.command(lib._replace(std=std), std == "c"), f"{'/I' if isinstance(compiler, Cl) else '-I'}{where}/"],
                          env={**os.environ, **compiler.env}, capture_output=True, text=True, errors="replace", timeout=300)
    return where / "made", f"exit code {done.returncode}: {done.stderr[-600:]}" if done.returncode else ""


def cxx_behind_c(compiler, jobs):
    """Whether a C header over a static library written in C++ needs no word for that: what is wrong, or nothing."""
    made, wrong = small_library(compiler, jobs, "cxx-behind-c", '#ifdef __cplusplus\nextern "C"\n#endif\nint label_size(int number);\n',
                                '#include <cmath>\n#include <sstream>\nint label_size(int number) { std::ostringstream s; s << "number " << std::acos(number / 100.0); return (int)s.str().size(); }\n', "c")
    if wrong:
        return f"C over C++: {wrong}"
    listed = (made / "list.txt").read_text(encoding="utf-8")
    return "" if "\tsymbol\tlabel_size\t" in listed or "\tsymbol\t_label_size\t" in listed else f"C over C++: {listed[-600:]}"


CAST = """
derive mine Shape
method Shape::corners
give 3
end
end
call n = corners_of mine
print n
call n = is_round mine
print n
derive problem std::exception
method std::exception::what
give "mine"
end
end
call n = is_bad_cast problem
print n
"""


def casts(compiler, jobs):
    """Whether the library's dynamic_cast takes classes of a client that linkrule-vm runs, which may have another C++ library than the wrappers: what is wrong, or nothing."""
    made, wrong = small_library(compiler, jobs, "casts", "#include <exception>\nstruct Shape { virtual ~Shape(); virtual int corners() const; };\nstruct Round : Shape { int corners() const override; };\n"
                                "int corners_of(const Shape&);\nint is_round(const Shape&);\nint is_bad_cast(const std::exception&);\n",
                                "#include <typeinfo>\nShape::~Shape() {}\nint Shape::corners() const { return 4; }\nint Round::corners() const { return 0; }\nint corners_of(const Shape& s) { return s.corners(); }\n"
                                "int is_round(const Shape& s) { return dynamic_cast<const Round*>(&s) != nullptr; }\nint is_bad_cast(const std::exception& e) { return dynamic_cast<const std::bad_cast*>(&e) != nullptr; }\n")
    if wrong:
        return f"casts: {wrong}"
    (made / "casts.steps").write_text(CAST, encoding="utf-8")
    # MinGW's without -static: what the run time has is in a DLL of its own, which a client loads, too.
    theirs = [pathlib.Path(shutil.which(compiler.cxx)).with_name("libstdc++-6.dll")] if run.WINDOWS and isinstance(compiler, Gnu) else []
    code, text, said = compiler.run(Library("rows", "microsoft", 17, []), program("vm"), "--model", made / "wrappers.model", "--steps", made / "casts.steps", *(a for f in [loaded_of(made)[0], *theirs] for a in ("--library", f)))
    return "" if not code and text.split() == ["3", "0", "0"] else f"casts: exit code {code & 0xffffffff:#x} behind {text.split()}: {said[-600:]}"


def only_the_refused(compiler, jobs):
    """Whether linkrule-bind leaves out of SHARED what does not compile, all of it and nothing else, whatever stands in one file: what is wrong, or nothing.
    The same of ODD, also behind a run with other files. And whether --own may name a file that declares nothing, as ImGui's imconfig.h, but none that was not read, and --header none of somebody else's."""
    where = OUT / "shared"
    where.mkdir(parents=True, exist_ok=True)
    (where / "rows.hpp").write_text('#include "settings.hpp"\n' + SHARED, encoding="utf-8")
    (where / "settings.hpp").write_text("// #define WIDE\n", encoding="utf-8")
    (where / "odd.hpp").write_text(ODD, encoding="utf-8")
    flag = "/I" if isinstance(compiler, Cl) else "-I"

    def made(part, *words, to="made", new=True):
        if new:
            shutil.rmtree(where / to, ignore_errors=True)
        done = subprocess.run([str(program("bind")), "--out", str(where / to), "--part", str(part), "--jobs", str(jobs), *words, "--", *compiler.command(Library("rows", "microsoft", 17, [])), f"{flag}{where}/"],
                              env={**os.environ, **compiler.env}, capture_output=True, text=True, errors="replace", timeout=300)
        if done.returncode:
            if (where / to / "list.txt").exists():
                raise Failed(f"a list beside an error: {done.stderr[-600:]}")
            return done.stderr
        return (where / to / "list.txt").read_text(encoding="utf-8")

    def lines(listed):
        if not listed.startswith("declaration\t"):
            raise Failed(listed[-600:])
        return list(csv.DictReader(listed.splitlines(), delimiter="\t", quoting=csv.QUOTE_NONE))
    for words, wanted in ((["--header", "rows.hpp", "--own", "rows.hpp", "--own", "nowhere.hpp"], "'nowhere.hpp'"), (["--header", "rows.hpp", "--header", "vector"], "the header vector is not one of the library's own")):
        if wanted not in (said := made(400, *words)):
            return f"{' '.join(words)}: {said[-600:]}"
    for part, to, new, both in ((400, "odd", True, False), (1, "odd", False, True), (1, "odd-new", True, True)):
        listed = lines(made(part, "--header", "odd.hpp", to=to, new=new))
        how = collections.Counter((d["name"], d["how"]) for d in listed)
        if not how["Pool<NoDefault>::make", "does not compile"] or not how["Sent<short>::get", "wrapper"] or not how["Holder<Plain>::good", "wrapper"] or how["User<char>::go", "wrapper"] + how["User<int>::go", "wrapper"] != 1 + both:
            return f"odd.hpp with --part {part} in {to}: {[k for k in how if k[0].startswith(('Pool', 'Sent', 'User', 'Holder'))]}"
    lists = [made(400, "--header", "rows.hpp"), made(7, "--header", "rows.hpp", "--own", "rows.hpp", "--own", "settings.hpp")]
    refused = collections.Counter(d["name"].split("::")[0] for d in lines(lists[0]) if d["how"] == "does not compile")
    wanted = {"Row<float, 2>": 1, "Named<float, 2>": 1, "Row<double, 2>": 1, "Named<double, 2>": 1, "Row<int, 1>": 2, "Named<int, 1>": 2}
    return "" if refused == wanted and lists[0] == lists[1] else f"refused are {dict(refused)}{'' if lists[0] == lists[1] else ', and files of another size give another list'}"


# Planted in the client: each has to make another line in the scenario of this library. A crash is not noticing.
MISTAKES = [("field_further", "zlib"), ("slots_swapped", "sfml"), ("answer_dropped", "sfml"), ("float_widened", "jolt"), ("registers_swapped", "jolt"), ("result_misplaced", "json"), ("slots_swapped", "llvm"), ("result_misplaced", "abseil"),
            ("not_promoted", "imgui"), ("answer_dropped", "imgui"), ("answer_dropped", "qt"), ("ended_by_the_other", "skia"), ("type_info_of_base", "juce")]


def loaded_of(made):
    """What a program loads at run time of all that linkrule-bind made there."""
    return [f for f in made.iterdir() if f.name.startswith(("wrappers.", "libwrappers.")) and f.suffix in (".dll", ".so", ".dylib")]


def scenario(compiler, lib, mistake=""):
    """The steps of NAME.steps by what linkrule-bind made alone, in LLVM IR linked with its static library, and done at once by linkrule-vm, which loads the other one.
    The program NAME.cpp has to print the same: "equal", or what is wrong. None: there is none."""
    steps, by_hand = SCENARIOS / f"{lib.name}.steps", SCENARIOS / f"{lib.name}.cpp"
    if not steps.exists():
        return None
    made, where = place_of(compiler, lib), place_of(compiler, lib) / ("scenario" + mistake)
    where.mkdir(parents=True, exist_ok=True)
    files = sum(compiler.files(lib), [])
    words = ["--model", str(made / "wrappers.model"), "--steps", str(steps), "--mistake", mistake]
    done = subprocess.run([str(program("client")), *words, "--out", str(where / "client")], capture_output=True, encoding="utf-8", errors="replace", timeout=300)
    if done.returncode:
        return f"client: {done.stderr[-600:]}"
    count = json.loads(done.stdout)
    clang = subprocess.run(["clang++", "-c", "-O1", "-Wno-override-module", f"--target={compiler.triple}", str(where / "client.ll"), "-o", str(where / "client.obj")],
                           capture_output=True, text=True, timeout=300)
    if clang.returncode:
        return f"LLVM: {clang.stderr[-600:]}"
    code, text = compiler.compile(lib, by_hand, where / "by-hand.obj")
    if code:
        return f"{by_hand.name}: {run.why_not(code, text)[:600]}"
    for name in archive.beside if (archive := compiler.archive(lib)) else ():
        for folder in (where, made):  # beside the programs, and beside the DLL that linkrule-vm loads
            shutil.copy(pathlib.Path(os.environ["SystemRoot"], "System32", name), folder)
    printed, codes, last = {}, {}, {}

    def ran(name, command):
        try:
            code, text, said = compiler.run(lib, *command)
        except subprocess.TimeoutExpired as late:
            code, text, said = "none, it was stopped", *((all_of_it or b"").decode("utf-8", "replace").replace("\r\n", "\n") for all_of_it in (late.stdout, late.stderr))
        last[name] = " / ".join(said.splitlines()[-4:])[-500:]
        (where / f"{name}.txt").write_text(text, encoding="utf-8")
        codes[name], printed[name] = code, text.splitlines()
        for line in said.splitlines() if name == "by-hand" else ():
            if line.startswith("uses "):  # what of this computer, as a graphics processor: for the reader of the row, and not compared
                print(f"       {line}")
    for name, more in {"by-hand": [], "client": [*made.glob("*wrappers-static.*")]}.items():
        if why := compiler.program(lib, [where / f"{name}.obj"], [*more, *files], where / f"{name}.exe"):
            return f"{name} does not link: {why}"
        ran(name, [where / f"{name}.exe"])
        if name == "by-hand" and codes[name] == NOT_HERE:
            return (printed[name] or ["not here: it does not say what"])[-1]
    ran("vm", [program("vm"), *words, *(a for f in [*loaded_of(made), *compiler.loaded(lib)] for a in ("--library", str(f)))])
    theirs = printed["by-hand"]
    for name, ours in printed.items():
        for i, (a, b) in enumerate(zip(ours, theirs), 1):
            if a != b:
                return f"line {i}{' of vm' if name == 'vm' else ''}: {a!r}, and by hand {b!r}"
    for name, code in codes.items():
        if code:
            return f"{name}: exit code {code if isinstance(code, str) else hex(code & 0xffffffff)} after line {len(printed[name])}{': ' + last[name] if last[name] else ''}"
    for name, ours in printed.items():
        if len(ours) != len(theirs) or count["lines"] not in (None, len(ours)) or not ours:
            return f"{name}: {len(ours)} lines, by hand {len(theirs)}, and {count['lines']} in the steps"
    return "equal"


def tell(compiler, lib, all_of_it):
    c = collections.Counter(d["how"] for d in all_of_it if d["kind"] in ("function", "variable"))
    public = sum(c.values()) - c["private"]
    nobody = sum(d["how"] not in ("private", "symbol", "table", "wrapper", "value") and d["kind"] in ("function", "variable") and NOBODY.search(d["why"]) is not None for d in all_of_it)
    ours = public - c["symbol"] - c["table"] - c["wrapper"] - c["value"] - nobody
    print(f"{lib.name} {compiler.name}: {public} public functions and variables: {c['symbol']} by a symbol that is in the library, {c['table']} by the table, {c['wrapper']} by a wrapper, {c['value']} constants by their value, "
          f"{nobody} that C++ cannot use either, {ours} not")
    print(f"       classes: {dict(collections.Counter(d['how'] for d in all_of_it if d['kind'] == 'class'))}, templates not made: {sum(d['kind'] == 'template' for d in all_of_it)}")
    besides = collections.Counter(f"{d['kind']}: {d['how']}" for d in all_of_it if " " in d["kind"])
    print(f"       besides: {dict(besides)}; {sum(d['how'] in ('symbol', 'table') and bool(d['wrapper']) for d in all_of_it)} with a symbol or in a table have a wrapper, too, as they can throw")
    why, example = collections.Counter(), {}
    for d in all_of_it:
        if d["why"] and d["kind"] != "template" and d["how"] != "private":
            key = f"{d['kind']} {d['how']}: {short(d['why'])}"
            why[key] += 1
            example.setdefault(key, (d["name"][:120], d["why"][:260]))
    for key, n in why.most_common(25):
        print(f"       {n:5} {key}\n             e.g. {example[key][0]}   {example[key][1]}")
    return {"library": lib.name, "compiler": compiler.name, "public": public, "symbol": c["symbol"], "table": c["table"], "wrapper": c["wrapper"], "value": c["value"],
            "nor C++": nobody, "not": ours, "besides": sum(besides.values())}


def small_objects():
    """Two in which wrappers call C1 of one class and C2 of another. The first has both names and lacks a base, and both have places with cl's names. In the third,
    of Windows, what lr_Tables lacks is asked for by a section that only belongs to it, as its tables for exceptions do."""
    made = []
    for name, text in {"two-names": """.text
lr_It:
 call _ZN2ItC1Ev@PLT
 ret
lr_other:
 call _ZN5OtherC2Ev@PLT
 ret
.section .text._ZN2ItC2Ev,"ax",@progbits
.weak _ZN2ItC2Ev
.weak _ZN2ItC1Ev
_ZN2ItC1Ev = _ZN2ItC2Ev
"$LN3":
_ZN2ItC2Ev:
 nop
"$LN4":
 call _ZN4BaseC2Ev@PLT
 ret
""", "other-names": """.text
.globl _ZN5OtherC2Ev
"$LN3":
_ZN5OtherC2Ev:
 nop
"$LN4":
 ret
""", "windows-tables": """.section .text,"xr",one_only,lr_Tables
.globl lr_Tables
lr_Tables:
 ret
.section .text,"xr",one_only,lr_next
.globl lr_next
lr_next:
 ret
.section .xdata,"dr",associative,lr_Tables
.rva gone
"""}.items():
        source = OUT / f"{name}.s"
        source.write_text(text, encoding="utf-8", newline="\n")
        made.append(source.with_suffix(".obj"))
        subprocess.run(["clang++", "--target=x86_64-" + ("windows-msvc" if name == "windows-tables" else "unknown-linux-gnu"), "-c", str(source), "-o", str(made[-1])], check=True, timeout=60)
    return made


def number_of(version):
    return tuple(map(int, version.split(".")))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", action="append", default=[])
    parser.add_argument("--version", default="19.43", help="of cl")
    parser.add_argument("--compiler", default="", help="only those whose name contains this: cl, MinGW, Linux GCC, Clang, Apple")
    parser.add_argument("--debug", action="store_true", help="cl with /MDd, and libraries of SOURCES built so")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--self-test", action="store_true", help="only: whether planted mistakes are noticed")
    options = parser.parse_args()
    if run.WINDOWS:  # a crash is an exit code, not a window on somebody's screen
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    every = [lib._replace(defines=[*lib.defines, *lib.debug]) for lib in LIBRARIES] if options.debug else LIBRARIES
    OUT.mkdir(parents=True, exist_ok=True)
    every_cl = sorted((number_of(v), v, cl, env) for cl, v, env in run.msvc_toolchains() if env) if run.WINDOWS else []
    microsoft = [Cl(v, cl, env, options.debug) for _, v, cl, env in every_cl if v == options.version]
    mixed = []
    if run.WINDOWS:
        run.find_mingw()
    gnu = [Gnu(v)] if run.WINDOWS and (v := run.gnu_version(["g++"], run.Here(), "x86_64")) else []
    if not run.WINDOWS and (place := check.gnu_place()):
        gnu.append(LinuxGnu("gcc", place[2]))
        if clang := run.gnu_version(["clang++"], run.Here()):
            gnu += [LinuxGnu("clang", clang), *[LinuxGnu("clang", clang, libcxx=True)] * bool(check.libcxx_headers())]
        else:
            print("not here: clang++ on Linux")
    elif place := check.apple_place():
        gnu.append(Apple(place[0], place[2]))
    clang = pathlib.Path(shutil.which("clang-cl") or "clang-cl")
    number = run.gnu_version(["clang++"], run.Here(), "x86_64")
    if not options.debug and number and clang.exists():  # with cl's library, and each with what the other built
        for c in list(microsoft):
            ours = Cl(options.version, c.cl, c.env, clang=(str(clang), number))
            mixed += [ours, Cl(options.version, c.cl, c.env, clang=(str(clang), number), builder=c), Cl(options.version, c.cl, c.env, builder=ours)]

    def given(static, least="0"):
        """Those for a library that others built, on Windows with the runtime that it was built for. If its C++ library is that of a later cl than the one asked for, with the first here that has it."""
        enough = [(v, cl, env) for n, v, cl, env in every_cl if n >= max(number_of(least), number_of(options.version))]
        if least != "0" and not enough and every_cl:
            print(f"not here: cl {least} or later, whose C++ library it needs")
        return [Cl(v, cl, env, clang=by, static=static) for v, cl, env in enough[:1] for by in [None, (str(clang), number)][:1 + bool(mixed)] if least != "0" or v == options.version]
    with_gnu = [c for c in gnu if not c.library]  # what a distribution or the makers built on Linux is for GNU's library

    def rows(lib):
        """Each compiler for it, and its row there."""
        if lib.place == "source":
            some = microsoft + mixed + gnu
        elif options.debug:
            some = []
        elif lib.place == "ours":  # LLVM as linkrule has it: on Linux from the distribution
            some = given(own_llvm()[1]) if run.WINDOWS else with_gnu
        else:
            some = [*(given(a.static_runtime, a.least or "0") if (a := prebuilt(lib).archives.get(Cl.triple)) else []), *with_gnu] if lib.place == "prebuilt" else microsoft if lib.place == "microsoft" else []
        for compiler in (c for c in some if options.compiler in c.name):
            if refused := [why for part, why in lib.refused.items() if part in compiler.name]:
                print(f"left out: {lib.name} with {compiler.name}: {refused[0]}")
            elif lib.place == "prebuilt" and not compiler.packaged(lib) and compiler.triple not in prebuilt(lib).archives:
                print(f"left out: {lib.name} with {compiler.name}: its makers built none for it")
            elif compiler in with_gnu and (archive := compiler.archive(lib)) and archive.least and number_of(place[2]) < number_of(archive.least):
                print(f"left out: {lib.name} with {compiler.name}: it needs the C++ library of GCC {archive.least} or later")
            else:
                yield compiler, compiler.row_of(lib)

    table, failed = [], 0
    if options.self_test:
        def planted(compiler, lib, flags, more):
            try:
                flags, more = ([compiler.no_object if w is None else w for w in words] for words in (flags, more))
                bind(compiler, lib, options.jobs, OUT / "planted", flags, more)
                return "nothing"
            except Failed as why:
                return str(why)
        def lost_field(compiler, lib):
            if not bind(compiler, lib, options.jobs, more=["--answers"]):
                return "not here"
            model = place_of(compiler, lib) / "wrappers.model"
            return "\n".join(check.open_model(program("open-model"), model, str(model) + ".txt", "lost_field")) or "nothing"
        tests = [(name, mistake, "^line ", lambda compiler, lib, mistake=mistake: scenario(compiler, lib, mistake) if bind(compiler, lib, options.jobs) else "not here") for mistake, name in MISTAKES]
        tests += [("re2", "an answer that is not the one from the headers", "^from the headers: ", lost_field)]
        tests += [(name, mistake, words, lambda *at, given=(flags, more): planted(*at, *given)) for name, mistake, flags, more, words in WRONG_ROWS if run.WINDOWS]
        for name, mistake, wanted, ask in tests:
            for one in every:
                for compiler, lib in rows(one) if one.name == name and (not options.only or name in options.only) else []:
                    try:
                        said = ask(compiler, lib)
                    except Failed as why:
                        said = str(why)
                    noticed = re.search(wanted, said)
                    failed += not noticed
                    table.append(mistake)
                    print(f"{'noticed' if noticed else 'NOT NOTICED'} {compiler.name} {name} {mistake}: {said[:200]}", flush=True)
        for compiler in (c for c in microsoft + mixed + gnu if not c.builder and options.compiler in c.name):
            try:
                wrong = only_the_refused(compiler, options.jobs) or breaks_once(compiler, options.jobs) or cxx_behind_c(compiler, options.jobs) or casts(compiler, options.jobs)
            except Failed as why:
                wrong = str(why)
            failed += bool(wrong)
            print(f"{'NOT SO' if wrong else 'as it should be'} {compiler.name}, good wrappers beside broken ones: {wrong or 'they stay'}", flush=True)
        read = subprocess.run([str(program("bind-check")), *map(str, small_objects())], capture_output=True, text=True)
        failed += read.returncode != 0
        print(f"what compilers, linkers and object files say: {read.stdout.strip()}")
        sys.exit(1 if failed or len(table) < (1 if options.only else len(tests)) else 0)
    for one in every:
        if (options.only and not any(o in one.name for o in options.only)) or not (one.libs or one.place == "source"):
            continue
        for compiler, lib in rows(one):
            try:
                listed = bind(compiler, lib, options.jobs, more=["--answers"])
                if listed is None:
                    print(f"not here: {lib.name}")
                    continue
                table.append({**tell(compiler, lib, listed), "scenario": "-"})
                wrong = check.opened_alike(program("open-model"), place_of(compiler, lib) / "wrappers.model")
                if not wrong:
                    table[-1]["scenario"] = ran = scenario(compiler, lib) or "-"
                    print(f"       scenario: {ran}")
                    wrong = [] if ran in ("-", "equal") else [f"scenario: {ran}"]
            except (Failed, RuntimeError, subprocess.TimeoutExpired) as why:
                wrong = [str(why)]
            failed += bool(wrong)
            for why in wrong:
                print(f"FAILED {lib.name}: {why}")
    for r in table:
        print(json.dumps(r), flush=True)
    sys.exit(1 if failed or not table else 0)


if __name__ == "__main__":
    main()
