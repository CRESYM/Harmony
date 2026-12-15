/**
 * @file Json.h
 * @brief nlohmann/json, protected against the byte_swap macro of FLINT.
 *
 * FLINT up to 3.1 (pulled in through SymEngine) defines a function-like macro byte_swap in longlong.h,
 * which breaks the member function of the same name in nlohmann/json. Include json through this header,
 * never <nlohmann/json.hpp> directly: it works with any FLINT version and any include order.
 */
#pragma once

#ifdef byte_swap
#undef byte_swap
#endif

#include <nlohmann/json.hpp>
