# What `cmake --install` installs: the public targets and headers, and a package for find_package(linkrule CONFIG).
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
set(package ${CMAKE_INSTALL_LIBDIR}/cmake/linkrule)

set(public linkrule linkrule-c)
if(LINKRULE_HEADERS)
  list(APPEND public linkrule-headers)
  # With the headers of Clang that it reads with: it looks for them beside itself, so that the folder works on another computer, too.
  string(REGEX REPLACE "[^/]+/*$" "" above "${CMAKE_INSTALL_BINDIR}")
  install(TARGETS linkrule-bind RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(DIRECTORY ${LINKRULE_CLANG_HEADERS}/include/ DESTINATION ${above}share/linkrule/clang/include)
  install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}) # this folder is the list of public headers
else()
  install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} PATTERN headers.hpp EXCLUDE) # its functions are not there
endif()
foreach(target ${public})
  string(REPLACE "linkrule-" "" name ${target})
  set_target_properties(${target} PROPERTIES EXPORT_NAME ${name})
  if(WIN32) # where programs for debugging have another runtime, and both libraries go into one folder
    set_target_properties(${target} PROPERTIES DEBUG_POSTFIX d)
  endif()
  # Each has a file of its own: the package leaves out what would not link.
  install(TARGETS ${target} EXPORT linkrule-${name} ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
          RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(EXPORT linkrule-${name} NAMESPACE linkrule:: FILE target-${name}.cmake DESTINATION ${package})
endforeach()

configure_package_config_file(cmake/linkruleConfig.cmake.in linkruleConfig.cmake INSTALL_DESTINATION ${package})
write_basic_package_version_file(linkruleConfigVersion.cmake COMPATIBILITY SameMinorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/linkruleConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/linkruleConfigVersion.cmake cmake/clang.cmake
        DESTINATION ${package})
