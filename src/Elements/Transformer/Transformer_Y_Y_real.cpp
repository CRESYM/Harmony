/**
 * @file Transformer_Y_Y_real.cpp
 * @brief Implementation of Wye-wye (Y-Y) real transformer topology.
 */
#include "Transformer_Y_Y_real.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// Constructor
TransformerYY_real::TransformerYY_real(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values)
    : Transformer_real(symbol, location, pins, values) {

}

// Destructor
TransformerYY_real::~TransformerYY_real() = default;
