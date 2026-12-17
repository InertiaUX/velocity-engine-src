cmake_minimum_required(VERSION 3.16)
project(velocity_savemgr VERSION 0.4.4 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(VELOCITY_SAVEMGR_BUILD_TESTS "Build host tests" ON)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

add_compile_options(-Wall -Wextra -Wpedantic -Wformat=2 -Wconversion -Werror=implicit-function-declaration)

set(VELOCITY_WORKER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../velocity-worker")
set(VELOCITY_BUILD_TESTS OFF CACHE BOOL "Disable nested worker tests" FORCE)
set(VELOCITY_BUILD_CLI OFF CACHE BOOL "Disable nested worker CLI" FORCE)
add_subdirectory(${VELOCITY_WORKER_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/velocity-worker)

set(VELOCITY_SAVEMGR_UI_EMBED ${CMAKE_CURRENT_BINARY_DIR}/ui_embed.c)
add_custom_command(
  OUTPUT ${VELOCITY_SAVEMGR_UI_EMBED}
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed-ui.py
          ${CMAKE_CURRENT_SOURCE_DIR}/ui ${VELOCITY_SAVEMGR_UI_EMBED}
  DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed-ui.py
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/index.html
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/styles.css
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/app.js
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/tv.html
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/tv.css
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/tv.js
  VERBATIM
)

set(VELOCITY_SAVEMGR_SOURCES
  src/error.c
  src/json.c
  src/path.c
  src/catalog.c
  src/detect.c
  src/identity.c
  src/console_platform.c
  src/session.c
  src/layout.c
  src/saves.c
  src/backup.c
  src/jobs.c
  src/api_help.c
  src/http_client.c
  src/update_notice.c
  src/console.c
  src/discovery.c
  src/key_helper.c
  src/app.c
  src/http/server.c
  src/adapters/host_fixture.c
  src/adapters/ps5.c
  ${VELOCITY_SAVEMGR_UI_EMBED}
)

add_library(velocity_savemgr STATIC ${VELOCITY_SAVEMGR_SOURCES})
target_include_directories(velocity_savemgr PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(velocity_savemgr PUBLIC velocity_core Threads::Threads OpenSSL::SSL OpenSSL::Crypto)
string(TIMESTAMP VELOCITY_SAVEMGR_BUILD_ID "%Y%m%d-%H%M%S" UTC)
target_compile_definitions(velocity_savemgr
  PUBLIC
    VELOCITY_SAVEMGR_VERSION="${PROJECT_VERSION}"
    VELOCITY_SAVEMGR_BUILD_ID="${VELOCITY_SAVEMGR_BUILD_ID}"
    VELOCITY_SAVEMGR_DEFAULT_UI="${CMAKE_CURRENT_SOURCE_DIR}/ui"
    VELOCITY_SAVEMGR_DEFAULT_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    VSM_HAVE_OPENSSL=1
)

add_executable(velocity-savemgr src/main.c)
target_link_libraries(velocity-savemgr PRIVATE velocity_savemgr)

if(VELOCITY_SAVEMGR_BUILD_TESTS)
  enable_testing()
  add_executable(test_savemgr tests/test_savemgr.c)
  target_link_libraries(test_savemgr PRIVATE velocity_savemgr)
  target_include_directories(test_savemgr PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  add_executable(test_key_helper tests/test_key_helper.c)
  target_link_libraries(test_key_helper PRIVATE velocity_savemgr)
  target_include_directories(test_key_helper PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  set(VELOCITY_BEARSSL_LIST ${CMAKE_CURRENT_BINARY_DIR}/bearssl-sources.txt)
  execute_process(
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/scripts/list-c-sources.py
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bearssl/src
            ${VELOCITY_BEARSSL_LIST}
    RESULT_VARIABLE VELOCITY_BEARSSL_LIST_RC)
  if(NOT VELOCITY_BEARSSL_LIST_RC EQUAL 0)
    message(FATAL_ERROR "Could not list BearSSL sources")
  endif()
  file(STRINGS ${VELOCITY_BEARSSL_LIST} VELOCITY_BEARSSL_SOURCES)
  add_library(velocity_bearssl STATIC ${VELOCITY_BEARSSL_SOURCES})
  target_include_directories(velocity_bearssl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bearssl/inc)
  target_include_directories(velocity_bearssl PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bearssl/src)
  target_compile_options(velocity_bearssl PRIVATE -Wno-unused-parameter -Wno-pedantic -Wno-conversion)
  add_executable(tls_bearssl_smoke
    tests/tls_bearssl_smoke.c
    src/tls_bearssl.c
    src/tls_roots.c
  )
  target_include_directories(tls_bearssl_smoke PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bearssl/inc)
  target_link_libraries(tls_bearssl_smoke PRIVATE velocity_bearssl Threads::Threads)
  add_test(NAME test_key_helper COMMAND test_key_helper)
  add_test(NAME test_savemgr COMMAND test_savemgr)
  add_test(NAME tls_bearssl_smoke COMMAND tls_bearssl_smoke)
  add_test(NAME secure_transfer_smoke COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/scripts/secure-transfer-smoke.sh)
endif()
