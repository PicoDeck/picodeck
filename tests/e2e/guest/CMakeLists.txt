# The UF2 guest the hardware tests install (guest.c, guest_save.c,
# ../test_uf2_guests_hw.py):
#
#   cmake -S tests/e2e/guest -B tests/e2e/guest/build && cmake --build tests/e2e/guest/build
#
# needs the Pico SDK (PICO_SDK_PATH) and writes them all to
# ../fixtures/uf2_guest/.  Like the native fixtures they are committed, so the
# hardware tests need no ARM toolchain: rebuild and commit them with
# their source.
cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pico2 CACHE STRING "Board")
set(PICO_PLATFORM rp2350-arm-s CACHE STRING "Platform")
set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type")
include(${CMAKE_CURRENT_LIST_DIR}/../../../pico_sdk_import.cmake)
project(uf2_test_guest C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

set(OUT ${CMAKE_CURRENT_LIST_DIR}/../fixtures/uf2_guest)

function(add_guest target source hold)
    add_executable(${target} ${source})
    pico_set_program_name(${target} "UF2 Test Guest")
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    target_compile_definitions(${target} PRIVATE
        GUEST_HOLD=${hold}
        USBD_PRODUCT="UF2 Test Guest"
        # The same source gives the same file.
        PICO_NO_BI_PROGRAM_BUILD_DATE=1
        # Nothing on the host can send it to BOOTSEL by accident: that skips
        # PicoDeck's boot, and so the lifting of the flash protection.
        PICO_STDIO_USB_ENABLE_RESET_VIA_BAUD_RATE=0
        PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE=0)
    target_link_libraries(${target} pico_stdlib hardware_watchdog)
    pico_enable_stdio_usb(${target} 1)
    pico_enable_stdio_uart(${target} 0)
    pico_add_uf2_output(${target})
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${OUT}
        COMMAND ${CMAKE_COMMAND} -E copy ${target}.uf2 ${OUT}/${target}.uf2)
endfunction()

add_guest(guest guest.c 0)
add_guest(guest_hold guest.c 1)  # never resets: for the reset button, by hand

# Saves to flash with the SDK's functions, unmodified: PicoDeck has to patch it.
add_guest(guest_save guest_save.c 0)
target_link_libraries(guest_save hardware_flash)
# Lets it carry on after the SDK's own assertion stops a bad call.
target_compile_definitions(guest_save PRIVATE PICO_PANIC_FUNCTION=guest_panic)
