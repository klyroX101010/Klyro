cmake_minimum_required(VERSION 3.20)
project(KlyroBackend LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(nlohmann_json REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(HTTPLIB REQUIRED IMPORTED_TARGET cpp-httplib)
find_path(GLM_INCLUDE_DIR NAMES glm/glm.hpp REQUIRED)
find_package(PostgreSQL QUIET)
if(PostgreSQL_FOUND)
    add_compile_definitions(KLYRO_HAVE_LIBPQ)
endif()

add_executable(klyro-backend
    src/main.cpp
    src/ApiServer.cpp
    src/SharedRealtime.cpp
    src/GameLogic.cpp
    src/AgentIdentity.cpp
    src/AiDetections.cpp
    src/Captcha.cpp
    src/CaptchaState.cpp
    src/CaptchaObservation.cpp
    src/CaptchaDetection.cpp
    src/CaptchaEngine.cpp
    src/Database.cpp
    src/Decoys.cpp
    src/EdgeSensor.cpp
    src/ResponseActions.cpp
    src/Roles.cpp
    ../client/src/Studio/KlyroScript.cpp
    ../client/src/Studio/StudioFeatures.cpp
    ../client/src/Studio/StudioGeometry.cpp
    ../client/src/Studio/StudioProject.cpp
)
target_include_directories(klyro-backend PRIVATE src)
target_include_directories(klyro-backend SYSTEM PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../client/src/Studio"
    "${GLM_INCLUDE_DIR}"
)
set_source_files_properties(
    "${CMAKE_CURRENT_SOURCE_DIR}/../client/src/Studio/StudioGeometry.cpp"
    PROPERTIES COMPILE_DEFINITIONS KLYRO_STUDIO_GEOMETRY_NO_GLTF_IMPORT
)
target_link_libraries(klyro-backend
    PRIVATE
    nlohmann_json::nlohmann_json
    SQLite::SQLite3
    OpenSSL::Crypto
    OpenSSL::SSL
    ZLIB::ZLIB
    Threads::Threads
    PkgConfig::HTTPLIB
)
if(PostgreSQL_FOUND)
    target_link_libraries(klyro-backend PRIVATE PostgreSQL::PostgreSQL)
endif()

if(UNIX)
    target_compile_options(klyro-backend PRIVATE
        -Wall -Wextra -Wpedantic -Werror=return-type
        -D_FORTIFY_SOURCE=2 -fstack-protector-strong -fPIE
    )
    target_link_options(klyro-backend PRIVATE -pie -Wl,-z,relro,-z,now)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME backend-help COMMAND klyro-backend --help)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME backend-multiplayer-smoke
            COMMAND Python3::Interpreter
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/multiplayer_smoke.py"
                "$<TARGET_FILE:klyro-backend>"
                "${CMAKE_CURRENT_SOURCE_DIR}/migrations"
                "${CMAKE_CURRENT_SOURCE_DIR}/web"
        )
        add_test(NAME backend-game-logic-smoke
            COMMAND Python3::Interpreter
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/game_logic_smoke.py"
                "$<TARGET_FILE:klyro-backend>"
                "${CMAKE_CURRENT_SOURCE_DIR}/migrations"
                "${CMAKE_CURRENT_SOURCE_DIR}/web"
        )
        add_test(NAME backend-asset-library-smoke
            COMMAND Python3::Interpreter
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/asset_library_smoke.py"
                "$<TARGET_FILE:klyro-backend>"
                "${CMAKE_CURRENT_SOURCE_DIR}/migrations"
                "${CMAKE_CURRENT_SOURCE_DIR}/web"
        )
    endif()
endif()
