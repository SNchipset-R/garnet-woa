// Copyright (c) Microsoft Corporation. All Rights Reserved.
// Copyright (c) Bingxing Wang. All Rights Reserved.
//
// Non-WPP trace shim: our Linux toolchain has no tracewpp/.tmh generator.
// Prints via DbgPrintEx instead of the original WPP macros; flag/level
// arguments are accepted for source compatibility but not filtered.

#pragma once

#define TRACE_LEVEL_NONE        0
#define TRACE_LEVEL_FATAL       1
#define TRACE_LEVEL_ERROR       2
#define TRACE_LEVEL_WARNING     3
#define TRACE_LEVEL_INFORMATION 4
#define TRACE_LEVEL_VERBOSE     5

#define TRACE_INIT       0
#define TRACE_REGISTRY    0
#define TRACE_HID         0
#define TRACE_PNP         0
#define TRACE_POWER       0
#define TRACE_SPB         0
#define TRACE_CONFIG      0
#define TRACE_REPORTING   0
#define TRACE_INTERRUPT   0
#define TRACE_SAMPLES     0
#define TRACE_OTHER       0
#define TRACE_IDLE        0
#define TRACE_DRIVER      0
#define TRACE_BREADCRUMB  0

#include <ftversion.h>

#if FT_DIAG
#define Trace(LEVEL, FLAGS, MSG, ...) \
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "FT3683Touch: " MSG "\n", ##__VA_ARGS__)
#else
// 1.0.11.0 release: compiled out (no format strings, no DbgPrintEx import).
// All call-site arguments are side-effect-free (audited P1).
#define Trace(LEVEL, FLAGS, MSG, ...) ((void)0)
#endif
