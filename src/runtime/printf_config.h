/*
 * printf_config.h - configuration of the vendored printf
 * (third_party/printf, eyalroz/printf v6.4.0)
 *
 * Read by printf.c and printf.h when PRINTF_INCLUDE_CONFIG_H is 1 (set by
 * CMakeLists.txt). The options are described at the top of printf.c.
 */

#ifndef PRINTF_CONFIG_H_
#define PRINTF_CONFIG_H_

/* %f, %F: on. Formatted without allocating, on the R5F's double-precision FPU */
#define PRINTF_SUPPORT_DECIMAL_SPECIFIERS           1
/* %e, %E, %g, %G: on */
#define PRINTF_SUPPORT_EXPONENTIAL_SPECIFIERS       1
/* %n writes the character count through a pointer argument: off */
#define PRINTF_SUPPORT_WRITEBACK_SPECIFIER          0
/* %I8, %I16... (Microsoft): off */
#define PRINTF_SUPPORT_MSVC_STYLE_INTEGER_SPECIFIERS 0
/* %lld, %llu, %llx: on */
#define PRINTF_SUPPORT_LONG_LONG                    1
/* Floating point arithmetic in double: the R5F's FPU does double in hardware */
#define PRINTF_USE_DOUBLE_INTERNALLY                1

/*
 * Keep the library's own names (printf_, snprintf_, ...): src/runtime/stdio.c
 * provides the standard names on top of them, routed to the log.
 */
#define PRINTF_ALIAS_STANDARD_FUNCTION_NAMES_SOFT   0
#define PRINTF_ALIAS_STANDARD_FUNCTION_NAMES_HARD   0

/* Upstream defaults */
#define PRINTF_INTEGER_BUFFER_SIZE                  32
#define PRINTF_DECIMAL_BUFFER_SIZE                  32
#define PRINTF_DEFAULT_FLOAT_PRECISION              6
#define PRINTF_MAX_INTEGRAL_DIGITS_FOR_DECIMAL      9
#define PRINTF_LOG10_TAYLOR_TERMS                   4
#define PRINTF_CHECK_FOR_NUL_IN_FORMAT_SPECIFIER    1

#endif /* PRINTF_CONFIG_H_ */
