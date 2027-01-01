# Finds the libraries of Clang, for the build of the headers module and again for whoever links the installed one: a static library does not
# have them in it. linkrule_no_clang says why there are none, or is empty. Not a function: what find_package() sets is wanted outside.
# linkrule_clang_major: only this version, and linkrule_clang_hint: where it was.
set(linkrule_no_clang "")
if(NOT CMAKE_C_COMPILER_LOADED)
  enable_language(C) # what LLVM looks for in its own find modules is written in C
endif()
find_package(Clang CONFIG QUIET HINTS "${linkrule_clang_hint}")
if(NOT Clang_FOUND)
  set(linkrule_no_clang "the libraries of Clang ${linkrule_clang_major} were not found: add their folder to CMAKE_PREFIX_PATH")
elseif(linkrule_clang_major AND NOT LLVM_VERSION_MAJOR EQUAL linkrule_clang_major)
  set(linkrule_no_clang "it was built with the libraries of Clang ${linkrule_clang_major}, and ${Clang_DIR} has ${LLVM_VERSION}")
elseif(NOT LLVM_VERSION_MAJOR MATCHES "^(18|20)$")
  set(linkrule_no_clang "it is written for the libraries of Clang 18 and 20, and ${Clang_DIR} has ${LLVM_VERSION}")
elseif(TARGET LLVMDebugInfoPDB)
  # LLVM's own archives for Windows name a library of Visual Studio by where it was on the computer that built them.
  get_target_property(linkrule_wanted LLVMDebugInfoPDB INTERFACE_LINK_LIBRARIES)
  string(REGEX MATCH "[^;<>]*/diaguids\\.lib" linkrule_dia "${linkrule_wanted}")
  if(linkrule_dia AND NOT EXISTS "${linkrule_dia}")
    find_library(LINKRULE_DIAGUIDS diaguids PATHS "$ENV{VSINSTALLDIR}/DIA SDK/lib/amd64" NO_DEFAULT_PATH)
    if(LINKRULE_DIAGUIDS)
      string(REPLACE "${linkrule_dia}" "${LINKRULE_DIAGUIDS}" linkrule_wanted "${linkrule_wanted}")
      set_target_properties(LLVMDebugInfoPDB PROPERTIES INTERFACE_LINK_LIBRARIES "${linkrule_wanted}")
    else()
      set(linkrule_no_clang "LLVM needs diaguids.lib of Visual Studio: configure in its developer prompt, or set LINKRULE_DIAGUIDS to the file")
    endif()
  endif()
endif()
