# Shared board support: AMOLED, touch, AXP2101, PCF85063, framebuffer graphics.
# Apps link against `amoled_board` to get the same drivers the launcher uses.
add_library(amoled_board INTERFACE)
pico_generate_pio_header(amoled_board ${CMAKE_CURRENT_LIST_DIR}/qspi.pio)
target_sources(amoled_board INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/board.c
    ${CMAKE_CURRENT_LIST_DIR}/i2c_bus.c
    ${CMAKE_CURRENT_LIST_DIR}/amoled.c
    ${CMAKE_CURRENT_LIST_DIR}/touch.c
    ${CMAKE_CURRENT_LIST_DIR}/axp2101.c
    ${CMAKE_CURRENT_LIST_DIR}/pcf85063.c
    ${CMAKE_CURRENT_LIST_DIR}/gfx.c
    ${CMAKE_CURRENT_LIST_DIR}/fonts_aa.c
    ${CMAKE_CURRENT_LIST_DIR}/syskeys.c
    ${CMAKE_CURRENT_LIST_DIR}/qmi8658.c
)
target_include_directories(amoled_board INTERFACE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(amoled_board INTERFACE
    pico_stdlib hardware_pio hardware_dma hardware_i2c hardware_gpio hardware_watchdog)

# TF card access (FatFs over SPI1) for apps that need it.
add_library(amoled_sd INTERFACE)
target_sources(amoled_sd INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/sd/hw_config.c
    ${CMAKE_CURRENT_LIST_DIR}/sd/sdcard.c
)
target_include_directories(amoled_sd INTERFACE ${CMAKE_CURRENT_LIST_DIR}/sd)
target_link_libraries(amoled_sd INTERFACE amoled_board no-OS-FatFS-SD-SDIO-SPI-RPi-Pico)

# Codec (ES8311): microphone recording and speaker playback.
add_library(amoled_audio INTERFACE)
pico_generate_pio_header(amoled_audio ${CMAKE_CURRENT_LIST_DIR}/audio.pio)
target_sources(amoled_audio INTERFACE ${CMAKE_CURRENT_LIST_DIR}/audio.c)
target_link_libraries(amoled_audio INTERFACE amoled_board hardware_pio hardware_dma hardware_clocks)
