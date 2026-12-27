if(NOT WIN32)
    message(FATAL_ERROR "The Klyro Debugger app is only supported on Windows")
endif()

find_package(nlohmann_json CONFIG REQUIRED)

add_executable(klyro-debugger WIN32 KlyroDebugger.cpp)
target_compile_definitions(klyro-debugger PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    "KLYRO_DEBUGGER_VERSION=\"${KLYRO_CLIENT_VERSION}\""
)
target_include_directories(klyro-debugger PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(klyro-debugger PRIVATE
    nlohmann_json::nlohmann_json
    user32
    gdi32
    shell32
    dwmapi
)
set_target_properties(klyro-debugger PROPERTIES
    OUTPUT_NAME "KlyroDebugger"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
)
