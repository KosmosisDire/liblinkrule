cmake_minimum_required(VERSION 3.15)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(top_level ON)
  # Without optimization, linkrule-gen takes longer than the compilers it checks. Before project(), which picks Debug on Windows.
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug, Release, RelWithDebInfo or MinSizeRel")
else()
  set(top_level OFF)
endif()
project(linkrule VERSION 0.1 LANGUAGES CXX)

option(LINKRULE_BUILD_VERIFY "Build the generator that checks the rules against real compilers" ${top_level})
option(LINKRULE_INSTALL "Let `cmake --install` install it, for find_package(linkrule)" ${top_level})
option(LINKRULE_HEADERS "Build linkrule-headers, which reads C and C++ headers with Clang's libraries" OFF)

add_library(linkrule
            src/model.cpp src/target.cpp src/evidence.cpp src/layout.cpp src/layout_itanium.cpp src/layout_microsoft.cpp src/traits.cpp
            src/overriders.cpp src/vtables.cpp src/vtables_itanium.cpp src/vtables_microsoft.cpp
            src/member_pointers.cpp src/type_info.cpp src/lifetime.cpp src/derived.cpp
            src/call.cpp src/llvm_view.cpp src/names.cpp src/names_itanium.cpp src/names_microsoft.cpp src/special_names.cpp
            src/spelling.cpp src/wrappers.cpp src/saved_model.cpp)
add_library(linkrule::linkrule ALIAS linkrule)
target_include_directories(linkrule PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_include_directories(linkrule PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(linkrule PUBLIC cxx_std_11)

function(linkrule_strict target)
  # C++11 is a promise to users of the library: compile as exactly that, where the compiler still can.
  set_target_properties(${target} PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED OFF CXX_EXTENSIONS OFF)
  if(top_level)
    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC" OR MSVC)
      target_compile_options(${target} PRIVATE /W4 /WX)
    else()
      # Not an error with GCC: what it warns about changes with optimization and is sometimes wrong (GCC 15, -Wnonnull).
      target_compile_options(${target} PRIVATE -Wall -Wextra $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Werror>)
    endif()
  endif()
endfunction()
linkrule_strict(linkrule)

# The C interface, for hosts in other languages: with the headers module in it, if that is built.
set(LINKRULE_C_LIBRARY STATIC CACHE STRING "What linkrule-c is: STATIC, or SHARED for a host that loads it")
add_library(linkrule-c ${LINKRULE_C_LIBRARY} src/c_api.cpp headers/c_api.cpp)
add_library(linkrule::c ALIAS linkrule-c)
target_include_directories(linkrule-c PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(linkrule-c PRIVATE linkrule)
target_include_directories(linkrule-c PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
linkrule_strict(linkrule-c)
if(LINKRULE_C_LIBRARY STREQUAL "SHARED")
  target_compile_definitions(linkrule-c PRIVATE LINKRULE_BUILDS_SHARED INTERFACE LINKRULE_SHARED)
  # Nothing but lr_*: what is linked into it (the core, std, Clang) would meet the host's own. A DLL gives out only what says so.
  if(APPLE)
    target_link_options(linkrule-c PRIVATE "LINKER:-exported_symbol,_lr_*")
  elseif(NOT WIN32)
    target_link_options(linkrule-c PRIVATE "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/c_api.map")
    set_property(TARGET linkrule-c APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/c_api.map)
  endif()
  set_target_properties(linkrule PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

if(LINKRULE_BUILD_VERIFY)
  add_executable(linkrule-gen verify/main.cpp verify/emit.cpp verify/generate.cpp verify/stubs.cpp verify/scalars.cpp
                 verify/records.cpp verify/calls.cpp verify/llvm.cpp verify/names.cpp verify/special.cpp
                 verify/typeinfo.cpp verify/vtables.cpp verify/lifetime.cpp verify/member_pointers.cpp verify/evidence.cpp verify/wrappers.cpp)
  target_link_libraries(linkrule-gen PRIVATE linkrule)
  target_include_directories(linkrule-gen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  linkrule_strict(linkrule-gen)

  # A model that the headers module wrote, for who has only the core: headers/check.py.
  if(NOT WIN32)
    find_package(Threads REQUIRED) # for one with a small stack
  endif()
  add_executable(linkrule-open-model verify/open_model.cpp verify/answers.cpp)
  target_link_libraries(linkrule-open-model PRIVATE linkrule $<$<NOT:$<BOOL:${WIN32}>>:Threads::Threads>)
  target_include_directories(linkrule-open-model PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  linkrule_strict(linkrule-open-model)

  # How long the questions take, with and without a Session: a table, no check.
  add_executable(linkrule-repeat verify/repeat.cpp)
  target_link_libraries(linkrule-repeat PRIVATE linkrule)
  linkrule_strict(linkrule-repeat)

  # The C interface from C: mistakes of a host come back as a status. `cmake --build build --target linkrule-c-check` runs it.
  enable_language(C)
  add_executable(linkrule-c-test verify/c_api.c)
  target_link_libraries(linkrule-c-test PRIVATE linkrule-c)
  set_target_properties(linkrule-c-test PROPERTIES C_STANDARD 11 C_EXTENSIONS OFF)
  if(top_level)
    target_compile_options(linkrule-c-test PRIVATE $<IF:$<BOOL:${MSVC}>,/W4;/WX,-Wall;-Wextra;-pedantic;-Werror>)
    if(NOT MSVC)
      target_compile_options(linkrule-c PRIVATE -pedantic)
    endif()
  endif()
  add_custom_target(linkrule-c-check COMMAND linkrule-c-test)
endif()

if(LINKRULE_HEADERS)
  include(cmake/clang.cmake)
  if(linkrule_no_clang)
    message(FATAL_ERROR "The headers module cannot be built: ${linkrule_no_clang}")
  endif()
  set(LINKRULE_CLANG_HEADERS "" CACHE PATH "The folder of Clang's own headers, lib/clang/<version>, that belongs to its libraries")
  if(NOT LINKRULE_CLANG_HEADERS)
    find_path(found_clang_headers include/stddef.h NO_DEFAULT_PATH PATHS
              ${LLVM_LIBRARY_DIR}/clang/${LLVM_VERSION_MAJOR} ${LLVM_TOOLS_BINARY_DIR}/lib/clang/${LLVM_VERSION_MAJOR}
              ${LLVM_TOOLS_BINARY_DIR}/../lib/clang/${LLVM_VERSION_MAJOR})
    if(NOT found_clang_headers)
      message(FATAL_ERROR "Clang's own headers were not found: set LINKRULE_CLANG_HEADERS to the folder that has include/stddef.h")
    endif()
    set(LINKRULE_CLANG_HEADERS ${found_clang_headers})
  endif()
  if(NOT EXISTS "${LINKRULE_CLANG_HEADERS}/include/stddef.h")
    message(FATAL_ERROR "LINKRULE_CLANG_HEADERS is ${LINKRULE_CLANG_HEADERS}, which has no include/stddef.h")
  endif()

  # What needs Clang's libraries, which are C++17 and mostly built without run-time type information.
  function(linkrule_with_clang target)
    linkrule_strict(${target})
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    target_include_directories(${target} SYSTEM PRIVATE ${CLANG_INCLUDE_DIRS} ${LLVM_INCLUDE_DIRS})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(MSVC) # what cl says about the insides of Clang's templates, where /external does not reach
      target_compile_options(${target} PRIVATE /wd4702 /wd4244)
    endif()
    if(NOT LLVM_ENABLE_RTTI)
      target_compile_options(${target} PRIVATE $<IF:$<BOOL:${MSVC}>,/GR-,-fno-rtti>)
    endif()
  endfunction()

  add_library(linkrule-headers headers/parse.cpp headers/reader.cpp headers/saved.cpp headers/values.cpp)
  include(headers/reader_hash.cmake)
  linkrule_reader_hash(${CMAKE_CURRENT_SOURCE_DIR} reader_hash reader)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${reader}) # when one of them changes, the build makes the hash again
  set_source_files_properties(headers/saved.cpp PROPERTIES COMPILE_DEFINITIONS LINKRULE_READER="${reader_hash}")
  add_library(linkrule::headers ALIAS linkrule-headers)
  linkrule_with_clang(linkrule-headers)
  target_compile_definitions(linkrule-headers PRIVATE LINKRULE_CLANG_HEADERS="${LINKRULE_CLANG_HEADERS}")
  target_link_libraries(linkrule-headers PUBLIC linkrule PRIVATE clangFrontend clangSema clangAST clangBasic)
  target_compile_definitions(linkrule-c PRIVATE LINKRULE_HEADERS)
  target_link_libraries(linkrule-c PRIVATE linkrule-headers)
  if(LINKRULE_C_LIBRARY STREQUAL "SHARED")
    set_target_properties(linkrule-headers PROPERTIES POSITION_INDEPENDENT_CODE ON)
  endif()

  # From headers, compiler and library to wrappers that link: docs/ahead-of-time.md.
  # Where Clang's libraries use LLVM as one shared library (Ubuntu), its archives beside it would be a second LLVM in the program.
  set(linkrule_llvm_object $<IF:$<BOOL:${LLVM_LINK_LLVM_DYLIB}>,LLVM,LLVMObject>)
  add_executable(linkrule-bind headers/bind.cpp headers/bind_compiler.cpp headers/bind_objects.cpp verify/answers.cpp)
  linkrule_with_clang(linkrule-bind)
  target_link_libraries(linkrule-bind PRIVATE linkrule-headers ${linkrule_llvm_object})

  if(LINKRULE_BUILD_VERIFY)
    add_executable(linkrule-headers-check headers/check.cpp headers/check_clang.cpp headers/check_compilers.cpp headers/check_saved.cpp headers/check_types.cpp verify/emit.cpp verify/answers.cpp)
    linkrule_with_clang(linkrule-headers-check)
    target_link_libraries(linkrule-headers-check PRIVATE linkrule-headers clangFrontend clangSema clangAST clangBasic)
    add_dependencies(linkrule-headers-check linkrule-open-model) # its models are for it
    add_executable(linkrule-bind-check headers/check_bind.cpp headers/bind_compiler.cpp headers/bind_objects.cpp)
    linkrule_with_clang(linkrule-bind-check)
    target_link_libraries(linkrule-bind-check PRIVATE linkrule-headers ${linkrule_llvm_object})
    add_executable(linkrule-client headers/client.cpp verify/llvm.cpp)
    linkrule_with_clang(linkrule-client)
    target_link_libraries(linkrule-client PRIVATE linkrule-c linkrule)
  endif()
endif()

if(LINKRULE_BUILD_VERIFY AND (NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" OR CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64"))
  # The steps of headers/scenarios done at once, as a runtime does them, from a model. It needs no Clang; only headers/real.py runs it. Its
  # assembly is that of the checks.
  add_executable(linkrule-by-plan-stubs headers/by_plan_stubs.cpp verify/stubs.cpp)
  target_link_libraries(linkrule-by-plan-stubs PRIVATE linkrule)
  target_include_directories(linkrule-by-plan-stubs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  linkrule_strict(linkrule-by-plan-stubs)
  set(by_plan ${CMAKE_CURRENT_BINARY_DIR}/by_plan)
  file(MAKE_DIRECTORY ${by_plan})
  add_custom_command(OUTPUT ${by_plan}/by_plan_stubs.inc ${by_plan}/by_plan_stubs.asm
                     COMMAND linkrule-by-plan-stubs ${by_plan}/by_plan_stubs.inc ${by_plan}/by_plan_stubs.asm DEPENDS linkrule-by-plan-stubs)
  add_executable(linkrule-vm headers/vm.cpp ${by_plan}/by_plan_stubs.inc)
  linkrule_strict(linkrule-vm)
  set_target_properties(linkrule-vm PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  target_include_directories(linkrule-vm PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${by_plan})
  target_link_libraries(linkrule-vm PRIVATE linkrule-c linkrule ${CMAKE_DL_LIBS})
  if(NOT LINKRULE_HEADERS)
    set_target_properties(linkrule-vm PROPERTIES EXCLUDE_FROM_ALL ON)
  endif()
  if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    enable_language(ASM_MASM)
    add_library(linkrule-by-plan-asm OBJECT ${by_plan}/by_plan_stubs.asm) # its own target: cl's options are not ml64's
    target_link_libraries(linkrule-vm PRIVATE linkrule-by-plan-asm)
  endif()
endif()

if(LINKRULE_INSTALL)
  include(cmake/install.cmake)
endif()

if(LINKRULE_BUILD_VERIFY)
  include(verify/readme.cmake)
  include(verify/install.cmake)
endif()
