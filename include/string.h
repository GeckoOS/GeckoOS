#pragma once

// Freestanding <string.h> stand-in.
// The implementations live in kernel/sys/std.c and are declared in
// sys/std.h; this header just exposes them under the standard name.
#include <sys/std.h>
