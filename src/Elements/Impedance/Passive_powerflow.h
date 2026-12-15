#ifndef PASSIVE_POWERFLOW_H
#define PASSIVE_POWERFLOW_H

/**
 * @file Passive_powerflow.h
 * @brief OPF branch data of the simple two-terminal elements (resistor, inductor, capacitor, switch).
 *
 * The OPF builder (PowerFlow::make_Passive) uses the row for a series branch between two buses or
 * for a shunt to ground at one bus. "open" = 1 means no current at the power-flow frequency
 * (a capacitor on a DC network, an open switch); r = x = 0 is a short circuit, which the builder
 * replaces by a small impedance.
 */

#include <complex>
#include <map>
#include <string>

#include "core/Location.h"

inline bool passiveIsDc(const std::string& location) {
    return location.size() >= 2 && (location[0] == 'D' || location[0] == 'd')
        && (location[1] == 'C' || location[1] == 'c');
}

/**
 * @param Z_ac Series impedance at the network frequency [Ohm] (0 = short).
 * @param open_ac No current at the network frequency.
 * @param R_dc Resistance at DC [Ohm] (0 = short).
 * @param open_dc No current at DC.
 */
inline void fillPassivePowerFlow(std::map<std::string, double>& row, std::map<std::string, double>& g,
    const std::string& location, std::complex<double> Z_ac, bool open_ac, double R_dc, bool open_dc,
    const std::map<std::string, double>& opf_info)
{
    const bool dc = passiveIsDc(location);
    row["grid"] = locationAreaNumber(location);
    row["b"] = 0.0;
    if (dc ? open_dc : open_ac) {
        row["open"] = 1.0;
        return;
    }
    if (dc) {
        row["r"] = R_dc / g["DCZbase"];
        row["x"] = 0.0;
    }
    else {
        row["transformer"] = 0;
        row["tap"] = 1.0;
        row["shift"] = 0.0;
        row["r"] = Z_ac.real() / g["ACZbase"];
        row["x"] = Z_ac.imag() / g["ACZbase"];
    }
    for (const auto& [key, value] : opf_info)
        row[key] = value;
}

#endif
