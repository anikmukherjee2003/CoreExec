cmake_minimum_required(VERSION 3.16)
project(CoreExec VERSION 1.0.0 LANGUAGES CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)
find_package(Threads REQUIRED)

set(COREEXEC_SANITIZER "" CACHE STRING "address, undefined or thread")
if(COREEXEC_SANITIZER)
  if(NOT COREEXEC_SANITIZER MATCHES "^(address|undefined|thread)$")
    message(FATAL_ERROR "Select one supported sanitizer")
  endif()
  add_compile_options(-fsanitize=${COREEXEC_SANITIZER} -fno-omit-frame-pointer -fno-sanitize-recover=all)
endif()

function(coreexec_warnings target)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
  endif()
endfunction()

add_library(coreexec src/runtime/thread_pool.cpp src/algorithms/workloads.cpp)
add_library(CoreExec::coreexec ALIAS coreexec)
target_compile_features(coreexec PUBLIC cxx_std_17)
target_include_directories(coreexec PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(coreexec PUBLIC Threads::Threads)
if(COREEXEC_SANITIZER)
  # Static consumers also need the runtime at final link, including after install.
  target_link_options(coreexec PUBLIC -fsanitize=${COREEXEC_SANITIZER})
endif()
coreexec_warnings(coreexec)

add_executable(coreexec_cli src/cli/main.cpp benchmarks/suite.cpp)
target_link_libraries(coreexec_cli PRIVATE CoreExec::coreexec)
set_target_properties(coreexec_cli PROPERTIES OUTPUT_NAME coreexec)
# A generated raw string keeps quotes in user flags out of command-line macros.
set(flags "$<CONFIG> ${CMAKE_CXX_FLAGS}")
foreach(config IN LISTS CMAKE_CONFIGURATION_TYPES CMAKE_BUILD_TYPE)
  string(TOUPPER "${config}" upper)
  string(APPEND flags "$<$<CONFIG:${config}>: ${CMAKE_CXX_FLAGS_${upper}}>")
endforeach()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/build_flags.hpp"
  CONTENT "constexpr char build_flags[] = R\"flags(${flags} ${COREEXEC_SANITIZER})flags\";\n")
target_include_directories(coreexec_cli PRIVATE benchmarks "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
coreexec_warnings(coreexec_cli)

if(BUILD_TESTING)
  add_executable(coreexec_tests tests/tests.cpp)
  target_link_libraries(coreexec_tests PRIVATE CoreExec::coreexec)
  coreexec_warnings(coreexec_tests)
  add_test(NAME unit COMMAND coreexec_tests)
  add_test(NAME stress COMMAND coreexec_tests stress)
  add_test(NAME smoke COMMAND coreexec_cli benchmark --threads 1,3 --size 13 --tile 5 --repeat 2 --warmup 0 --output smoke.csv)
  add_test(NAME invalid COMMAND ${CMAKE_COMMAND}
    -DCLI=$<TARGET_FILE:coreexec_cli> -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/invalid.cmake)
  set_tests_properties(unit stress smoke invalid PROPERTIES TIMEOUT 90)
endif()

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/CoreExec")
install(TARGETS coreexec EXPORT CoreExecTargets)
install(TARGETS coreexec_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT CoreExecTargets NAMESPACE CoreExec:: DESTINATION ${package_dir})
write_basic_package_version_file(CoreExecConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES cmake/CoreExecConfig.cmake "${CMAKE_CURRENT_BINARY_DIR}/CoreExecConfigVersion.cmake"
        DESTINATION ${package_dir})
