#!/bin/sh
# Builds linkrule-bind and the two clients in a WSL distribution that has g++, cmake, make and python3, and nothing of LLVM:
#     wsl -d Ubuntu-22.04 -- sh headers/build_in_wsl.sh LLVM BUILD
# LLVM: the folder with what is needed of LLVM's own archive for Linux, whose SHA-256 is in docs/verification.md. It holds bitcode and was built with LLVM's own C++
# library, so its clang, lld and libc++ build this, too. BUILD: where to, on a disk of Linux.
set -e
llvm=$1 build=$2 here=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$build/bin"
ln -sf "$llvm/bin/clang-20" "$build/bin/clang++"
ln -sf "$llvm/bin/clang-20" "$build/bin/clang"
ln -sf "$llvm/bin/lld" "$build/bin/ld.lld"
ln -sf "$llvm/bin/llvm-ar" "$build/bin/llvm-ar"
ln -sf "$llvm/bin/llvm-ar" "$build/bin/llvm-ranlib"
# Its CMake files want every file of the archive to be there, needed or not.
cat "$llvm"/lib/cmake/llvm/LLVMExports*.cmake "$llvm"/lib/cmake/clang/ClangTargets*.cmake | grep -o '{_IMPORT_PREFIX}/[^"; )]*' | sed 's/^{_IMPORT_PREFIX}//' | sort -u | while read -r file; do
    [ -e "$llvm$file" ] || { mkdir -p "$(dirname "$llvm$file")"; : > "$llvm$file"; }
done
cmake -S "$here" -B "$build" -DCMAKE_BUILD_TYPE=Release -DLINKRULE_HEADERS=ON -DCMAKE_PREFIX_PATH="$llvm" -DLINKRULE_CLANG_HEADERS="$llvm/lib/clang/20" -DLINKRULE_CLANG="$build/bin/clang" \
    -DCMAKE_C_COMPILER="$build/bin/clang" -DCMAKE_CXX_COMPILER="$build/bin/clang++" -DCMAKE_AR="$build/bin/llvm-ar" -DCMAKE_RANLIB="$build/bin/llvm-ranlib" \
    -DCMAKE_CXX_FLAGS="-stdlib=libc++ --no-default-config" -DCMAKE_CXX_STANDARD_LIBRARIES="$llvm/lib/x86_64-unknown-linux-gnu/libc++abi.a" -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++ -static-libstdc++ --ld-path=$build/bin/ld.lld -Wl,--thinlto-jobs=2"
cmake --build "$build" -j 2 --target linkrule-bind linkrule-bind-check linkrule-client linkrule-vm linkrule-open-model
# real.py runs from a copy beside it, as building over /mnt/c is slow, and has hung: PATH=BUILD/bin:$PATH python3 BUILD/rows/headers/real.py --only re2
mkdir -p "$build/rows/out/downloads"
ln -sfn .. "$build/rows/build"
cp -r "$here/headers" "$here/verify" "$build/rows/"
