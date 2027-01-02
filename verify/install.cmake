# The target linkrule-install-check: projects outside of this one (verify/project) use the library in each way that README.md shows, in C++11
# and in C11, static and shared. CMakeLists.txt includes this; the rest is done by this file as a script, in build/install.
if(NOT CMAKE_SCRIPT_MODE_FILE)
  set(install ${CMAKE_CURRENT_BINARY_DIR}/install)
  linkrule_from_readme("# installed\n" ON ${install}/find_package.cmake)
  linkrule_from_readme("# a folder of your project\n" ON ${install}/add_subdirectory.cmake)
  linkrule_from_readme("# downloaded by CMake\n" ON ${install}/FetchContent.cmake)
  file(WRITE ${install}/build.cmake "set(CMAKE_CXX_COMPILER [[${CMAKE_CXX_COMPILER}]] CACHE FILEPATH \"\")
set(CMAKE_C_COMPILER [[${CMAKE_C_COMPILER}]] CACHE FILEPATH \"\")\n")
  add_custom_target(linkrule-install-check
                    COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR} -DINSTALL=${install} -DASK=${readme} -DGENERATOR=${CMAKE_GENERATOR}
                            -P ${CMAKE_CURRENT_LIST_FILE}
                    USES_TERMINAL VERBATIM)
  return()
endif()

set(work ${INSTALL}/work)
file(REMOVE_RECURSE ${work})

# Stops if it does not end with 0, or with FAILS if it does, or does not say that.
function(run)
  cmake_parse_arguments(run "" "FAILS" "COMMAND" ${ARGN})
  execute_process(COMMAND ${run_COMMAND} RESULT_VARIABLE code OUTPUT_VARIABLE said ERROR_VARIABLE said)
  string(REGEX REPLACE "[ \n]+" " " one_line "${said}") # CMake breaks the lines of its messages
  string(FIND "${one_line}" "${run_FAILS}" at)
  if(run_FAILS AND (code STREQUAL "0" OR at EQUAL -1))
    message(FATAL_ERROR "${run_COMMAND}\nended with ${code}, and has to fail with: ${run_FAILS}\n${said}")
  elseif(NOT run_FAILS AND NOT code STREQUAL "0")
    message(FATAL_ERROR "${run_COMMAND}\nended with ${code}\n${said}")
  endif()
endfunction()
function(configure source build config)
  run(COMMAND ${CMAKE_COMMAND} -G ${GENERATOR} -C ${INSTALL}/build.cmake -S ${source} -B ${build} -DCMAKE_BUILD_TYPE=${config} ${ARGN})
endfunction()

# A project that gets the library in this way, built and run. `languages`: with ; between them.
function(host name way config languages)
  set(folder ${work}/${name}-${config})
  file(COPY ${SOURCE}/verify/project/CMakeLists.txt ${SOURCE}/verify/c_api.c ${ASK}/ask.cpp ${ASK}/ask.txt DESTINATION ${folder})
  configure_file(${INSTALL}/${way}.cmake ${folder}/way.cmake COPYONLY)
  file(WRITE ${folder}/languages.cmake "set(HOST_LANGUAGES \"${languages}\" CACHE STRING \"\")\n")
  if(way STREQUAL "add_subdirectory")
    file(COPY ${SOURCE}/CMakeLists.txt ${SOURCE}/cmake ${SOURCE}/include ${SOURCE}/src ${SOURCE}/headers DESTINATION ${folder}/liblinkrule)
  endif()
  configure(${folder} ${folder}/build ${config} -C ${folder}/languages.cmake -DCOMPARE=${SOURCE}/verify/readme.cmake ${ARGN})
  run(COMMAND ${CMAKE_COMMAND} --build ${folder}/build --config ${config})
  message(STATUS "${name} ${config}: builds and runs")
endfunction()

set(configs Release)
if(CMAKE_HOST_WIN32) # both in one folder
  list(APPEND configs Debug)
endif()
foreach(kind STATIC SHARED)
  set(prefix ${work}/installed-${kind})
  foreach(config ${configs})
    set(build ${work}/library-${kind}-${config})
    configure(${SOURCE} ${build} ${config} -DLINKRULE_BUILD_VERIFY=OFF -DLINKRULE_C_LIBRARY=${kind})
    run(COMMAND ${CMAKE_COMMAND} --build ${build} --config ${config} --parallel 4)
    run(COMMAND ${CMAKE_COMMAND} --install ${build} --config ${config} --prefix ${prefix})
  endforeach()
  file(GLOB_RECURSE package ${prefix}/*.cmake)
  foreach(file ${package})
    file(READ ${file} text)
    string(FIND "${text}" "${SOURCE}" at)
    if(NOT at EQUAL -1)
      message(FATAL_ERROR "${file} names the folder of the source")
    endif()
  endforeach()
  foreach(config ${configs})
    host(installed-${kind}-for-cxx find_package ${config} "CXX" -DCMAKE_PREFIX_PATH=${prefix})
    if(kind STREQUAL "SHARED") # then C needs no C++ compiler
      host(installed-${kind}-for-c find_package ${config} "C" -DCMAKE_PREFIX_PATH=${prefix})
    else()
      host(installed-${kind}-for-c find_package ${config} "C;CXX" -DCMAKE_PREFIX_PATH=${prefix})
    endif()
  endforeach()
endforeach()
host(folder add_subdirectory Release "C;CXX")
host(downloaded FetchContent Release "C;CXX" -DFETCHCONTENT_SOURCE_DIR_LINKRULE=${SOURCE} -DLINKRULE_C_LIBRARY=SHARED)

# What a package cannot give, it says.
file(WRITE ${work}/refused/CMakeLists.txt "cmake_minimum_required(VERSION 3.15)
project(host LANGUAGES \${HOST_LANGUAGES})
find_package(linkrule CONFIG REQUIRED COMPONENTS \${WANTED})\n")
configure(${work}/refused ${work}/refused/headers Release -DHOST_LANGUAGES=CXX -DWANTED=headers -DCMAKE_PREFIX_PATH=${work}/installed-STATIC
          FAILS "There is no linkrule::headers: it was not built")
configure(${work}/refused ${work}/refused/c Release -DHOST_LANGUAGES=C -DWANTED=c -DCMAKE_PREFIX_PATH=${work}/installed-STATIC
          FAILS "There is no linkrule::c: it is a static C++ library")
message(STATUS "what was not built is refused with the reason")
