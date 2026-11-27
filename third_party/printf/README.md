# printf (vendored)

Standalone `printf` implementation for embedded systems: no allocation, no
`FILE` layer, output through a callback.

- Upstream: https://github.com/eyalroz/printf
- Version: v6.4.0, commit 92c735948e33633b141209240b3e414b86b869bf
- License: MIT (`LICENSE`), Copyright (c) 2014 Marco Paland, (c) 2021 Eyal Rozenberg

`printf/printf.c` and `printf/printf.h` are copied unmodified from the
upstream `src/printf/`. The firmware's configuration is in
`src/runtime/printf_config.h`, and the standard function names (`printf`,
`snprintf`, `fprintf`...) are provided on top of it by
`src/runtime/stdio.c`.

To update: copy the two files from a newer release, update the version and
commit above, and check `printf_config.h` against the options in
`printf/printf.c`.
