#ifndef HARMONY_CORE_LOCATION_H
#define HARMONY_CORE_LOCATION_H

/**
 * @file Location.h
 * @brief Area number of a location string ("AC1", "AC12", "DC3", "AC10_DC2").
 */

#include <cctype>
#include <string>

/**
 * @brief Number of the AC or DC area in a location string: the digits after the two-letter prefix,
 * up to the first non-digit ("AC12" -> 12, "AC10_DC2" -> 10, "DC3" -> 3). Returns 1 when there are none.
 */
inline int locationAreaNumber(const std::string& location)
{
    int n = 0;
    bool any = false;
    for (size_t i = 2; i < location.size() && std::isdigit(static_cast<unsigned char>(location[i])); ++i) {
        n = 10 * n + (location[i] - '0');
        any = true;
    }
    return any ? n : 1;
}

#endif
