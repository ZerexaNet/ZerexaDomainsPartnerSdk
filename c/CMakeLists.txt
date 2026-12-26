cmake_minimum_required(VERSION 3.16)
project(zerexa_partner VERSION 0.0.1 LANGUAGES C)

option(ZEREXA_BUILD_TESTS "Build the tests (POSIX only)" ON)

find_package(CURL REQUIRED)

add_library(zerexa_partner src/zerexa_partner.c)
target_include_directories(zerexa_partner PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_link_libraries(zerexa_partner PUBLIC CURL::libcurl)
if(NOT WIN32)
  target_link_libraries(zerexa_partner PRIVATE m)
endif()
set_target_properties(zerexa_partner PROPERTIES
  C_STANDARD 99 C_STANDARD_REQUIRED ON
  VERSION ${PROJECT_VERSION} SOVERSION 0)
if(NOT MSVC)
  target_compile_options(zerexa_partner PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(GNUInstallDirs)
install(TARGETS zerexa_partner EXPORT zerexa_partnerTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES include/zerexa_partner.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT zerexa_partnerTargets NAMESPACE zerexa:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/zerexa_partner)
include(CMakePackageConfigHelpers)
configure_package_config_file(cmake/zerexa_partnerConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/zerexa_partnerConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/zerexa_partner)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/zerexa_partnerConfigVersion.cmake
  COMPATIBILITY SameMinorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/zerexa_partnerConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/zerexa_partnerConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/zerexa_partner)
# Lets other projects use add_subdirectory() or FetchContent with the same target name.
add_library(zerexa::zerexa_partner ALIAS zerexa_partner)
configure_file(zerexa_partner.pc.in zerexa_partner.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/zerexa_partner.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

if(ZEREXA_BUILD_TESTS AND NOT WIN32)
  enable_testing()
  find_package(Threads REQUIRED)
  add_executable(zerexa_partner_test tests/test_client.c)
  target_link_libraries(zerexa_partner_test PRIVATE zerexa_partner Threads::Threads)
  add_test(NAME zerexa_partner_test COMMAND zerexa_partner_test)
endif()
