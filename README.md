# uscope_firmware

Bare-metal firmware for the Zynq UltraScale+ RPU (Cortex-R5F), loaded from
Linux through remoteproc.

## Toolchain

Any `arm-none-eabi` GCC that ships newlib. The C library is taken from the
compiler's own sysroot, so nothing else needs installing. Any of these works:

- [Arm GNU Toolchain](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads)
  (`arm-none-eabi`): recommended. It includes newlib and newlib-nano.
- Distro packages, e.g. Debian/Ubuntu: `gcc-arm-none-eabi libnewlib-arm-none-eabi`
- The toolchain bundled with Vitis (`armr5-none-eabi-`, no newlib-nano)

You also need CMake ≥ 3.25 and Ninja.

## Building

With the compiler in `PATH`:

```sh
cmake --preset r5
cmake --build --preset r5
```

This builds one firmware per RPU core, `build/uscope_firmware_r5_0.elf` and
`build/uscope_firmware_r5_1.elf`. Each is compiled with `R5_CORE` set to its
core number.

The `r5-nano` preset links newlib-nano instead (`build-nano/`).

By default the whole program runs from the core's TCM (64 KiB code, 64 KiB
data and stacks). The `r5-ddr` preset (`-DR5_DDR=ON`, `build-ddr/`) puts code
and data in the core's 8 MB DDR carve-out instead: `0x09800000` for R5_0,
`0x0A000000` for R5_1. Only the vectors, boot code, stacks and what is marked
`TCM_CODE` / `TCM_DATA` (`src/hal/tcm.h`) stay in TCM. This build needs those
carve-outs in the device tree, as `no-map` `reserved-memory` regions listed
in each core's remoteproc `memory-region`; without them remoteproc cannot
load the DDR segments. See `docs/internals/memory.rst`.

The configure step prints the compiler, the newlib version and the library
variant it picked, and stops if the toolchain has no hard-float newlib for the
R5.

### Shared memory

`ucube_lkm` allocates each core's shared memory window when it loads, so the
firmware learns the address at run time: the module pushes it to the core in
an IPI message every time remoteproc starts the core, and again when the
module loads if the core is already running. For that the module needs each
core's remoteproc node in the uScope device tree node (`ucube,rproc`). See
`src/hal/ipi.h` for the messages. Nothing needs configuring at build time.

IPI messages are the management channel (the window, "a request is
waiting"); the application's own data goes through the window, as
`ipc_message`s (`src/core/ipc.h`) dispatched by type. Type 0 is a version
request, answered with the text `main()` sets with `set_version()` or the
git commit of the build, followed by `(TCM)` or `(DDR)` for where it runs.

### Using a compiler that is not in PATH

Set `R5_TOOLCHAIN_PATH` to its `bin/` directory, either as an environment
variable or in a `CMakeUserPresets.json` next to `CMakePresets.json`. That file
is git-ignored, so machine-specific paths stay out of the repo:

```json
{
    "version": 6,
    "configurePresets": [
        {
            "name": "r5-local",
            "inherits": "r5",
            "cacheVariables": { "R5_TOOLCHAIN_PATH": "/opt/arm-gnu-toolchain/bin" }
        }
    ],
    "buildPresets": [ { "name": "r5-local", "configurePreset": "r5-local" } ]
}
```

### IDEs

CLion, VS Code (CMake Tools) and Qt Creator read `CMakePresets.json` and
`CMakeUserPresets.json` directly: open the folder and pick the `r5` preset (or
your local one).

## Documentation

`docs/` is a Sphinx site: usage (the shared memory echo example) and a
detailed internals section (boot sequence, memory map, MPU, interrupts, the
IPI messages and the shared memory window, the event loop). It needs `sphinx-build`, the
packages in `docs/requirements.txt` and Graphviz (`dot`):

```sh
cmake --build --preset r5 --target docs     # -> build/docs/index.html
```

## Layout

- `src/app/`: each core's application and entry point. `r5_0.cpp` runs
  periodic tasks on a 1 ms tick (`uscope::Scheduler`, TTC3); `r5_1.cpp` is
  the foreground, driven by PL interrupts. Both create the
  `uscope::EventLoop`, register a handler per message type (`on_message`)
  and run it
- `src/core/`: `EventLoop` (C++), the background loop that owns the
  interrupt setup, the IPI messages and the shared memory window, and
  `Scheduler`, the periodic tasks
- `src/hal/`: drivers: GIC, IPI messages, shared memory window, TTC3 (tick
  and timestamp)
- `src/regs/`: register maps (`uscope::regs`), one header per peripheral:
  register blocks with a named bitfield per bit, addresses and interrupt IDs,
  checked against the reference manual's offsets and bit positions at compile
  time
- `src/runtime/`: C library and C++ runtime support. No allocation at run
  time: allocating code fails to link, and there is no heap. `panic()`: every
  fatal error, a System stack overflow included, stops the core and leaves a
  crash record and a log report
- `src/init/`: CPU startup, vectors, MPU and cache code, from the Xilinx
  standalone BSP (MIT), configured by hand through `r5_config.h`
- `Includes/`: headers for the above, plus `r5_config.h`, the hand-written
  build configuration
- `linker/`: linker scripts. `r5_0.ld`/`r5_1.ld` hold each core's memory
  map (its own TCM: code in ATCM, data/stacks in BTCM), `r5_0_ddr.ld`/
  `r5_1_ddr.ld` the same with code and data in the core's DDR carve-out
  (`R5_DDR=ON`, checked by `r5_ddr_checks.ld`), and all include
  `r5_sections.ld`, the shared section layout
- `third_party/`: vendored code, unmodified, each with its license and
  provenance. `printf/` is eyalroz/printf v6.4.0 (MIT), behind the standard
  `printf` family in `src/runtime/stdio.c`
- `cmake/toolchain-r5.cmake`: cross toolchain definition
