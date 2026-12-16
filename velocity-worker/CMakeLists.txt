cmake_minimum_required(VERSION 3.16)
project(velocity_worker VERSION 0.4.3 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(VELOCITY_BUILD_TESTS "Build tests" ON)
option(VELOCITY_BUILD_CLI "Build CLI" ON)
option(VELOCITY_PS5_BUILD "Build the Velocity PS5 payload ELF with the external SDK toolchain" OFF)

add_compile_options(-Wall -Wextra -Wpedantic -Wformat=2 -Wconversion -Werror=implicit-function-declaration)

if(VELOCITY_PS5_BUILD)
  get_filename_component(VELOCITY_C_COMPILER_NAME "${CMAKE_C_COMPILER}" NAME)
  if(NOT VELOCITY_C_COMPILER_NAME MATCHES "prospero-clang")
    message(FATAL_ERROR
      "VELOCITY_PS5_BUILD requires the external ps5-payload-sdk toolchain. "
      "Configure with -DCMAKE_TOOLCHAIN_FILE=$PS5_PAYLOAD_SDK/toolchain/prospero.cmake")
  endif()
endif()

set(VELOCITY_CORE_SOURCES
  src/core/log.c
  src/core/config.c
  src/core/error.c
  src/core/artifact.c
  src/core/checksum.c
  src/core/fsutil.c
  src/core/job.c
  src/core/job_io.c
  src/core/registry.c
  src/core/runner.c
  src/core/worker.c
  src/ops/inspect.c
  src/ops/validate.c
  src/ops/transform.c
  src/adapters/sim_adapter.c
  src/adapters/ps5_adapter.c
  src/ps5/savedata_fs.c
  src/ps5/ps5_image.c
  src/ps5/privilege.c
  src/ps5/ncdt_keys.c
  src/util/json.c
  src/util/sfo.c
  src/util/classify.c
  src/util/zipscan.c
)

add_library(velocity_core STATIC ${VELOCITY_CORE_SOURCES})
target_include_directories(velocity_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(velocity_core PRIVATE VELOCITY_VERSION="${PROJECT_VERSION}")

if(VELOCITY_PS5_BUILD)
  target_compile_definitions(velocity_core PUBLIC VELOCITY_PLATFORM_PS5_BUILD=1)
endif()

if(VELOCITY_BUILD_CLI AND NOT VELOCITY_PS5_BUILD)
  add_executable(velocity-worker src/main.c)
  target_link_libraries(velocity-worker PRIVATE velocity_core)
  target_compile_definitions(velocity-worker PRIVATE VELOCITY_VERSION="${PROJECT_VERSION}")
endif()

if(VELOCITY_PS5_BUILD)
  set(VELOCITY_SAVEMGR_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../integrations/velocity-savemgr")
  set(VELOCITY_SAVEMGR_UI_EMBED ${CMAKE_CURRENT_BINARY_DIR}/savemgr_ui_embed.c)
  add_custom_command(
    OUTPUT ${VELOCITY_SAVEMGR_UI_EMBED}
    COMMAND python3 ${VELOCITY_SAVEMGR_ROOT}/scripts/embed-ui.py
            ${VELOCITY_SAVEMGR_ROOT}/ui ${VELOCITY_SAVEMGR_UI_EMBED}
    DEPENDS
      ${VELOCITY_SAVEMGR_ROOT}/scripts/embed-ui.py
      ${VELOCITY_SAVEMGR_ROOT}/ui/index.html
      ${VELOCITY_SAVEMGR_ROOT}/ui/styles.css
      ${VELOCITY_SAVEMGR_ROOT}/ui/app.js
      ${VELOCITY_SAVEMGR_ROOT}/ui/tv.html
      ${VELOCITY_SAVEMGR_ROOT}/ui/tv.css
      ${VELOCITY_SAVEMGR_ROOT}/ui/tv.js
    VERBATIM
  )
  set(VELOCITY_BEARSSL_LIST ${CMAKE_CURRENT_BINARY_DIR}/bearssl-sources.txt)
  execute_process(
    COMMAND python3 ${VELOCITY_SAVEMGR_ROOT}/scripts/list-c-sources.py
            ${VELOCITY_SAVEMGR_ROOT}/third_party/bearssl/src
            ${VELOCITY_BEARSSL_LIST}
    RESULT_VARIABLE VELOCITY_BEARSSL_LIST_RC)
  if(NOT VELOCITY_BEARSSL_LIST_RC EQUAL 0)
    message(FATAL_ERROR "Could not list BearSSL sources")
  endif()
  file(STRINGS ${VELOCITY_BEARSSL_LIST} VELOCITY_BEARSSL_SOURCES)
  add_library(velocity_bearssl STATIC ${VELOCITY_BEARSSL_SOURCES})
  target_include_directories(velocity_bearssl PUBLIC ${VELOCITY_SAVEMGR_ROOT}/third_party/bearssl/inc)
  target_include_directories(velocity_bearssl PRIVATE ${VELOCITY_SAVEMGR_ROOT}/third_party/bearssl/src)
  target_compile_definitions(velocity_bearssl PRIVATE BR_USE_URANDOM=1 BR_USE_UNIX_TIME=1)
  target_compile_options(velocity_bearssl PRIVATE -Wno-unused-parameter -Wno-pedantic -Wno-conversion)

  add_library(velocity_savemgr_ps5 STATIC
    ${VELOCITY_SAVEMGR_ROOT}/src/error.c
    ${VELOCITY_SAVEMGR_ROOT}/src/json.c
    ${VELOCITY_SAVEMGR_ROOT}/src/path.c
    ${VELOCITY_SAVEMGR_ROOT}/src/catalog.c
    ${VELOCITY_SAVEMGR_ROOT}/src/detect.c
    ${VELOCITY_SAVEMGR_ROOT}/src/identity.c
    ${VELOCITY_SAVEMGR_ROOT}/src/console_platform.c
    ${VELOCITY_SAVEMGR_ROOT}/src/session.c
    ${VELOCITY_SAVEMGR_ROOT}/src/layout.c
    ${VELOCITY_SAVEMGR_ROOT}/src/saves.c
    ${VELOCITY_SAVEMGR_ROOT}/src/backup.c
    ${VELOCITY_SAVEMGR_ROOT}/src/jobs.c
    ${VELOCITY_SAVEMGR_ROOT}/src/api_help.c
    ${VELOCITY_SAVEMGR_ROOT}/src/http_client.c
    ${VELOCITY_SAVEMGR_ROOT}/src/update_notice.c
    ${VELOCITY_SAVEMGR_ROOT}/src/tls_bearssl.c
    ${VELOCITY_SAVEMGR_ROOT}/src/tls_roots.c
    ${VELOCITY_SAVEMGR_ROOT}/src/console.c
    ${VELOCITY_SAVEMGR_ROOT}/src/discovery.c
    ${VELOCITY_SAVEMGR_ROOT}/src/key_helper.c
    ${VELOCITY_SAVEMGR_ROOT}/src/app.c
    ${VELOCITY_SAVEMGR_ROOT}/src/http/server.c
    ${VELOCITY_SAVEMGR_ROOT}/src/adapters/host_fixture.c
    ${VELOCITY_SAVEMGR_ROOT}/src/adapters/ps5.c
    ${VELOCITY_SAVEMGR_UI_EMBED}
  )
  target_include_directories(velocity_savemgr_ps5 PUBLIC
    ${VELOCITY_SAVEMGR_ROOT}/include
    ${VELOCITY_SAVEMGR_ROOT}/third_party/bearssl/inc)
  target_link_libraries(velocity_savemgr_ps5 PUBLIC velocity_bearssl)
  find_package(Threads REQUIRED)
  target_link_libraries(velocity_savemgr_ps5 PUBLIC velocity_core Threads::Threads)
  string(TIMESTAMP VELOCITY_SAVEMGR_BUILD_ID "%Y%m%d-%H%M%S" UTC)
  set(VELOCITY_PS5_HTTP_PORT "8888" CACHE STRING "Console manager HTTP port")
  target_compile_definitions(velocity_savemgr_ps5 PUBLIC
    VELOCITY_PLATFORM_PS5_BUILD=1
    VSM_HAVE_BEARSSL=1
    VELOCITY_SAVEMGR_VERSION="0.4.3"
    VELOCITY_SAVEMGR_BUILD_ID="${VELOCITY_SAVEMGR_BUILD_ID}"
    VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT=${VELOCITY_PS5_HTTP_PORT}u)

  # The enroll token admits workers. It is not the submit token, and it is not
  # committed. Each console enrolls once and stores its own device token.
  set(VELOCITY_ENROLL_HEADER "${CMAKE_CURRENT_BINARY_DIR}/vsm_builtin_enroll.h")
  set(_velocity_enroll "$ENV{VELOCITY_API_ENROLL_TOKEN}")
  string(LENGTH "${_velocity_enroll}" _velocity_enroll_len)
  if(_velocity_enroll_len GREATER 0)
    if(_velocity_enroll_len LESS 8 OR _velocity_enroll_len GREATER 79 OR NOT _velocity_enroll MATCHES "^[A-Za-z0-9._~+/-]+$")
      message(FATAL_ERROR "VELOCITY_API_ENROLL_TOKEN is not a valid enroll token")
    endif()
    file(WRITE "${VELOCITY_ENROLL_HEADER}" "#define VSM_BUILTIN_ENROLL_TOKEN \"${_velocity_enroll}\"\n")
    message(STATUS "PS5 payload will enroll itself with the Velocity API")
  else()
    file(WRITE "${VELOCITY_ENROLL_HEADER}" "/* No built-in enroll token. Set VELOCITY_API_ENROLL_TOKEN when configuring a release payload. */\n")
    message(STATUS "PS5 payload has no built-in API enroll token")
  endif()
  unset(_velocity_enroll)
  unset(_velocity_enroll_len)
  target_include_directories(velocity_savemgr_ps5 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

  set(VELOCITY_PPSA_EMBED "${CMAKE_CURRENT_BINARY_DIR}/ppsa_embed.c")
  set_source_files_properties("${VELOCITY_PPSA_EMBED}" PROPERTIES GENERATED TRUE)
  if(NOT EXISTS "${VELOCITY_PPSA_EMBED}")
    file(WRITE "${VELOCITY_PPSA_EMBED}"
"#include \"ppsa_embed.h\"\n"
"int v_ppsa_embed_ready(void) { return 0; }\n"
"const unsigned char *v_ppsa_embed_eboot(size_t *len) { if (len) *len = 0; return 0; }\n"
"const unsigned char *v_ppsa_embed_param(size_t *len) { if (len) *len = 0; return 0; }\n"
"const unsigned char *v_ppsa_embed_param_system(size_t *len) { if (len) *len = 0; return 0; }\n"
"const unsigned char *v_ppsa_embed_icon(size_t *len) { if (len) *len = 0; return 0; }\n")
  endif()

  add_executable(velocity-worker-ps5
    src/payload/main.c
    src/payload/notify.c
    src/ppsa/title_present.c
    src/ppsa/title_system_param.c
    src/ppsa/title_install.c
    src/ppsa/title_embed.c
    ${VELOCITY_PPSA_EMBED}
  )
  target_link_libraries(velocity-worker-ps5 PRIVATE velocity_core velocity_savemgr_ps5 SceFsInternalForVsh)
  target_include_directories(velocity-worker-ps5 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/payload
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ppsa
    ${VELOCITY_SAVEMGR_ROOT}/include
  )
  target_compile_definitions(velocity-worker-ps5 PRIVATE VELOCITY_VERSION="${PROJECT_VERSION}")
  set_target_properties(velocity-worker-ps5 PROPERTIES OUTPUT_NAME "velocity-engine.elf")

  # Freestanding home-screen executable. The SDK payload runtime expects loader
  # arguments and does not emit PT_SCE_PROCPARAM. The PS5 clang driver also
  # rejects -static and forces a PIE link, so this target compiles with that
  # driver and links a static executable with the SDK linker and a Velocity
  # linker script.
  set(VELOCITY_PPSA_EBOOT_ELF "${CMAKE_CURRENT_BINARY_DIR}/velocity-ppsa-eboot.elf")
  set(VELOCITY_PPSA_EBOOT_OBJ "${CMAKE_CURRENT_BINARY_DIR}/launch_eboot.o")
  add_custom_command(
    OUTPUT "${VELOCITY_PPSA_EBOOT_ELF}"
    COMMAND "${CMAKE_C_COMPILER}"
            -ffreestanding -fno-stack-protector -mno-red-zone
            -Wall -Wextra -Werror
            -c "${CMAKE_CURRENT_SOURCE_DIR}/src/ppsa/launch_eboot.c"
            -o "${VELOCITY_PPSA_EBOOT_OBJ}"
    COMMAND "${PS5_PAYLOAD_SDK}/bin/prospero-lld"
            --static -e _start
            -T "${CMAKE_CURRENT_SOURCE_DIR}/src/ppsa/launch_eboot.ld"
            -o "${VELOCITY_PPSA_EBOOT_ELF}"
            "${VELOCITY_PPSA_EBOOT_OBJ}"
    DEPENDS src/ppsa/launch_eboot.c src/ppsa/launch_eboot.ld
    COMMENT "Link the freestanding home-screen eboot"
    VERBATIM
  )
  add_custom_target(velocity-ppsa-eboot ALL DEPENDS "${VELOCITY_PPSA_EBOOT_ELF}")

  set(VELOCITY_PPSA_PACKAGE_DIR "${CMAKE_CURRENT_BINARY_DIR}/app/PPSA11011")
  set(VELOCITY_PPSA_EBOOT_BIN "${VELOCITY_PPSA_PACKAGE_DIR}/eboot.bin")
  add_custom_command(
    OUTPUT "${VELOCITY_PPSA_EBOOT_BIN}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${VELOCITY_PPSA_PACKAGE_DIR}/sce_sys"
    COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_CURRENT_SOURCE_DIR}/app/PPSA11011/sce_sys/param.json"
            "${VELOCITY_PPSA_PACKAGE_DIR}/sce_sys/param.json"
    COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_CURRENT_SOURCE_DIR}/app/PPSA11011/sce_sys/param.json.system"
            "${VELOCITY_PPSA_PACKAGE_DIR}/sce_sys/param.json.system"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/scripts/make-ppsa-icon.py"
            "${VELOCITY_PPSA_PACKAGE_DIR}/sce_sys/icon0.png"
    COMMAND ${CMAKE_COMMAND} -E env "PS5_PAYLOAD_SDK=${PS5_PAYLOAD_SDK}"
            bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/sign-ppsa-eboot.sh"
            "${VELOCITY_PPSA_EBOOT_ELF}"
            "${VELOCITY_PPSA_EBOOT_BIN}"
    DEPENDS velocity-ppsa-eboot
            "${VELOCITY_PPSA_EBOOT_ELF}"
            scripts/sign-ppsa-eboot.sh
            scripts/make-ppsa-icon.py
            app/PPSA11011/sce_sys/param.json
            app/PPSA11011/sce_sys/param.json.system
    COMMENT "Package the freestanding home-screen eboot"
    VERBATIM
  )
  add_custom_target(velocity-ppsa-package ALL DEPENDS "${VELOCITY_PPSA_EBOOT_BIN}")

  add_executable(velocity-ppsa-install
    src/ppsa/install_main.c
    src/ppsa/title_present.c
    src/ppsa/title_system_param.c
    src/ppsa/title_install.c
    src/payload/notify.c
  )
  target_include_directories(velocity-ppsa-install PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/payload
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ppsa
  )
  set_target_properties(velocity-ppsa-install PROPERTIES OUTPUT_NAME "velocity-ppsa-install.elf")

  if(PS5_DEPLOY)
    add_custom_target(payload-deploy
      COMMAND ${PS5_DEPLOY} $<TARGET_FILE:velocity-worker-ps5>
      DEPENDS velocity-worker-ps5
      USES_TERMINAL
      COMMENT "Send the ELF to an already-running payload loader"
    )
  endif()
endif()

if(VELOCITY_BUILD_TESTS AND NOT VELOCITY_PS5_BUILD)
  enable_testing()
  add_executable(test_core tests/test_core.c)
  target_link_libraries(test_core PRIVATE velocity_core)
  target_include_directories(test_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  add_test(NAME test_core COMMAND test_core)

  add_executable(test_inspect tests/test_inspect.c)
  target_link_libraries(test_inspect PRIVATE velocity_core)
  target_include_directories(test_inspect PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  add_test(NAME test_inspect COMMAND test_inspect)

  add_executable(test_validate tests/test_validate.c)
  target_link_libraries(test_validate PRIVATE velocity_core)
  target_include_directories(test_validate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  add_test(NAME test_validate COMMAND test_validate)

  add_executable(test_transform tests/test_transform.c)
  target_link_libraries(test_transform PRIVATE velocity_core)
  target_include_directories(test_transform PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  add_test(NAME test_transform COMMAND test_transform)

  add_executable(test_title tests/test_title.c src/ppsa/title_present.c)
  target_include_directories(test_title PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/ppsa)
  add_test(NAME test_title COMMAND test_title)

  add_executable(test_system_param tests/test_system_param.c src/ppsa/title_system_param.c)
  target_include_directories(test_system_param PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/ppsa)
  add_test(NAME test_system_param COMMAND test_system_param)
endif()
