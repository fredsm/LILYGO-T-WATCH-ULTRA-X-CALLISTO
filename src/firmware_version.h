#pragma once
// Bump for each firmware release. Build fingerprint is generated from source.
#define TWATCH_FW_NAME "13:37"
#define TWATCH_FW_VERSION "1.1.0"
#if !defined(TWATCH_BUILD_ID) && __has_include("firmware_build_generated.h")
#include "firmware_build_generated.h"
#endif
#ifndef TWATCH_BUILD_ID
#define TWATCH_BUILD_ID "unversioned"
#endif
#ifdef TWATCH_ADDON_SDK
#define TWATCH_FW_EDITION "sdk"
#else
#define TWATCH_FW_EDITION "standard"
#endif
