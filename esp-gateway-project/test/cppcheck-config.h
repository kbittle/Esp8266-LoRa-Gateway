/*
 * Passed to cppcheck with --include (see the cppcheck target in the Makefile); not used
 * by any build.
 *
 * GCC asm labels such as
 *     extern const uint8_t index_html_start[] asm("_binary_index_html_start");
 * only rename the symbol for the linker. cppcheck 2.19+ (Ubuntu 26.04, GitHub's
 * ubuntu-latest) reports them as a syntax error and stops checking the file, in any
 * --std mode and with either spelling, so they are removed before analysis.
 */
#define asm(name)
#define __asm__(name)
