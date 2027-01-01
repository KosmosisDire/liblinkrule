"""Builds a library of SOURCES in headers/libraries.py from its own archive, or unpacks one of PREBUILT, for headers/real.py. Everything stays in out/."""
import hashlib
import io
import os
import pathlib
import shutil
import subprocess
import tarfile
import urllib.request

from libraries import LISTS, PREBUILT, SOURCES


class InWsl:
    """A folder of ours in a WSL distribution's own file system, with the files of `out` under the same names: building over /mnt/c is slow,
    and has hung. Files go there and back as tar streams. close() removes it."""
    def __init__(self, wsl, out):
        self.prefix, self.out = wsl.prefix, out.resolve()
        self.home = self.said(["sh", "-c", 'mktemp -d "$HOME/linkrule-XXXXXX"'])
        self.there = set()

    def said(self, command, given=None, timeout=600):
        done = subprocess.run([*self.prefix, *command], input=given, stdin=None if given is not None else subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout)
        if done.returncode:
            raise RuntimeError(f"{command[0]} in WSL: {done.stderr.decode('utf-8', 'replace')[-600:]}")
        return done.stdout.decode("utf-8", "replace").strip()

    def path(self, file):
        return f"{self.home}/{pathlib.Path(file).resolve().relative_to(self.out).as_posix()}"

    def push(self, files):
        """Files or folders of `out`."""
        text = io.BytesIO()
        with tarfile.open(fileobj=text, mode="w") as tar:
            for file in files:
                tar.add(file, pathlib.Path(file).resolve().relative_to(self.out).as_posix())
        self.said(["tar", "-x", "-C", self.home], text.getvalue())

    def push_once(self, folder):
        if folder not in self.there:
            self.push([folder])
            self.there.add(folder)

    def pull(self, folder):
        done = subprocess.run([*self.prefix, "tar", "-ch", "-C", self.path(folder), "."], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, timeout=600)
        if done.returncode:
            raise RuntimeError(f"{folder} does not come back from WSL")
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        with tarfile.open(fileobj=io.BytesIO(done.stdout)) as tar:
            tar.extractall(folder, filter="data") if hasattr(tarfile, "data_filter") else tar.extractall(folder)
        self.there.add(folder)

    def close(self):
        if self.home.rpartition("/")[2].startswith("linkrule-"):
            self.said(["rm", "-rf", self.home])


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
    """The folder with the include, lib and bin that its makers built for this triple, or None if they did not. Another library is a row in PREBUILT
    (a URL and SHA-256 per triple, compared with what the makers publish) and one in LIBRARIES with the place "prebuilt". The archive is anything that
    `cmake -E tar` reads (7z, zip, tar.*), and include, lib and bin have to be at its top. The defines of its build go into `defines`."""
    library = PREBUILT[name]
    if triple not in library.archives:
        return None
    url, sha256 = library.archives[triple]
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


def built(name, compiler, cmake, env, out, place=None):
    """The folder with its include, lib and bin. `compiler`: a name for the folder. `cmake`: more words for it, which name the compiler.
    `place`: an InWsl that builds it."""
    source = SOURCES[name]
    others = [built(other, compiler, cmake, env, out, place) for other in source.after]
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
    if place:
        place.push([folder])
        for o in others:
            place.push_once(o)
    log = work / "log.txt"
    path = place.path if place else pathlib.Path.as_posix
    start = place.prefix if place else []
    made = path(work / "build")
    with open(log, "wb") as to:
        for command in (["cmake", "-S", path(folder / source.folder), "-B", made, "-G", "Unix Makefiles" if place else "Ninja", "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_INSTALL_PREFIX={path(prefix)}",
                         "-DCMAKE_POLICY_VERSION_MINIMUM=3.5", "-DCMAKE_CXX_STANDARD=17", "-DBUILD_SHARED_LIBS=OFF", f"-DCMAKE_PREFIX_PATH={';'.join(path(o) for o in others)}",
                         *source.options, *cmake],
                        ["cmake", "--build", made, "-j", "1" if place else "2"], ["cmake", "--install", made], ):
            if subprocess.run([*start, *command], env=env or os.environ, stdout=to, stderr=subprocess.STDOUT, timeout=1700).returncode:
                raise RuntimeError(f"{name} was not built: {log.read_text(encoding='utf-8', errors='replace')[-900:]}")
    if place:
        place.pull(prefix)
    (prefix / "done").write_text(how, encoding="utf-8")
    shutil.rmtree(work, ignore_errors=True)
    return prefix
