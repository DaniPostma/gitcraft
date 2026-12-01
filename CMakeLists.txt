cmake_minimum_required(VERSION 3.20)
project(gitcraft VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(GITCRAFT_ENABLE_SANITIZERS "Enable ASan and UBSan" OFF)

set(GITCRAFT_WARNINGS -Wall -Wextra -Wpedantic)
set(GITCRAFT_SAN_FLAGS)
if(GITCRAFT_ENABLE_SANITIZERS)
  set(GITCRAFT_SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)
endif()

add_library(gitcraft_core STATIC
  src/core/process.cpp
  src/core/repo.cpp
  src/core/git_status.cpp
  src/core/git_graph.cpp
  src/core/diff.cpp
  src/core/syntax.cpp
  src/core/oplog.cpp
  src/core/merge3.cpp
  src/core/stack.cpp
  src/core/worktree.cpp
)
target_include_directories(gitcraft_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(gitcraft_core PRIVATE ${GITCRAFT_WARNINGS} ${GITCRAFT_SAN_FLAGS})
target_link_options(gitcraft_core PUBLIC ${GITCRAFT_SAN_FLAGS})

add_library(gitcraft_tui STATIC
  src/tui/term.cpp
  src/tui/theme.cpp
  src/tui/canvas.cpp
  src/tui/app.cpp
)
target_include_directories(gitcraft_tui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(gitcraft_tui PUBLIC gitcraft_core)
target_compile_options(gitcraft_tui PRIVATE ${GITCRAFT_WARNINGS} ${GITCRAFT_SAN_FLAGS})

add_executable(gitcraft
  src/cli/main.cpp
)
target_link_libraries(gitcraft PRIVATE gitcraft_tui gitcraft_core)
target_compile_options(gitcraft PRIVATE ${GITCRAFT_WARNINGS} ${GITCRAFT_SAN_FLAGS})
target_compile_definitions(gitcraft PRIVATE GITCRAFT_VERSION="${PROJECT_VERSION}")

install(TARGETS gitcraft RUNTIME DESTINATION bin)

enable_testing()

add_executable(gitcraft_tests
  tests/test_main.cpp
  tests/test_process_repo.cpp
  tests/test_status_graph.cpp
  tests/test_diff_syntax.cpp
  tests/test_oplog.cpp
  tests/test_merge3.cpp
  tests/test_stack.cpp
  tests/test_worktree.cpp
)
target_include_directories(gitcraft_tests PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/tests
)
target_link_libraries(gitcraft_tests PRIVATE gitcraft_tui gitcraft_core)
target_compile_options(gitcraft_tests PRIVATE ${GITCRAFT_WARNINGS} ${GITCRAFT_SAN_FLAGS})

foreach(suite IN ITEMS process_repo status_graph diff_syntax oplog merge3 stack worktree)
  add_test(NAME ${suite} COMMAND gitcraft_tests ${suite})
endforeach()

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(
    NAME tui_pty
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tui_pty.py $<TARGET_FILE:gitcraft>
  )
endif()
