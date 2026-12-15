/**
 * @file Output_paths.cpp
 * @brief Implementation of the configurable result-file folder.
 */
#include "Output_paths.h"

#include <algorithm>
#include <ostream>
#include <system_error>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace harmony_output {

namespace {
std::filesystem::path& current() {
	static std::filesystem::path dir = defaultDirectory();
	return dir;
}
} // namespace

const std::filesystem::path& defaultDirectory() {
	static const std::filesystem::path dir("./files");
	return dir;
}

const std::filesystem::path& directory() {
	return current();
}

void setDirectory(const std::filesystem::path& dir) {
	current() = dir.empty() ? defaultDirectory() : dir;
}

namespace {
int& precisionRef() {
	static int digits = 0;
	return digits;
}
} // namespace

int csvPrecision() { return precisionRef(); }

void setCsvPrecision(int digits) { precisionRef() = std::clamp(digits, 0, 17); }

std::ostream& applyCsvPrecision(std::ostream& os) {
	if (precisionRef() > 0)
		os.precision(precisionRef());
	return os;
}

std::string file(const std::string& name) {
	std::error_code ec;
	std::filesystem::create_directories(current(), ec);
	return (current() / name).string();
}

} // namespace harmony_output
