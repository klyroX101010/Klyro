cmake_minimum_required(VERSION 3.16)
project(KlyroClient VERSION 1.0.0 LANGUAGES CXX C)

set(KLYRO_CLIENT_VERSION "${PROJECT_VERSION}" CACHE STRING
    "Version embedded in the client and installer")

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_definitions(NOMINMAX)
endif()

set(KLYRO_ULTIMATE_ANTICHEAT_ENABLED OFF)
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    enable_language(ASM_MASM)

    set(KLYRO_UAC_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/UltimateAntiCheat")
    file(GLOB_RECURSE KLYRO_UAC_SOURCES CONFIGURE_DEPENDS
        "${KLYRO_UAC_ROOT}/AntiDebug/*.cpp"
        "${KLYRO_UAC_ROOT}/AntiTamper/*.cpp"
        "${KLYRO_UAC_ROOT}/Common/*.cpp"
        "${KLYRO_UAC_ROOT}/Core/*.cpp"
        "${KLYRO_UAC_ROOT}/Environment/*.cpp"
        "${KLYRO_UAC_ROOT}/Network/*.cpp"
        "${KLYRO_UAC_ROOT}/Obscure/*.cpp"
        "${KLYRO_UAC_ROOT}/Process/*.cpp"
    )
    list(REMOVE_ITEM KLYRO_UAC_SOURCES
        "${KLYRO_UAC_ROOT}/Core/AntiCheat.cpp"
        "${KLYRO_UAC_ROOT}/Network/HttpClient.cpp"
    )
    list(APPEND KLYRO_UAC_SOURCES
        "${KLYRO_UAC_ROOT}/Obscure/ASMStubs.asm"
    )

    add_library(klyro-ultimate-anticheat STATIC ${KLYRO_UAC_SOURCES})
    target_compile_features(klyro-ultimate-anticheat PUBLIC cxx_std_20)
    target_include_directories(klyro-ultimate-anticheat PUBLIC "${KLYRO_UAC_ROOT}")
    target_compile_definitions(klyro-ultimate-anticheat PRIVATE
        KLYRO_ENABLE_UAC_RUNTIME_PREVENTIONS=1
        KLYRO_DISABLE_UAC_RUNTIME_IMAGE_MUTATION=1
        KLYRO_DISABLE_UAC_TLS_CALLBACK=1
        _CRT_SECURE_NO_WARNINGS
        _WIN32_WINNT=0x0A00
        UNICODE
        _UNICODE
        "_MAIN_MODULE_NAME=\"klyro-client.exe\""
        "_MAIN_MODULE_NAME_W=L\"klyro-client.exe\""
    )
    target_link_libraries(klyro-ultimate-anticheat PUBLIC
        advapi32
        bcrypt
        crypt32
        imagehlp
        iphlpapi
        ntdll
        ole32
        oleaut32
        psapi
        setupapi
        user32
        wintrust
        wbemuuid
        ws2_32
    )
    set(KLYRO_ULTIMATE_ANTICHEAT_ENABLED ON)
endif()

find_package(OpenGL REQUIRED)
find_package(glfw3 REQUIRED)
find_package(glm REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(httplib CONFIG QUIET)
find_package(OpenSSL REQUIRED)
find_path(CGLTF_INCLUDE_DIR NAMES cgltf.h REQUIRED)
find_path(STB_INCLUDE_DIR NAMES stb_image.h REQUIRED)

if(httplib_FOUND)
    set(KLYRO_HTTP_TARGET httplib::httplib)
else()
    find_path(HTTPLIB_INCLUDE_DIR NAMES httplib.h REQUIRED)
    find_library(HTTPLIB_LIBRARY NAMES cpp-httplib REQUIRED)
    find_package(Threads REQUIRED)
    find_package(OpenSSL REQUIRED)
    add_library(KlyroHttplib INTERFACE)
    target_include_directories(KlyroHttplib INTERFACE "${HTTPLIB_INCLUDE_DIR}")
    target_link_libraries(KlyroHttplib INTERFACE
        "${HTTPLIB_LIBRARY}"
        Threads::Threads
        OpenSSL::SSL
        OpenSSL::Crypto
    )
    set(KLYRO_HTTP_TARGET KlyroHttplib)
endif()

file(GLOB_RECURSE KLYRO_CLIENT_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
list(APPEND KLYRO_CLIENT_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ThirdParty/glad/src/glad.c"
)

if(MSVC)
    add_executable(klyro-client WIN32 ${KLYRO_CLIENT_SOURCES})
    target_link_options(klyro-client PRIVATE /SUBSYSTEM:WINDOWS)
else()
    add_executable(klyro-client ${KLYRO_CLIENT_SOURCES})
endif()
set_target_properties(klyro-client PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
)
target_compile_features(klyro-client PRIVATE cxx_std_20)
target_compile_definitions(klyro-client PRIVATE
    "KLYRO_CLIENT_VERSION=\"${KLYRO_CLIENT_VERSION}\""
)
target_include_directories(klyro-client PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ThirdParty/glad/include"
    "${CGLTF_INCLUDE_DIR}"
    "${STB_INCLUDE_DIR}"
)
target_link_libraries(klyro-client PRIVATE
    OpenGL::GL
    glfw
    glm::glm
    ${KLYRO_HTTP_TARGET}
    nlohmann_json::nlohmann_json
    OpenSSL::SSL
    OpenSSL::Crypto
)
if(KLYRO_ULTIMATE_ANTICHEAT_ENABLED)
    target_compile_definitions(klyro-client PRIVATE KLYRO_HAS_ULTIMATE_ANTICHEAT=1)
    target_link_libraries(klyro-client PRIVATE klyro-ultimate-anticheat)
endif()
if(WIN32)
    target_link_libraries(klyro-client PRIVATE Crypt32 Urlmon Comctl32 Ole32)
endif()

add_custom_command(TARGET klyro-client POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:klyro-client>/assets"
)
if(KLYRO_ULTIMATE_ANTICHEAT_ENABLED)
    add_custom_command(TARGET klyro-client POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:klyro-client>/source/UltimateAntiCheat"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${KLYRO_UAC_ROOT}"
            "$<TARGET_FILE_DIR:klyro-client>/source/UltimateAntiCheat"
    )
    install(DIRECTORY "${KLYRO_UAC_ROOT}"
        DESTINATION bin/source/UltimateAntiCheat
    )
endif()

install(TARGETS klyro-client RUNTIME DESTINATION bin)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    DESTINATION bin
)

if(WIN32)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../installer"
        "${CMAKE_CURRENT_BINARY_DIR}/installer")
endif()
