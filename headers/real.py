"""Links real libraries by what liblinkrule says about their headers alone.

    python headers/real.py                 every library of headers/libraries.py that is built here
    python headers/real.py --only sfml     rows whose name contains this
    python headers/real.py --compiler MinGW     only with this compiler: a part of its name, as in the rows

For each public function and variable of the headers: its symbol is looked up in the library that the compiler built, or, where every
user makes it for itself (inline, templates) or the library does not have it, a wrapper is written and compiled with that compiler, and
all wrappers are linked with the library. What is declined, not found, not compiled or not linked is listed by reason, the largest first.
"""
import argparse
import atexit
import collections
import concurrent.futures
import ctypes
import hashlib
import json
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "verify"))
import run  # noqa: E402  how compilers are found
import check  # noqa: E402  beside this file: where Linux and its headers are
import build  # noqa: E402  beside this file
from libraries import LIBRARIES, headers_of, prebuilt  # noqa: E402  beside this file

OUT = run.OUT / "real"
VCPKG = pathlib.Path("C:/tools/vcpkg/installed/x64-windows")
CPLUSPLUS = {14: 201402, 17: 201703, 20: 202002}
PART = 400  # wrappers in one file


def own_llvm():
    """The LLVM that linkrule-real is built with, and whether that has the static runtime of cl."""
    for cache in ROOT.glob("build*/CMakeCache.txt"):
        kept = dict(re.findall(r"^(\w+):\w+=(.*)$", cache.read_text(encoding="utf-8", errors="replace"), re.M))
        if "LLVM_DIR" in kept and next(cache.parent.glob("linkrule-real*"), None):
            # Resolved: Ubuntu has llvm-18/cmake, a link to llvm-18/lib/cmake/llvm, and CMake finds that first.
            above = pathlib.Path(kept["LLVM_DIR"]).resolve().parents  # lib/cmake/llvm, or share/llvm of vcpkg
            return next((f for f in above if (f / "include/llvm").is_dir()), pathlib.Path("no LLVM")), kept.get("CMAKE_MSVC_RUNTIME_LIBRARY") == "MultiThreaded"
    return pathlib.Path("no LLVM"), False


def symbols_of(files):
    """Everything that these files give to a linker. Kept beside the list of files, as LLVM's take minutes."""
    kept = OUT / f"symbols-{hashlib.sha256(repr([(str(f), f.stat().st_mtime) for f in files]).encode()).hexdigest()[:16]}.txt"
    if not kept.exists():
        found = set()
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            for text in pool.map(lambda f: subprocess.run(["llvm-nm", "--defined-only", "--extern-only", "--format=just-symbols", *["--dynamic"] * (f.suffix == ".so"), str(f)], capture_output=True, text=True, errors="replace").stdout, files):
                found.update(line for line in text.splitlines() if line and not line.endswith(":"))
            if any(f.suffix == ".so" for f in files):  # `_ZN7QString4sizeEv@@Qt_6`: with the version
                found = {symbol.partition("@")[0] for symbol in found}
        kept.write_text("\n".join(sorted(found)), encoding="utf-8")
    return set(kept.read_text(encoding="utf-8").splitlines())


class Compiler:
    """Has `name`, `env`, `cmake` (words that name it), `prefix` and `suffix` of a static library's file, `triple` for LLVM."""
    prefix = ""
    place = None  # a build.InWsl, if it is not started here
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
        return build.built(name, (self.name + self.library_of).replace(" ", "-"), self.cmake, {**os.environ, **self.env}, run.OUT, self.place)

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

    def own_paths(self, lib):
        return [a for i in self.includes(lib) for a in ("--include", str(i))]

    def request(self, lib):
        """What the programs that read headers are told about this library."""
        return [*self.reading(lib), *(["--c"] if lib.std == "c" else ["--std", str(lib.std)]), "--code", lib.code,
                *(a for h in headers_of(lib, self.folder(lib)) for a in ("--header", h)), *(a for d in lib.defines for a in ("--define", d))]

    def run(self, lib, exe, *words):
        """Its exit code, what it prints, and apart from that what it or the library says on stderr."""
        command = [*(self.place.prefix if self.place else []), self.path(exe), *words]
        done = subprocess.run(command, env=self.surroundings(lib), stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
        return done.returncode, *(text.decode("utf-8", "replace") for text in (done.stdout, done.stderr))

    def path(self, file):
        return str(file)

    def surroundings(self, lib):
        return {**self.env, "PATH": f"{self.at(lib) / 'bin'};{self.env.get('PATH', self.env.get('Path', ''))}"}

    def first_file(self, headers, where):
        first = where / "headers.hpp"
        # Once, whatever the headers do for that: GCC reads one with #pragma once and a byte order mark again behind a precompiled header.
        first.write_text("#ifndef LR_HEADERS\n#define LR_HEADERS\n" + "".join(f"#include <{h}>\n" for h in headers) + "#endif\n", encoding="utf-8")
        return first


class Cl(Compiler):
    """cl with the libraries that vcpkg built. Or, with `clang`, its path and version, Clang with cl's command line, library and linker."""
    suffix, triple = ".lib", "x86_64-pc-windows-msvc"
    SYSTEM = [f"{n}.lib" for n in "user32 gdi32 advapi32 comdlg32 shell32 ole32 oleaut32 uuid ws2_32 version ntdll psapi".split()]

    def __init__(self, version, cl, env, debug=False, clang=None, builder=None, static=False):
        self.name, self.cl, self.env, self.debug, self.builder, self.static = f"cl {version}{' debug' if debug else ''}", cl, env, debug, builder, static
        self.linker, self.words_to_read = str(pathlib.Path(cl).with_name("link.exe")), ["--compiler", "msvc", "--version", version]
        if clang:
            self.cl, number = clang
            self.name, self.words_to_read = f"Clang {number} for Windows", ["--compiler", "clang", "--version", number]
            self.library_of = f" cl {version}"
        cl = self.cl
        if builder:
            self.name += f", libraries of {builder.name}"
        if static:
            self.name += " static"
        self.cmake = [f"-DCMAKE_{language}_COMPILER={pathlib.Path(cl).as_posix()}" for language in ("CXX", "C")] + ["-DCMAKE_BUILD_TYPE=Debug"] * debug
        d = "d" * debug
        self.runtime = ["libcmt.lib", "libcpmt.lib", "libvcruntime.lib", "libucrt.lib", "kernel32.lib"] if static else [f"msvcrt{d}.lib", f"msvcprt{d}.lib", f"vcruntime{d}.lib", f"ucrt{d}.lib", "kernel32.lib"]

    def reading(self, lib):
        paths = [*self.own_paths(lib), *(a for p in self.env["INCLUDE"].split(";") if p for a in ("--system", p))]
        return ["--target", "x86_64-windows-msvc", *self.words_to_read, *paths, *([] if self.static else ["--define", "_DLL"]), "--define", "_MT", *(["--define", "_DEBUG"] if self.debug else []),
                *(["--define", f"__cplusplus={CPLUSPLUS[lib.std]}L"] if lib.strict and "msvc" in self.words_to_read else [])]

    def read_before(self, lib, headers, where):
        """Reads the headers once for all files with wrappers, which is most of the time that each of them takes."""
        first = self.first_file(headers, where)
        source = where / "headers.cc"
        source.write_text("", encoding="utf-8")
        code, text = self.compile(lib, source, where / "headers.obj", f"/Yc{first}")
        if code:
            raise RuntimeError(f"{lib.name}: its headers do not compile: {text[-600:]}")
        return [where / "headers.obj"]

    def compile(self, lib, source, out, precompiled=None):
        first = source.parent / "headers.hpp"  # `precompiled`: "" for a file that reads its own headers
        before = [] if precompiled == "" else [f"/FI{first}", precompiled or f"/Yu{first}", f"/Fp{source.parent / 'headers.pch'}"]
        return run.output_of([self.cl, "/nologo", "/c", "/w", "/TP", *before, "/MDd" if self.debug else "/MT" if self.static else "/MD", "/EHsc", "/bigobj", f"/std:c++{max(17, 0 if lib.std == 'c' else lib.std)}", "/utf-8", *["/Zc:__cplusplus", "/permissive-"] * lib.strict, *(f"/I{i}" for i in self.includes(lib)),
                              *(f"/D{d}" for d in lib.defines), f"/Fo{out}", str(source)], env=self.env, timeout=1500)

    def program(self, objects, files, out):
        """An .exe, or why not. vcpkg's libraries for this are DLLs, which run() finds."""
        if self.debug:  # what the debug runtime finds wrong is said on stderr and ends the program, not a window on somebody's screen
            quiet = out.with_name("quiet.cpp")
            quiet.write_text("#include <crtdbg.h>\n#include <stdlib.h>\nstatic int quiet() {\n    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);\n"
                             "    for (int i = 0; i < _CRT_ERRCNT; ++i) { _CrtSetReportMode(i, _CRTDBG_MODE_FILE); _CrtSetReportFile(i, _CRTDBG_FILE_STDERR); }\n    return 0;\n}\nint lr_quiet = quiet();\n", encoding="utf-8")
            code, text = run.output_of([self.cl, "/nologo", "/c", "/MDd", f"/Fo{quiet.with_suffix('.obj')}", str(quiet)], env=self.env, timeout=300)
            if code:
                return text[-900:]
            objects = [quiet.with_suffix(".obj"), *objects]
        code, text = run.output_of([self.linker, "/NOLOGO", "/SUBSYSTEM:CONSOLE", f"/OUT:{out}", *map(str, [*objects, *files]), *self.runtime, *self.SYSTEM, "legacy_stdio_definitions.lib"], env=self.env, timeout=300)
        return "" if code == 0 else text[-900:]

    def link(self, objects, files, out):
        """What the linker does not find: (symbol, the function that wants it)."""
        listed = out.with_suffix(".rsp")
        listed.write_text("\n".join(f'"{f}"' for f in [*objects, *files]), encoding="utf-8")
        # Embedded, since Windows reads no manifest beside a DLL: JUCE asks for version 6 of comctl32 in it.
        code, text = run.output_of([self.linker, "/NOLOGO", "/DLL", "/MANIFEST:EMBED", "/IGNORE:4099,4217,4286", f"/OUT:{out}", f"@{listed}", *self.runtime, *self.SYSTEM], env=self.env, timeout=1500)
        lost = re.findall(r"unresolved external symbol (?:\"[^\"]*\" \()?([^\s)]+)\)?(?: referenced in function (?:\"[^\"]*\" \()?([^\s)]+))?", text)
        return code, lost, text

    def loadable(self, objects, files, out, symbols):
        """The DLL of a host that only looks for these symbols when it runs, or why not."""
        listed = out.with_suffix(".def")
        listed.write_text("EXPORTS\n" + "".join(f"  {s}\n" for s in symbols), encoding="utf-8", newline="\n")
        code, lost, text = self.link([*objects], [*files, f"/DEF:{listed}"], out)
        return "" if code == 0 else f"{lost[:3]} {text[-600:]}"

    def errors(self, text):
        """Each with what the compiler says about it: the line of the error, and all lines where it can name the wrapper. For a member of a class template
        cl names two: who used the class first, and behind that who used this member."""
        for block in re.split(r"\n(?=\S.*(?:error|fatal error)(?: C\d+)?:)", text):
            if ERROR.search(block):
                lines = block.splitlines()
                yield next(line for line in lines if ERROR.search(line)), "\n".join(sorted(lines, key=lambda line: "see the first reference to" not in line))


class Gnu(Compiler):
    """MinGW's g++ in the PATH, with the libraries that are built here."""
    words, static, shared = ["-Wa,-mbig-obj"], ["-static"], ["-Wl,--exclude-all-symbols"]
    prefix, suffix, triple = "lib", ".a", "x86_64-w64-windows-gnu"
    group = "-Wl,--start-group", "-Wl,--end-group"
    cxx, cc, library = "g++", "gcc", []  # library: the words for another standard library than the compiler's own
    SYSTEM = ["-lws2_32", "-luser32", "-ladvapi32", "-lshell32", "-lole32", "-luuid", "-lbcrypt", "-ldbghelp"]

    def __init__(self, version):
        self.name, self.env = f"MinGW GCC {version}", dict(os.environ)
        self.words_to_read = ["--target", "x86_64-windows-gnu", "--compiler", "gcc", "--version", version]
        self.cmake = ["-DCMAKE_CXX_COMPILER=g++", "-DCMAKE_C_COMPILER=gcc"]
        said = subprocess.run(["g++", "-E", "-v", "-xc++", "NUL"], capture_output=True, text=True).stderr
        paths = [os.path.normpath(p.strip()) for p in said.split("search starts here:\n")[-1].split("End of search")[0].splitlines()]
        cxx = [p for p in paths if "c++" in pathlib.Path(p).parts]
        # Not the compiler's own <stddef.h> and so on: the reader has those that belong to its Clang.
        self.paths = [*(a for p in cxx for a in ("--cxx-library", p)), *(a for p in paths if "c++" not in pathlib.Path(p).parts and "gcc" not in pathlib.Path(p).parts for a in ("--system", p))]

    def path(self, file):
        """Of a file, or a word for the linker, which a list of files takes, too."""
        return self.place.path(file) if self.place and not str(file).startswith("-") else pathlib.Path(file).as_posix()

    def execute(self, command, timeout=1500):
        return run.output_of([*(self.place.prefix if self.place else []), *command], timeout=timeout)

    def reading(self, lib):
        return [*self.words_to_read, *self.own_paths(lib), *self.paths]

    def read_before(self, lib, headers, where):
        first = self.first_file(headers, where)
        code, text = self.compile(lib, first, where / "headers.hpp.gch", "")
        if code:
            raise RuntimeError(f"{lib.name}: its headers do not compile: {text[-600:]}")
        return []

    def compile(self, lib, source, out, precompiled=None):
        before = [] if precompiled == "" else ["-include", self.path(source.parent / "headers.hpp")]
        return self.execute([self.cxx, *self.library, "-xc++-header" if source.suffix == ".hpp" else "-xc++", f"-std=c++{max(17, 0 if lib.std == 'c' else lib.std)}", "-w", "-fmax-errors=0", "-ffunction-sections", *self.words, *lib.words, *before,
                              *(f"-I{self.path(i)}" for i in self.includes(lib)), *(f"-D{d}" for d in lib.defines), "-c", self.path(source), "-o", self.path(out)])

    def linked(self, words, objects, files, out):
        listed = out.with_suffix(".rsp")
        listed.write_text("\n".join(f'"{self.path(f)}"' for f in objects) + f"\n{self.group[0]}\n" + "\n".join(f'"{self.path(f)}"' for f in files) + f"\n{self.group[1]}\n",
                          encoding="utf-8", newline="\n")
        return self.execute([self.cxx, *self.library, *self.static, "-Wl,--no-demangle", *words, "-o", self.path(out), *self.listing(listed), *self.SYSTEM])

    def listing(self, listed):
        if self.place:
            self.place.push([listed])
        return [f"@{self.path(listed)}"]

    def program(self, objects, files, out):
        code, text = self.linked([], objects, files, out)
        return "" if code == 0 else text[-900:]

    def link(self, objects, files, out):
        code, text = self.linked(["-shared", *self.shared], objects, files, out)
        return code, self.missing(text), text

    def loadable(self, objects, files, out, symbols):
        """As Cl.loadable(). The linker takes from a static library only what somebody asks for, as `-u` does."""
        listed = out.with_suffix(".def")
        listed.write_text("EXPORTS\n" + "".join(f"  {s}\n" for s in symbols), encoding="utf-8", newline="\n")
        code, text = self.linked(["-shared", *(f"-Wl,-u,{s}" for s in symbols)], [*objects, listed], files, out)
        return "" if code == 0 else text[-600:]

    def missing(self, text):
        lost, by = [], None
        for line in text.splitlines():
            if inside := re.search(r"[Ii]n function [`']([^`']+)'", line):
                by = inside[1]
            elif wanted := re.search(r"undefined reference to [`']([^`']+)'", line):
                # Or the section that it is in, which has the function's name.
                section = re.search(r"\(\.text[$.]([^+)\[]+)[^+)]*\+", line)  # `[its group]` behind it
                lost.append((wanted[1], section[1] if section else by))
        return lost

    def errors(self, text):
        """The lines before an error say for which use of a template it is."""
        before = []
        for line in text.splitlines():
            if ERROR.search(line):
                yield line, "\n".join([*before, line])
                before = []
            elif " note: " not in line:
                before.append(line)


class LinuxGnu(Gnu):
    """The g++ or clang++ of this Linux, or of the WSL distribution whose headers headers/check.py reads. `libcxx`: with LLVM's library."""
    triple, words, static, shared, SYSTEM = f"{'x86_64' if run.WINDOWS else platform.machine()}-unknown-linux-gnu", ["-fPIC"], [], ["-Wl,-z,defs"], ["-pthread"]
    packages = True

    def __init__(self, target, compiler, version, paths, libcxx=False):
        self.name, self.env, self.place = f"Linux {'Clang' if compiler == 'clang' else 'GCC'} {version}{' libc++' * libcxx}", {}, build.InWsl(check.wsl(), run.OUT) if run.WINDOWS else None
        if compiler == "clang":
            self.cxx, self.cc = "clang++", "clang"
        if self.place:
            atexit.register(self.place.close)
        self.words_to_read = ["--target", target, "--compiler", compiler, "--version", version]
        self.paths = paths
        self.cmake = [f"-DCMAKE_CXX_COMPILER={self.cxx}", f"-DCMAKE_C_COMPILER={self.cc}", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON"]
        if libcxx:
            self.library = ["-stdlib=libc++"]
            self.cmake.append("-DCMAKE_CXX_FLAGS=-stdlib=libc++")

    def loadable(self, objects, files, out, symbols):
        """As Cl.loadable(), by a table of names and addresses: a symbol that its makers hid (-fvisibility=hidden) is not given out by any word for the linker,
        but what is linked with it can still name it."""
        table = out.with_suffix(".c")
        table.write_text("".join(f'extern char s{i}[] __asm__("{s}");\n' for i, s in enumerate(symbols)) + "const struct { const char* name; void* address; } lr_addresses[] = {\n" +
                         "".join(f'    {{"{s}", s{i}}},\n' for i, s in enumerate(symbols)) + "    {0, 0}};\n", encoding="utf-8", newline="\n")
        code, text = self.execute([self.cc, *self.words, "-c", self.path(table), "-o", self.path(table.with_suffix(".o"))])
        if code == 0:
            code, text = self.linked(["-shared", *self.private(table)], [*objects, table.with_suffix(".o")], files, out)
        return "" if code == 0 else text[-600:]

    def private(self, table):
        """Words for a library that gives out only the table and uses its own: linkrule-vm can have another LLVM inside, and what a program has comes first."""
        kept = table.with_suffix(".map")
        kept.write_text("{ global: lr_addresses; local: *; };\n", encoding="utf-8", newline="\n")
        return ["-Wl,-Bsymbolic", f"-Wl,--version-script={self.path(kept)}"]

    def packaged(self, lib):
        return lib.place == "prebuilt" and bool(prebuilt(lib).linux)

    def at(self, lib):
        if self.packaged(lib):
            return pathlib.Path("/usr")
        folder = super().at(lib)
        if folder and lib.place == "prebuilt" and self.place:
            self.place.push_once(folder)
        return folder

    def folder(self, lib):
        if not self.packaged(lib):
            return super().folder(lib)
        return next(iter([] if self.place else pathlib.Path("/usr/include").glob(prebuilt(lib).linux)), pathlib.Path("/nowhere"))

    def files(self, lib):
        return super().files(lib) if not self.packaged(lib) else ([f for name in lib.libs for f in pathlib.Path("/usr/lib").glob(f"*/lib{name}.so")], [])

    def loaded(self, lib):
        return self.files(lib)[0] if self.packaged(lib) else super().loaded(lib)

    def built(self, name):
        folder = super().built(name)
        if self.place:
            self.place.push_once(folder)
        return folder

    def read_before(self, lib, headers, where):
        if self.place:  # its objects were removed with the folder there
            for kept in where.glob("part-*.json"):
                kept.unlink()
        return super().read_before(lib, headers, where)

    def compile(self, lib, source, out, precompiled=None):
        if self.place:
            if run.OUT.resolve() not in source.resolve().parents:
                source = pathlib.Path(shutil.copy(source, out.parent))
            self.place.said(["mkdir", "-p", self.path(out.parent)])
            self.place.said(["sh", "-c", 'cat > "$0"', self.path(source)], source.read_bytes())
        code, text = super().compile(lib, source, out, precompiled)
        if self.place and code == 0:
            out.write_bytes(b"")  # it stays there
        return code, text

    def linked(self, words, objects, files, out):
        if self.place:
            self.place.push([f for f in objects if f.stat().st_size])  # LLVM's, made here
        return super().linked(words, objects, files, out)

    def surroundings(self, lib):
        return None  # those of this program


class Apple(LinuxGnu):
    """Apple's Clang and libc++. Not the clang++ in the PATH, which is LLVM's, for the client's IR."""
    cxx, cc, shared, group, packages = "/usr/bin/clang++", "/usr/bin/clang", [], ("", ""), False
    SYSTEM = [w for f in "CoreFoundation Cocoa IOKit Security QuartzCore Metal MetalKit Accelerate CoreAudio CoreMIDI AudioToolbox".split() for w in ("-framework", f)]

    def __init__(self, target, compiler, version, paths):
        super().__init__(target, compiler, version, paths)
        self.name, self.triple = f"Apple Clang {version} {platform.machine()}", check.apple_triple(target)
        self.words = ["-target", self.triple]
        self.cmake.append("-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0")

    def linked(self, words, objects, files, out):
        return super().linked([*self.words, *words], objects, files, out)

    def private(self, table):
        return []  # its linker takes none of these words, and a symbol is bound to the library that it was linked with

    def missing(self, text):
        """Apple's linker says each symbol, and below it who wants it."""
        lost, wanted = [], None
        for line in text.splitlines():
            if symbol := re.match(r'\s*"([^"]+)", referenced from:', line):
                wanted = symbol[1]
            elif wanted and (by := re.match(r"\s+(\S+) in \S+$", line)):
                lost.append((wanted, by[1][1:] if by[1].startswith("_lr") else by[1]))  # a wrapper, as its source calls it
        return lost


IN_HEADERS = "in the library's headers: "  # the body of what was asked for, as C++ would make it, too
ERROR = re.compile(r"(?:fatal )?error(?: C\d+)?:")
START = re.compile(r'^extern "C" LINKRULE_EXPORT .*?(\w+)\(', re.M)


def last_name(name):
    """`f` of `A<B<int>>::f<C::D>`."""
    while (less := re.sub(r"<[^<>]*>", "", name)) != name:
        name = less
    return name.split("::")[-1]


def wrappers_in(lines):
    """{(line, name): the line behind it}, without the helpers' own."""
    starts = [(i, m[1]) for i, line in enumerate(lines) if (m := START.match(line)) and not m[1].endswith("_free")]
    return dict(zip(starts, [*(i for i, _ in starts[1:]), len(lines)]))


def leave_out(lines, first, end):
    for i in range(first, end):  # the lines stay, so that numbers still fit
        last = lines[i].startswith("}")
        lines[i] = ""
        if last:
            break


def users_in(objects):
    """Who uses each symbol. It takes a while: once for all questions about the same objects. A function can have several names: GCC on Linux calls a
    constructor C1, and the same code is C2 for the linker. Each has the users of all."""
    users, also = collections.defaultdict(set), collections.defaultdict(set)
    for o in objects:
        names, at = set(), ""
        for line in subprocess.run(["llvm-objdump", "-dr", "--show-all-symbols", "--no-show-raw-insn", str(o)], capture_output=True, text=True, errors="replace").stdout.splitlines():
            if label := re.match(r"([0-9a-f]+) <(.+)>:$", line):
                if label[2][0] in ".$":  # a section, or a place that cl calls $LN3 in many functions of every file
                    continue
                names = {*(names if at == label[1] else ()), label[2]}
                at = label[1]
                for name in names:
                    also[name] |= names
            elif line:
                at = ""
            if names and (use := re.match(r"\s+[0-9a-f]+:\s+(?:IMAGE_REL|R_|ARM64_RELOC|X86_64_RELOC)\w*\s+(\S+)", line)):
                users[re.sub(r"[-+]0x[0-9a-f]+$", "", use[1])] |= names
    return collections.defaultdict(set, {name: set().union(*(users[n] for n in also[name] | {name})) for name in {*users, *also}})


def wrappers_behind(users, wanted, wrappers):
    """The wrappers that lead to the function `wanted`, through any number of functions of the headers."""
    found, seen, left = set(), {wanted}, [wanted]
    while left:
        for by in users[left.pop()] - seen:
            seen.add(by)
            name = by[1:] if by.startswith("_lr") else by
            if name in wrappers:
                found.add(name)
            else:
                left.append(by)
    return found


def two_names():
    """Objects in which wrappers call C1 of one class and C2 of another. The first has both names and lacks a base, and both have places with cl's names."""
    made = []
    for name, text in {"two-names": """.text
lr0_It:
 call _ZN2ItC1Ev@PLT
 ret
lr0_other:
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
"""}.items():
        source = OUT / f"{name}.s"
        source.write_text(text, encoding="utf-8", newline="\n")
        made.append(source.with_suffix(".obj"))
        subprocess.run(["clang++", "--target=x86_64-unknown-linux-gnu", "-c", str(source), "-o", str(made[-1])], check=True, timeout=60)
    return made


def alone(compiler, lib, source, lines, ends):
    """By halves, the wrappers that the compiler refuses without the others, each with the first error then."""
    def refused(numbered):
        number, some = numbered
        rest, attempt = list(lines), source.with_name(f"{source.stem}-half{number}.cc")
        for s in set(ends) - set(some):
            leave_out(rest, s[0], ends[s])
        attempt.write_text("\n".join(rest), encoding="utf-8", newline="\n")
        code, text = compiler.compile(lib, attempt, attempt.with_suffix(".obj"))
        for file in (attempt, attempt.with_suffix(".obj")):
            file.unlink(missing_ok=True)
        return code and next((line for line in text.splitlines() if ERROR.search(line)), "error: " + text[-200:]).replace(attempt.name, source.name)
    if refused((0, [])):
        return {}  # it is none of them
    found, groups = {}, [list(ends)]
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        while groups:
            halves = [half for g in groups for half in ((g[:len(g) // 2], g[len(g) // 2:]) if len(g) > 1 else (g,))]
            bad = [(half, why) for half, why in zip(halves, pool.map(refused, enumerate(halves))) if why]
            found.update((half[0], why) for half, why in bad if len(half) == 1)
            groups = [half for half, _ in bad if len(half) > 1]
    return found


def compile_part(compiler, lib, source, seen=""):
    """Not again for a text that went through before with the same headers and flags (`seen`). Leaves out what the compiler refuses until it takes the rest: ({wrapper: the compiler's words}, object file or None)."""
    refused, out, kept = {}, source.with_suffix(".obj"), source.with_suffix(".json")
    asked = hashlib.sha256(source.read_bytes() + seen.encode()).hexdigest()
    if kept.exists() and out.exists() and (known := json.loads(kept.read_text(encoding="utf-8")))["asked"] == asked:
        return known["refused"], out
    while True:
        code, text = compiler.compile(lib, source, out)
        if code == 0:
            kept.write_text(json.dumps({"asked": asked, "refused": refused}), encoding="utf-8")
            return refused, out
        lines = source.read_text(encoding="utf-8").split("\n")
        ends = wrappers_in(lines)
        bad = {}
        for error, block in compiler.errors(text):
            for at in re.findall(re.escape(source.name) + r"[:(](\d+)", block):
                owner = max((s for s in ends if s[0] < int(at)), default=None)
                if owner:
                    bad.setdefault(owner, error)
                    break
        if not bad:  # the compiler does not say for which one it was: look for one that fails alone
            bad = alone(compiler, lib, source, lines, ends)
            if not bad:
                return {**refused, "": f"{source.name}: {run.why_not(code, text)[:600]}"}, None
        for (first, name), why in bad.items():
            ours = source.name in why[:ERROR.search(why).start()]
            refused[name] = ("" if ours else IN_HEADERS) + why[ERROR.search(why).start():]
            leave_out(lines, first, ends[first, name])
        source.write_text("\n".join(lines), encoding="utf-8", newline="\n")


# What no C++ program can use either: the library's own doing, or the language's. A class that the headers only declare may be in one
# that was not read; a template's that they do not define (cl: undefined type 'convert<T>') is for its user to define.
NOBODY = re.compile(r"the library does not have the symbol|is abstract: it is only a base|" + IN_HEADERS + r"(?!.*undefined type '[^'<]*')")


def seen_by(compiler, lib):
    """What a kept object file depends on beside its text: the headers, and this file, which has the flags."""
    times = sorted((str(f), f.stat().st_mtime_ns) for folder in compiler.includes(lib) for f in folder.rglob("*") if f.is_file())
    return hashlib.sha256(repr((times, lib, pathlib.Path(__file__).read_bytes())).encode()).hexdigest()


def wrong_with(result, ran):
    """Why this row is no success, or "". What is declined is in its numbers; these are for what nobody expects."""
    if result["errors"]:
        return f"{len(result['errors'])} errors, as {result['errors'][0][:300]}"
    if result["linked"].startswith("no"):
        return f"the wrappers do not link: {result['linked'][:300]}"
    return "" if ran in (None, "equal") else f"scenario: {ran}"


def number_of(version):
    return tuple(map(int, version.split(".")))


def short(why):
    """A reason without the names in it, so that the same ones count together."""
    return re.sub(r"\d+", "N", re.sub(r"'[^']*'|\"[^\"]*\"", "'...'", why))[:200]


def row(tool, compiler, lib, jobs, mistake=""):
    where = OUT / f"{lib.name}-{compiler.name.replace(' ', '-')}{mistake}"
    where.mkdir(parents=True, exist_ok=True)
    for old in where.glob("*.cpp"):
        old.unlink()
    headers = headers_of(lib, compiler.folder(lib))
    files, more = compiler.files(lib) if headers else ([], [])
    if not headers or (lib.libs and not files):
        return None
    command = [str(tool), *compiler.request(lib), *(a for o in lib.own for a in ("--own", o)), "--saved", str(where / "real.model")]

    def ask(*more):
        done = subprocess.run([*command, *more], capture_output=True, encoding="utf-8", errors="replace", timeout=1500)
        if done.returncode:
            raise RuntimeError(f"{lib.name}: exit code {done.returncode & 0xffffffff:#x}: {done.stderr[-600:]}")
        return json.loads(done.stdout)
    has = symbols_of(files)
    model = where / "opened.model"
    first = ask("--model", str(model))
    if opened := check.opened_alike(tool, model):
        return {"library": lib.name, "compiler": compiler.name, "linked": "", "errors": [f"opened without Clang: {p}" for p in opened], "absent": 0, "all": first["all"]}
    absent = sorted({d["symbol"] for d in first["all"] if d["how"] == "symbol" and not {d["symbol"], "__imp_" + d["symbol"]} & has})
    (where / "absent.txt").write_text("\n".join(absent), encoding="utf-8")
    answer = ask("--absent", str(where / "absent.txt"), "--wrappers", str(where / "part"), "--part", str(PART), "--first", "headers.hpp") if lib.std != "c" else first
    if lib.std == "c":  # nothing of it can be written as a C++ wrapper: the header itself is all there is
        for d in answer["all"]:
            if d.get("symbol") in absent and d["how"] == "symbol":
                d.update(how="not in the library", why="the library does not have the symbol")
    objects = compiler.read_before(lib, headers, where) if any(where.glob("part-*.cpp")) else []
    by_wrapper = {d["wrapper"]: d for d in answer["all"] if "wrapper" in d}
    sources = sorted(where.glob("part-*.cpp"))
    seen = seen_by(compiler, lib) if sources else ""

    def take(refused, out, source):
        for name, why in refused.items():
            if name:
                by_wrapper[name].update(how="does not compile", why=why)
            else:
                answer["errors"].append(why)
                for d in by_wrapper.values():
                    if source.name == f"part-{d['part']}.cpp" and d["how"] == "wrapper":
                        d.update(how="does not compile", why="the file: " + why)
        if not out and source.with_suffix(".obj") in objects:
            objects.remove(source.with_suffix(".obj"))
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for n, (refused, out) in enumerate(pool.map(lambda s: compile_part(compiler, lib, s, seen), sources), 1):
            objects += [out] if out else []
            take(refused, out, sources[n - 1])
            print(json.dumps({"done": n, "total": len(sources)}), flush=True)
    linked = ""
    by_symbol = {d["symbol"]: name for name, d in by_wrapper.items() if "symbol" in d}
    while objects:  # until it links: what lacks something is left out, and the rest has to come through
        code, lost, text = compiler.link(objects, [*files, *more], where / "all.dll")
        gone, users = {}, None
        for symbol, by in lost:
            name = by if by in by_wrapper else by_symbol.get(by) or by_symbol.get(symbol)  # or the function of the headers that it calls, or the one that is wrapped
            # If that one is gone already, others lead to the same function of the headers: the linker names only one.
            if by and not (name and by_wrapper[name]["how"] == "wrapper"):
                users = users or users_in(objects)
                names = wrappers_behind(users, by, by_wrapper)
            else:
                names = [name] if name else []
            for name in names:
                if by_wrapper[name]["how"] != "wrapper":
                    continue
                wanted = by_wrapper[name].get("symbol")  # without one we have no name for it: then it is what its wrapper calls and is called like it
                own = symbol.replace("__imp_", "") == wanted if wanted else by == name and last_name(by_wrapper[name]["name"]) in symbol
                by_wrapper[name].update(how="not in the library", why="the library does not have the symbol") if own else by_wrapper[name].update(
                    how="does not link", why=(IN_HEADERS if by != name else "") + f"needs {symbol}")
                gone.setdefault(by_wrapper[name]["part"], set()).add(name)
        # cl gives two templates that differ only in a result that is `auto` one symbol, and its linker refuses a file with both.
        if (twice := re.search(r"duplicate COMDAT '([^']+)'", text)) and by_wrapper.get(name := by_symbol.get(twice[1]), {}).get("how") == "wrapper":
            by_wrapper[name].update(how="does not link", why=IN_HEADERS + f"another function has the same symbol: {twice[1]}")
            gone.setdefault(by_wrapper[name]["part"], set()).add(name)
        if code == 0 or not gone:
            linked = "yes" if code == 0 else f"no: {len({s for s, _ in lost})} symbols missing, as {lost[0][0]}" if lost else "no: " + text[-300:]
            break
        for part, names in gone.items():
            source = where / f"part-{part}.cpp"
            lines = source.read_text(encoding="utf-8").split("\n")
            for (first, name), end in wrappers_in(lines).items():
                if name in names:
                    leave_out(lines, first, end)
            source.write_text("\n".join(lines), encoding="utf-8", newline="\n")
            take(*compile_part(compiler, lib, source, seen), source)  # one can have compiled only thanks to another that is gone
    result = {"library": lib.name, "compiler": compiler.name, "linked": linked, "errors": answer["errors"], "absent": len(absent), "all": answer["all"]}
    (where / "result.json").write_text(json.dumps(result, indent=1), encoding="utf-8")
    return result


NOT_HERE = 77  # the exit code of a NAME.cpp that lacks something of this computer, as a graphics processor. Its last line says what: that row is no success
SCENARIOS = pathlib.Path(__file__).resolve().parent / "scenarios"


# Planted in the row of a library: what a method of the compiler does then, and what the row has to say.
WRONG_ROWS = [("re2", "link", lambda real: lambda *a: (1, [], "LINK : fatal error LNK1104: planted"), "do not link"),
              ("re2", "compile", lambda real: lambda lib, source, *a: (1, "planted") if source.name.startswith("part-") else real(lib, source, *a), "errors, as part-0.cpp")]
# Planted in the client: each has to make another line in the scenario of this library. A crash is not noticing.
MISTAKES = [("field_further", "zlib"), ("slots_swapped", "sfml"), ("answer_dropped", "sfml"), ("float_widened", "jolt"), ("registers_swapped", "jolt"), ("result_misplaced", "json"), ("slots_swapped", "llvm"), ("result_misplaced", "abseil"),
            ("not_promoted", "imgui"), ("answer_dropped", "imgui"), ("answer_dropped", "qt"), ("ended_by_the_other", "skia"), ("ended_by_the_other", "dawn"), ("type_info_of_base", "juce")]


def scenario(compiler, lib, mistake=""):
    """The steps of NAME.steps in LLVM IR, done at once by linkrule-vm, and the program NAME.cpp have to print the same: "equal", or what is wrong. None: there is none."""
    steps, by_hand = SCENARIOS / f"{lib.name}.steps", SCENARIOS / f"{lib.name}.cpp"
    if not steps.exists():
        return None
    where = OUT / f"{lib.name}-{compiler.name.replace(' ', '-')}" / ("scenario" + mistake)
    where.mkdir(parents=True, exist_ok=True)
    client, vm = (next(f for f in ROOT.glob(f"build*/linkrule-{name}*") if f.suffix in ("", ".exe")) for name in ("client", "vm"))
    files = sum(compiler.files(lib), [])
    words = [*compiler.request(lib), "--steps", str(steps), "--mistake", mistake, "--saved", str(where.parent / "client.model")]
    done = subprocess.run([str(client), *words, "--out", str(where / "client")], capture_output=True, encoding="utf-8", errors="replace", timeout=300)
    if done.returncode:
        return f"client: {done.stderr[-600:]}"
    count = json.loads(done.stdout)
    clang = subprocess.run(["clang++", "-c", "-O1", "-Wno-override-module", f"--target={compiler.triple}", str(where / "client.ll"), "-o", str(where / "client.obj")],
                           capture_output=True, text=True, timeout=300)
    if clang.returncode:
        return f"LLVM: {clang.stderr[-600:]}"
    objects = {"by-hand": [where / "by-hand.obj"], "client": [where / "client.obj"]}
    texts = [(by_hand, where / "by-hand.obj")]
    if count["wrappers"]:
        texts.append((where / "client.cpp", where / "wrappers.obj"))
        objects["client"].append(where / "wrappers.obj")
    for source, made in texts:
        code, text = compiler.compile(lib, source, made, "")
        if code:
            return f"{source.name}: {run.why_not(code, text)[:600]}"
    for name in archive.beside if (archive := compiler.archive(lib)) else ():
        shutil.copy(pathlib.Path(os.environ["SystemRoot"], "System32", name), where)
    printed, codes, last = {}, {}, {}

    def ran(name, program):
        try:
            code, text, said = compiler.run(lib, *program)
        except subprocess.TimeoutExpired as late:
            code, text, said = "none, it was stopped", *((all_of_it or b"").decode("utf-8", "replace").replace("\r\n", "\n") for all_of_it in (late.stdout, late.stderr))
        last[name] = " / ".join(said.splitlines()[-4:])[-500:]
        (where / f"{name}.txt").write_text(text, encoding="utf-8")
        codes[name], printed[name] = code, text.splitlines()
        for line in said.splitlines() if name == "by-hand" else ():
            if line.startswith("uses "):  # what of this computer, as a graphics processor: for the reader of the row, and not compared
                print(f"       {line}")
    for name in objects:
        if why := compiler.program(objects[name], files, where / f"{name}.exe"):
            return f"{name} does not link: {why}"
        ran(name, [where / f"{name}.exe"])
        if name == "by-hand" and codes[name] == NOT_HERE:
            return (printed[name] or ["not here: it does not say what"])[-1]
    if not compiler.place:  # the same steps without a compiler: see vm.cpp
        has = symbols_of([*(f for f in files if f.is_file()), *objects["client"][1:]]) if count["perhaps"] else set()
        if why := compiler.loadable(objects["client"][1:], files, where / "loaded.dll", [*count["symbols"], *(s for s in count["perhaps"] if s in has)]):
            return f"vm: its library does not link: {why}"
        ran("vm", [vm, "--model", str(where / "client.model"), "--steps", str(steps), "--mistake", mistake, *(a for f in [where / "loaded.dll", *compiler.loaded(lib)] for a in ("--library", str(f)))])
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


def tell(result):
    all_of_it = result["all"]
    c = collections.Counter(d["how"] for d in all_of_it if d["kind"] in ("function", "variable"))
    public = sum(c.values()) - c["private"]
    nobody = sum(d["how"] != "private" and d["kind"] in ("function", "variable") and NOBODY.search(d.get("why", "")) is not None for d in all_of_it)
    ours = public - c["symbol"] - c["table"] - c["wrapper"] - c["value"] - nobody
    print(f"{result['library']} {result['compiler']}: {public} public functions and variables: {c['symbol']} by a symbol that is in the library, {c['table']} by the table, {c['wrapper']} by a wrapper, {c['value']} constants by their value, "
          f"{nobody} that C++ cannot use either, {ours} not; {result['absent']} symbols not in the library; wrappers linked: {result['linked'] or '-'}")
    print(f"       classes: {dict(collections.Counter(d['how'] for d in all_of_it if d['kind'] == 'class'))}, templates not made: {sum(d['kind'] == 'template' for d in all_of_it)}")
    for e in result["errors"][:5]:
        print(f"       ! {e[:300]}")
    why, example = collections.Counter(), {}
    for d in all_of_it:
        if "why" in d and d["kind"] != "template" and d["how"] != "private":
            key = f"{d['kind']} {d['how']}: {short(d['why'])}"
            why[key] += 1
            example.setdefault(key, (d["name"][:120], d["why"][:260]))
    for key, n in why.most_common(25):
        print(f"       {n:5} {key}\n             e.g. {example[key][0]}   {example[key][1]}")
    return {"library": result["library"], "compiler": result["compiler"], "public": public, "symbol": c["symbol"], "table": c["table"], "wrapper": c["wrapper"], "value": c["value"],
            "nor C++": nobody, "not": ours, "wrappers linked": result["linked"] or "-"}


def with_planted(tool, compiler, lib, jobs, method, instead):
    """What the row says while this method of the compiler does something else."""
    setattr(compiler, method, instead(getattr(compiler, method)))
    try:
        return wrong_with(row(tool, compiler, lib, jobs, f"-{method}"), None)
    finally:
        delattr(compiler, method)  # the one of its class stays


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", action="append", default=[])
    parser.add_argument("--version", default="19.43", help="of cl")
    parser.add_argument("--compiler", default="", help="only those whose name contains this: cl, MinGW, Linux GCC, Clang, Apple")
    parser.add_argument("--debug", action="store_true", help="cl with /MDd, and libraries of SOURCES built so")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--self-test", action="store_true", help="only: whether the scenarios notice planted mistakes")
    options = parser.parse_args()
    if run.WINDOWS:  # a crash is an exit code, not a window on somebody's screen
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    every = [lib._replace(defines=[*lib.defines, *lib.debug]) for lib in LIBRARIES] if options.debug else LIBRARIES
    OUT.mkdir(parents=True, exist_ok=True)
    tool = next(f for f in ROOT.glob("build*/linkrule-real*") if f.suffix in ("", ".exe"))
    every_cl = sorted((number_of(v), v, cl, env) for cl, v, env in run.msvc_toolchains() if env) if run.WINDOWS else []
    microsoft = [Cl(v, cl, env, options.debug) for _, v, cl, env in every_cl if v == options.version]
    mixed = []
    if run.WINDOWS:
        run.find_mingw()
    gnu = [Gnu(v)] if run.WINDOWS and (v := run.gnu_version(["g++"], run.Here(), "x86_64")) else []
    if (not run.WINDOWS or "Linux" in options.compiler) and (place := check.gnu_place()):  # on Windows only when asked for: it starts WSL
        gnu.append(LinuxGnu(*place))
        if clang := run.gnu_version(["clang++"], check.wsl()):
            gnu.append(LinuxGnu(place[0], "clang", clang, place[3]))
            if not run.WINDOWS and (libcxx := check.libcxx_headers()):
                gnu.append(LinuxGnu(place[0], "clang", clang, check.with_libcxx(libcxx, place), libcxx=True))
        else:
            print("not here: clang++ on Linux")
    elif place := check.apple_place():
        gnu.append(Apple(*place))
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
        tests = [(name, mistake, "^line ", lambda compiler, lib, mistake=mistake: scenario(compiler, lib, mistake)) for mistake, name in MISTAKES]
        tests += [(name, method, words, lambda *at, planted=(method, instead): with_planted(tool, *at, options.jobs, *planted)) for name, method, instead, words in WRONG_ROWS]
        for name, mistake, wanted, ask in tests:
            for one in every:
                for compiler, lib in rows(one) if one.name == name else []:
                    said = ask(compiler, lib)
                    noticed = re.search(wanted, said)
                    failed += not noticed
                    table.append(mistake)
                    print(f"{'noticed' if noticed else 'NOT NOTICED'} {compiler.name} {name} {mistake}: {said[:200]}")
        for name in ("_ZN2ItC1Ev", "_ZN2ItC2Ev", "_ZN4BaseC2Ev"):  # as GCC on Linux writes them, whoever compiles here
            found = wrappers_behind(users_in(two_names()), name, {"lr0_It", "lr0_other"})
            failed += found != {"lr0_It"}
            print(f"{'traced' if found == {'lr0_It'} else 'NOT TRACED'} {name}: {sorted(found)}")
        sys.exit(1 if failed or len(table) < len(MISTAKES) + len(WRONG_ROWS) else 0)
    for one in every:
        if (options.only and not any(o in one.name for o in options.only)) or not (one.libs or one.place == "source"):
            continue
        for compiler, lib in rows(one):
            try:
                result = row(tool, compiler, lib, 1 if isinstance(compiler.place, build.InWsl) else options.jobs)
            except (RuntimeError, subprocess.TimeoutExpired) as why:
                print(f"FAILED {lib.name}: {why}")
                failed += 1
                continue
            if result:
                ran = scenario(compiler, lib)
                wrong = wrong_with(result, ran)
                failed += bool(wrong)
                table.append({**tell(result), "scenario": ran or "-"})
                print(f"       scenario: {ran or '-'}")
                if wrong:
                    print(f"FAILED {lib.name}: {wrong}")
            else:
                print(f"not here: {lib.name}")
    for r in table:
        print(json.dumps(r), flush=True)
    sys.exit(1 if failed or not table else 0)


if __name__ == "__main__":
    main()
