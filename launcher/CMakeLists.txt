add_executable(launcher
    main.c
    app_store.c
)
target_link_libraries(launcher PRIVATE hardware_clocks
    amoled_board
    amoled_sd
    hardware_flash
    pico_bootrom
)
pico_set_program_name(launcher "AMOLED launcher")
pico_set_program_version(launcher "0.1")
pico_enable_stdio_usb(launcher 1)
pico_enable_stdio_uart(launcher 0)
pico_add_extra_outputs(launcher)

# The launcher must stay below the slot-info sector at 0x1FF000.
target_link_options(launcher PRIVATE -Wl,--print-memory-usage)
target_compile_options(launcher PRIVATE -Wall -Wextra -Wno-unused-parameter)
