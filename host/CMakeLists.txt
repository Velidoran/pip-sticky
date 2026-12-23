# Linux build of the hardware-independent firmware code: unit tests and a
# screen renderer that writes PNGs, so UI work doesn't need a flash cycle.
#
#   cmake -S host -B host/build && cmake --build host/build && ctest --test-dir host/build
#   host/build/pip_render host/out
cmake_minimum_required(VERSION 3.16)
project(pip_host C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(FW_COMPONENTS ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/components)
file(GLOB PIP_CORE_SOURCES
    ${FW_COMPONENTS}/pip_gfx/*.cpp
    ${FW_COMPONENTS}/pip_gfx/fonts/*.cpp
    ${FW_COMPONENTS}/pip_input/*.cpp
    ${FW_COMPONENTS}/pip_state/*.cpp
    ${FW_COMPONENTS}/pip_pet/*.cpp
    ${FW_COMPONENTS}/pip_focus/*.cpp
    ${FW_COMPONENTS}/pip_social/*.cpp
    ${FW_COMPONENTS}/pip_notes/*.cpp
    ${FW_COMPONENTS}/pip_env/*.cpp
    ${FW_COMPONENTS}/pip_sudoku/*.cpp
    ${FW_COMPONENTS}/pip_backup/*.cpp
    ${FW_COMPONENTS}/pip_storage/record_file.cpp
    ${FW_COMPONENTS}/pip_net/wire.cpp
    ${FW_COMPONENTS}/pip_net/survey.cpp
    ${FW_COMPONENTS}/pip_net/listen.cpp
    ${FW_COMPONENTS}/pip_net/pcap.cpp
    ${FW_COMPONENTS}/pip_voice/voice.cpp
    ${FW_COMPONENTS}/pip_voice/extract.cpp
    ${FW_COMPONENTS}/pip_ui/*.cpp
    ${FW_COMPONENTS}/pip_books/*.cpp
)
# ble.cpp is the device's NimBLE service; the host builds only the Stage 1
# payload codec (stage1.cpp) and the encounter store (encounters.cpp).
list(REMOVE_ITEM PIP_CORE_SOURCES ${FW_COMPONENTS}/pip_social/ble.cpp)
# The device inflates with the ESP32-S3 ROM's tinfl; the host with zlib.
list(REMOVE_ITEM PIP_CORE_SOURCES ${FW_COMPONENTS}/pip_books/inflate_rom.cpp)
find_package(ZLIB REQUIRED)
# The device decodes JPEG covers with the ROM's TJpgDec; the host with libjpeg
# (libjpeg-turbo8-dev, or its .deb unpacked into PIP_JPEG_ROOT without root).
# Without it the host build has no covers and skips their tests.
list(REMOVE_ITEM PIP_CORE_SOURCES ${FW_COMPONENTS}/pip_books/jpeg_rom.cpp)
set(PIP_JPEG_ROOT $ENV{HOME}/.local/opt/libjpeg-dev/usr CACHE PATH "An unpacked libjpeg-turbo8-dev")
if(EXISTS ${PIP_JPEG_ROOT}/include/jpeglib.h AND NOT JPEG_INCLUDE_DIR)
    set(JPEG_INCLUDE_DIR ${PIP_JPEG_ROOT}/include)
    set(JPEG_LIBRARY ${PIP_JPEG_ROOT}/lib/${CMAKE_LIBRARY_ARCHITECTURE}/libjpeg.a)
endif()
find_package(JPEG)

# cJSON comes from the ESP-IDF install, the same copy the firmware uses.
if(DEFINED ENV{IDF_PATH})
    set(DEFAULT_IDF_PATH $ENV{IDF_PATH})
else()
    set(DEFAULT_IDF_PATH $ENV{HOME}/esp/esp-idf-v5.4.4)
endif()
set(IDF_PATH ${DEFAULT_IDF_PATH} CACHE PATH "ESP-IDF checkout providing cJSON")
set(CJSON_DIR ${IDF_PATH}/components/json/cJSON)
if(NOT EXISTS ${CJSON_DIR}/cJSON.c)
    message(FATAL_ERROR "cJSON not found under ${CJSON_DIR}; set -DIDF_PATH=<esp-idf checkout>")
endif()
add_library(cjson STATIC ${CJSON_DIR}/cJSON.c)
target_include_directories(cjson PUBLIC ${CJSON_DIR})
set_target_properties(cjson PROPERTIES LINKER_LANGUAGE C)

# Nayuki's QR library (C, MIT), vendored unmodified: its own target, without -Werror.
add_library(qrcodegen STATIC ${FW_COMPONENTS}/qrcodegen/qrcodegen.c)
target_include_directories(qrcodegen PUBLIC ${FW_COMPONENTS}/qrcodegen/include)

add_library(pip_core STATIC ${PIP_CORE_SOURCES})
target_include_directories(pip_core PUBLIC
    ${FW_COMPONENTS}/pip_gfx/include
    ${FW_COMPONENTS}/pip_input/include
    ${FW_COMPONENTS}/pip_state/include
    ${FW_COMPONENTS}/pip_pet/include
    ${FW_COMPONENTS}/pip_focus/include
    ${FW_COMPONENTS}/pip_social/include
    ${FW_COMPONENTS}/pip_notes/include
    ${FW_COMPONENTS}/pip_env/include
    ${FW_COMPONENTS}/pip_sudoku/include
    ${FW_COMPONENTS}/pip_backup/include
    ${FW_COMPONENTS}/pip_storage/include
    ${FW_COMPONENTS}/pip_voice/include
    ${FW_COMPONENTS}/pip_net/include
    ${FW_COMPONENTS}/pip_ui/include
    ${FW_COMPONENTS}/pip_books/include
)
target_link_libraries(pip_core PUBLIC cjson qrcodegen ZLIB::ZLIB)
if(JPEG_FOUND)
    target_link_libraries(pip_core PUBLIC JPEG::JPEG)
    target_compile_definitions(pip_core PRIVATE PIP_HAVE_LIBJPEG)
    if(EXISTS ${PIP_JPEG_ROOT}/include/${CMAKE_LIBRARY_ARCHITECTURE}/jconfig.h)
        target_include_directories(pip_core PRIVATE ${PIP_JPEG_ROOT}/include/${CMAKE_LIBRARY_ARCHITECTURE})
    endif()
else()
    message(STATUS "libjpeg not found: the host build has no book covers")
endif()
target_compile_options(pip_core PRIVATE -Wall -Wextra -Werror)

add_library(host_support STATIC png.cpp)
target_include_directories(host_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(host_support PUBLIC pip_core)

add_executable(pip_render render.cpp)
target_link_libraries(pip_render PRIVATE host_support)

# Writes firmware/components/pip_sudoku/packs.cpp; built without the packs it writes.
add_executable(pip_sudoku_gen sudoku_gen.cpp ${FW_COMPONENTS}/pip_sudoku/sudoku.cpp)
target_include_directories(pip_sudoku_gen PRIVATE ${FW_COMPONENTS}/pip_sudoku/include)
target_compile_options(pip_sudoku_gen PRIVATE -O2 -Wall -Wextra -Werror)

add_executable(pip_pwn pwn_tool.cpp)
target_link_libraries(pip_pwn PRIVATE pip_core)
target_compile_options(pip_pwn PRIVATE -Wall -Wextra -Werror)

add_executable(pip_tests tests.cpp)
target_link_libraries(pip_tests PRIVATE host_support)
target_compile_options(pip_tests PRIVATE -Wall -Wextra -Werror)
# test_target_ids reads the UI headers for every kTarget constant.
target_compile_definitions(pip_tests PRIVATE PIP_UI_HEADERS="${FW_COMPONENTS}/pip_ui/include/pip/ui")

# The book code: zip, XML, EPUB, TXT, the book text and page layout.
add_executable(pip_book_tests book_tests.cpp)
target_link_libraries(pip_book_tests PRIVATE host_support)
target_compile_options(pip_book_tests PRIVATE -Wall -Wextra -Werror)
if(JPEG_FOUND)
    # The tests make their own JPEGs to decode.
    target_compile_definitions(pip_book_tests PRIVATE PIP_HAVE_LIBJPEG)
    if(EXISTS ${PIP_JPEG_ROOT}/include/${CMAKE_LIBRARY_ARCHITECTURE}/jconfig.h)
        target_include_directories(pip_book_tests PRIVATE ${PIP_JPEG_ROOT}/include/${CMAKE_LIBRARY_ARCHITECTURE})
    endif()
endif()

# Prepares a real EPUB or TXT the way Pip does and renders its pages:
#   host/build/pip_book BOOK OUT_DIR [SIZE 0-3] [PAGE...]
add_executable(pip_book book_tool.cpp)
target_link_libraries(pip_book PRIVATE host_support)
target_compile_options(pip_book PRIVATE -Wall -Wextra -Werror)

enable_testing()
add_test(NAME pip_tests COMMAND pip_tests)
add_test(NAME pip_book_tests COMMAND pip_book_tests)
