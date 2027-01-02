# The target linkrule-readme: the programs in README.md, built from the very text that stands there, have to print what it says.
# Every block that begins with the name of a file is that file. CMakeLists.txt includes this; as a script it compares:
#   cmake -DPROGRAM=... [-DARGUMENT=...] -DEXPECTED=FILE -P verify/readme.cmake
if(CMAKE_SCRIPT_MODE_FILE)
  execute_process(COMMAND ${PROGRAM} ${ARGUMENT} OUTPUT_VARIABLE printed RESULT_VARIABLE code)
  file(READ ${EXPECTED} expected)
  string(REPLACE "\r" "" printed "${printed}")
  if(NOT code STREQUAL "0" OR NOT printed STREQUAL expected)
    message(FATAL_ERROR "${PROGRAM} ended with ${code} and printed\n${printed}\nREADME.md says\n${expected}")
  endif()
  message(STATUS "README.md: ${PROGRAM} prints what it says")
  return()
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS README.md)
file(READ README.md readme_text)
string(REPLACE "\r" "" readme_text "${readme_text}")

# What stands between `begin` and the end of the block, into a file that only changes if the text does.
function(linkrule_from_readme begin with_begin file)
  string(FIND "${readme_text}" "${begin}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "README.md has no block with ${begin}")
  endif()
  if(NOT with_begin)
    string(LENGTH "${begin}" length)
    math(EXPR at "${at} + ${length}")
  endif()
  string(SUBSTRING "${readme_text}" ${at} -1 text)
  string(FIND "${text}" "\n```" end)
  math(EXPR end "${end} + 1")
  string(SUBSTRING "${text}" 0 ${end} text)
  file(WRITE ${file}.new "${text}")
  configure_file(${file}.new ${file} COPYONLY)
endfunction()

set(readme ${CMAKE_CURRENT_BINARY_DIR}/readme)
linkrule_from_readme("// ask.cpp\n" ON ${readme}/ask.cpp)
linkrule_from_readme("$ ask\n" OFF ${readme}/ask.txt)
add_executable(linkrule-readme-ask EXCLUDE_FROM_ALL ${readme}/ask.cpp)
target_link_libraries(linkrule-readme-ask PRIVATE linkrule)
linkrule_strict(linkrule-readme-ask)
set(compare -P ${CMAKE_CURRENT_LIST_FILE})
add_custom_target(linkrule-readme COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:linkrule-readme-ask> -DEXPECTED=${readme}/ask.txt ${compare})
add_dependencies(linkrule-readme linkrule-readme-ask)

if(LINKRULE_HEADERS)
  linkrule_from_readme("// ask_shop.c\n" ON ${readme}/ask_shop.c)
  linkrule_from_readme("$ ask_shop \$PWD/shop.hpp\n" OFF ${readme}/ask_shop.txt)
  add_executable(linkrule-readme-c EXCLUDE_FROM_ALL ${readme}/ask_shop.c)
  target_link_libraries(linkrule-readme-c PRIVATE linkrule-c)
  set_target_properties(linkrule-readme-c PROPERTIES C_STANDARD 11)
  add_custom_target(linkrule-readme-ask-shop COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:linkrule-readme-c> -DARGUMENT=${readme}/shop/shop.hpp
                    -DEXPECTED=${readme}/ask_shop.txt ${compare} VERBATIM)
  add_dependencies(linkrule-readme linkrule-readme-ask-shop)

  # A project of its own, as for somebody who copies it, with the compiler of this build and the library that it installs.
  foreach(name shop.hpp shop.cpp call_shop.cpp)
    linkrule_from_readme("// ${name}\n" ON ${readme}/shop/${name})
  endforeach()
  linkrule_from_readme("# CMakeLists.txt\n" ON ${readme}/shop/CMakeLists.txt)
  linkrule_from_readme("$ build/shop\n" OFF ${readme}/shop.txt)

  string(TOLOWER "${CMAKE_CXX_COMPILER_ID}" compiler)
  string(REPLACE "gnu" "gcc" compiler "${compiler}")
  string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" processor)
  string(REGEX REPLACE "^(amd64|x64)$" "x86_64" processor "${processor}")
  string(REPLACE "arm64" "aarch64" processor "${processor}")
  if(APPLE)
    set(system macos)
  elseif(MINGW)
    set(system windows-gnu)
  elseif(WIN32)
    set(system windows-msvc)
  else()
    set(system linux-gnu)
  endif()
  find_program(LINKRULE_CLANG clang REQUIRED HINTS ${LLVM_TOOLS_BINARY_DIR})
  get_filename_component(clang_folder ${LINKRULE_CLANG} DIRECTORY)
  if(WIN32)
    set(path "$ENV{PATH}")
    string(REPLACE ";" "\\;" path "${clang_folder};${path}")
  else()
    set(path "${clang_folder}:$ENV{PATH}")
  endif()
  # A cache file, since lists do not survive a command line.
  # Nothing says where LLVM is: the installed package has to find what linkrule::headers needs of it.
  file(WRITE ${readme}/shop.cmake "set(BUILT_BY [[${processor}-${system};${compiler};${CMAKE_CXX_COMPILER_VERSION}]] CACHE STRING \"\")
set(CMAKE_PREFIX_PATH [[${readme}/installed]] CACHE STRING \"\")
set(CMAKE_CXX_COMPILER [[${CMAKE_CXX_COMPILER}]] CACHE FILEPATH \"\")
set(CMAKE_BUILD_TYPE [[${CMAKE_BUILD_TYPE}]] CACHE STRING \"\")\n")
  if(CMAKE_MSVC_RUNTIME_LIBRARY)
    file(APPEND ${readme}/shop.cmake "set(CMAKE_MSVC_RUNTIME_LIBRARY [[${CMAKE_MSVC_RUNTIME_LIBRARY}]] CACHE STRING \"\")\n")
  endif()
  add_custom_target(linkrule-readme-shop
                    COMMAND ${CMAKE_COMMAND} --install ${CMAKE_CURRENT_BINARY_DIR} --config $<CONFIG> --prefix ${readme}/installed
                    COMMAND ${CMAKE_COMMAND} -G ${CMAKE_GENERATOR} -C ${readme}/shop.cmake -S ${readme}/shop -B ${readme}/shop/build
                    COMMAND ${CMAKE_COMMAND} -E env "PATH=${path}" ${CMAKE_COMMAND} --build ${readme}/shop/build
                    COMMAND ${CMAKE_COMMAND} -DPROGRAM=${readme}/shop/build/shop${CMAKE_EXECUTABLE_SUFFIX} -DEXPECTED=${readme}/shop.txt ${compare}
                    USES_TERMINAL VERBATIM)
  add_dependencies(linkrule-readme-shop linkrule linkrule-c linkrule-headers linkrule-bind) # what is installed
  add_dependencies(linkrule-readme linkrule-readme-shop)
endif()
