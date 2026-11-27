# Cross toolchain for the Zynq UltraScale+ RPU (Cortex-R5F), bare metal.
#
# Any arm-none-eabi GCC that ships newlib works: the Arm GNU Toolchain, a
# distro's gcc-arm-none-eabi + libnewlib-arm-none-eabi, or the one bundled
# with Vitis (armr5-none-eabi-). The C library always comes from the
# compiler's own sysroot.
#
# By default the compiler is taken from PATH. To use another one, set
# R5_TOOLCHAIN_PATH (CMake cache variable or environment variable) to its
# bin/ directory, e.g. in a CMakeUserPresets.json, which is not committed.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

if(NOT R5_TOOLCHAIN_PATH AND DEFINED ENV{R5_TOOLCHAIN_PATH})
    set(R5_TOOLCHAIN_PATH "$ENV{R5_TOOLCHAIN_PATH}")
endif()
set(R5_TOOLCHAIN_PATH "${R5_TOOLCHAIN_PATH}" CACHE PATH
    "bin/ directory of the cross compiler (empty: search PATH)")
# try_compile runs this file again in a fresh project: hand the path over
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES R5_TOOLCHAIN_PATH)

# NAMES_PER_DIR: a compiler in R5_TOOLCHAIN_PATH wins over any name in PATH
find_program(R5_GCC NAMES arm-none-eabi-gcc armr5-none-eabi-gcc NAMES_PER_DIR
             HINTS ${R5_TOOLCHAIN_PATH} REQUIRED)
string(REGEX REPLACE "gcc$" "" R5_PREFIX "${R5_GCC}")

set(CMAKE_C_COMPILER   ${R5_GCC})
set(CMAKE_CXX_COMPILER ${R5_PREFIX}g++)
set(CMAKE_ASM_COMPILER ${R5_GCC})
set(CMAKE_OBJCOPY      ${R5_PREFIX}objcopy CACHE FILEPATH "")
set(CMAKE_SIZE         ${R5_PREFIX}size    CACHE FILEPATH "")

# Cortex-R5F, VFPv3-D16 with the hard-float ABI. In the *_INIT flags so
# compiler checks, newlib multilib selection and the link all agree.
#
# C and C++ are compiled to Thumb-2: about a third smaller than ARM code, at
# nearly the same speed on the R5. The assembly stays ARM: the vector table
# and the exception entry code must be, since the core takes exceptions in
# ARM state (SCTLR.TE = 0). Calls between the two switch state on their own
# (the linker turns BL into BLX where needed).
set(R5_CPU_FLAGS "-mcpu=cortex-r5 -mfpu=vfpv3-d16 -mfloat-abi=hard")
set(CMAKE_C_FLAGS_INIT   "${R5_CPU_FLAGS} -mthumb")
set(CMAKE_CXX_FLAGS_INIT "${R5_CPU_FLAGS} -mthumb")
set(CMAKE_ASM_FLAGS_INIT "${R5_CPU_FLAGS} -marm")

# No OS to run test executables on
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
