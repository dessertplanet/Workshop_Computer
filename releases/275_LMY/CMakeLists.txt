# Dream Chord (card 275): CMake for a Workshop Computer program card.
# Included: ComputerCard.h (v0.4.0, MIT, Chris Johnson) and pico_sdk_import.cmake,
# both copied from Demonstrations+HelloWorlds/PicoSDK/ComputerCard/.
#
# Build in the repo's dev container:   cd releases/275_LMY && make
# (configures and builds into ./build/ and copies the .uf2 into ./UF2/)
cmake_minimum_required(VERSION 3.13)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

include(pico_sdk_import.cmake)
project(dream_chord C CXX ASM)
pico_sdk_init()

add_executable(dream_chord main.cpp)
target_include_directories(dream_chord PRIVATE ${CMAKE_CURRENT_LIST_DIR})

target_compile_options(dream_chord PRIVATE -Wdouble-promotion -Wfloat-conversion -Wall -Wextra)
target_link_options(dream_chord PRIVATE -Wl,--print-memory-usage)      # prints the RAM/flash table: check RAM < 100%
target_compile_definitions(dream_chord PRIVATE PICO_XOSC_STARTUP_DELAY_MULTIPLIER=64)   # works after a reset, not just on first flash
target_link_libraries(dream_chord pico_unique_id pico_stdlib pico_multicore pico_rand
	hardware_dma hardware_i2c hardware_pwm hardware_adc hardware_spi)
pico_enable_stdio_usb(dream_chord 0)            # USB serial interferes with the normalisation probe
pico_set_binary_type(dream_chord copy_to_ram)   # run from RAM: no flash-cache timing jitter
pico_add_extra_outputs(dream_chord)             # produces dream_chord.uf2
