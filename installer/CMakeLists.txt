if(NOT WIN32)
    message(FATAL_ERROR "The Klyro setup executable is only supported on Windows")
endif()

add_executable(klyro-payload-pack PayloadPacker.cpp)
target_compile_features(klyro-payload-pack PRIVATE cxx_std_20)

set(KLYRO_PAYLOAD_FILE "${CMAKE_CURRENT_BINARY_DIR}/klyro-payload.bin")
set(KLYRO_SETUP_RESOURCE "${CMAKE_CURRENT_BINARY_DIR}/KlyroSetup.rc")
set(KLYRO_VERSION_HEADER "${CMAKE_CURRENT_BINARY_DIR}/KlyroVersion.h")
file(TO_CMAKE_PATH "${KLYRO_PAYLOAD_FILE}" KLYRO_PAYLOAD_PATH)
string(REPLACE "." "," KLYRO_VERSION_RC "${KLYRO_CLIENT_VERSION}")
set(KLYRO_VERSION_RC "${KLYRO_VERSION_RC},0")
configure_file(KlyroSetup.rc.in "${KLYRO_SETUP_RESOURCE}" @ONLY)
configure_file(KlyroVersion.h.in "${KLYRO_VERSION_HEADER}" @ONLY)
set_source_files_properties("${KLYRO_SETUP_RESOURCE}" PROPERTIES
    OBJECT_DEPENDS "${KLYRO_PAYLOAD_FILE}")

set(KLYRO_PAYLOAD_DEPENDS klyro-client)
set(KLYRO_OPTIONAL_PAYLOAD_ARGUMENTS)
if(KLYRO_ULTIMATE_ANTICHEAT_ENABLED)
    list(APPEND KLYRO_OPTIONAL_PAYLOAD_ARGUMENTS
        "$<TARGET_FILE_DIR:klyro-client>/source/UltimateAntiCheat")
endif()

add_custom_command(
    OUTPUT "${KLYRO_PAYLOAD_FILE}"
    COMMAND "$<TARGET_FILE:klyro-payload-pack>"
        "${KLYRO_PAYLOAD_FILE}"
        "$<TARGET_FILE:klyro-client>"
        "${CMAKE_CURRENT_SOURCE_DIR}/../client/assets"
        ${KLYRO_OPTIONAL_PAYLOAD_ARGUMENTS}
    DEPENDS klyro-payload-pack ${KLYRO_PAYLOAD_DEPENDS}
    COMMENT "Packing Klyro client files into the setup payload"
    VERBATIM
)
add_custom_target(klyro-setup-payload DEPENDS "${KLYRO_PAYLOAD_FILE}")

add_executable(klyro-setup WIN32 KlyroSetup.cpp "${KLYRO_SETUP_RESOURCE}")
add_dependencies(klyro-setup klyro-setup-payload)
target_compile_features(klyro-setup PRIVATE cxx_std_20)
target_compile_definitions(klyro-setup PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_include_directories(klyro-setup PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(klyro-setup PRIVATE comctl32 ole32 shell32 advapi32 uuid)
set_target_properties(klyro-setup PROPERTIES
    OUTPUT_NAME "Klyro-Setup"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
)
