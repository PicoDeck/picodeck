# libFuzzer targets, built from tests/unit/CMakeLists.txt with -DPICODECK_FUZZ=ON
# (see `make fuzz`).  Clang only: skipped with a warning when the compiler
# cannot link -fsanitize=fuzzer.
set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer")
set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=fuzzer")
check_c_source_compiles(
    "#include <stdint.h>
     #include <stddef.h>
     int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) { (void)d; (void)n; return 0; }"
    PICODECK_HAVE_LIBFUZZER)
unset(CMAKE_REQUIRED_FLAGS)
unset(CMAKE_REQUIRED_LINK_OPTIONS)

if(NOT PICODECK_HAVE_LIBFUZZER)
    message(WARNING "PICODECK_FUZZ=ON but ${CMAKE_C_COMPILER} has no libFuzzer "
                    "(-fsanitize=fuzzer); fuzz targets not built. Use clang.")
    return()
endif()

set(PICODECK_FUZZ_FLAGS -fsanitize=fuzzer,address,undefined
    -fno-sanitize-recover=all -fno-omit-frame-pointer)

# picodeck_fuzz_target(<name> SOURCES <files...> [INCLUDES <dirs...>])
function(picodeck_fuzz_target name)
    cmake_parse_arguments(F "" "" "SOURCES;INCLUDES" ${ARGN})
    add_executable(${name} ${CMAKE_CURRENT_SOURCE_DIR}/${name}.c ${F_SOURCES})
    target_include_directories(${name} PRIVATE ${PICODECK_ROOT}/src/os ${F_INCLUDES})
    target_compile_options(${name} PRIVATE ${PICODECK_FUZZ_FLAGS})
    target_link_options(${name} PRIVATE ${PICODECK_FUZZ_FLAGS})
endfunction()

picodeck_fuzz_target(fuzz_elf_plan SOURCES ${PICODECK_ROOT}/src/os/elf_plan.c)
picodeck_fuzz_target(fuzz_uf2_plan SOURCES ${PICODECK_ROOT}/src/os/uf2_plan.c)
picodeck_fuzz_target(fuzz_uf2_patch SOURCES ${PICODECK_ROOT}/src/os/uf2_patch.c
                     INCLUDES ${PICODECK_ROOT}/tests/unit)
picodeck_fuzz_target(fuzz_uf2_stub SOURCES ${PICODECK_ROOT}/src/os/uf2_stub.c
                     ${PICODECK_ROOT}/src/os/uf2_plan.c
                     INCLUDES ${PICODECK_ROOT}/tests/unit)
picodeck_fuzz_target(fuzz_app_manifest SOURCES ${PICODECK_ROOT}/src/os/app_manifest.c)
picodeck_fuzz_target(fuzz_fs_grant SOURCES ${PICODECK_ROOT}/src/os/fs_path.c ${PICODECK_ROOT}/src/os/mv_path.c)
picodeck_fuzz_target(fuzz_file_types
                     SOURCES ${PICODECK_ROOT}/src/os/file_types.c ${PICODECK_ROOT}/src/os/app_manifest.c
                             ${PICODECK_ROOT}/tests/unit/fakes/sdcard_fake.c
                             ${PICODECK_ROOT}/tests/unit/fakes/umm_fake.c
                     INCLUDES ${PICODECK_ROOT}/simulator/stubs ${PICODECK_ROOT}/src/drivers)
picodeck_fuzz_target(fuzz_wav SOURCES ${PICODECK_ROOT}/src/drivers/wav.c INCLUDES ${PICODECK_ROOT}/src/drivers)
picodeck_fuzz_target(fuzz_qoa SOURCES ${PICODECK_ROOT}/src/drivers/qoa.c
                     INCLUDES ${PICODECK_ROOT}/src/drivers ${PICODECK_ROOT}/simulator/stubs)
picodeck_fuzz_target(fuzz_hid_pad SOURCES ${PICODECK_ROOT}/src/drivers/hid_pad.c
                     ${PICODECK_ROOT}/src/drivers/pad_source.c
                     INCLUDES ${PICODECK_ROOT}/src/drivers)
picodeck_fuzz_target(fuzz_chargrid_text
                     SOURCES ${PICODECK_ROOT}/src/os/chargrid.c ${PICODECK_ROOT}/src/os/chargrid_shapes.c
                             ${PICODECK_ROOT}/src/os/color256.c
                             ${PICODECK_ROOT}/src/os/chargrid_text.c ${PICODECK_ROOT}/src/os/text_wrap.c)
target_compile_definitions(fuzz_chargrid_text PRIVATE CG_MALLOC=malloc CG_FREE=free)
picodeck_fuzz_target(fuzz_charshader
                     SOURCES ${PICODECK_ROOT}/src/os/charshader_compile.c ${PICODECK_ROOT}/src/os/charshader_vm.c
                             ${PICODECK_ROOT}/src/os/chargrid.c ${PICODECK_ROOT}/src/os/chargrid_shapes.c
                             ${PICODECK_ROOT}/src/os/color256.c)
target_compile_definitions(fuzz_charshader PRIVATE CG_MALLOC=malloc CG_FREE=free)
target_compile_options(fuzz_charshader PRIVATE -ffp-contract=off)
target_link_libraries(fuzz_charshader PRIVATE m)
