# A model that read_headers() saved holds for the reader that made it. `hash` stands for all sources that decide what a model says and how it
# is written, `files` are these. Nobody has to remember a number. Alone it says the hash: cmake -DROOT=FOLDER -P headers/reader_hash.cmake
function(linkrule_reader_hash root hash files)
  set(depends CONFIGURE_DEPENDS) # a file that is new counts, too
  if(CMAKE_SCRIPT_MODE_FILE)
    set(depends "")
  endif()
  file(GLOB reader ${depends} ${root}/headers/*.hpp ${root}/headers/*.cpp
       ${root}/include/linkrule/abi.hpp ${root}/include/linkrule/declarations.hpp ${root}/include/linkrule/evidence.hpp ${root}/include/linkrule/headers.hpp ${root}/include/linkrule/model.hpp
       ${root}/include/linkrule/result.hpp ${root}/include/linkrule/target.hpp ${root}/src/evidence.hpp ${root}/src/fields.hpp ${root}/src/model.cpp ${root}/src/saved_model.cpp ${root}/src/saved_model.hpp ${root}/src/target.cpp)
  list(FILTER reader EXCLUDE REGEX "/(check[^/]*|client|real|arguments|table_order|c_api)\\.[ch]pp$")
  set(all "")
  foreach(file ${reader})
    file(SHA256 ${file} one)
    string(APPEND all ${one})
  endforeach()
  string(SHA256 all "${all}")
  set(${hash} ${all} PARENT_SCOPE)
  set(${files} ${reader} PARENT_SCOPE)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE)
  linkrule_reader_hash(${ROOT} hash files)
  message("${hash}")
endif()
