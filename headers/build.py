"""Builds a library of SOURCES in headers/libraries.py from its own archive, for headers/real.py. Everything stays in out/."""
import hashlib
import os
import pathlib
import shutil
import subprocess
import tarfile
import urllib.request

from libraries import SOURCES


def archive_of(name, out):
    """The archive, with the content that is pinned, or an error: then nothing of it is looked at."""
    source = SOURCES[name]
    file = out / "downloads" / f"{name}-{source.version}.tar.gz"
    if not file.exists():
        file.parent.mkdir(parents=True, exist_ok=True)
        part = file.with_suffix(".part")
        with urllib.request.urlopen(source.url, timeout=120) as answer, open(part, "wb") as to:
            shutil.copyfileobj(answer, to)
        part.replace(file)
    found = hashlib.sha256(file.read_bytes()).hexdigest()
    if found != source.sha256:
        raise RuntimeError(f"{file} has SHA-256 {found}, and {source.sha256} is expected: nothing was unpacked")
    return file


def built(name, compiler, cmake, env, out):
    """The folder with its include, lib and bin. `compiler`: a name for the folder. `cmake`: more words for it, which name the compiler."""
    source = SOURCES[name]
    others = [built(other, compiler, cmake, env, out) for other in source.after]
    prefix = out / "built" / f"{name}-{source.version}-{compiler}"
    if (prefix / "done").exists():
        return prefix
    archive = archive_of(name, out)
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
    log = work / "log.txt"
    with open(log, "wb") as to:
        for command in (["cmake", "-S", str(folder), "-B", str(work / "build"), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_INSTALL_PREFIX={prefix.as_posix()}",
                         "-DCMAKE_POLICY_VERSION_MINIMUM=3.5", "-DCMAKE_CXX_STANDARD=17", "-DBUILD_SHARED_LIBS=OFF", f"-DCMAKE_PREFIX_PATH={';'.join(o.as_posix() for o in others)}",
                         *cmake, *source.options],
                        ["cmake", "--build", str(work / "build"), "-j", "2"], ["cmake", "--install", str(work / "build")]):
            if subprocess.run(command, env=env or os.environ, stdout=to, stderr=subprocess.STDOUT, timeout=1700).returncode:
                raise RuntimeError(f"{name} was not built: {log.read_text(encoding='utf-8', errors='replace')[-900:]}")
    (prefix / "done").write_text(source.sha256, encoding="utf-8")
    shutil.rmtree(work, ignore_errors=True)
    return prefix
