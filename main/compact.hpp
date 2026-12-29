#pragma once
// Keep extra inlining out of the P4 XIP image for boot, configuration
// transactions, navigation and HTTP formatting. Acquisition, control and draw
// loops retain the normal optimization profile.
#if defined(ESP_PLATFORM) && defined(__GNUC__) && !defined(__clang__) && !defined(HC7_NO_COMPACT)
#define HC7_COMPACT __attribute__((optimize("Os")))
#else
#define HC7_COMPACT
#endif
