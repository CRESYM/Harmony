/**
 * @file harmony_launcher.cpp
 * @brief HarmonyUI launcher: pick examples/JSON, run solvers, optional plots and PNG export.
 */
#include "harmony_launcher.h"

#include "core/Constants.h"
#include "cli.h"
#include "harmony_banner_gui.h"
#include "log_capture.h"
#include "Visualization.h"
#include "Solver/OPF/Opf_model.h"

#ifdef __APPLE__
    #define GLFW_INCLUDE_GLCOREARB
#endif
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>

#include <algorithm>
#include <set>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <future>
#include <mutex>
#include <optional>
#include <thread>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

enum class SourceKind {
	Cpp,
	Json
};

enum class MainTab {
	Launcher = 0,
	Plots = 1,
	Log = 2
};

struct LauncherState {
	SourceKind sourceKind = SourceKind::Json;
	int cppIndex = 0;
	int jsonIndex = 0;
	bool plot = false;
	bool verbose = true;
	/// OPF solver of the run: 0 = automatic, otherwise index + 1 into opf::availableSolvers()
	int opfSolverIndex = 0;
	std::atomic<bool> running{ false };
	std::atomic<int> lastExitCode{ 0 };
	std::atomic<bool> switchToPlotsTab{ false };
	MainTab selectedMainTab = MainTab::Launcher;
	char jsonPathInput[512]{ "passives_rlc.json" };
	bool catalogLoaded = false;
	char outputDir[512]{ "." };

	std::vector<std::string> cppNames;
	std::vector<std::filesystem::path> jsonFiles;
	/// Same groups, in the same order, for both lists (see exampleGroup()).
	std::vector<std::pair<std::string, std::vector<std::string>>> cppGroups;
	std::vector<std::pair<std::string, std::vector<std::filesystem::path>>> jsonGroups;
	std::vector<std::filesystem::path> searchPaths;

	std::mutex logMutex;
	std::deque<std::string> logLines;
	std::string logText;
	bool logScrollToBottom = true;

	std::future<void> worker;

	ImFont* bannerFont = nullptr;
};

void drawEmbeddedBanner(LauncherState& state) {
	harmonyDrawBannerImGui(state.bannerFont, /*compact*/ false);
	ImGui::Separator();
}

/// Group names in display order; every bundled example appears under the same group in the
/// C++ and the JSON list (JSON twins have the same name as the --cpp example).
const char* const kGroups[] = { "OPF", "Time domain (DQsym)", "Components & networks",
	"C++ only (API demos)", "Other JSON files" };

std::string lowerCase(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

std::string exampleGroup(const std::string& rawName, bool cppOnly) {
	const std::string name = lowerCase(rawName);
	if (cppOnly) return "C++ only (API demos)";      // keeps the OPF/DQsym/component groups identical in both lists
	if (name.rfind("opf", 0) == 0 || name == "point2point_case" || name == "stability_check") return "OPF";
	if (name.rfind("dqsym", 0) == 0) return "Time domain (DQsym)";
	return "Components & networks";
}

bool isBundledJson(const std::filesystem::path& path) {
	return path.parent_path().filename() == "json" && path.parent_path().parent_path().filename() == "examples";
}

void appendLogLine(LauncherState& state, const std::string& line) {
	std::lock_guard<std::mutex> lock(state.logMutex);
	state.logLines.push_back(line);
	while (state.logLines.size() > 4000) {
		state.logLines.pop_front();
	}
	state.logText.clear();
	for (const auto& entry : state.logLines) {
		state.logText += entry;
		state.logText += '\n';
	}
	state.logScrollToBottom = true;
}

void clearLog(LauncherState& state) {
	std::lock_guard<std::mutex> lock(state.logMutex);
	state.logLines.clear();
	state.logText.clear();
}

void selectJsonByPath(LauncherState& state, const std::filesystem::path& path);
void syncTwin(LauncherState& state, const std::string& name, bool fromCpp);

void refreshCatalog(LauncherState& state) {
	state.searchPaths = buildJsonSearchPaths({}, {});

	state.cppNames = cppExampleNames();

	state.jsonFiles = discoverJsonFiles(state.searchPaths);
	std::set<std::string> bundledStems;
	for (const auto& path : state.jsonFiles)
		if (isBundledJson(path)) bundledStems.insert(lowerCase(path.stem().string()));
	state.cppGroups.clear();
	state.jsonGroups.clear();
	for (const char* g : kGroups) {
		state.cppGroups.emplace_back(g, std::vector<std::string>{});
		state.jsonGroups.emplace_back(g, std::vector<std::filesystem::path>{});
	}
	auto cppSlot = [&state](const std::string& g) -> std::vector<std::string>& {
		for (auto& [name, items] : state.cppGroups) if (name == g) return items;
		return state.cppGroups.back().second;
	};
	auto jsonSlot = [&state](const std::string& g) -> std::vector<std::filesystem::path>& {
		for (auto& [name, items] : state.jsonGroups) if (name == g) return items;
		return state.jsonGroups.back().second;
	};
	for (const auto& name : state.cppNames) {
		if (lowerCase(name) == "dqsym_simple_mmc") continue;   // same example as dqsym_mmc
		cppSlot(exampleGroup(name, !bundledStems.count(lowerCase(name)))).push_back(name);
	}
	for (const auto& path : state.jsonFiles) {
		jsonSlot(isBundledJson(path) ? exampleGroup(path.stem().string(), false) : "Other JSON files").push_back(path);
	}

	if (state.cppIndex >= static_cast<int>(state.cppNames.size())) {
		state.cppIndex = 0;
	}
	if (state.jsonIndex >= static_cast<int>(state.jsonFiles.size())) {
		state.jsonIndex = 0;
	}
	if (!state.catalogLoaded) {
		// First load: show the same bundled example in both lists and in the path field
		// (the path field default if it is bundled, else the first bundled case of the first group).
		state.catalogLoaded = true;
		std::filesystem::path pick;
		for (const auto& p : state.jsonFiles)
			if (isBundledJson(p) && p.filename().string() == state.jsonPathInput) { pick = p; break; }
		for (const auto& [group, paths] : state.jsonGroups) {
			if (!pick.empty()) break;
			for (const auto& p : paths) if (isBundledJson(p)) { pick = p; break; }
		}
		if (!pick.empty()) {
			const int idx = state.jsonIndex;
			state.jsonIndex = -1;
			selectJsonByPath(state, pick);
			if (state.jsonIndex < 0) state.jsonIndex = idx;
			syncTwin(state, pick.stem().string(), false);
		}
	}
}

std::filesystem::path selectedJsonPath(const LauncherState& state) {
	if (state.jsonIndex >= 0 && state.jsonIndex < static_cast<int>(state.jsonFiles.size())) {
		return state.jsonFiles[static_cast<size_t>(state.jsonIndex)];
	}
	return resolveJsonPath(state.jsonPathInput, state.searchPaths);
}

std::string selectedCppName(const LauncherState& state) {
	if (state.cppIndex >= 0 && state.cppIndex < static_cast<int>(state.cppNames.size())) {
		return state.cppNames[static_cast<size_t>(state.cppIndex)];
	}
	return {};
}

void selectCppByName(LauncherState& state, const std::string& name) {
	const auto it = std::find(state.cppNames.begin(), state.cppNames.end(), name);
	if (it != state.cppNames.end()) state.cppIndex = static_cast<int>(std::distance(state.cppNames.begin(), it));
}

void selectJsonByPath(LauncherState& state, const std::filesystem::path& path) {
	const auto it = std::find(state.jsonFiles.begin(), state.jsonFiles.end(), path);
	if (it != state.jsonFiles.end()) state.jsonIndex = static_cast<int>(std::distance(state.jsonFiles.begin(), it));
	std::strncpy(state.jsonPathInput, path.filename().string().c_str(), sizeof(state.jsonPathInput) - 1);
}

/// Keep the other list on the same example (C++ name == JSON stem of the bundled twin).
void syncTwin(LauncherState& state, const std::string& name, bool fromCpp) {
	if (fromCpp) {
		for (const auto& p : state.jsonFiles)
			if (isBundledJson(p) && lowerCase(p.stem().string()) == lowerCase(name)) { selectJsonByPath(state, p); return; }
	}
	else {
		for (const auto& n : state.cppNames)
			if (lowerCase(n) == lowerCase(name)) { selectCppByName(state, n); return; }
	}
}

void drawCppCombo(LauncherState& state) {
	if (ImGui::BeginCombo("C++ example", selectedCppName(state).c_str(), ImGuiComboFlags_HeightLarge)) {
		for (const auto& [group, names] : state.cppGroups) {
			if (names.empty()) continue;
			ImGui::SeparatorText(group.c_str());
			for (const auto& name : names) {
				const bool selected = (selectedCppName(state) == name);
				if (ImGui::Selectable(name.c_str(), selected)) {
					selectCppByName(state, name);
					syncTwin(state, name, true);
				}
				if (selected) ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}
}

void drawJsonCombo(LauncherState& state) {
	const auto current = selectedJsonPath(state);
	const std::string currentLabel = current.empty() ? "(custom path)" : current.filename().string();
	if (ImGui::BeginCombo("JSON file", currentLabel.c_str(), ImGuiComboFlags_HeightLarge)) {
		for (const auto& [group, paths] : state.jsonGroups) {
			if (paths.empty()) continue;
			ImGui::SeparatorText(group.c_str());
			for (const auto& path : paths) {
				const std::string label = isBundledJson(path) ? path.filename().string()
					: (path.parent_path().filename() / path.filename()).generic_string();
				const bool selected = (current == path);
				if (ImGui::Selectable(label.c_str(), selected)) {
					selectJsonByPath(state, path);
					if (isBundledJson(path)) syncTwin(state, path.stem().string(), false);
				}
				if (selected) ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}

	ImGui::InputText("Or path / filename", state.jsonPathInput, IM_ARRAYSIZE(state.jsonPathInput));
	if (ImGui::Button("Refresh list")) {
		refreshCatalog(state);
	}
}

void startRun(LauncherState& state) {
	if (state.running.load()) {
		return;
	}

	clearLog(state);
	if (state.plot) {
		visualization_clear_tabs();
	}
	state.running = true;
	state.lastExitCode = 0;

	const SourceKind kind = state.sourceKind;
	const bool plot = state.plot;
	const bool verbose = state.verbose;
	// OPF solver of this run (as --opf-solver: a solver named in the JSON case itself wins)
	const auto solvers = opf::availableSolvers();
	const std::string opfSolver = state.opfSolverIndex > 0 && state.opfSolverIndex <= static_cast<int>(solvers.size())
		? solvers[static_cast<size_t>(state.opfSolverIndex - 1)] : std::string("auto");
	opf::setDefaultSolver(opfSolver);
	const std::string cppName = selectedCppName(state);
	const std::filesystem::path jsonPath = selectedJsonPath(state);
	const std::vector<std::filesystem::path> searchPaths = state.searchPaths;

	state.worker = std::async(std::launch::async, [&, kind, plot, verbose, cppName, jsonPath, searchPaths, opfSolver]() {
		StreamCapture capture([&state](const std::string& line) {
			appendLogLine(state, line);
		});

		int exitCode = EXIT_FAILURE;
		try {
			if (kind == SourceKind::Cpp) {
				appendLogLine(state, "Running C++ example: " + cppName
					+ " (plot=" + std::string(plot ? "on" : "off") + ", OPF solver=" + opfSolver + ")");
				exitCode = runCppExample(cppName, plot, verbose, /*waitForPlotClose*/ false);
			}
			else {
				std::filesystem::path resolved = jsonPath;
				if (!std::filesystem::exists(resolved)) {
					resolved = resolveJsonPath(jsonPath.generic_string(), searchPaths);
				}
				if (!std::filesystem::exists(resolved)) {
					printJsonNotFoundHelp(jsonPath.generic_string(), searchPaths);
					exitCode = EXIT_FAILURE;
				}
				else {
					appendLogLine(state, "Running JSON: " + resolved.generic_string()
						+ " (plot=" + std::string(plot ? "on" : "off") + ", OPF solver=" + opfSolver + ")");
					exitCode = runJsonSimulation(resolved, verbose, plot, /*waitForPlotClose*/ false);
				}
			}
		}
		catch (const std::exception& ex) {
			appendLogLine(state, std::string("Run failed: ") + ex.what());
			exitCode = EXIT_FAILURE;
		}

		if (plot && visualization_has_tabs()) {
			appendLogLine(state, "Plots ready - open the Plots tab.");
			state.switchToPlotsTab = true;
		}
		else if (plot) {
			appendLogLine(state,
				kind == SourceKind::Cpp
					? "Plot was checked but no visualization tabs were created by the C++ example."
					: "Plot was checked but no visualization tabs were created "
					  "(JSON needs \"plot\": true on the computation step).");
		}

		appendLogLine(state, exitCode == EXIT_SUCCESS ? "Finished successfully." : "Finished with errors.");
		state.lastExitCode = exitCode;
		state.running = false;
	});
}

void drawLauncherContent(LauncherState& state) {
	drawEmbeddedBanner(state);

	if (const auto root = harmonyRepoRoot()) {
		ImGui::TextDisabled("Repo: %s", root->generic_string().c_str());
	}
	else {
		ImGui::TextDisabled("Repo: (not detected - use full paths or run from repo root)");
	}

	ImGui::Separator();

	const char* sourceLabels[] = { "C++ example", "JSON file" };
	int sourceIndex = static_cast<int>(state.sourceKind);
	if (ImGui::Combo("Source", &sourceIndex, sourceLabels, IM_ARRAYSIZE(sourceLabels))) {
		state.sourceKind = static_cast<SourceKind>(sourceIndex);
	}

	if (state.sourceKind == SourceKind::Cpp) {
		drawCppCombo(state);
		ImGui::TextDisabled("Every bundled JSON example has a C++ twin with the same name; switching Source keeps the selection.");
	}
	else {
		drawJsonCombo(state);
		ImGui::TextDisabled("Bundled cases: src/examples/json (same names as the C++ examples).");
	}

	ImGui::Separator();

	ImGui::Checkbox("Plot", &state.plot);
	ImGui::SameLine();
	ImGui::TextDisabled("(C++ examples and JSON steps with \"plot\": true)");
	ImGui::Checkbox("Verbose log", &state.verbose);

	{
		// OPF solver: the solvers of this build (Gurobi, Clarabel, SCIP, Ipopt, whichever CMake found)
		const auto solvers = opf::availableSolvers();
		std::vector<std::string> labels{ "automatic" };
		for (const auto& name : solvers) labels.push_back(name);
		if (state.opfSolverIndex >= static_cast<int>(labels.size())) state.opfSolverIndex = 0;
		if (ImGui::BeginCombo("OPF solver", labels[static_cast<size_t>(state.opfSolverIndex)].c_str())) {
			for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
				const bool selected = i == state.opfSolverIndex;
				if (ImGui::Selectable(labels[static_cast<size_t>(i)].c_str(), selected)) state.opfSolverIndex = i;
				if (selected) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		if (solvers.empty())
			ImGui::TextDisabled("(no OPF solver in this build: OPF runs fail)");
		else
			ImGui::TextDisabled("(automatic: HARMONY_OPF_SOLVER, else clarabel, ipopt, gurobi, scip; a solver named in the JSON case wins)");
	}

	ImGui::InputText("PNG output directory", state.outputDir, IM_ARRAYSIZE(state.outputDir));

	ImGui::Separator();

	const bool running = state.running.load();
	if (running) {
		ImGui::BeginDisabled();
	}
	if (ImGui::Button("Run")) {
		startRun(state);
	}
	if (running) {
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::Text("Running...");
	}
	ImGui::SameLine();
	if (ImGui::Button("Validate JSON") && state.sourceKind == SourceKind::Json) {
		clearLog(state);
		std::filesystem::path resolved = selectedJsonPath(state);
		if (!std::filesystem::exists(resolved)) {
			resolved = resolveJsonPath(state.jsonPathInput, state.searchPaths);
		}
		if (!std::filesystem::exists(resolved)) {
			StreamCapture capture([&state](const std::string& line) {
				appendLogLine(state, line);
			});
			printJsonNotFoundHelp(state.jsonPathInput, state.searchPaths);
		}
		else {
			std::string error;
			if (validateJsonFile(resolved, error)) {
				appendLogLine(state, "Validation OK: " + resolved.generic_string());
			}
			else {
				appendLogLine(state, "Validation failed: " + error);
			}
		}
	}
	if (!state.running.load() && state.lastExitCode.load() != 0) {
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(1.f, 0.45f, 0.45f, 1.f), "Last run failed (%d)", state.lastExitCode.load());
	}
	if (!state.running.load() && !state.logText.empty() && state.lastExitCode.load() == 0) {
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(0.45f, 1.f, 0.55f, 1.f), "Last run OK");
	}
}

void drawPlotsContent(LauncherState& state) {
	if (!visualization_has_tabs()) {
		ImGui::TextWrapped(
			"Enable Plot on the Launcher tab, set \"plot\": true in the JSON computation, "
			"and run a case that produces charts.");
		return;
	}

	const std::filesystem::path outDir(state.outputDir);
	if (!outDir.empty() && !std::filesystem::exists(outDir)) {
		ImGui::TextColored(ImVec4(1.f, 0.8f, 0.3f, 1.f), "PNG output directory does not exist yet.");
		if (ImGui::Button("Create output directory")) {
			std::error_code ec;
			std::filesystem::create_directories(outDir, ec);
		}
		ImGui::Separator();
	}

	if (ImGui::Button("Save all tabs as PNG")) {
		for (const auto& title : visualization_tab_titles()) {
			visualization_save_tab(title, outDir);
		}
		appendLogLine(state, "Scheduled PNG save for all plot tabs.");
	}

	ImGui::Separator();
	visualization_draw_embedded("HarmonyPlotTabs");
}

void drawLogContent(LauncherState& state) {
	if (ImGui::Button("Clear")) {
		clearLog(state);
	}
	ImGui::SameLine();
	ImGui::Checkbox("Auto-scroll", &state.logScrollToBottom);

	std::string textCopy;
	{
		std::lock_guard<std::mutex> lock(state.logMutex);
		textCopy = state.logText;
	}

	const ImVec2 size = ImVec2(0, 0);
	ImGui::BeginChild("LogScroll", size, false, ImGuiWindowFlags_HorizontalScrollbar);
	ImGui::TextUnformatted(textCopy.c_str());
	if (state.logScrollToBottom) {
		ImGui::SetScrollHereY(1.0f);
	}
	ImGui::EndChild();
}

void drawMainWindow(LauncherState& state) {
	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(0, 0));
	ImGui::SetNextWindowSize(io.DisplaySize);
	ImGui::Begin(
		"HarmonyUI",
		nullptr,
		ImGuiWindowFlags_NoTitleBar |
		ImGuiWindowFlags_NoResize |
		ImGuiWindowFlags_NoMove |
		ImGuiWindowFlags_NoBringToFrontOnFocus);

	if (state.switchToPlotsTab.exchange(false)) {
		state.selectedMainTab = MainTab::Plots;
	}

	const auto tabButton = [&](const char* label, MainTab tab) {
		const bool selected = (state.selectedMainTab == tab);
		if (selected) {
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.26f, 0.52f, 0.78f, 1.f));
		}
		if (ImGui::Button(label)) {
			state.selectedMainTab = tab;
		}
		if (selected) {
			ImGui::PopStyleColor();
		}
		ImGui::SameLine();
	};

	tabButton("Launcher", MainTab::Launcher);
	tabButton("Plots", MainTab::Plots);
	tabButton("Log", MainTab::Log);
	ImGui::NewLine();
	ImGui::Separator();

	switch (state.selectedMainTab) {
	case MainTab::Launcher:
		drawLauncherContent(state);
		break;
	case MainTab::Plots:
		drawPlotsContent(state);
		break;
	case MainTab::Log:
		drawLogContent(state);
		break;
	default:
		break;
	}

	ImGui::End();
}

} // namespace

int runHarmonyLauncher(int argc, char* argv[]) {
	if (argc > 0) {
		initCliPaths(argv[0]);
	}

	LauncherState state;
	refreshCatalog(state);
	visualization_set_embedded_mode(true);

	glfwSetErrorCallback([](int, const char* desc) {
		std::cerr << "GLFW Error: " << desc << '\n';
	});
	if (!glfwInit()) {
		std::cerr << "HarmonyUI: GLFW init failed\n";
		return EXIT_FAILURE;
	}

#ifdef __APPLE__
	const char* glslVersion = "#version 150";
#else
	const char* glslVersion = "#version 130";
#endif
#ifdef __APPLE__
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
	glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif

	GLFWwindow* window = nullptr;
	int initialWidth = 1500;
	int initialHeight = 980;
	if (GLFWmonitor* monitor = glfwGetPrimaryMonitor()) {
		if (const GLFWvidmode* mode = glfwGetVideoMode(monitor)) {
			initialWidth = static_cast<int>(mode->width * 0.88);
			initialHeight = static_cast<int>(mode->height * 0.88);
		}
	}

	window = glfwCreateWindow(initialWidth, initialHeight, "HarmonyUI", nullptr, nullptr);
	if (window == nullptr) {
		std::cerr << "HarmonyUI: failed to create window\n";
		glfwTerminate();
		return EXIT_FAILURE;
	}

	glfwMakeContextCurrent(window);
	glfwSwapInterval(1);

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImPlot::CreateContext();
	ImGui::StyleColorsDark();
	ImGui_ImplGlfw_InitForOpenGL(window, true);
	ImGui_ImplOpenGL3_Init(glslVersion);

	harmonyConfigurePlotUi(ImGui::GetIO());
	state.bannerFont = harmonyInitBannerFont(ImGui::GetIO(), kHarmonyLauncherBannerFontSizePx);
	ImGui::GetIO().Fonts->Build();
	ImGui_ImplOpenGL3_DestroyDeviceObjects();
	ImGui_ImplOpenGL3_CreateDeviceObjects();

	appendLogLine(state,
		"HarmonyUI ready. Select a case, check Plot only if you want charts, then Run.\n"
		"Plots appear in the Plots tab (same window).\n"
		"Developer CLI unchanged: use Harmony --cpp / --json from a terminal.");

	while (!glfwWindowShouldClose(window)) {
		glfwPollEvents();

		if (state.worker.valid()) {
			using namespace std::chrono_literals;
			if (state.worker.wait_for(0ms) == std::future_status::ready) {
				state.worker.get();
			}
		}

		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();

		drawMainWindow(state);

		ImGui::Render();
		int fbW = 0;
		int fbH = 0;
		glfwGetFramebufferSize(window, &fbW, &fbH);
		glViewport(0, 0, fbW, fbH);
		glClearColor(0.12f, 0.12f, 0.14f, 1.f);
		glClear(GL_COLOR_BUFFER_BIT);
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
		visualization_process_pending_save(window);
		glfwSwapBuffers(window);
	}

	visualization_stop();
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplGlfw_Shutdown();
	ImPlot::DestroyContext();
	ImGui::DestroyContext();
	glfwDestroyWindow(window);
	glfwTerminate();

	if (state.worker.valid()) {
		state.worker.wait();
	}

	return EXIT_SUCCESS;
}
