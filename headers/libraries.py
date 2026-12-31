"""The one list of libraries, for headers/check.py (are the headers understood?) and headers/real.py (does it link and run?)."""
import collections

# place: whose build of it: "gnu" what Ubuntu installs, "microsoft" what vcpkg has built with cl. std: the C++ standard, or "c".
# folder: what has to be searched for its headers, below the place's own. headers: a name with * stands for all such files, without those
# in `without`. code: what templates are to be made. own: parts of the paths of its files. libs: what it was built to, below the
# place's folder for that; none: it is only read. needs: other libraries that it was built with.
Library = collections.namedtuple("Library", "name place std headers folder code more own libs without defines needs", defaults=("", "", (), (), (), (), (), ()))

LIBRARIES = [
    Library("fmt", "gnu", 17, ["fmt/format.h", "fmt/chrono.h", "fmt/ostream.h", "fmt/ranges.h"], code="template class fmt::basic_memory_buffer<char, 100>;"),
    Library("sdl", "gnu", 17, ["SDL.h"], "SDL2", more=["x86_64-linux-gnu"]),
    Library("sdl", "gnu", "c", ["SDL.h"], "SDL2", more=["x86_64-linux-gnu"]),
    Library("spdlog", "gnu", 17, ["spdlog/spdlog.h", "spdlog/sinks/basic_file_sink.h"]),
    Library("bullet", "gnu", 14, ["btBulletDynamicsCommon.h"], "bullet"),
    Library("eigen", "gnu", 14, ["Eigen/Dense"], "eigen3", "typedef Eigen::Matrix4f M0; typedef Eigen::MatrixXd M1; typedef Eigen::Quaternionf M2;"),
    Library("opencv", "gnu", 14, ["opencv2/core.hpp", "opencv2/imgproc.hpp"], "opencv4"),
    Library("gtest", "gnu", 14, ["gtest/gtest.h"]),
    Library("sfml", "microsoft", 17, ["SFML/Audio.hpp", "SFML/Graphics.hpp", "SFML/Network.hpp", "SFML/System.hpp", "SFML/Window.hpp"], own=["/SFML/"], libs=["sfml-*.lib"]),
    Library("clang", "microsoft", 17, ["clang/AST/ASTContext.h", "clang/AST/DeclCXX.h", "clang/AST/ExprCXX.h", "clang/Sema/Sema.h", "clang/Frontend/CompilerInstance.h"],
            own=["/include/clang/", "/include/llvm/"], libs=["clang*.lib", "LLVM*.lib"], needs=["zlib.lib", "zstd.lib"]),
    Library("flac++", "microsoft", 17, ["FLAC++/all.h"], own=["/FLAC++/"], libs=["FLAC++.lib"]),
    Library("flac", "microsoft", "c", ["FLAC/all.h"], own=["/FLAC/"], libs=["FLAC.lib"]),
    Library("freetype", "microsoft", "c", ["ft2build.h", "freetype/freetype.h", "freetype/ft*.h"], own=["/freetype/"], libs=["freetype.lib"],
            without=["freetype/ftchapters.h", "freetype/ftmac.h", "freetype/fterrdef.h"]),
    Library("zlib", "microsoft", "c", ["zlib.h"], own=["/zlib.h"], libs=["zlib.lib"]),
    Library("zstd", "microsoft", "c", ["zstd.h", "zdict.h", "zstd_errors.h"], own=["/zstd.h", "/zdict.h", "/zstd_errors.h"], libs=["zstd.lib"]),
    Library("brotli", "microsoft", "c", ["brotli/encode.h", "brotli/decode.h"], own=["/brotli/"], libs=["brotli*.lib"]),
    Library("libpng", "microsoft", "c", ["png.h"], own=["/png.h"], libs=["libpng16.lib"]),
    Library("bzip2", "microsoft", "c", ["bzlib.h"], own=["/bzlib.h"], libs=["bz2.lib"]),
    Library("vorbis", "microsoft", "c", ["vorbis/codec.h", "vorbis/vorbisenc.h", "vorbis/vorbisfile.h", "ogg/ogg.h"], own=["/vorbis/", "/ogg/"], libs=["vorbis*.lib", "ogg.lib"]),
]


def headers_of(library, folder):
    """The names for #include, without those that are not here."""
    found = []
    for name in library.headers:
        several = sorted(p.relative_to(folder).as_posix() for p in folder.glob(name)) if "*" in name else [name] * (folder / name).exists()
        found += [h for h in several if h not in library.without and h not in found]
    return found
