/* Minimal test harness: no dependencies, prints each failure with file:line. */
#ifndef TEST_H
#define TEST_H
#include <stdio.h>
#include <string.h>
#include <stdint.h>

extern int g_test_failures;
extern int g_test_checks;
extern const char *g_test_name;

#define CHECK(cond) do { g_test_checks++; if (!(cond)) { g_test_failures++; \
    printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, g_test_name, #cond); } } while (0)

#define CHECK_INT(actual, expected) do { long long a_ = (long long)(actual), e_ = (long long)(expected); \
    g_test_checks++; if (a_ != e_) { g_test_failures++; \
    printf("  FAIL %s:%d [%s] %s == %lld, expected %lld\n", __FILE__, __LINE__, g_test_name, #actual, a_, e_); } } while (0)

#define CHECK_STR(actual, expected) do { const char *a_ = (actual), *e_ = (expected); g_test_checks++; \
    if (!((a_ == NULL && e_ == NULL) || (a_ && e_ && strcmp(a_, e_) == 0))) { g_test_failures++; \
    printf("  FAIL %s:%d [%s] %s == \"%s\", expected \"%s\"\n", __FILE__, __LINE__, g_test_name, #actual, \
           a_ ? a_ : "(null)", e_ ? e_ : "(null)"); } } while (0)

#define CHECK_MEM(actual, expected, n) do { g_test_checks++; if (memcmp((actual), (expected), (n)) != 0) { \
    g_test_failures++; printf("  FAIL %s:%d [%s] %s differs from %s (%zu bytes)\n", __FILE__, __LINE__, \
    g_test_name, #actual, #expected, (size_t)(n)); } } while (0)

/* A check that currently fails because of a known, documented firmware bug. It is
 * reported but does not fail the run - until the bug is fixed, when it fails so that
 * it gets turned into a normal CHECK. */
extern int g_test_known_bugs;
#define KNOWN_BUG(cond, why) do { g_test_checks++; if (cond) { g_test_failures++; \
    printf("  FAIL %s:%d [%s] known bug now fixed, change KNOWN_BUG to CHECK: %s\n", \
           __FILE__, __LINE__, g_test_name, #cond); } else { g_test_known_bugs++; \
    printf("  KNOWN BUG %s:%d [%s] %s\n", __FILE__, __LINE__, g_test_name, why); } } while (0)

#define RUN(fn) do { g_test_name = #fn; int before_ = g_test_failures; fn(); \
    printf("%s %s\n", g_test_failures == before_ ? "  ok  " : "  FAIL", #fn); } while (0)

#define TEST_DEFINE_GLOBALS int g_test_failures = 0; int g_test_known_bugs = 0; int g_test_checks = 0; const char *g_test_name = "";

#define TEST_SUMMARY(suite) (printf("%s: %d checks, %d failed, %d known bugs\n", suite, g_test_checks, \
    g_test_failures, g_test_known_bugs), \
    g_test_failures ? 1 : 0)

#endif
