cmake_minimum_required(VERSION 3.25)

# This is firmware for the R5 only: always cross compile with the R5
# toolchain (arm-none-eabi-gcc), never the host compiler, whether configured
# through a preset, a plain `cmake -B build` or an IDE.
if(NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/toolchain-r5.cmake
        CACHE FILEPATH "Cross toolchain file")
endif()

project(uscope_firmware C CXX ASM)

# C++ for the firmware's own code, without the parts that need runtime
# support on bare metal: no exceptions, no RTTI, no locks around statics
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options(
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
    $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
    $<$<COMPILE_LANGUAGE:CXX>:-fno-threadsafe-statics>
)

# Optimise for size by default (MinSizeRel: -Os -DNDEBUG): code lives in the
# core's 64 KiB of ATCM, and -O3 makes compiled code about half as large
# again for little speed on the R5. Hot functions can still ask for speed
# with __attribute__((optimize("O2"))).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE MinSizeRel CACHE STRING "Build type" FORCE)
endif()

# Catch a host compiler anyway (a stale build directory, or an IDE forcing its
# own compiler): the target triple must be arm-*-eabi.
execute_process(
    COMMAND ${CMAKE_C_COMPILER} -dumpmachine
    OUTPUT_VARIABLE R5_TARGET OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT R5_TARGET MATCHES "^arm.*-eabi")
    message(FATAL_ERROR
        "C compiler ${CMAKE_C_COMPILER} targets '${R5_TARGET}', not arm-none-eabi. "
        "Configure in a fresh build directory with "
        "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_CURRENT_SOURCE_DIR}/cmake/toolchain-r5.cmake "
        "(the default), and do not override CMAKE_C_COMPILER.")
endif()

# Startup and CPU support, from the Xilinx standalone BSP (MIT). Identical
# for both cores, so it is compiled once and linked into each firmware.
add_library(r5_startup OBJECT
    src/init/boot.S
    src/init/xil-crt0.S
    src/init/cpu_init.S
    src/init/asm_vectors.S
    src/init/vectors.c
    src/init/xil_exception.c
    src/init/mpu_r5.c
    src/init/xil_mpu_r5.c
    src/init/xil_cache.c
)
target_include_directories(r5_startup PUBLIC Includes)
target_compile_definitions(r5_startup PUBLIC ARMR5)
target_compile_options(r5_startup PUBLIC
    -ffunction-sections -fdata-sections
    $<$<COMPILE_LANGUAGE:C>:-Wall>
)

# printf from third_party/printf (eyalroz/printf, MIT), configured by
# src/runtime/printf_config.h. src/runtime/stdio.c puts the standard names on
# top of it.
add_library(r5_printf OBJECT third_party/printf/printf/printf.c)
target_include_directories(r5_printf PUBLIC third_party/printf src/runtime)
target_compile_definitions(r5_printf PUBLIC PRINTF_INCLUDE_CONFIG_H=1)
target_compile_options(r5_printf PRIVATE -ffunction-sections -fdata-sections)

# C library and C++ runtime support: no allocation at run time
# (src/runtime/no_alloc.c), system calls for a firmware without files, with
# stdout/stderr going to the log area of the shared memory window
# (src/runtime/syscalls.c), the standard printf family (src/runtime/stdio.c),
# and panic(), where every fatal error ends, with the stack guard
# (src/runtime/panic.c)
add_library(r5_runtime OBJECT
    src/runtime/no_alloc.c
    src/runtime/no_alloc_new.cpp
    src/runtime/syscalls.c
    src/runtime/stdio.c
    src/runtime/panic.c
)
target_include_directories(r5_runtime PRIVATE src/hal Includes)
target_compile_definitions(r5_runtime PRIVATE ARMR5)
target_link_libraries(r5_runtime PRIVATE r5_printf)
target_compile_options(r5_runtime PRIVATE
    -ffunction-sections -fdata-sections -Wall -Wextra
)

# Allocation functions wrapped to __wrap_<name>, which does not exist: a call
# from firmware code fails the link, naming the caller. The operator new names
# are the ARM EABI manglings (std::size_t is unsigned int, "j"): new, new[],
# each also with std::nothrow, std::align_val_t, and both.
set(R5_NO_ALLOC_SYMBOLS
    malloc calloc realloc memalign aligned_alloc posix_memalign
    _Znwj _Znaj
    _ZnwjRKSt9nothrow_t _ZnajRKSt9nothrow_t
    _ZnwjSt11align_val_t _ZnajSt11align_val_t
    _ZnwjSt11align_val_tRKSt9nothrow_t _ZnajSt11align_val_tRKSt9nothrow_t
)
list(TRANSFORM R5_NO_ALLOC_SYMBOLS PREPEND "-Wl,--wrap=" OUTPUT_VARIABLE R5_NO_ALLOC_LINK_OPTIONS)

# C library: newlib from the toolchain's own sysroot, picked by multilib to
# match the CPU flags. boot.S/xil-crt0.S are the startup code, so newlib's
# crt0 is left out (-nostartfiles), but crti/crtbegin/crtend/crtn are still
# needed: they provide _init/_fini, which __libc_init_array calls from
# xil-crt0.S. nosys.specs supplies stub syscalls (_write, _sbrk, ...) until
# there are real ones.
option(R5_NEWLIB_NANO "Link newlib-nano (smaller printf/malloc) instead of full newlib" OFF)

separate_arguments(_cpu_flags UNIX_COMMAND "${CMAKE_C_FLAGS}")

# Which library variant the compiler picks for our flags. It must be a
# hard-float one, or libc/libm would not match our calling convention.
execute_process(
    COMMAND ${CMAKE_C_COMPILER} ${_cpu_flags} -print-multi-directory
    OUTPUT_VARIABLE R5_MULTILIB OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT R5_MULTILIB MATCHES "hard")
    message(FATAL_ERROR
        "${CMAKE_C_COMPILER} has no hard-float library variant for "
        "'${CMAKE_C_FLAGS}' (it picked '${R5_MULTILIB}'). Use a toolchain "
        "whose newlib is built for Cortex-R/v7 hard float, e.g. the Arm GNU Toolchain.")
endif()

# newlib version, read from the toolchain's headers
file(WRITE ${CMAKE_BINARY_DIR}/newlib_version.c "#include <_newlib_version.h>\n")
execute_process(
    COMMAND ${CMAKE_C_COMPILER} ${_cpu_flags} -E -dM ${CMAKE_BINARY_DIR}/newlib_version.c
    OUTPUT_VARIABLE _newlib_defs ERROR_QUIET)
if(NOT _newlib_defs MATCHES "#define _NEWLIB_VERSION \"([^\"]+)\"")
    message(FATAL_ERROR "${CMAKE_C_COMPILER} does not ship newlib (no _newlib_version.h)")
endif()
set(R5_NEWLIB_VERSION ${CMAKE_MATCH_1})

if(R5_NEWLIB_NANO)
    execute_process(
        COMMAND ${CMAKE_C_COMPILER} ${_cpu_flags} -print-file-name=libc_nano.a
        OUTPUT_VARIABLE _nano OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT IS_ABSOLUTE "${_nano}")
        message(FATAL_ERROR "R5_NEWLIB_NANO is ON but this toolchain has no newlib-nano "
                            "for '${R5_MULTILIB}'")
    endif()
    set(_libc_name "newlib-nano")
else()
    set(_libc_name "newlib")
endif()

message(STATUS "R5 compiler: ${CMAKE_C_COMPILER} (GCC ${CMAKE_C_COMPILER_VERSION})")
message(STATUS "R5 C library: ${_libc_name} ${R5_NEWLIB_VERSION}, variant ${R5_MULTILIB}")

foreach(_crt crti crtbegin crtend crtn)
    execute_process(
        COMMAND ${CMAKE_C_COMPILER} ${_cpu_flags} -print-file-name=${_crt}.o
        OUTPUT_VARIABLE CRT_${_crt} OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT IS_ABSOLUTE "${CRT_${_crt}}")
        message(FATAL_ERROR "toolchain has no ${_crt}.o for: ${CMAKE_C_FLAGS}")
    endif()
endforeach()

# The crt objects must sit around everything else on the link line. The
# firmware links as C++ (it has C++ sources); the C rule is kept for C-only
# targets.
foreach(_lang C CXX)
    set(CMAKE_${_lang}_LINK_EXECUTABLE
        "<CMAKE_${_lang}_COMPILER> <FLAGS> <CMAKE_${_lang}_LINK_FLAGS> <LINK_FLAGS> ${CRT_crti} ${CRT_crtbegin} <OBJECTS> -o <TARGET> <LINK_LIBRARIES> ${CRT_crtend} ${CRT_crtn}")
endforeach()

# One firmware per RPU core: uscope_firmware_r5_<core>.elf, linked with
# linker/r5_<core>.ld and built with R5_CORE=<core>
set(R5_LINKER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/linker)

# Where the program goes. OFF: entirely in the core's TCM (64 KiB code, 64 KiB
# data and stacks). ON: code and data in the core's 8 MB DDR carve-out (rproc0
# / rproc1 in the device tree), 4 MB for code and 4 MB for data, with only the
# vectors, boot code, stacks and what is marked TCM_CODE / TCM_DATA (tcm.h)
# left in TCM. Linked with linker/r5_<core>_ddr.ld.
option(R5_DDR "Put code and data in the core's DDR carve-out instead of TCM" OFF)
if(R5_DDR)
    set(R5_LINKER_SUFFIX _ddr)
    set(R5_EXTRA_LINKER_SCRIPTS ${R5_LINKER_DIR}/r5_ddr_checks.ld)
    message(STATUS "R5 memory: code and data in DDR (R5_DDR=ON)")
else()
    set(R5_LINKER_SUFFIX "")
    set(R5_EXTRA_LINKER_SCRIPTS "")
    message(STATUS "R5 memory: TCM only")
endif()

# The source tree's git version (git describe --always --dirty), for the
# IPC_MSG_VERSION reply. Regenerated at every build, rewritten only when it
# changes; also once now, so the header exists for IDEs.
find_package(Git QUIET)
set(R5_GIT_VERSION_HEADER ${CMAKE_BINARY_DIR}/generated/git_version.h)
set(_git_version_cmd ${CMAKE_COMMAND} -DGIT=${GIT_EXECUTABLE}
    -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${R5_GIT_VERSION_HEADER}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/git_version.cmake)
execute_process(COMMAND ${_git_version_cmd})
add_custom_target(git_version
    COMMAND ${_git_version_cmd}
    BYPRODUCTS ${R5_GIT_VERSION_HEADER}
    VERBATIM)

function(add_r5_firmware core)
    set(tgt uscope_firmware_r5_${core})
    set(script ${R5_LINKER_DIR}/r5_${core}${R5_LINKER_SUFFIX}.ld)

    add_executable(${tgt}
        # The core's application: R5_0 the periodic tasks, R5_1 the foreground
        src/app/r5_${core}.cpp
        src/core/event_loop.cpp
        src/core/scheduler.cpp
        src/core/supervisor.cpp
        src/core/heartbeat.c
        # Per-core: the IPI channel and GIC routing depend on R5_CORE
        src/hal/gic.c
        src/hal/irq_nested.S
        src/hal/ipi.cpp
        src/hal/shm.c
        src/hal/shm_log.c
        src/hal/ttc.cpp
        src/hal/fiq.cpp
        src/hal/rtc.cpp
        src/hal/wdt.cpp
    )
    target_include_directories(${tgt} PRIVATE src src/core src/hal ${CMAKE_BINARY_DIR}/generated)
    add_dependencies(${tgt} git_version)
    target_compile_options(${tgt} PRIVATE -Wall -Wextra)
    # R5_CORE: which core. R5_DDR: 1 if the image is linked into the core's
    # DDR carve-out, 0 if it runs from TCM (the version reply says which).
    target_compile_definitions(${tgt} PRIVATE R5_CORE=${core} R5_DDR=$<BOOL:${R5_DDR}>)
    target_link_libraries(${tgt} PRIVATE r5_startup r5_runtime r5_printf m)
    set_target_properties(${tgt} PROPERTIES
        SUFFIX .elf
        LINK_DEPENDS "${script};${R5_LINKER_DIR}/r5_sections.ld;${R5_EXTRA_LINKER_SCRIPTS}"
    )
    target_link_options(${tgt} PRIVATE
        -L${R5_LINKER_DIR}              # for INCLUDE r5_sections.ld, r5_ddr_checks.ld
        -T ${script}
        -nostartfiles
        $<$<BOOL:${R5_NEWLIB_NANO}>:--specs=nano.specs>
        --specs=nosys.specs
        -Wl,--gc-sections
        # R5_0's tasks run on the System stack, with the background: 16 KiB
        # instead of the default 8. The IRQ stack holds two nested interrupt
        # frames (the tick and one preempting a task): 2 KiB instead of 1.
        $<$<EQUAL:${core},0>:-Wl,--defsym=_STACK_SIZE=0x4000>
        $<$<EQUAL:${core},0>:-Wl,--defsym=_IRQ_STACK_SIZE=0x800>
        -Wl,-Map=$<TARGET_FILE_DIR:${tgt}>/${tgt}.map
        ${R5_NO_ALLOC_LINK_OPTIONS}
    )
    add_custom_command(TARGET ${tgt} POST_BUILD
        COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${tgt}>
        VERBATIM)
endfunction()

add_r5_firmware(0)
add_r5_firmware(1)

# Documentation (docs/, Sphinx + Graphviz): cmake --build <dir> --target docs
find_program(SPHINX_BUILD sphinx-build)
if(SPHINX_BUILD)
    add_custom_target(docs
        COMMAND ${SPHINX_BUILD} -b html -q ${CMAKE_CURRENT_SOURCE_DIR}/docs
                ${CMAKE_BINARY_DIR}/docs
        COMMENT "Building the documentation in ${CMAKE_BINARY_DIR}/docs"
        VERBATIM)
endif()
