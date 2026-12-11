// Offline check that ncp_safe_sprintf.h truncates instead of failing fast.
// Build (x64 Developer prompt):  cl /nologo /EHsc safe_string_test.cpp
// Run: safe_string_test.exe  -> prints the truncated strings, exit code 0 when every result is correct.
// Without the header, each of these calls would hit the CRT invalid-parameter handler and abort.
#include "../../proxy_d3d9/src/ncp_safe_sprintf.h"
#include <string.h>

int main()
{
    char a[8];  strcpy_s(a, "0123456789ABC");           // array form, overflows
    char b[8] = "abc"; strcat_s(b, "defghijkl");        // append overflows
    char c[8];  sprintf_s(c, "%s", "0123456789");       // formatted write overflows
    char d[8];  strcpy_s(d, sizeof(d), "xyz");          // explicit-size form, fits
    printf("%s|%s|%s|%s\n", a, b, c, d);
    const bool ok = strlen(a) == 7 && strlen(b) == 7 && strlen(c) == 7 && strcmp(d, "xyz") == 0;
    return ok ? 0 : 1;
}
