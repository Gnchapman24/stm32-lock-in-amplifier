# Firmware for the STM32G474 lock-in amplifier (decisions D17, D32, D36, D37).
#
# One project, two builds, chosen by the preset:
#   target  cross-compiles the firmware for the MCU (cmake/arm-gcc.cmake)
#   host    builds the hardware-free modules in src/lib for the PC and runs
#           their unit tests with CTest
#
#   cmake --preset target && cmake --build --preset target
#   cmake --build --preset target --target flash        # program the Nucleo
#   cmake --preset host && cmake --build --preset host && ctest --preset host

cmake_minimum_required(VERSION 3.25)

if(CMAKE_TOOLCHAIN_FILE)
    project(lockin_firmware C ASM)
else()
    project(lockin_firmware C)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)                 # gnu11: inline asm, __attribute__
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Warnings for our own code only; the vendored files are compiled as they are.
set(LOCKIN_WARNINGS -Wall -Wextra -Wshadow -Wdouble-promotion -Wundef -Wstrict-prototypes)
option(LOCKIN_WERROR "Treat warnings in our own code as errors" ON)
if(LOCKIN_WERROR)
    list(APPEND LOCKIN_WARNINGS -Werror)
endif()

# Hardware-free modules: built for both the MCU and the PC.
set(LIB_SOURCES
    src/lib/capture_frame.c
    src/lib/cordic_check.c
    src/lib/crc32.c
    src/lib/dac_buf.c
    src/lib/demod.c
    src/lib/lockin.c
    src/lib/meas.c
)

if(CMAKE_CROSSCOMPILING)
    # ------------------------------------------------------------------ target
    # HSE is the default since bring-up (D19): HSI16 measured about +200..+400 ppm and drifting.
    # If the crystal fails to start, clock_init() falls back to HSI16 and reports it.
    option(LOCKIN_USE_HSE "Clock the PLL from the 24 MHz HSE crystal (OFF = HSI16, D19)" ON)
    option(LOCKIN_NO_PLL  "Bring-up: stay on HSI16 at 16 MHz, never start the PLL" OFF)

    # Firmware version from git, refreshed at build time (rewrites header only on change).
    set(FW_VERSION_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/fw_version.h")
    add_custom_target(fw_version ALL
        COMMAND ${CMAKE_COMMAND}
            -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
            -DOUT_FILE=${FW_VERSION_HEADER}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_version.cmake
        BYPRODUCTS ${FW_VERSION_HEADER}
        COMMENT "Updating fw_version.h")

    set(TP ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
    set(LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/linker/stm32g474re_flash.ld)

    add_library(vendor OBJECT
        ${TP}/cmsis_device_g4/Source/startup_stm32g474xx.s
        ${TP}/cmsis_device_g4/Source/system_stm32g4xx.c
    )
    target_include_directories(vendor PUBLIC
        ${TP}/cmsis_core/Include
        ${TP}/cmsis_device_g4/Include
        ${TP}/stm32g4xx_ll/Inc
    )
    target_compile_definitions(vendor PUBLIC
        STM32G474xx
        HSE_VALUE=24000000U                   # X3 crystal on NUCLEO-G474RE (must match HSE_HZ)
        USER_VECT_TAB_ADDRESS                 # SystemInit sets VTOR = start of flash
    )

    add_executable(lockin
        ${LIB_SOURCES}
        src/bsp/adc_in.c
        src/bsp/clock.c
        src/bsp/cordic.c
        src/bsp/crc_hw.c
        src/bsp/dac_out.c
        src/bsp/fault.c
        src/bsp/gpio.c
        src/bsp/sample_clock.c
        src/bsp/serial_port.c
        src/bsp/syscalls.c
        src/bsp/tick.c
        src/app/capture.c
        src/app/lockin_app.c
        src/app/main.c
        src/app/mot.c
        src/app/telemetry.c
    )
    set_target_properties(lockin PROPERTIES SUFFIX ".elf")
    add_dependencies(lockin fw_version)
    target_include_directories(lockin PRIVATE
        src/lib src/bsp src/app
        ${CMAKE_CURRENT_BINARY_DIR}/generated)
    target_compile_options(lockin PRIVATE ${LOCKIN_WARNINGS})
    target_compile_definitions(lockin PRIVATE
        LOCKIN_USE_HSE=$<BOOL:${LOCKIN_USE_HSE}>
        LOCKIN_NO_PLL=$<BOOL:${LOCKIN_NO_PLL}>
    )
    target_link_libraries(lockin PRIVATE vendor m)   # libm: hypotf/atan2f in meas.c (D42)
    target_link_options(lockin PRIVATE
        -T${LINKER_SCRIPT}
        -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/lockin.map
        -Wl,--no-warn-rwx-segments
    )
    set_target_properties(lockin PROPERTIES LINK_DEPENDS ${LINKER_SCRIPT})

    add_custom_command(TARGET lockin POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:lockin> lockin.bin
        COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:lockin> lockin.hex
        COMMAND ${CMAKE_SIZE} $<TARGET_FILE:lockin>
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "lockin.bin / lockin.hex"
        VERBATIM)

    # Flashing (D36): STM32_Programmer_CLI, from PATH or an STM32CubeIDE install.
    file(GLOB _cubeide_programmers
        "C:/ST/STM32CubeIDE_*/STM32CubeIDE/plugins/*cubeprogrammer*/tools/bin"
        "/opt/st/stm32cubeide_*/plugins/*cubeprogrammer*/tools/bin")
    find_program(STM32_PROGRAMMER_CLI STM32_Programmer_CLI
        HINTS ${_cubeide_programmers}
        DOC "Path to STM32_Programmer_CLI (used by the flash target)")
    set(LOCKIN_STLINK_SN "" CACHE STRING "Optional ST-LINK USB serial number for flash target")
    if(STM32_PROGRAMMER_CLI)
        set(_swd_connect port=SWD mode=UR)
        if(LOCKIN_STLINK_SN)
            list(APPEND _swd_connect "sn=${LOCKIN_STLINK_SN}")
        endif()
        add_custom_target(flash
            COMMAND ${STM32_PROGRAMMER_CLI} -c ${_swd_connect} -w $<TARGET_FILE:lockin> -v -rst
            DEPENDS lockin
            USES_TERMINAL
            COMMENT "Programming the Nucleo over SWD (connect under reset)")
    else()
        message(STATUS "STM32_Programmer_CLI not found: no 'flash' target "
                       "(set -DSTM32_PROGRAMMER_CLI=<path>)")
    endif()

else()
    # -------------------------------------------------------------------- host
    option(LOCKIN_SANITIZE "Build host C tests with ASan + UBSan" OFF)
    set(LOCKIN_SAN_FLAGS "")
    if(LOCKIN_SANITIZE)
        set(LOCKIN_SAN_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=all)
    endif()

    enable_testing()
    add_library(lockin_lib STATIC ${LIB_SOURCES})
    target_include_directories(lockin_lib PUBLIC src/lib)
    target_compile_options(lockin_lib PRIVATE ${LOCKIN_WARNINGS} ${LOCKIN_SAN_FLAGS})
    target_link_options(lockin_lib PUBLIC ${LOCKIN_SAN_FLAGS})
    add_subdirectory(tests)
endif()
