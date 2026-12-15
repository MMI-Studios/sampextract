cmake_minimum_required(VERSION 3.24)
project(SampExtract VERSION 0.1.0 LANGUAGES C CXX)

include(FetchContent)
set(BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC ON CACHE BOOL "" FORCE)
set(BUILD_LITE OFF CACHE BOOL "" FORCE)
set(WITH_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(LIBXMP_DISABLE_DEPACKERS ON CACHE BOOL "" FORCE)
set(LIBXMP_DISABLE_PROWIZARD ON CACHE BOOL "" FORCE)
set(SAMPEXTRACT_LIBXMP_ARCHIVE "" CACHE FILEPATH "Optional offline libxmp archive (verified against pinned SHA-256)")
set(libxmp_url https://codeload.github.com/libxmp/libxmp/tar.gz/1e0812137e4f9e15cc026c0c75af82d71d3cb5ad)
if(SAMPEXTRACT_LIBXMP_ARCHIVE)
    set(libxmp_url "${SAMPEXTRACT_LIBXMP_ARCHIVE}")
endif()
FetchContent_Declare(libxmp
    URL "${libxmp_url}"
    URL_HASH SHA256=f2ee83c3ec146d5024bcba2a094ba9cf48eebbf9518bca02cf2e7cb139889a43
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(libxmp)

add_executable(sampextract src/main.cpp src/extract.cpp)
target_compile_features(sampextract PRIVATE cxx_std_17)
target_link_libraries(sampextract PRIVATE libxmp::xmp_static)
target_compile_definitions(sampextract PRIVATE SAMPEXTRACT_VERSION="${PROJECT_VERSION}")
if(MSVC)
    target_compile_options(sampextract PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(sampextract PRIVATE -Wall -Wextra -Wpedantic)
endif()
install(TARGETS sampextract RUNTIME DESTINATION bin)
install(FILES THIRD_PARTY_NOTICES.md DESTINATION share/sampextract)

include(CTest)
if(BUILD_TESTING)
    add_executable(text_encoding_test tests/text_encoding.cpp)
    target_compile_features(text_encoding_test PRIVATE cxx_std_17)
    target_include_directories(text_encoding_test PRIVATE src)
    add_test(NAME text_encoding COMMAND text_encoding_test)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME extraction COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.py" "$<TARGET_FILE:sampextract>")
endif()
