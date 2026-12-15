/**
 * @file Powerflow_data.cpp
 * @brief Implementation of PowerFlow CSV I/O and network data loading.
 */
#include "Powerflow.h"

#include <filesystem>
#include <cstdlib>
#include "core/Repo_paths.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace {

std::filesystem::path findHarmonyDataDirectory() {
	namespace fs = std::filesystem;
	fs::path dir = fs::current_path();
	for (int depth = 0; depth < 10; ++depth) {
		const fs::path candidate = dir / "src" / "data";
		if (fs::is_directory(candidate)) {
			return candidate;
		}
		if (!dir.has_parent_path() || dir == dir.parent_path()) {
			break;
		}
		dir = dir.parent_path();
	}
	// Not under the working directory: try HARMONY_DATA_DIR, then the repository
	// found from the executable's location (Harmony run from any folder).
	if (const char* env = std::getenv("HARMONY_DATA_DIR"); env && fs::is_directory(env)) {
		return fs::path(env);
	}
	if (const auto root = harmonyRepoRoot(); root && fs::is_directory(*root / "src" / "data")) {
		return *root / "src" / "data";
	}
	return {};
}

std::string harmonyDataCsvPath(const std::string& filename) {
	if (const auto dataDir = findHarmonyDataDirectory(); !dataDir.empty()) {
		return (dataDir / filename).string();
	}
	return "../../src/data/" + filename;
}

} // namespace

Eigen::MatrixXd PowerFlow::readCSVtoCpp(const std::string& filename) {
    std::ifstream file(filename);
    if (!file.is_open()) {
        throw std::runtime_error("Cannot open file: " + filename);
    }

    std::vector<std::vector<double>> data;
    std::string line;
    int lineNo = 0;

    while (std::getline(file, line)) {
        ++lineNo;
        std::stringstream lineStream(line);
        std::vector<double> row;
        std::string cell;

        while (std::getline(lineStream, cell, ',')) {
            // A cell that is not a number is an error in the case file (it was read as 0.0, which shifts no
            // column but silently changes a bus, branch or generator parameter).
            try {
                row.push_back(std::stod(cell));
            }
            catch (const std::logic_error&) {   // invalid_argument or out_of_range
                throw std::runtime_error("Invalid number in file " + filename + ", line " + std::to_string(lineNo)
                    + ": '" + cell + "'");
            }
        }

        if (!row.empty()) {
            data.push_back(row);
        }
    }

    if (data.empty()) {
        return Eigen::MatrixXd();
    }

    size_t ncols = data[0].size();
    for (size_t i = 1; i < data.size(); ++i) {
        if (data[i].size() != ncols) {
            throw std::runtime_error("Inconsistent number of columns in file: " + filename);
        }
    }

    Eigen::MatrixXd matrix(data.size(), ncols);
    for (size_t i = 0; i < data.size(); ++i) {
        for (size_t j = 0; j < ncols; ++j) {
            matrix(i, j) = data[i][j];
        }
    }

    return matrix;
}


std::unordered_map<std::string, Eigen::MatrixXd> PowerFlow::create_ac(const std::string& case_name) {
    std::unordered_map<std::string, Eigen::MatrixXd> ac;

    try {
        
        ac["baseMVA"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_baseMVA_ac.csv"));
        ac["bus"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_bus_ac.csv"));
        ac["branch"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_branch_ac.csv"));
        ac["generator"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_gen_ac.csv"));
        ac["gencost"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_gencost_ac.csv"));
        ac["res"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_res_ac.csv"));
    }
    catch (const std::exception& e) {
        std::cerr << "Error in create_ac: " << e.what() << std::endl;
        throw std::runtime_error("Failed to load AC grid data. Ensure all required CSV files exist.");
    }

    return ac;
}


std::unordered_map<std::string, Eigen::MatrixXd> PowerFlow::create_dc(const std::string& case_name) {
    std::unordered_map<std::string, Eigen::MatrixXd> dc;

    try {

        dc["baseMW"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_baseMW_dc.csv"));
        dc["pol"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_pol_dc.csv"));
        dc["bus"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_bus_dc.csv"));
        dc["branch"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_branch_dc.csv"));
        dc["converter"] = readCSVtoCpp(harmonyDataCsvPath(case_name + "_conv_dc.csv"));
    }
    catch (const std::exception& e) {
        std::cerr << "Error in create_dc: " << e.what() << std::endl;
        throw std::runtime_error("Failed to load DC grid data. Ensure all required CSV files exist.");
    }

    return dc;
}
