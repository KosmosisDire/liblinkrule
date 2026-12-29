cmake_minimum_required(VERSION 3.15)
project(linkrule LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(top_level ON)
else()
  set(top_level OFF)
endif()
option(LINKRULE_BUILD_VERIFY "Build the generator that checks the rules against real compilers" ${top_level})

<<<<<<< HEAD
add_library(linkrule src/model.cpp src/target.cpp src/layout.cpp src/call.cpp src/names.cpp)
=======
add_library(linkrule src/model.cpp src/target.cpp src/layout.cpp src/traits.cpp src/call.cpp src/names.cpp)
>>>>>>> origin/main
add_library(linkrule::linkrule ALIAS linkrule)
target_include_directories(linkrule PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_compile_features(linkrule PUBLIC cxx_std_11)

function(linkrule_strict target)
  # C++11 is a promise to users of the library: compile as exactly that, where the compiler still can.
  set_target_properties(${target} PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED OFF CXX_EXTENSIONS OFF)
  if(top_level)
    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC" OR MSVC)
      target_compile_options(${target} PRIVATE /W4 /WX)
    else()
      target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    endif()
  endif()
endfunction()
linkrule_strict(linkrule)

if(LINKRULE_BUILD_VERIFY)
<<<<<<< HEAD
  add_executable(linkrule-gen verify/main.cpp verify/emit.cpp verify/scalars.cpp)
=======
  add_executable(linkrule-gen verify/main.cpp verify/emit.cpp verify/generate.cpp verify/scalars.cpp verify/records.cpp)
>>>>>>> origin/main
  target_link_libraries(linkrule-gen PRIVATE linkrule)
  target_include_directories(linkrule-gen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  linkrule_strict(linkrule-gen)
endif()
