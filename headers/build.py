"""Builds a library of SOURCES in headers/libraries.py from its own archive, or unpacks one of PREBUILT, for headers/real.py. Everything stays in out/."""
import hashlib
import os
import pathlib
import shutil
import subprocess
import tarfile
import urllib.request

from libraries import LISTS, PREBUILT, SOURCES


def archive_of(file, url, sha256):
    """The file, with the content that is pinned, or an error: then nothing of it is looked at."""
    if not file.exists():
        file.parent.mkdir(parents=True, exist_ok=True)
        part = file.with_suffix(".part")
        with urllib.request.urlopen(url, timeout=120) as answer, open(part, "wb") as to:
            shutil.copyfileobj(answer, to)
        part.replace(file)
    found = hashlib.sha256(file.read_bytes()).hexdigest()
    if found != sha256:
        raise RuntimeError(f"{file} has SHA-256 {found}, and {sha256} is expected: nothing was unpacked")
    return file


def unpacked(name, triple, out):
    """The folder with what its makers built for this triple, or None if they did not. Another library is a row in PREBUILT (an Archive per triple, its
    SHA-256 compared with what the makers publish) and one in LIBRARIES with the place "prebuilt". The archive is anything that `cmake -E tar` reads (7z, zip,
    tar.*). The defines of its build go into `defines`."""
    library = PREBUILT[name]
    if triple not in library.archives:
        return None
    url, sha256 = library.archives[triple][:2]
    prefix = out / "built" / f"{name}-{library.version}-{triple}"
    if not (prefix / "done").exists() or (prefix / "done").read_text(encoding="utf-8") != sha256:
        file = archive_of(out / "downloads" / f"{name}-{library.version}-{triple}{pathlib.PurePosixPath(url).suffix}", url, sha256)
        shutil.rmtree(prefix, ignore_errors=True)
        prefix.mkdir(parents=True)
        listed = subprocess.run(["cmake", "-E", "tar", "tf", str(file.resolve())], capture_output=True, text=True, encoding="utf-8", check=True, timeout=600).stdout.splitlines()
        for inside in listed:  # nothing beside its folder
            to = (prefix / inside).resolve()
            if prefix.resolve() not in to.parents and to != prefix.resolve():
                raise RuntimeError(f"{file}: {inside} leads outside")
        subprocess.run(["cmake", "-E", "tar", "xf", str(file.resolve())], cwd=prefix, capture_output=True, check=True, timeout=1700)
        (prefix / "done").write_text(sha256, encoding="utf-8")
    return prefix


def built(name, compiler, cmake, env, out):
    """The folder with its include, lib and bin. `compiler`: a name for the folder. `cmake`: more words for it, which name the compiler."""
    source = SOURCES[name]
    others = [built(other, compiler, cmake, env, out) for other in source.after]
    prefix = out / "built" / f"{name}-{source.version}-{compiler}"
    how = repr((source, cmake, [(o / "done").read_text(encoding="utf-8") for o in others])) + LISTS.get(name, "")  # another way to build it is another library
    if (prefix / "done").exists() and (prefix / "done").read_text(encoding="utf-8") == how:
        return prefix
    archive = archive_of(out / "downloads" / f"{name}-{source.version}.tar.gz", source.url, source.sha256)
    work = out / "work" / f"{name}-{compiler}"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    with tarfile.open(archive) as tar:
        for member in tar.getmembers():  # nothing beside its folder
            to = (work / member.name).resolve()
            if work.resolve() not in to.parents and to != work.resolve():
                raise RuntimeError(f"{archive}: {member.name} leads outside")
        tar.extractall(work, members=[m for m in tar.getmembers() if m.isfile() or m.isdir()])
    folder = next(p for p in work.iterdir() if p.is_dir())
    if name in LISTS:
        (folder / "CMakeLists.txt").write_text(LISTS[name], encoding="utf-8", newline="\n")
    log = work / "log.txt"
    made = (work / "build").as_posix()
    with open(log, "wb") as to:
        for command in (["cmake", "-S", (folder / source.folder).as_posix(), "-B", made, "-G", "Ninja" if os.name == "nt" or shutil.which("ninja") else "Unix Makefiles", "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_INSTALL_PREFIX={prefix.as_posix()}",
                         "-DCMAKE_POLICY_VERSION_MINIMUM=3.5", "-DCMAKE_CXX_STANDARD=17", "-DBUILD_SHARED_LIBS=OFF", f"-DCMAKE_PREFIX_PATH={';'.join(o.as_posix() for o in others)}",
                         *source.options, *cmake],
                        ["cmake", "--build", made, "-j", "2"], ["cmake", "--install", made], ):
            if subprocess.run(command, env=env or os.environ, stdout=to, stderr=subprocess.STDOUT, timeout=1700).returncode:
                raise RuntimeError(f"{name} was not built: {log.read_text(encoding='utf-8', errors='replace')[-900:]}")
    (prefix / "done").write_text(how, encoding="utf-8")
    shutil.rmtree(work, ignore_errors=True)
    return prefix
