"""Checks the rules against every real compiler this machine can reach.

    python verify/run.py                         every check, every toolchain found, every standard
    python verify/run.py --only linux --check scalars --std 17
    python verify/run.py --self-test             breaks one fact at a time: every check must notice
    python verify/run.py --list                  the toolchains found here, and the ones that are missing

Each case: linkrule-gen writes a C++ program holding the library's answers, the real compiler compiles it, and it runs.
A toolchain that is missing is listed as missing, never counted as passed. Prints JSON lines for `atrium run --live`.
"""
import argparse
import concurrent.futures
import glob
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
# Every check, with the facts it must notice being wrong (--self-test).
CHECKS = {
    "scalars": ["char_signed", "wchar_signed", "wchar_size", "long_size", "long_double", "align_8byte_scalar",
                "pointer_size"],
<<<<<<< HEAD
=======
    "records": ["long_size", "long_double", "pointer_size", "align_8byte_scalar"],
>>>>>>> origin/main
}
WINDOWS = os.name == "nt"


def output_of(command, **kw):
    try:
        done = subprocess.run(command, capture_output=True, text=True, timeout=120, errors="replace", **kw)
        return done.returncode, done.stdout + done.stderr
    except (OSError, subprocess.TimeoutExpired) as error:
        return -1, str(error)


class Toolchain:
    """One real compiler for one target: how to compile a file to a program, and how to run it."""

    def __init__(self, name, target, compiler, version, stds, compile, run=None, env=None):
        self.name, self.target, self.compiler, self.version = name, target, compiler, version
        self.stds, self.compile, self.env = stds, compile, env
        self.run = run or (lambda exe: [exe])


def gnu_compile(driver, *extra):
    return lambda src, exe, std: [*driver, f"-std=gnu++{std}", "-w", *extra, src, "-o", exe]


def cl_compile(cl):
    # cl has no switch below C++14: that mode is what C++11 code gets built with.
    return lambda src, exe, std: [cl, "/nologo", "/w", "/EHsc", f"/std:c++{max(std, 14)}", src,
                                  f"/Fe{exe}", f"/Fo{exe}.obj"]


def msvc_toolchains():
    """Every installed MSVC for x64: (cl.exe, version, environment)."""
    installs = {}
    for root in glob.glob(r"C:\Program Files*\Microsoft Visual Studio\*\*\VC"):
        vcvars = os.path.join(root, "Auxiliary", "Build", "vcvarsall.bat")
        for tools in glob.glob(os.path.join(root, "Tools", "MSVC", "*")):
            cl = os.path.join(tools, "bin", "Hostx64", "x64", "cl.exe")
            if os.path.exists(cl) and os.path.exists(vcvars):
                installs.setdefault(".".join(os.path.basename(tools).split(".")[:2]), (cl, vcvars))

<<<<<<< HEAD
    def load(item):
        toolset, (cl, vcvars) = item
        code, text = output_of(f'"{vcvars}" x64 -vcvars_ver={toolset} >nul && set', shell=True)
        env = dict(line.split("=", 1) for line in text.splitlines() if "=" in line)
        major, minor = toolset.split(".")
        # Toolset 14.44 is _MSC_VER 19.44. An install that cannot set itself up is reported, not skipped quietly.
        return (cl, f"{int(major) + 5}.{minor}", env if code == 0 and "INCLUDE" in env else None)

    with concurrent.futures.ThreadPoolExecutor() as pool:
        return list(pool.map(load, sorted(installs.items())))
=======
    # vcvarsall takes up to a minute, so what it sets is kept in out/ until that installation changes. Only the variables
    # the compiler reads are kept, not the user's whole environment.
    kept_in = ROOT / "out" / "msvc.json"
    try:
        kept = json.loads(kept_in.read_text())
    except (OSError, ValueError):
        kept = {}

    def load(item):
        toolset, (cl, vcvars) = item
        key = f"{cl}|{os.path.getmtime(cl)}|{os.path.getmtime(vcvars)}"
        if key not in kept:
            code, text = output_of(f'"{vcvars}" x64 -vcvars_ver={toolset} >nul && set', shell=True)
            env = dict(line.split("=", 1) for line in text.splitlines() if "=" in line)
            if code == 0 and "INCLUDE" in env:
                kept[key] = {name.upper(): value for name, value in env.items()
                             if name.upper() in ("INCLUDE", "LIB", "LIBPATH", "PATH")}
        major, minor = toolset.split(".")
        # Toolset 14.44 is _MSC_VER 19.44. An install that cannot set itself up is reported, not skipped quietly.
        env = {name: value for name, value in os.environ.items() if name.upper() not in kept[key]} | kept[key] \
            if key in kept else None
        return (cl, f"{int(major) + 5}.{minor}", env)

    with concurrent.futures.ThreadPoolExecutor() as pool:
        loaded = list(pool.map(load, sorted(installs.items())))
    if kept:
        kept_in.parent.mkdir(exist_ok=True)
        kept_in.write_text(json.dumps(kept))
    return loaded
>>>>>>> origin/main


def gnu_version(driver):
    code, text = output_of([*driver, "-dumpfullversion", "-dumpversion"])
    match = re.search(r"^(\d+)\.?(\d*)", text, re.M)
    return f"{match[1]}.{match[2] or 0}" if code == 0 and match else None


def discover():
    found, missing = [], []

    def add(name, target, compiler, driver, stds, extra=(), run=None, env=None):
        version = gnu_version(driver) if shutil.which(driver[0]) else None
        if version:
            found.append(Toolchain(f"{name}-{version.split('.')[0]}", target, compiler, version, stds,
                                   gnu_compile(driver, *extra), run, env))
        else:
            missing.append(name)

    modern = [11, 14, 17, 20]
    if WINDOWS:
        msvc = msvc_toolchains()
        missing += [f"windows-x64-msvc-{version} (vcvarsall fails)" for _, version, env in msvc if not env]
        msvc = [m for m in msvc if m[2]]
        for cl, version, env in msvc:
            found.append(Toolchain(f"windows-x64-msvc-{version}", "x86_64-windows-msvc", "msvc", version,
                                   [14, 17, 20], cl_compile(cl), env=env))
        if not msvc:
            missing.append("windows-x64-msvc")
        add("windows-x64-clang", "x86_64-windows-msvc", "clang", ["clang++", "--target=x86_64-pc-windows-msvc"], modern,
            env=msvc[-1][2] if msvc else None)
        code, machine = output_of(["g++", "-dumpmachine"])
        if code == 0 and machine.startswith("x86_64"):
            add("windows-x64-mingw", "x86_64-windows-gnu", "gcc", ["g++"], modern, extra=["-static"])
        else:
            missing.append("windows-x64-mingw")
        wsl = ["wsl.exe", "-d", "Ubuntu-22.04", "--"]
        version = gnu_version([*wsl, "g++"])
        if version:
            def to_wsl(path):
                path = pathlib.Path(path).resolve()
                return f"/mnt/{path.drive[0].lower()}{path.as_posix()[2:]}"
            found.append(Toolchain(
                f"linux-x64-gcc-{version.split('.')[0]}", "x86_64-linux-gnu", "gcc", version, modern,
                lambda src, exe, std: gnu_compile([*wsl, "g++"])(to_wsl(src), to_wsl(exe), std),
                run=lambda exe: [*wsl, to_wsl(exe)]))
        else:
            missing.append("linux-x64-gcc")
    else:
        arch = {"arm64": "aarch64", "aarch64": "aarch64", "x86_64": "x86_64"}[os.uname().machine]
        if sys.platform == "darwin":
            add(f"macos-{arch}-appleclang", f"{arch}-macos", "appleclang", ["clang++"], modern)
        else:
            add(f"linux-{arch}-gcc", f"{arch}-linux-gnu", "gcc", ["g++"], modern)
            add(f"linux-{arch}-clang", f"{arch}-linux-gnu", "clang", ["clang++"], modern)
    return found, missing


def run_case(gen, out, check, tool, std, seed, count, broken=None):
    """With `broken`, one fact is wrong on purpose and the row passes only if the program ran and found it."""
    stem = out / f"{check}-{tool.name}-{std}-{seed}{'-' + broken if broken else ''}"
    src, exe = f"{stem}.cpp", f"{stem}.exe"
    row = {"row": f"{check} {tool.name} C++{std}{' without ' + broken if broken else ''}", "check": check, "toolchain": tool.name, "std": std}
    sabotage = ["--sabotage", broken] if broken else []
    code, text = output_of([str(gen), check, "--target", tool.target, "--compiler", tool.compiler, "--version",
                            tool.version, "--std", str(std), "--seed", str(seed), "--count", str(count), "--out", src, *sabotage])
    if code != 0:
        return {**row, "result": "failed", "detail": text.strip()}
    row.update(json.loads(text))
    if row["cases"] == 0:
        return {**row, "result": "failed", "detail": "the program checks nothing"}
    env = tool.env and {**tool.env, "PATH": tool.env.get("PATH", tool.env.get("Path", "")) + os.pathsep + os.environ["PATH"]}
    code, text = output_of(tool.compile(src, exe, std), env=env, cwd=out)
    if code != 0:
        return {**row, "result": "failed", "detail": "does not compile: " + text.strip()[:600]}
    code, text = output_of(tool.run(exe))
    if broken:
        noticed = code == 1 and "MISMATCH" in text
        return {**row, "result": "passed" if noticed else "failed", "detail": text.strip().split("\n")[0]}
    return {**row, "result": "passed" if code == 0 else "failed", **({"detail": text.strip()[:600]} if code else {})}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="append", choices=CHECKS)
    parser.add_argument("--only", default="", help="toolchains whose name contains this")
    parser.add_argument("--std", type=int, action="append")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=200)
    parser.add_argument("--gen", default=None, help="linkrule-gen; found in build*/ by default")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()

    found, missing = discover()
    found = [t for t in found if args.only in t.name]
    for tool in found if args.list else []:
        print(f"{tool.name}: {tool.target}")
    print("not on this machine: " + (", ".join(missing) or "none"), file=sys.stderr)
    if args.list:
        return 0
    gens = [args.gen] if args.gen else sorted(ROOT.glob("build*/**/linkrule-gen*"), key=os.path.getmtime)
    gens = [g for g in gens if pathlib.Path(g).suffix in ("", ".exe") and pathlib.Path(g).is_file()]
    if not gens or not found:
        print("no linkrule-gen built" if not gens else "no toolchain matches", file=sys.stderr)
        return 2
    out = ROOT / "out"
    out.mkdir(exist_ok=True)
    jobs = [(c, t, s, None) for c in args.check or CHECKS for t in found for s in t.stds if not args.std or s in args.std]
    if args.self_test:
        jobs = [(c, t, s, fact) for c, t, s, _ in jobs if s == 17 for fact in CHECKS[c]]
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max(2, (os.cpu_count() or 4) // 2)) as pool:
        cases = [pool.submit(run_case, gens[-1], out, c, t, s, args.seed, args.count, b) for c, t, s, b in jobs]
        for case in concurrent.futures.as_completed(cases):
            row = case.result()
            failed += row["result"] != "passed"
            print(json.dumps(row), flush=True)
    print(f"{len(jobs) - failed} of {len(jobs)} passed", file=sys.stderr)
    return 1 if failed or not jobs else 0


if __name__ == "__main__":
    sys.exit(main())
