/**
 * @file Constants.h
 * @brief Central include hub for Harmony: math libraries, standard headers, and shared type aliases.
 *
 * Pulls in SymEngine (symbolic math) and Eigen (dense/sparse linear algebra).
 * Defines common `using` aliases for SymEngine and Eigen types used across the
 * codebase, and provides the `map2dense` helper for converting string-keyed
 * tables to Eigen matrices.
 *
 * Plotting (GLFW/ImGui/ImPlot), SUNDIALS, and Gurobi headers are included only
 * by the translation units that need them.
 */

#ifndef HARMONY_CORE_CONSTANTS_H
#define HARMONY_CORE_CONSTANTS_H

// SymEngine library for symbolic mathematics
#include <symengine/basic.h>
#include <symengine/symbol.h>
#include <symengine/add.h>
#include <symengine/mul.h>
#include <symengine/pow.h>
#include <symengine/real_double.h>
#include <symengine/eval_double.h>
#include <symengine/eval.h>
#include <symengine/functions.h>
#include <symengine/complex.h>
#include <symengine/complex_double.h>
#include <symengine/expression.h>
#include <symengine/symengine_config.h>
#include <symengine/matrix.h> // Ensure you include the necessary SymEngine headers
#include <symengine/subs.h>
#include <symengine/simplify.h>
#include <symengine/matrices/identity_matrix.h> // identity matrix
#include <symengine/matrices/matrix_mul.h> // matrix multiplications
#include <symengine/matrices/matrix_add.h>
#include <symengine/matrix_expressions.h>
#include <symengine/matrices/immutable_dense_matrix.h>
#include <symengine/polys/basic_conversions.h>
#include <symengine/printers.h>  // Correct header for printing
#include <symengine/real_mpfr.h>

// Eigen library for linear algebra
#include <Eigen/Dense>
#include <Eigen/Sparse>
#include <unsupported/Eigen/MatrixFunctions>
#include <unsupported/Eigen/NonLinearOptimization>
#include <unsupported/Eigen/NumericalDiff>

#define _USE_MATH_DEFINES // NOLINT(bugprone-reserved-identifier)
#include <math.h> 
#include <string>
#include <iostream>
#include <fstream>
#include <vector> // For handling matrices in multi-phase systems
#include <complex>
#include <stdexcept>
#include <tuple>
#include <variant>
#include <algorithm>
#include <sstream>
#include <thread>
#include <chrono>
#include <any>
#include <map>
#include <cctype> // Include the header for std::tolower
#include <regex>
#include <memory>  
#include <unordered_map>
#include <cmath>
#include <functional>
#include <iomanip>
#include <filesystem>
#include <set>
#include <mutex>
#include <atomic>
#include <deque>
#include <cstdlib>

/// pi (one definition for all translation units; also in unity builds)
inline constexpr double kPi = 3.14159265358979323846;

using SymEngine::RCP;
using SymEngine::Basic;
using SymEngine::DenseMatrix;
using SymEngine::integer;
using SymEngine::mul;
using SymEngine::symbol;
using SymEngine::one;
using SymEngine::ComplexDouble;
using SymEngine::map_basic_basic;
using SymEngine::real_double;
using SymEngine::minus_one;
using SymEngine::zero;
using SymEngine::I;
using SymEngine::complex_double;
using SymEngine::vec_uint;
using SymEngine::Symbol;
using SymEngine::SymEngineException;
using SymEngine::RealMPFR;


/**
 * @brief Convert a nested string-keyed table to a dense Eigen matrix.
 *
 * Row indices are parsed from the outer map keys via `std::stoi`. Column order follows
 * @p colNames; missing entries default to 0.0.
 *
 * @tparam Table Nested map type: outer key is row id string, inner map is column name to value.
 * @param tbl Source table.
 * @param colNames Ordered column names defining matrix column layout.
 * @return Dense matrix with shape (rows in tbl, cols in colNames).
 */
template<typename Table>
Eigen::MatrixXd map2dense(const Table& tbl,
    const std::vector<std::string>& colNames)
{
    const int nRow = static_cast<int>(tbl.size());
    const int nCol = static_cast<int>(colNames.size());
    Eigen::MatrixXd M(nRow, nCol);

    for (const auto& [rowKey, colMap] : tbl)
    {
        int r = std::stoi(rowKey);
        for (int c = 0; c < nCol; ++c)
        {
            auto it = colMap.find(colNames[c]);
            M(r, c) = (it != colMap.end()) ? it->second : 0.0;
        }
    }
    return M;
}

#endif // HARMONY_CORE_CONSTANTS_H
