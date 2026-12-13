// Single source of truth for driver version and FT_DIAG default.
#pragma once

// FT_DIAG=1: diagnostic build (Trace/DbgPrintEx, RAM breadcrumbs, heartbeat
// thread, registry telemetry). FT_DIAG=0 (default): release build.
#ifndef FT_DIAG
#define FT_DIAG 0
#endif

#define FT_DRIVER_VERSION_MAJOR 1
#define FT_DRIVER_VERSION_MINOR 0
#define FT_DRIVER_VERSION_PATCH 16
#define FT_DRIVER_VERSION_BUILD 2
#define FT_DRIVER_VERSION_RC 1, 0, 16, 2
#define FT_DRIVER_VERSION_STR "1.0.16.2"
#define FT_DRIVER_VERSION_W L"1.0.16.2"

#if FT_DIAG
#define FT_DRIVER_VERSION_DIAG_STR "1.0.16.1-diag"
#define FT_DRIVER_VERSION_DIAG_W   L"1.0.16.1-diag"
#endif
