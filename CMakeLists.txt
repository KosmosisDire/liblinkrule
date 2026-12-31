cmake_minimum_required(VERSION 3.15)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(top_level ON)
  # Without optimization, linkrule-gen takes longer than the compilers it checks. Before project(), which picks Debug on Windows.
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug, Release, RelWithDebInfo or MinSizeRel")
else()
  set(top_level OFF)
endif()
project(linkrule LANGUAGES CXX)

option(LINKRULE_BUILD_VERIFY "Build the generator that checks the rules against real compilers" ${top_level})

add_library(linkrule
            src/model.cpp src/target.cpp src/evidence.cpp src/layout.cpp src/layout_itanium.cpp src/layout_microsoft.cpp src/traits.cpp
            src/overriders.cpp src/vtables.cpp src/vtables_itanium.cpp src/vtables_microsoft.cpp
            src/member_pointers.cpp src/type_info.cpp src/lifetime.cpp
            src/call.cpp src/llvm_view.cpp src/names.cpp src/names_itanium.cpp src/names_microsoft.cpp src/special_names.cpp)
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

if(LINKRULE_BUILD_VERIFY)
  add_executable(linkrule-gen verify/main.cpp verify/emit.cpp verify/generate.cpp verify/stubs.cpp verify/scalars.cpp
                 verify/records.cpp verify/calls.cpp verify/llvm.cpp verify/names.cpp verify/special.cpp
                 verify/typeinfo.cpp verify/vtables.cpp verify/lifetime.cpp verify/member_pointers.cpp verify/evidence.cpp)
  target_link_libraries(linkrule-gen PRIVATE linkrule)
  target_include_directories(linkrule-gen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  linkrule_strict(linkrule-gen)

  # How long the questions take, with and without a Session: a table, no check.
  add_executable(linkrule-repeat verify/repeat.cpp)
  target_link_libraries(linkrule-repeat PRIVATE linkrule)
  linkrule_strict(linkrule-repeat)
endif()
