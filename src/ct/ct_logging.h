/*
 * ct_logging.h
 *
 * Copyright 2009-2026 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2026 Evgenii Gurianov <https://github.com/txe>
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
 * Changed for CherryTree DocModel in 2026
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 */

#pragma once

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#ifdef SHARED_FMT_SPDLOG
#include <spdlog/spdlog.h>
#include <fmt/core.h>
#include <fmt/printf.h>
#else // not SHARED_FMT_SPDLOG
#include "spdlog/spdlog.h"
#include "spdlog/fmt/bundled/core.h"
#include "spdlog/fmt/bundled/printf.h"
#endif // not SHARED_FMT_SPDLOG

#if FMT_VERSION >= 80000
#define CT_FMT_RUNTIME(format) fmt::runtime(format)
#else
#define CT_FMT_RUNTIME(format) (format)
#endif

#ifdef _WIN32
#ifdef ERROR
#undef ERROR
#endif
#ifdef DOUBLE_CLICK
#undef DOUBLE_CLICK
#endif
#endif

// Compatibility macro for fmt::runtime (introduced in fmt 8.0)
// For older versions, the format string can be passed directly
#if FMT_VERSION >= 80000
#    define FMT_RUNTIME(format_string) fmt::runtime(format_string)
#else
#    define FMT_RUNTIME(format_string) format_string
#endif
