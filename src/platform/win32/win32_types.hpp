#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

// Evitar colisión de macros GDI con enum class BackdropMode::TRANSPARENT y ToolType::PASSTHROUGH
#ifdef TRANSPARENT
#undef TRANSPARENT
#endif
#ifdef PASSTHROUGH
#undef PASSTHROUGH
#endif