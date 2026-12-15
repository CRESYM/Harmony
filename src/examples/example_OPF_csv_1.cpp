/**
 * @file example_OPF_csv_1.cpp
 * @brief Runnable example: Variant OPF case from CSV data.
 */
#include "Examples.h"
#include "Solver/OPF/Powerflow.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_OPF_csv_1(bool plotting_enabled /*=true*/)
{
    PowerFlow pf;
    std::unordered_map<std::string, Eigen::MatrixXd>* noData = nullptr;

    std::string dc_case = "mtdc3slack_a";
    std::string ac_case = "ac9ac14";

    pf.solve_opf(dc_case, ac_case, noData,
        /*vscControl=*/true,
        /*writeTxt=*/false,
        /*plotResult=*/plotting_enabled,
        /*print_info=*/false);
}