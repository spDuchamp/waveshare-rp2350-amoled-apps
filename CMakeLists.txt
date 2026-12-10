cmake_minimum_required(VERSION 3.13)

# Custom board header (16 MB flash, no LED on GPIO25).
set(PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_LIST_DIR}/boards)
set(PICO_BOARD waveshare_rp2350_touch_amoled_1_8 CACHE STRING "Board type")
set(PICO_PLATFORM rp2350-arm-s CACHE STRING "Platform")

include(pico_sdk_import.cmake)

project(rp2350_amoled_launcher C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_subdirectory(board)
add_subdirectory(third_party/no-OS-FatFS)
add_subdirectory(launcher)
add_subdirectory(apps/level)
add_subdirectory(apps/doodle)
add_subdirectory(apps/recorder)
add_subdirectory(apps/gallery)
add_subdirectory(apps/alarm)
add_subdirectory(apps/stopwatch)
add_subdirectory(apps/timer)
add_subdirectory(apps/snake)
add_subdirectory(apps/maze)
add_subdirectory(apps/bird)
add_subdirectory(apps/tuner)
add_subdirectory(apps/metronome)
add_subdirectory(apps/dice)
