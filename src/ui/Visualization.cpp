/**
 * @file Visualization.cpp
 * @brief Implementation of Interactive ImGui/ImPlot visualization for solver results.
 */
#include "core/Constants.h"
#include "Visualization.h"
#include "harmony_banner_gui.h"

#ifdef __APPLE__
    #define GLFW_INCLUDE_GLCOREARB
#endif
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>

// stb_image_write — single-header PNG/BMP writer (no external lib required).
// Drop stb_image_write.h into your source tree from https://github.com/nothings/stb
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


// ============================================================
// INTERNAL STATE
// ============================================================

namespace {

    struct PlotTab
    {
        std::string           title;
        std::function<void()> draw;
    };

    std::vector<PlotTab>  g_tabs;
    std::mutex            g_mutex;

    std::thread           g_guiThread;
    std::atomic<bool>     g_running{ false };
    std::atomic<bool>     g_initialized{ false };
    std::atomic<bool>     g_stop{ false };
    std::atomic<bool>     g_embedded{ false };

    GLFWwindow* g_window = nullptr;
    const char* glsl_version = "#version 130";

    struct GuiThreadGuard
    {
        ~GuiThreadGuard()
        {
            g_stop = true;
            if (g_guiThread.joinable())
                g_guiThread.join();
        }
    } g_guard;

    std::once_flag g_start_flag;  // guarantees ensure_running fires exactly once

    // ----------------------------------------------------------
    // SAVE STATE
    // Set g_pending_save to a filename to trigger a PNG capture
    // on the next rendered frame (before buffer swap).
    // ----------------------------------------------------------
    std::string g_pending_save;   // guarded by g_mutex when set externally

    // Sanitise a string for use as a filename (replace problematic chars).
    static std::string sanitise_filename(const std::string& s)
    {
        std::string out = s;
        for (char& c : out)
            if (c == ' ' || c == '/' || c == '\\' || c == ':' || c == '*')
                c = '_';
        return out;
    }

    // Capture the current OpenGL back-buffer and write to a PNG file.
    // Must be called AFTER ImGui render draw data but BEFORE glfwSwapBuffers.
    static void save_framebuffer(GLFWwindow* window, const std::string& path)
    {
        if (window == nullptr) {
            return;
        }
        int w = 0, h = 0;
        glfwGetFramebufferSize(window, &w, &h);
        if (w == 0 || h == 0) return;

        std::vector<uint8_t> buf(static_cast<size_t>(w * h * 3));
        glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, buf.data());

        // OpenGL origin is bottom-left; PNG expects top-left — flip rows.
        const size_t stride = static_cast<size_t>(w * 3);
        std::vector<uint8_t> tmp(stride);
        for (int y = 0; y < h / 2; ++y)
        {
            uint8_t* top = buf.data() + y * stride;
            uint8_t* bot = buf.data() + (h - 1 - y) * stride;
            std::copy(top, top + stride, tmp.data());
            std::copy(bot, bot + stride, top);
            std::copy(tmp.begin(), tmp.end(), bot);
        }

        const std::string safe = sanitise_filename(path);
        if (stbi_write_png(safe.c_str(), w, h, 3, buf.data(),
            static_cast<int>(stride)))
            std::cout << "[viz] Saved: " << safe << '\n';
        else
            std::cerr << "[viz] PNG write failed: " << safe << '\n';
    }

    // ----------------------------------------------------------
    // ORANGES COLORMAP  (shared by viz_opf)
    // ----------------------------------------------------------

    static const std::vector<float> oranges_stops = {
        0.0f, 0.125f, 0.25f, 0.375f, 0.5f, 0.625f, 0.75f, 0.875f, 1.0f
    };
    static const std::vector<std::array<float, 3>> oranges_colors = {
        {1.00f,0.96f,0.92f}, {1.00f,0.90f,0.81f},
        {0.99f,0.82f,0.64f}, {0.99f,0.68f,0.42f},
        {0.99f,0.55f,0.23f}, {0.95f,0.41f,0.07f},
        {0.85f,0.28f,0.00f}, {0.65f,0.21f,0.01f},
        {0.50f,0.15f,0.02f}
    };

    static std::array<float, 3> oranges_colormap(float t)
    {
        constexpr float t_min = 0.05f;
        t = t_min + t * (1.0f - t_min);
        if (t <= oranges_stops.front()) return oranges_colors.front();
        if (t >= oranges_stops.back())  return oranges_colors.back();

        auto it = std::upper_bound(oranges_stops.begin(), oranges_stops.end(), t);
        int  idx = static_cast<int>(std::distance(oranges_stops.begin(), it));

        float t0 = oranges_stops[idx - 1], t1 = oranges_stops[idx];
        const auto& c0 = oranges_colors[idx - 1];
        const auto& c1 = oranges_colors[idx];
        float a = (t - t0) / (t1 - t0);

        return { c0[0] + a * (c1[0] - c0[0]),
                 c0[1] + a * (c1[1] - c0[1]),
                 c0[2] + a * (c1[2] - c0[2]) };
    }

    // ----------------------------------------------------------
    // FRUCHTERMAN-REINGOLD spring layout  (shared by viz_opf)
    // Replaces matplot's kawai layout algorithm.
    // ----------------------------------------------------------

    static void spring_layout(
        int                                          N,
        const std::vector<std::pair<size_t, size_t>>& edges,
        std::vector<double>& xs,
        std::vector<double>& ys,
        int                                          iterations = 250)
    {
        xs.assign(N, 0.0);
        ys.assign(N, 0.0);

        for (int i = 0; i < N; ++i)
        {
            xs[i] = std::cos(2.0 * M_PI * i / N);
            ys[i] = std::sin(2.0 * M_PI * i / N);
        }

        const double k = std::sqrt(4.0 / std::max(N, 1));
        double t = 1.0;

        std::vector<double> dx(N), dy(N);

        for (int iter = 0; iter < iterations; ++iter)
        {
            std::fill(dx.begin(), dx.end(), 0.0);
            std::fill(dy.begin(), dy.end(), 0.0);

            for (int u = 0; u < N; ++u)
                for (int v = u + 1; v < N; ++v)
                {
                    double ddx = xs[u] - xs[v];
                    double ddy = ys[u] - ys[v];
                    double dist = std::max(std::hypot(ddx, ddy), 1e-6);
                    double f = k * k / dist;
                    double fx = ddx / dist * f;
                    double fy = ddy / dist * f;
                    dx[u] += fx;  dy[u] += fy;
                    dx[v] -= fx;  dy[v] -= fy;
                }

            for (auto& [u, v] : edges)
            {
                double ddx = xs[u] - xs[v];
                double ddy = ys[u] - ys[v];
                double dist = std::max(std::hypot(ddx, ddy), 1e-6);
                double f = dist * dist / k;
                double fx = ddx / dist * f;
                double fy = ddy / dist * f;
                dx[u] -= fx;  dy[u] -= fy;
                dx[v] += fx;  dy[v] += fy;
            }

            for (int u = 0; u < N; ++u)
            {
                double disp = std::max(std::hypot(dx[u], dy[u]), 1e-6);
                xs[u] += dx[u] / disp * std::min(disp, t);
                ys[u] += dy[u] / disp * std::min(disp, t);
            }
            t *= 0.95;
        }
    }

} // namespace

// ============================================================
// GLFW ERROR
// ============================================================

static void glfw_error_callback(int error, const char* desc)
{
    std::cerr << "GLFW Error " << error << ": " << desc << std::endl;
}

// ============================================================
// INIT GUI
// ============================================================

static void init_gui()
{
    glfwSetErrorCallback(glfw_error_callback);

    if (!glfwInit())
        throw std::runtime_error("GLFW init failed");

#ifdef __APPLE__
    glsl_version = "#version 150";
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

    int vizWidth = 1500;
    int vizHeight = 900;
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor()) {
        if (const GLFWvidmode* mode = glfwGetVideoMode(monitor)) {
            vizWidth = static_cast<int>(mode->width * 0.85);
            vizHeight = static_cast<int>(mode->height * 0.85);
        }
    }

    g_window = glfwCreateWindow(vizWidth, vizHeight, "Harmony Visualization", NULL, NULL);
    if (!g_window) {
        glfwTerminate();
        throw std::runtime_error("Failed to create window");
    }

    glfwMakeContextCurrent(g_window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGui::StyleColorsDark();

    ImGui_ImplGlfw_InitForOpenGL(g_window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    harmonyConfigurePlotUi(ImGui::GetIO());
    ImGui::GetIO().Fonts->Build();
    ImGui_ImplOpenGL3_DestroyDeviceObjects();
    ImGui_ImplOpenGL3_CreateDeviceObjects();

    g_initialized = true;
    g_running = true;
}

// Draw registered plot tabs (shared by standalone window and HarmonyUI embedded mode).
static void draw_plot_tabs(const char* tabBarId)
{
    if (!ImGui::BeginTabBar(tabBarId, ImGuiTabBarFlags_AutoSelectNewTabs))
        return;

    std::vector<PlotTab> snapshot;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        snapshot = g_tabs;
    }

    for (auto& tab : snapshot)
    {
        if (ImGui::BeginTabItem(tab.title.c_str()))
        {
            {
                constexpr const char* btnLabel = "Save PNG";
                const ImGuiStyle&   st = ImGui::GetStyle();
                const float         btnH = ImGui::GetFrameHeight();
                const float         toolbarH = btnH + st.ItemSpacing.y * 2.0f;
                const float         btnW = ImGui::CalcTextSize(btnLabel).x
                    + st.FramePadding.x * 2.0f + 16.0f;

                ImGui::BeginChild(
                    "##tab_save_toolbar",
                    ImVec2(-1.f, toolbarH),
                    ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

                const float rightX = ImGui::GetCursorPosX()
                    + ImGui::GetContentRegionAvail().x - btnW;
                ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), rightX));
                ImGui::PushStyleColor(ImGuiCol_Button,
                    ImVec4(0.18f, 0.42f, 0.18f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                    ImVec4(0.25f, 0.58f, 0.25f, 1.f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                    ImVec4(0.12f, 0.30f, 0.12f, 1.f));

                if (ImGui::Button(btnLabel, ImVec2(btnW, btnH)))
                {
                    std::lock_guard<std::mutex> lk(g_mutex);
                    g_pending_save = tab.title + ".png";
                }
                ImGui::PopStyleColor(3);
                ImGui::EndChild();
            }

            ImGui::Separator();
            tab.draw();
            ImGui::EndTabItem();
        }
    }

    ImGui::EndTabBar();
}

// ============================================================
// GUI LOOP  (standalone window — CLI / C++ examples)
// ============================================================

static void gui_loop()
{
    init_gui();

    while (!glfwWindowShouldClose(g_window) && !g_stop)
    {
        glfwPollEvents();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("Harmony Visualization",
            nullptr,
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus);

        draw_plot_tabs("HarmonyPlotTabs");

        ImGui::End();
        ImGui::Render();

        int w, h;
        glfwGetFramebufferSize(g_window, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        {
            std::string pending;
            {
                std::lock_guard<std::mutex> lk(g_mutex);
                std::swap(pending, g_pending_save);
            }
            if (!pending.empty())
                save_framebuffer(g_window, pending);
        }

        glfwSwapBuffers(g_window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(g_window);
    g_window = nullptr;
    glfwTerminate();

    g_running = false;
}

// ============================================================
// ENSURE RUNNING  (called automatically by every plot function)
// ============================================================

static void ensure_running()
{
    if (g_embedded.load()) {
        g_running = true;
        return;
    }

    std::call_once(g_start_flag, []()
        {
            g_guiThread = std::thread(gui_loop);
            while (!g_initialized)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        });
}

// ============================================================
// INTERNAL TAB REGISTRATION
// ============================================================

static void add_tab(const std::string& title, std::function<void()> fn)
{
    ensure_running();
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& tab : g_tabs) {
        if (tab.title == title) {
            tab.draw = std::move(fn);
            return;
        }
    }
    g_tabs.push_back({ title, std::move(fn) });
}

// ============================================================
// PUBLIC API
// ============================================================

void visualization_set_embedded_mode(const bool enabled)
{
    g_embedded = enabled;
}

void visualization_stop()
{
    g_stop = true;
    if (g_embedded.load()) {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_tabs.clear();
        g_pending_save.clear();
        g_running = false;
        return;
    }

    if (g_guiThread.joinable()) {
        g_guiThread.join();
    }

    std::lock_guard<std::mutex> lock(g_mutex);
    g_tabs.clear();
    g_pending_save.clear();
}

bool visualization_is_running()
{
    if (g_embedded.load()) {
        std::lock_guard<std::mutex> lock(g_mutex);
        return !g_tabs.empty();
    }
    return g_running.load();
}

bool visualization_has_tabs()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return !g_tabs.empty();
}

void visualization_clear_tabs()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_tabs.clear();
    g_pending_save.clear();
}

void visualization_draw_embedded(const char* tabBarId)
{
    draw_plot_tabs(tabBarId != nullptr ? tabBarId : "HarmonyPlotTabs");
}

void visualization_process_pending_save(GLFWwindow* window)
{
    std::string pending;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        std::swap(pending, g_pending_save);
    }
    if (!pending.empty()) {
        save_framebuffer(window, pending);
    }
}

/// Block until the standalone visualization window is closed by the user.
void visualization_wait()
{
	if (g_embedded.load())
		return;

	if (g_guiThread.joinable()) {
		g_guiThread.join();
		return;
	}

	// Fallback if the thread handle was already joined elsewhere.
	while (g_running.load())
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

/// Schedule a PNG capture of the named tab on the next rendered frame.
/// The file is written as "<tab_title>.png" in the working directory.
/// Thread-safe: can be called from any thread.
void visualization_save_tab(
    const std::string& tab_title,
    const std::filesystem::path& output_dir)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    const std::string filename = sanitise_filename(tab_title) + ".png";
    if (output_dir.empty()) {
        g_pending_save = filename;
    }
    else {
        g_pending_save = (output_dir / filename).generic_string();
    }
}

std::vector<std::string> visualization_tab_titles()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    std::vector<std::string> titles;
    titles.reserve(g_tabs.size());
    for (const auto& tab : g_tabs) {
        titles.push_back(tab.title);
    }
    return titles;
}

/// Public interface used by external modules (e.g. viz_opf).
void add_plot_tab(const std::string& title, std::function<void()> fn)
{
    add_tab(title, std::move(fn));
}

// ============================================================
// BODE
// ============================================================

namespace {

/** X = scanned [f0, f1]; Y = data min/max + pad so traces are not clipped.
 *  applyLimits: force range this frame (see ABC — Cond_Once is session-sticky). */
void setup_bode_axis_limits(
    const std::vector<double>& freq,
    const std::vector<std::vector<double>>& yData,
    const int nSignals,
    const bool applyLimits)
{
    if (!applyLimits || freq.empty() || yData.empty() || nSignals <= 0) {
        return;
    }

    double f0 = freq.front();
    double f1 = freq.back();
    if (!(f0 > 0.0) || !(f1 > f0)) {
        // Log axis needs a positive span; fall back to a tiny decade.
        f0 = std::max(f0, 1e-12);
        f1 = (f1 > f0) ? f1 : f0 * 10.0;
    }

    double yMin = 0.0;
    double yMax = 0.0;
    bool haveY = false;
    for (const auto& row : yData) {
        const int n = std::min(nSignals, static_cast<int>(row.size()));
        for (int j = 0; j < n; ++j) {
            const double v = row[static_cast<size_t>(j)];
            if (!std::isfinite(v)) {
                continue;
            }
            if (!haveY) {
                yMin = yMax = v;
                haveY = true;
            }
            else {
                yMin = std::min(yMin, v);
                yMax = std::max(yMax, v);
            }
        }
    }

    const double span = haveY ? (yMax - yMin) : 0.0;
    const double pad = span > 0.0 ? 0.08 * span : 1.0;
    const double yLo = haveY ? (yMin - pad) : -1.0;
    const double yHi = haveY ? (yMax + pad) : 1.0;

    ImPlot::SetupAxisLimits(ImAxis_X1, f0, f1, ImPlotCond_Always);
    ImPlot::SetupAxisLimits(ImAxis_Y1, yLo, yHi, ImPlotCond_Always);
}

} // namespace

void bode_plot_implot(
    const std::vector<double>& freq,
    const std::vector<std::vector<double>>& mag_dB,
    const std::vector<std::vector<double>>& phase_deg,
    const std::vector<std::string>& labels,
    const std::string& title)
{
    // Shared so the flag survives draw_plot_tabs()'s std::function copy each frame.
    const auto applyLimits = std::make_shared<bool>(true);
    add_tab(title, [=]()
        {
            if (freq.empty() || mag_dB.empty() || phase_deg.empty())
                return;

            const int N = (int)freq.size();
            const int nSignals = (int)labels.size();

            // NoScrollWithMouse: otherwise the child steals the wheel and ImPlot cannot zoom.
            ImGui::BeginChild(("BodeLayout##" + title).c_str(), ImVec2(0, 0), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollWithMouse);

            // Fit both panels in the visible area (avoids "only magnitude" when phase is below the fold).
            const float gap = ImGui::GetStyle().ItemSpacing.y;
            const float availH = std::max(240.0f, ImGui::GetContentRegionAvail().y);
            const float panelH = std::max(160.0f, 0.5f * (availH - gap));

            // Dense multi-channel sweeps exceed ImGui's 16-bit draw-index budget
            // (~65k). Magnitude draws first and phase then truncates mid-trace
            // (e.g. stops near ~100 Hz). Cap vertices per panel by channel count.
            auto plot_bode_panel = [&](const char* plotTitle,
                const char* yLabel,
                const std::vector<std::vector<double>>& yData)
            {
                if (!ImPlot::BeginPlot(plotTitle, ImVec2(-1, panelH))) {
                    return;
                }
                ImPlot::SetupAxes("Frequency (Hz)", yLabel);
                ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
                setup_bode_axis_limits(freq, yData, nSignals, *applyLimits);
                ImPlot::SetupLegend(ImPlotLocation_SouthWest);

                constexpr int kMaxVertsPerPanel = 6000;
                const int maxPtsByBudget = std::max(64, kMaxVertsPerPanel / std::max(nSignals, 1));
                const int maxPtsByWidth = std::max(128, static_cast<int>(ImPlot::GetPlotSize().x));
                const int maxPts = std::min({ N, maxPtsByBudget, maxPtsByWidth });
                const int stride = std::max(1, (N + maxPts - 1) / maxPts);
                const int nDraw = (N + stride - 1) / stride;

                std::vector<double> xs(static_cast<size_t>(nDraw));
                std::vector<double> ys(static_cast<size_t>(nDraw));
                for (int k = 0; k < nDraw; ++k) {
                    xs[static_cast<size_t>(k)] = freq[static_cast<size_t>(std::min(k * stride, N - 1))];
                }

                for (int j = 0; j < nSignals; ++j)
                {
                    for (int k = 0; k < nDraw; ++k) {
                        const int i = std::min(k * stride, N - 1);
                        ys[static_cast<size_t>(k)] =
                            (j < static_cast<int>(yData[static_cast<size_t>(i)].size()))
                            ? yData[static_cast<size_t>(i)][static_cast<size_t>(j)]
                            : 0.0;
                    }
                    ImPlot::PlotLine(labels[j].c_str(), xs.data(), ys.data(), nDraw);
                }

                ImPlot::EndPlot();
            };

            plot_bode_panel("Magnitude (dB)", "20 log10 |H(jw)|", mag_dB);
            ImGui::Dummy(ImVec2(0, gap));
            plot_bode_panel("Phase (deg)", "Angle H(jw)", phase_deg);

            ImGui::EndChild();
            *applyLimits = false;
        });
}

// ============================================================
// NYQUIST
// ============================================================

void nyquist_plot_implot(
    const std::vector<std::vector<std::complex<double>>>& H_data,
    const std::vector<std::string>& labels,
    const std::string& title)
{
    const auto applyLimits = std::make_shared<bool>(true);
    add_tab(title, [=]()
        {
            if (H_data.empty())
                return;

            const int N = (int)H_data.size();
            const int channels = (int)H_data[0].size();

            ImGui::BeginChild(("NyquistLayout##" + title).c_str(), ImVec2(0, 0), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollWithMouse);

            if (ImPlot::BeginPlot("Nyquist"))
            {
                ImPlot::SetupAxes("Re{H(jw)}", "Im{H(jw)}");

                // Auto-fit limits with equal scaling
                double min_re = 1e100, max_re = -1e100;
                double min_im = 1e100, max_im = -1e100;

                for (const auto& row : H_data)
                    for (const auto& v : row)
                    {
                        min_re = std::min(min_re, std::real(v));
                        max_re = std::max(max_re, std::real(v));
                        min_im = std::min(min_im, std::imag(v));
                        max_im = std::max(max_im, std::imag(v));
                    }

                double pad_re = 0.08 * (max_re - min_re);
                double pad_im = 0.08 * (max_im - min_im);
                if (pad_re <= 0.0) pad_re = 0.1;
                if (pad_im <= 0.0) pad_im = 0.1;
                min_re -= pad_re; max_re += pad_re;
                min_im -= pad_im; max_im += pad_im;

                double range = std::max(max_re - min_re, max_im - min_im);
                double cx = 0.5 * (min_re + max_re);
                double cy = 0.5 * (min_im + max_im);
                double half = 0.5 * range;

                if (*applyLimits) {
                    ImPlot::SetupAxesLimits(cx - half, cx + half,
                        cy - half, cy + half,
                        ImPlotCond_Always);
                }

                constexpr int kMaxVerts = 6000;
                const int maxPts = std::max(64, std::min(N, kMaxVerts / std::max(channels, 1)));
                const int stride = std::max(1, (N + maxPts - 1) / maxPts);
                const int nDraw = (N + stride - 1) / stride;

                // Curves
                for (int j = 0; j < channels; ++j)
                {
                    std::vector<double> re(static_cast<size_t>(nDraw));
                    std::vector<double> im(static_cast<size_t>(nDraw));
                    for (int k = 0; k < nDraw; ++k)
                    {
                        const int i = std::min(k * stride, N - 1);
                        re[static_cast<size_t>(k)] = std::real(H_data[static_cast<size_t>(i)][j]);
                        im[static_cast<size_t>(k)] = std::imag(H_data[static_cast<size_t>(i)][j]);
                    }

                    const std::string lbl = (j < (int)labels.size())
                        ? labels[j]
                        : ("TF_" + std::to_string(j + 1));

                    ImPlot::PlotLine(lbl.c_str(), re.data(), im.data(), nDraw);
                }

                // Unit circle
                std::vector<double> theta(500), xc(500), yc(500);
                for (int i = 0; i < 500; ++i)
                {
                    theta[i] = 2.0 * M_PI * (double)i / 499.0;
                    xc[i] = std::cos(theta[i]);
                    yc[i] = std::sin(theta[i]);
                }

                ImPlotSpec spec;
                spec.LineColor = ImVec4(0.3f, 0.3f, 0.3f, 1.0f);
                spec.LineWeight = 1.5f;
                ImPlot::PlotLine("Unit Circle", xc.data(), yc.data(), 500, spec);

                ImPlot::EndPlot();
            }

            ImGui::EndChild();
            *applyLimits = false;
        });
}

// ============================================================
// EIGENVALUES
// ============================================================

void plot_eigenvalues_implot(
    const std::vector<std::complex<double>>& eigvals,
    const std::string& title)
{
    add_tab(title, [=]()
        {
            if (eigvals.empty())
                return;

            std::vector<double> re, im;
            re.reserve(eigvals.size());
            im.reserve(eigvals.size());

            for (const auto& l : eigvals)
            {
                re.push_back(std::real(l));
                im.push_back(std::imag(l));
            }

            ImGui::BeginChild(("EigLayout##" + title).c_str(), ImVec2(0, 0), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollWithMouse);

            if (ImPlot::BeginPlot("Eigenvalues (s-plane)",
                ImVec2(-1, kHarmonyPlotEigenHeightPx),
                ImPlotFlags_Equal))
            {
                ImPlot::SetupAxes("Re(lambda)", "Im(lambda)");
                ImPlot::SetupLegend(ImPlotLocation_SouthWest);

                ImPlotSpec scatterSpec; // style for scatter plot
                scatterSpec.Marker = ImPlotMarker_Circle;
                scatterSpec.MarkerSize = 12.0f;
                scatterSpec.MarkerFillColor = ImVec4(0.1f, 0.4f, 0.8f, 1.0f);
                scatterSpec.MarkerLineColor = ImVec4(0.0f, 0.0f, 0.0f, 1.0f);
      
                ImPlot::PlotScatter("Eigenvalues",
                    re.data(), im.data(),
                    (int)re.size(), scatterSpec);

                ImPlotSpec lineSpec; // style for reference axes
                lineSpec.LineColor = ImVec4(0.5f, 0.5f, 0.5f, 0.6f);
                lineSpec.LineWeight = 1.0f;
                
                // Reference axes — "##" prefix hides them from the legend
                double zero = 0.0;
                ImPlot::PlotInfLines("##re0", &zero, 1, lineSpec);
                lineSpec.Flags = ImPlotInfLinesFlags_Horizontal;
                ImPlot::PlotInfLines("##im0", &zero, 1, lineSpec);

                ImPlot::EndPlot();
            }

            ImGui::EndChild();
        });
}

// ============================================================
// NETWORK VIEW (characteristic loci of a large cut)
// ============================================================

void network_loci_plot_implot(const NetworkLociPlotData& d, const std::string& title)
{
    if (d.f.empty() || d.lambda.empty())
        return;
    // Prepared once (not per frame): decimated loci within the 16-bit vertex budget of a draw list.
    const int N = static_cast<int>(d.f.size());
    const int nLoci = static_cast<int>(d.lambda.front().size());
    constexpr int kMaxSegments = 9000;
    const int stride = std::max(1, (N * std::max(nLoci, 1) + kMaxSegments - 1) / kMaxSegments);
    auto lociRe = std::make_shared<std::vector<std::vector<double>>>(static_cast<size_t>(nLoci));
    auto lociIm = std::make_shared<std::vector<std::vector<double>>>(static_cast<size_t>(nLoci));
    for (int i = 0; i < nLoci; ++i) {
        for (int k = 0; k < N; k += stride) {
            (*lociRe)[static_cast<size_t>(i)].push_back(d.lambda[static_cast<size_t>(k)][static_cast<size_t>(i)].real());
            (*lociIm)[static_cast<size_t>(i)].push_back(d.lambda[static_cast<size_t>(k)][static_cast<size_t>(i)].imag());
        }
    }
    auto critRe = std::make_shared<std::vector<double>>(), critIm = std::make_shared<std::vector<double>>();
    if (d.iMin >= 0)
        for (int k = 0; k < N; ++k) {
            critRe->push_back(d.lambda[static_cast<size_t>(k)][static_cast<size_t>(d.iMin)].real());
            critIm->push_back(d.lambda[static_cast<size_t>(k)][static_cast<size_t>(d.iMin)].imag());
        }
    // curve of the exact count, at most 4000 points
    auto gF = std::make_shared<std::vector<double>>(), gP = std::make_shared<std::vector<double>>();
    if (!d.gridF.empty()) {
        const size_t gs = std::max<size_t>(1, d.gridF.size() / 4000);
        for (size_t k = 0; k < d.gridF.size(); k += gs) { gF->push_back(d.gridF[k]); gP->push_back(d.gridPhaseDeg[k]); }
    }
    // mode shape: largest 10
    const int nBars = static_cast<int>(std::min<size_t>(10, d.modeShape.size()));
    auto barVals = std::make_shared<std::vector<double>>(), barPos = std::make_shared<std::vector<double>>();
    auto barNames = std::make_shared<std::vector<std::string>>();
    for (int b = 0; b < nBars; ++b) {
        const auto& ms = d.modeShape[static_cast<size_t>(nBars - 1 - b)];   // largest on top
        barVals->push_back(100.0 * ms.second);
        barPos->push_back(static_cast<double>(b));
        barNames->push_back(ms.first);
    }
    const double fCrit = d.kMin >= 0 ? d.f[static_cast<size_t>(d.kMin)] : 0.0;
    double distTop = 2.0;
    for (double v : d.minDist) if (std::isfinite(v)) distTop = std::max(distTop, std::min(1e3, 1.5 * v));
    const std::complex<double> lCrit = d.kMin >= 0 ? d.lambda[static_cast<size_t>(d.kMin)][static_cast<size_t>(d.iMin)] : 0.0;

    add_tab(title, [=]()
        {
            ImGui::BeginChild(("NetworkLoci##" + title).c_str(), ImVec2(0, 0), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::TextWrapped("%s", d.summary.c_str());
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            const float availW = ImGui::GetContentRegionAvail().x;
            // minimum sizes: below them the child scrolls (on a small window the plots would be too flat
            // for their tick labels)
            const float availH = std::max(780.0f, ImGui::GetContentRegionAvail().y - 4.0f);
            const float topH = 0.62f * availH, lowH = availH - topH - ImGui::GetStyle().ItemSpacing.y;
            const float leftW = 0.68f * (availW - gap), rightW = availW - gap - leftW - 2.0f;

            // 1. characteristic loci around -1
            // no legend in the plot (it took a fifth of the height or covered the loci): colours in the text above
            if (ImPlot::BeginPlot("Characteristic loci of H(jw)", ImVec2(leftW, topH), ImPlotFlags_Equal | ImPlotFlags_NoLegend)) {
                ImPlot::SetupAxes("Re lambda", "Im lambda");
                const double half = std::max(2.0, 1.5 * std::abs(lCrit + 1.0));
                ImPlot::SetupAxesLimits(-1.0 - half, -1.0 + half, -half, half, ImPlotCond_Once);
                // legend outside the axes: inside it covered the loci and the annotation
                ImPlotSpec all;
                all.LineColor = ImVec4(0.45f, 0.65f, 0.95f, 0.55f);
                all.LineWeight = 1.0f;
                for (int i = 0; i < nLoci; ++i) {
                    const auto& re = (*lociRe)[static_cast<size_t>(i)];
                    const auto& im = (*lociIm)[static_cast<size_t>(i)];
                    ImPlot::PlotLine(i == 0 ? "loci" : ("##l" + std::to_string(i)).c_str(), re.data(), im.data(), static_cast<int>(re.size()), all);
                }
                if (!critRe->empty()) {
                    ImPlotSpec crit;
                    crit.LineColor = ImVec4(0.85f, 0.20f, 0.15f, 1.0f);
                    crit.LineWeight = 2.0f;
                    ImPlot::PlotLine("closest", critRe->data(), critIm->data(), static_cast<int>(critRe->size()), crit);
                }
                std::vector<double> xc(361), yc(361);
                for (int i = 0; i <= 360; ++i) { xc[static_cast<size_t>(i)] = std::cos(i * M_PI / 180.0); yc[static_cast<size_t>(i)] = std::sin(i * M_PI / 180.0); }
                ImPlotSpec circle;
                circle.LineColor = ImVec4(0.5f, 0.5f, 0.5f, 0.8f);
                ImPlot::PlotLine("|z| = 1", xc.data(), yc.data(), 361, circle);
                ImPlotSpec mark;
                mark.Marker = ImPlotMarker_Cross;
                mark.MarkerSize = 9.0f;
                mark.MarkerLineColor = ImVec4(0.0f, 0.0f, 0.0f, 1.0f);
                mark.LineWeight = 2.0f;
                const double m1x = -1.0, m1y = 0.0;
                ImPlot::PlotScatter("-1", &m1x, &m1y, 1, mark);
                if (d.kMin >= 0) {
                    const double cx = lCrit.real(), cy = lCrit.imag();
                    ImPlotSpec cm;
                    cm.Marker = ImPlotMarker_Circle;
                    cm.MarkerSize = 6.0f;
                    cm.MarkerFillColor = ImVec4(0.85f, 0.20f, 0.15f, 1.0f);
                    // the value is in the summary line above (an annotation here covered the loci or was cut)
                    cm.LineColor = ImVec4(0.85f, 0.20f, 0.15f, 1.0f);
                    cm.MarkerLineColor = ImVec4(0.85f, 0.20f, 0.15f, 1.0f);
                    ImPlot::PlotScatter("##closestdot", &cx, &cy, 1, cm);
                }
                ImPlot::EndPlot();
            }
            ImGui::SameLine();
            // 2. mode shape at the closest approach
            if (ImPlot::BeginPlot("Mode shape", ImVec2(rightW, topH))) {
                ImPlot::SetupAxes("participation (%)", nullptr, ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
                if (nBars > 0) {
                    std::vector<const char*> names;
                    for (const auto& s : *barNames) names.push_back(s.c_str());
                    ImPlot::SetupAxisTicks(ImAxis_Y1, barPos->data(), nBars, names.data());
                    ImPlotSpec bars;
                    bars.Flags = ImPlotBarsFlags_Horizontal;
                    bars.FillColor = ImVec4(0.85f, 0.20f, 0.15f, 0.8f);
                    ImPlot::PlotBars("##modeshape", barVals->data(), barPos->data(), nBars, 0.7, bars);
                }
                ImPlot::EndPlot();
            }
            // 3. distance to -1 over frequency
            const float halfW = 0.5f * (availW - gap) - 1.0f;
            if (ImPlot::BeginPlot("Distance to -1: min |1+lambda(jw)|", ImVec2(halfW, lowH))) {
                ImPlot::SetupAxes("Frequency (Hz)", "|1+lambda|");
                ImPlot::SetupAxisLimits(ImAxis_X1, d.f.front(), d.f.back(), ImPlotCond_Once);
                ImPlot::SetupAxisLimits(ImAxis_Y1, std::max(1e-6, 0.5 * d.minDistance), distTop, ImPlotCond_Once);
                ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
                ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);
                ImPlotSpec line;
                line.LineColor = ImVec4(0.45f, 0.65f, 0.95f, 1.0f);
                line.LineWeight = 1.5f;
                ImPlot::PlotLine("##dist", d.f.data(), d.minDist.data(), N, line);
                if (d.kMin >= 0) {
                    ImPlotSpec cm;
                    cm.Marker = ImPlotMarker_Circle;
                    cm.MarkerSize = 5.0f;
                    cm.MarkerFillColor = ImVec4(0.85f, 0.20f, 0.15f, 1.0f);
                    const double y = d.minDistance;
                    ImPlot::PlotScatter("##dmin", &fCrit, &y, 1, cm);
                }
                ImPlot::EndPlot();
            }
            ImGui::SameLine();
            // 4. the curve of the exact count
            if (ImPlot::BeginPlot("Exact count: phase of det(Y)", ImVec2(halfW, lowH))) {
                // short axis label (the long one did not fit the height); x range padded so that the
                // last decade label (1e+06) is not cut at the right edge
                ImPlot::SetupAxes("Frequency (Hz)", "phase (deg)", ImPlotAxisFlags_None, ImPlotAxisFlags_AutoFit);
                ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
                if (!gF->empty()) ImPlot::SetupAxisLimits(ImAxis_X1, gF->front() / 2.0, gF->back() * 4.0, ImPlotCond_Once);
                if (!gF->empty()) {
                    // decade labels, every k-th one so that they do not overlap (1e-4 .. 1e7 is 12 decades)
                    const int e0 = static_cast<int>(std::floor(std::log10(gF->front()))), e1 = static_cast<int>(std::ceil(std::log10(gF->back())));
                    const int fit = std::max(2, static_cast<int>(halfW / 75.0f));
                    const int step = std::max(1, (e1 - e0 + fit) / fit);
                    std::vector<double> tv;
                    std::vector<std::string> tl;
                    for (int e = e0; e <= e1; e += step) {
                        tv.push_back(std::pow(10.0, e));
                        tl.push_back(e == 0 ? "1" : (e > 0 && e < 4) ? std::to_string(static_cast<long>(std::pow(10.0, e))) : "1e" + std::to_string(e));
                    }
                    std::vector<const char*> tc;
                    for (const auto& t : tl) tc.push_back(t.c_str());
                    ImPlot::SetupAxisTicks(ImAxis_X1, tv.data(), static_cast<int>(tv.size()), tc.data());
                }
                if (!gF->empty()) {
                    ImPlotSpec line;
                    line.LineColor = ImVec4(0.95f, 0.70f, 0.25f, 1.0f);
                    line.LineWeight = 1.5f;
                    ImPlot::PlotLine("##det", gF->data(), gP->data(), static_cast<int>(gF->size()), line);
                }
                else ImPlot::PlotText("no exact count for this cut", 1.0, 0.0);
                ImPlot::EndPlot();
            }
            ImGui::EndChild();
        });
}

void stability_scan_plot_implot(const StabilityScanPlotData& d, const std::string& title)
{
    if (d.x.empty())
        return;
    const int n = static_cast<int>(d.x.size());
    auto okX = std::make_shared<std::vector<double>>(), okZeta = std::make_shared<std::vector<double>>(), okDist = std::make_shared<std::vector<double>>();
    auto badX = std::make_shared<std::vector<double>>(), badZeta = std::make_shared<std::vector<double>>(), badDist = std::make_shared<std::vector<double>>();
    auto zVals = std::make_shared<std::vector<double>>();
    double zetaLo = 0.0, zetaHi = 10.0, distHi = 1.0, xLo = d.x.front(), xHi = d.x.front();
    for (int k = 0; k < n; ++k) {
        const bool ok = d.acceptable[static_cast<size_t>(k)];
        (ok ? okX : badX)->push_back(d.x[static_cast<size_t>(k)]);
        (ok ? okZeta : badZeta)->push_back(d.modeZetaPct[static_cast<size_t>(k)]);
        (ok ? okDist : badDist)->push_back(d.minDistance[static_cast<size_t>(k)]);
        zVals->push_back(static_cast<double>(d.Z[static_cast<size_t>(k)]));
        if (std::isfinite(d.modeZetaPct[static_cast<size_t>(k)])) {
            zetaLo = std::min(zetaLo, d.modeZetaPct[static_cast<size_t>(k)]);
            zetaHi = std::max(zetaHi, d.modeZetaPct[static_cast<size_t>(k)]);
        }
        if (std::isfinite(d.minDistance[static_cast<size_t>(k)])) distHi = std::max(distHi, d.minDistance[static_cast<size_t>(k)]);
        xLo = std::min(xLo, d.x[static_cast<size_t>(k)]);
        xHi = std::max(xHi, d.x[static_cast<size_t>(k)]);
    }
    const double xPad = 0.04 * std::max(xHi - xLo, 1e-9);
    double zMax = 1.0;
    for (double z : *zVals) zMax = std::max(zMax, z);
    const std::string xLabel = d.unit.empty() ? d.variable : d.variable + " (" + d.unit + ")";
    const ImVec4 green(0.18f, 0.62f, 0.34f, 1.0f), red(0.89f, 0.29f, 0.28f, 1.0f), gray(0.55f, 0.58f, 0.63f, 1.0f);
    auto boundaryLine = [d](double y0, double y1) {
        if (!d.boundaryFound) return;
        const double bx[2] = { d.boundary, d.boundary }, by[2] = { y0, y1 };
        ImPlotSpec b;
        b.LineColor = ImVec4(0.95f, 0.70f, 0.25f, 1.0f);
        b.LineWeight = 2.0f;
        ImPlot::PlotLine("boundary", bx, by, 2, b);
    };
    auto points = [&](const char* okName, const char* badName, const std::vector<double>& ox, const std::vector<double>& oy,
                      const std::vector<double>& bx, const std::vector<double>& by) {
        ImPlotSpec g, r;
        g.Marker = ImPlotMarker_Circle; g.MarkerSize = 5.0f; g.MarkerFillColor = green; g.MarkerLineColor = green;
        r.Marker = ImPlotMarker_Circle; r.MarkerSize = 5.0f; r.MarkerFillColor = red; r.MarkerLineColor = red;
        if (!ox.empty()) ImPlot::PlotScatter(okName, ox.data(), oy.data(), static_cast<int>(ox.size()), g);
        if (!bx.empty()) ImPlot::PlotScatter(badName, bx.data(), by.data(), static_cast<int>(bx.size()), r);
    };
    add_tab(title, [=]()
        {
            ImGui::BeginChild(("Scan##" + title).c_str(), ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::TextWrapped("%s", d.summary.c_str());
            ImGui::TextColored(green, "green: acceptable");
            ImGui::SameLine();
            ImGui::TextColored(red, "red: not acceptable");
            if (d.boundaryFound) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.95f, 0.70f, 0.25f, 1.0f), "orange: boundary");
            }
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            const float availW = ImGui::GetContentRegionAvail().x;
            const float availH = std::max(620.0f, ImGui::GetContentRegionAvail().y - 4.0f);
            const float topH = 0.64f * availH, lowH = availH - topH - ImGui::GetStyle().ItemSpacing.y;
            const float halfW = 0.5f * (availW - gap) - 1.0f;
            // 1. damping of the critical mode
            if (ImPlot::BeginPlot("Critical mode: damping ratio", ImVec2(halfW, topH), ImPlotFlags_NoLegend)) {
                ImPlot::SetupAxes(xLabel.c_str(), "damping (%)");
                ImPlot::SetupAxisLimits(ImAxis_X1, xLo - xPad, xHi + xPad, ImPlotCond_Once);
                const double span = std::max(zetaHi - zetaLo, 1.0);
                ImPlot::SetupAxisLimits(ImAxis_Y1, zetaLo - 0.1 * span, zetaHi + 0.15 * span, ImPlotCond_Once);
                ImPlotSpec line;
                line.LineColor = gray;
                line.LineWeight = 1.5f;
                ImPlot::PlotLine("##zeta", d.x.data(), d.modeZetaPct.data(), n, line);
                points("acceptable", "not acceptable", *okX, *okZeta, *badX, *badZeta);
                const double zx[2] = { xLo - xPad, xHi + xPad }, zy[2] = { 0.0, 0.0 };
                ImPlotSpec zero;
                zero.LineColor = ImVec4(0.6f, 0.6f, 0.6f, 0.6f);
                ImPlot::PlotLine("##zero", zx, zy, 2, zero);
                if (d.criterion == "damping") {
                    const double ty[2] = { d.threshold, d.threshold };
                    ImPlotSpec th;
                    th.LineColor = red;
                    ImPlot::PlotLine("threshold", zx, ty, 2, th);
                }
                boundaryLine(zetaLo - 0.1 * span, zetaHi + 0.15 * span);
                ImPlot::EndPlot();
            }
            ImGui::SameLine();
            // 2. distance to -1
            if (ImPlot::BeginPlot("Closest approach of the loci to -1", ImVec2(halfW, topH), ImPlotFlags_NoLegend)) {
                ImPlot::SetupAxes(xLabel.c_str(), "|1+lambda|");
                ImPlot::SetupAxisLimits(ImAxis_X1, xLo - xPad, xHi + xPad, ImPlotCond_Once);
                ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 1.15 * distHi, ImPlotCond_Once);
                ImPlotSpec line;
                line.LineColor = gray;
                line.LineWeight = 1.5f;
                ImPlot::PlotLine("##dist", d.x.data(), d.minDistance.data(), n, line);
                points("acceptable##d", "not acceptable##d", *okX, *okDist, *badX, *badDist);
                if (d.criterion == "min_distance") {
                    const double zx[2] = { xLo - xPad, xHi + xPad }, ty[2] = { d.threshold, d.threshold };
                    ImPlotSpec th;
                    th.LineColor = red;
                    ImPlot::PlotLine("threshold##d", zx, ty, 2, th);
                }
                boundaryLine(0.0, 1.15 * distHi);
                ImPlot::EndPlot();
            }
            // 3. closed-loop RHP poles
            if (ImPlot::BeginPlot("Exact count: closed-loop RHP poles Z", ImVec2(-1, lowH), ImPlotFlags_NoLegend)) {
                ImPlot::SetupAxes(xLabel.c_str(), "Z");
                ImPlot::SetupAxisLimits(ImAxis_Y1, -0.5, zMax + 0.5, ImPlotCond_Always);
                ImPlot::SetupAxisFormat(ImAxis_Y1, "%.0f");
                ImPlot::SetupAxisLimits(ImAxis_X1, xLo - xPad, xHi + xPad, ImPlotCond_Once);
                ImPlotSpec st;
                st.LineColor = red;
                st.LineWeight = 2.0f;
                st.Marker = ImPlotMarker_Square;
                st.MarkerSize = 4.0f;
                ImPlot::PlotStairs("##Z", d.x.data(), zVals->data(), n, st);
                ImPlot::EndPlot();
            }
            ImGui::EndChild();
        });
}

// ============================================================
// PARTICIPATION FACTORS
// ============================================================

void plot_participation_factors_implot(
    const std::vector<std::vector<double>>& P,
    const std::vector<std::string>& state_labels,
    const std::vector<std::string>& mode_labels,
    const std::string& title)
{
    add_tab(title, [=]()
        {
            if (P.empty() || state_labels.empty() || mode_labels.empty())
                return;

            const int n_states = static_cast<int>(P.size());
            const int n_modes = static_cast<int>(P[0].size());

            // ----------------------------------------------------------
            // Column-wise normalisation (each mode sums to 1)
            // ----------------------------------------------------------
            std::vector<std::vector<double>> P_norm = P;
            for (int j = 0; j < n_modes; ++j)
            {
                double col_sum = 0.0;
                for (int i = 0; i < n_states; ++i)
                    col_sum += std::abs(P[i][j]);
                if (col_sum > 1e-12)
                    for (int i = 0; i < n_states; ++i)
                        P_norm[i][j] /= col_sum;
            }

            // ----------------------------------------------------------
            // Distinct 10-color palette (tab10-inspired)
            // ----------------------------------------------------------
            static const ImVec4 palette[10] = {
                {0.122f, 0.467f, 0.706f, 1.f},  // blue
                {1.000f, 0.498f, 0.055f, 1.f},  // orange
                {0.173f, 0.627f, 0.173f, 1.f},  // green
                {0.839f, 0.153f, 0.157f, 1.f},  // red
                {0.580f, 0.404f, 0.741f, 1.f},  // purple
                {0.549f, 0.337f, 0.294f, 1.f},  // brown
                {0.890f, 0.467f, 0.761f, 1.f},  // pink
                {0.498f, 0.498f, 0.498f, 1.f},  // grey
                {0.737f, 0.741f, 0.133f, 1.f},  // olive
                {0.090f, 0.745f, 0.812f, 1.f},  // cyan
            };

            constexpr double LABEL_THRESHOLD = 0.05;  // annotate bars >= 5 %

            // ----------------------------------------------------------
            // Plot
            // ----------------------------------------------------------
            ImGui::BeginChild(("pf_child##" + title).c_str(), ImVec2(-1, -1), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollWithMouse);

            const double bar_width = 0.8 / n_modes;

            if (ImPlot::BeginPlot("##pf",
                ImVec2(-1, -1),
                ImPlotFlags_NoMouseText))
            {
                ImPlot::SetupAxes("State Variables",
                    "Normalised Participation Factor",
                    ImPlotAxisFlags_None,
                    ImPlotAxisFlags_None);

                // Y-axis: initial 0–1.05 (Once so the user can still zoom).
                ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 1.05, ImPlotCond_Once);

                // Custom tick labels on X
                std::vector<double>      x_ticks(n_states);
                std::vector<const char*> x_lbls(n_states);
                for (int i = 0; i < n_states; ++i)
                {
                    x_ticks[i] = static_cast<double>(i);
                    x_lbls[i] = state_labels[i].c_str();
                }
                ImPlot::SetupAxisTicks(ImAxis_X1,
                    x_ticks.data(), n_states,
                    x_lbls.data());

                // X limits: half bar-group margin on each side
                ImPlot::SetupAxisLimits(ImAxis_X1,
                    -0.6, n_states - 1 + 0.6,
                    ImPlotCond_Once);

                ImPlot::SetupLegend(ImPlotLocation_NorthEast,
                    ImPlotLegendFlags_Outside);

                // ---- draw bars ----
                for (int j = 0; j < n_modes; ++j)
                {
                    // Centered grouping: shift so bars are symmetric around tick
                    // offset = (j + 0.5) * bar_width - 0.4
                    std::vector<double> x_pos(n_states), y_val(n_states);
                    for (int i = 0; i < n_states; ++i)
                    {
                        x_pos[i] = i + (j + 0.5) * bar_width - 0.4;
                        y_val[i] = P_norm[i][j];
                    }

                    const ImVec4& col = palette[j % 10];
                    ImPlotSpec barSpec;
                    barSpec.FillColor = ImVec4(col.x, col.y, col.z, 0.85f);
                    barSpec.LineColor = ImVec4(col.x, col.y, col.z, 0.85f);
                    
                    ImPlot::PlotBars(mode_labels[j].c_str(),
                        x_pos.data(), y_val.data(),
                        n_states, bar_width * 0.92, barSpec); // slight gap between bars
                }

                // ---- value annotations above significant bars ----
                for (int j = 0; j < n_modes; ++j)
                {
                    for (int i = 0; i < n_states; ++i)
                    {
                        double v = P_norm[i][j];
                        if (v < LABEL_THRESHOLD) continue;

                        double xp = i + (j + 0.5) * bar_width - 0.4;
                        char buf[8];
                        snprintf(buf, sizeof(buf), "%.2f", v);
                        ImPlot::PlotText(buf, xp, v + 0.015, ImVec2(0, 0));
                    }
                }

                // ---- hover tooltip ----
                if (ImPlot::IsPlotHovered())
                {
                    ImPlotPoint mouse = ImPlot::GetPlotMousePos();
                    int nearest_state = static_cast<int>(std::round(mouse.x));
                    if (nearest_state >= 0 && nearest_state < n_states)
                    {
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(state_labels[nearest_state].c_str());
                        ImGui::Separator();
                        for (int j = 0; j < n_modes; ++j)
                        {
                            const ImVec4& c = palette[j % 10];
                            ImGui::ColorButton("##c", c,
                                ImGuiColorEditFlags_NoTooltip |
                                ImGuiColorEditFlags_NoBorder,
                                ImVec2(10, 10));
                            ImGui::SameLine();
                            ImGui::Text("%s: %.3f", mode_labels[j].c_str(),
                                P_norm[nearest_state][j]);
                        }
                        ImGui::EndTooltip();
                    }
                }

                ImPlot::EndPlot();
            }

            ImGui::EndChild();
        });
}

// ============================================================
// ABC WAVEFORMS
// ============================================================

namespace {

/** X: simulation time [t.front(), t.back()]; Y: min/max of xa/xb/xc + margin.
 *  When applyLimits is true, force the range this frame (Always). Call that only
 *  on the first draw of a newly registered tab — Cond_Once is sticky per plot ID
 *  for the whole ImGui session, so HarmonyUI re-runs would otherwise keep stale
 *  ranges and clip new waveforms. */
void setup_abc_plot_axis_limits(
    const std::vector<double>& t,
    const std::vector<double>& xa,
    const std::vector<double>& xb,
    const std::vector<double>& xc,
    const bool applyLimits)
{
    if (t.empty()) {
        return;
    }

    double t0 = t.front();
    double t1 = t.back();
    if (t1 <= t0) {
        t1 = t0 + 1e-9;
    }

    double yMin = 0.0;
    double yMax = 0.0;
    bool haveY = false;
    auto widen = [&](const std::vector<double>& series) {
        for (double v : series) {
            if (!std::isfinite(v)) {
                continue;
            }
            if (!haveY) {
                yMin = yMax = v;
                haveY = true;
            }
            else {
                yMin = std::min(yMin, v);
                yMax = std::max(yMax, v);
            }
        }
    };
    widen(xa);
    widen(xb);
    widen(xc);

    const double span = haveY ? (yMax - yMin) : 0.0;
    const double pad = span > 0.0 ? 0.08 * span : 1.0;
    const double yLo = haveY ? (yMin - pad) : -1.0;
    const double yHi = haveY ? (yMax + pad) : 1.0;

    ImPlot::SetupAxes("t (s)", "Amplitude");
    if (applyLimits) {
        ImPlot::SetupAxisLimits(ImAxis_X1, t0, t1, ImPlotCond_Always);
        ImPlot::SetupAxisLimits(ImAxis_Y1, yLo, yHi, ImPlotCond_Always);
    }
}

/** Shared legend + axis setup for abc waveform panels. */
void setup_abc_plot_panel(
    const std::vector<double>& t,
    const std::vector<double>& xa,
    const std::vector<double>& xb,
    const std::vector<double>& xc,
    const bool applyLimits)
{
    setup_abc_plot_axis_limits(t, xa, xb, xc, applyLimits);
    ImPlot::SetupLegend(ImPlotLocation_NorthWest, ImPlotLegendFlags_None);
}

/**
 * Reduce a series to at most two samples (min and max) per pixel column of the
 * visible x-range. Drawing 25k-50k samples per phase across several panels
 * exceeds ImGui's 16-bit draw-index budget, which truncates the traces partway
 * and leaves stray filled geometry behind.
 */
void decimate_visible(
    const std::vector<double>& t,
    const std::vector<double>& y,
    const double xMin,
    const double xMax,
    const int columns,
    std::vector<double>& tOut,
    std::vector<double>& yOut)
{
    tOut.clear();
    yOut.clear();

    const size_t n = std::min(t.size(), y.size());
    if (n == 0) {
        return;
    }

    // t is monotonically increasing; pad by one sample so the trace still
    // reaches the plot edges.
    const auto tBegin = t.begin();
    const auto tEnd = t.begin() + static_cast<std::ptrdiff_t>(n);
    size_t i0 = static_cast<size_t>(std::lower_bound(tBegin, tEnd, xMin) - tBegin);
    size_t i1 = static_cast<size_t>(std::upper_bound(tBegin, tEnd, xMax) - tBegin);
    if (i0 > 0) {
        --i0;
    }
    if (i1 < n) {
        ++i1;
    }
    if (i1 <= i0) {
        return;
    }

    const size_t visible = i1 - i0;
    const size_t cols = static_cast<size_t>(std::max(columns, 1));
    if (visible <= cols * 2) {
        tOut.assign(t.begin() + static_cast<std::ptrdiff_t>(i0),
            t.begin() + static_cast<std::ptrdiff_t>(i1));
        yOut.assign(y.begin() + static_cast<std::ptrdiff_t>(i0),
            y.begin() + static_cast<std::ptrdiff_t>(i1));
        return;
    }

    tOut.reserve(cols * 2);
    yOut.reserve(cols * 2);
    for (size_t c = 0; c < cols; ++c)
    {
        const size_t b0 = i0 + visible * c / cols;
        const size_t b1 = i0 + visible * (c + 1) / cols;
        if (b1 <= b0) {
            continue;
        }

        size_t iMin = b0;
        size_t iMax = b0;
        for (size_t i = b0; i < b1; ++i) {
            if (y[i] < y[iMin]) {
                iMin = i;
            }
            if (y[i] > y[iMax]) {
                iMax = i;
            }
        }

        const size_t first = std::min(iMin, iMax);
        const size_t second = std::max(iMin, iMax);
        tOut.push_back(t[first]);
        yOut.push_back(y[first]);
        if (second != first) {
            tOut.push_back(t[second]);
            yOut.push_back(y[second]);
        }
    }
}

/** Draw the xa/xb/xc traces, decimated to the current plot width. */
void plot_abc_lines(
    const std::vector<double>& t,
    const std::vector<double>& xa,
    const std::vector<double>& xb,
    const std::vector<double>& xc)
{
    const ImPlotRect limits = ImPlot::GetPlotLimits();
    const int columns = std::max(64, static_cast<int>(ImPlot::GetPlotSize().x));

    const char* names[3] = { "xa", "xb", "xc" };
    const std::vector<double>* series[3] = { &xa, &xb, &xc };

    std::vector<double> td;
    std::vector<double> yd;
    for (int s = 0; s < 3; ++s)
    {
        decimate_visible(t, *series[s], limits.X.Min, limits.X.Max, columns, td, yd);
        if (td.size() < 2) {
            continue;
        }
        ImPlot::PlotLine(names[s], td.data(), yd.data(), static_cast<int>(td.size()));
    }
}

} // namespace

void plot_abc_groups_implot(
    const std::vector<double>& t,
    const std::vector<Eigen::MatrixXd>& Xabc_groups,
    const std::string& title,
    std::function<void(double t_sel)> on_analyze,
    std::function<void(double t_sel, double extra_t)> on_continue)
{
    auto t_copy = t;
    auto X_copy = Xabc_groups;
    const auto applyLimits = std::make_shared<bool>(true);
    const auto t_sel = std::make_shared<double>(t.empty() ? 0.0 : t.back());
    const double defaultExtra = (!t.empty() && t.back() > t.front())
        ? (t.back() - t.front()) : 0.1;
    const auto extra_t = std::make_shared<double>(defaultExtra);
    const auto status = std::make_shared<std::string>();

    add_tab(title, [t_copy = std::move(t_copy), X_copy = std::move(X_copy), title,
        applyLimits, t_sel, extra_t, status,
        on_analyze = std::move(on_analyze), on_continue = std::move(on_continue)]()
        {
            const size_t nGroups = X_copy.size();
            constexpr float PLOT_H = kHarmonyPlotWaveformHeightPx;
            const float groupGap = ImGui::GetStyle().ItemSpacing.y;

            if (!t_copy.empty()) {
                ImGui::SetNextItemWidth(160.0f);
                ImGui::InputDouble("t* (s)", t_sel.get(), 0.0, 0.0, "%.6f");
                *t_sel = std::clamp(*t_sel, t_copy.front(), t_copy.back());
                ImGui::SameLine();
                ImGui::TextDisabled("Ctrl+click a trace to set t*");
                if (on_analyze) {
                    ImGui::SameLine();
                    if (ImGui::Button("Analyze at t*")) {
                        try {
                            on_analyze(*t_sel);
                            *status = "Linearized at t* = " + std::to_string(*t_sel) + " s";
                        }
                        catch (const std::exception& ex) {
                            *status = std::string("Analyze failed: ") + ex.what();
                        }
                    }
                }
                if (on_continue) {
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(110.0f);
                    ImGui::InputDouble("extra (s)", extra_t.get(), 0.0, 0.0, "%.4f");
                    if (*extra_t < 0.0)
                        *extra_t = 0.0;
                    ImGui::SameLine();
                    if (ImGui::Button("Continue from t*")) {
                        try {
                            on_continue(*t_sel, *extra_t);
                            *status = "Continued from t* = " + std::to_string(*t_sel)
                                + " s by " + std::to_string(*extra_t) + " s";
                        }
                        catch (const std::exception& ex) {
                            *status = std::string("Continue failed: ") + ex.what();
                        }
                    }
                }
                if (!status->empty()) {
                    ImGui::TextUnformatted(status->c_str());
                }
            }

            // Scroll with the scrollbar; keep the wheel for ImPlot zoom on the panels below.
            ImGui::BeginChild(("##abc_groups_scroll##" + title).c_str(), ImVec2(-1, -1), ImGuiChildFlags_None,
                ImGuiWindowFlags_NoScrollWithMouse);

            for (size_t g = 0; g < nGroups; ++g)
            {
                const auto& X = X_copy[g];
                std::vector<double> xa(t_copy.size()), xb(t_copy.size()), xc(t_copy.size());
                for (size_t i = 0; i < t_copy.size(); ++i)
                {
                    xa[i] = X(i, 0);
                    xb[i] = X(i, 1);
                    xc[i] = X(i, 2);
                }

                const std::string childId = "##abc_group_slot_" + std::to_string(g);
                ImGui::BeginChild(childId.c_str(), ImVec2(-1, PLOT_H), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

                // Unique ImPlot ID per group (suffix after ##); label before ## is shown.
                const std::string plotId = "Group " + std::to_string(g + 1)
                    + "##" + title + "_g" + std::to_string(g);

                if (ImPlot::BeginPlot(plotId.c_str(), ImVec2(-1, -1)))
                {
                    setup_abc_plot_panel(t_copy, xa, xb, xc, *applyLimits);
                    plot_abc_lines(t_copy, xa, xb, xc);
                    const double tMark = *t_sel;
                    ImPlot::PlotInfLines("t*", &tMark, 1);
                    if (ImPlot::IsPlotHovered()
                        && ImGui::IsMouseClicked(ImGuiMouseButton_Left)
                        && (ImGui::GetIO().KeyCtrl))
                    {
                        *t_sel = std::clamp(ImPlot::GetPlotMousePos().x,
                            t_copy.front(), t_copy.back());
                    }
                    ImPlot::EndPlot();
                }

                ImGui::EndChild();

                if (g + 1 < nGroups) {
                    ImGui::Dummy(ImVec2(0, groupGap));
                }
            }

            ImGui::EndChild();
            *applyLimits = false;
        });
}

// ============================================================
// VIZ OPF — AC/DC optimal power flow network visualisation
// ============================================================

void viz_opf(const OPFVisualData& d)
{
    // ----------------------------------------------------------
    // 1.  REINDEX AC DATA
    // ----------------------------------------------------------

    const int numBuses_ac = d.bus_entire_ac.rows();
    const int numColsBuses = d.bus_entire_ac.cols();
    const int numColsBranches_ac = d.branch_entire_ac.cols();
    const int numBranches_ac = d.branch_entire_ac.rows();

    Eigen::MatrixXd bus_ac_new = d.bus_entire_ac;
    for (int i = 0; i < numBuses_ac; ++i) {
        bus_ac_new(i, 0) = i + 1;
    }

    std::map<std::pair<int, int>, int> mapping_ac;
    for (int i = 0; i < numBuses_ac; ++i)
    {
        int oldId = static_cast<int>(d.bus_entire_ac(i, 0));
        int area = static_cast<int>(d.bus_entire_ac(i, numColsBuses - 1));
        mapping_ac[{oldId, area}] = i + 1;
    }

    Eigen::MatrixXd branch_ac_new = d.branch_entire_ac;
    for (int i = 0; i < numBranches_ac; ++i)
    {
        int area = static_cast<int>(d.branch_entire_ac(i, numColsBranches_ac - 1));
        auto itF = mapping_ac.find({ (int)d.branch_entire_ac(i, 0), area });
        auto itT = mapping_ac.find({ (int)d.branch_entire_ac(i, 1), area });
        if (itF != mapping_ac.end()) branch_ac_new(i, 0) = itF->second;
        if (itT != mapping_ac.end()) branch_ac_new(i, 1) = itT->second;
    }

    // ----------------------------------------------------------
    // 2.  REINDEX DC DATA
    // ----------------------------------------------------------

    const int numBuses_dc = d.bus_dc.rows();
    const int numBranches_dc = d.branch_dc.rows();
    const int numConvs = d.conv_dc.rows();

    Eigen::MatrixXd bus_dc_new = d.bus_dc;
    bus_dc_new.col(0).array() += numBuses_ac;

    Eigen::MatrixXd branch_dc_new = d.branch_dc;
    branch_dc_new.leftCols<2>().array() += numBuses_ac;

    Eigen::MatrixXd conv_dc_new = d.conv_dc;
    conv_dc_new.col(0).array() += numBuses_ac;

    std::map<std::pair<int, int>, int> mapping_conv;
    for (int i = 0; i < numBuses_ac; ++i)
    {
        int old_ac = static_cast<int>(d.bus_entire_ac(i, 0));
        int new_ac = static_cast<int>(bus_ac_new(i, 0));
        int area = static_cast<int>(d.bus_entire_ac(i, numColsBuses - 1));
        mapping_conv[{old_ac, area}] = new_ac;
    }
    for (int i = 0; i < numConvs; ++i)
    {
        int old_ac = static_cast<int>(d.conv_dc(i, 1));
        int area = static_cast<int>(d.conv_dc(i, 2));
        auto it = mapping_conv.find({ old_ac, area });
        if (it != mapping_conv.end())
            conv_dc_new(i, 1) = it->second;
    }

    // ----------------------------------------------------------
    // 3.  REINDEX GENERATOR DATA + INJECT SOLUTION VALUES
    // ----------------------------------------------------------

    Eigen::MatrixXd gen_ac_new = d.gen_entire_ac;
    const int numGens = d.gen_entire_ac.rows();
    const int numGenCols = d.gen_entire_ac.cols();

    for (int i = 0; i < numGens; ++i)
    {
        int old_bus = static_cast<int>(d.gen_entire_ac(i, 0));
        int area = static_cast<int>(d.gen_entire_ac(i, numGenCols - 1));
        auto it = mapping_conv.find({ old_bus, area });
        if (it != mapping_conv.end())
            gen_ac_new(i, 0) = it->second;
    }

    int idxGen = 0;
    for (int ng = 0; ng < d.ngrids; ++ng)
        for (int j = 0; j < d.ngens_ac[ng]; ++j)
        {
            gen_ac_new(idxGen, 1) = d.pgen_ac_k[ng](j) * d.baseMVA_ac;
            gen_ac_new(idxGen, 2) = d.qgen_ac_k[ng](j) * d.baseMVA_ac;
            ++idxGen;
        }

    // ----------------------------------------------------------
    // 4.  BUILD EDGE LIST
    // ----------------------------------------------------------

    const int nFrom = numBranches_ac + numBranches_dc + numConvs;

    Eigen::VectorXi fromNode(nFrom), toNode(nFrom);
    fromNode.head(numBranches_ac) = branch_ac_new.col(0).cast<int>();
    fromNode.segment(numBranches_ac, numBranches_dc) = branch_dc_new.col(0).cast<int>();
    fromNode.tail(numConvs) = conv_dc_new.col(0).cast<int>();

    toNode.head(numBranches_ac) = branch_ac_new.col(1).cast<int>();
    toNode.segment(numBranches_ac, numBranches_dc) = branch_dc_new.col(1).cast<int>();
    toNode.tail(numConvs) = conv_dc_new.col(1).cast<int>();

    std::vector<int> allNodes;
    allNodes.reserve(2 * nFrom);
    for (int k = 0; k < nFrom; ++k)
    {
        allNodes.push_back(fromNode[k]);
        allNodes.push_back(toNode[k]);
    }
    std::sort(allNodes.begin(), allNodes.end());
    allNodes.erase(std::unique(allNodes.begin(), allNodes.end()), allNodes.end());

    std::vector<std::pair<size_t, size_t>> edges;
    edges.reserve(nFrom);
    for (int k = 0; k < nFrom; ++k)
    {
        size_t u = static_cast<size_t>(fromNode[k] - 1);
        size_t v = static_cast<size_t>(toNode[k] - 1);
        if (u > v) std::swap(u, v);
        edges.emplace_back(u, v);
    }
    std::sort(edges.begin(), edges.end(),
        [](auto& a, auto& b) {
            return a.first != b.first ? a.first < b.first
                : a.second < b.second;
        });

    // ----------------------------------------------------------
    // 5.  SPRING LAYOUT
    // ----------------------------------------------------------

    const int N = static_cast<int>(allNodes.size());
    std::vector<double> xs, ys;
    spring_layout(N, edges, xs, ys);

    // ----------------------------------------------------------
    // 6.  NODE CLASSIFICATION
    // ----------------------------------------------------------

    Eigen::VectorXi acNodesVec = bus_ac_new.col(0).cast<int>();
    Eigen::VectorXi dcNodesVec = bus_dc_new.col(0).cast<int>();

    std::vector<size_t> idx_dc, idx_ac;
    idx_dc.reserve(numBuses_dc);
    for (int i = 0; i < dcNodesVec.size(); ++i) {
        idx_dc.push_back(static_cast<size_t>(dcNodesVec(i) - 1));
    }

    for (size_t i = 0; i < static_cast<size_t>(N); ++i) {
        if (std::find(idx_dc.begin(), idx_dc.end(), i) == idx_dc.end()) {
            idx_ac.push_back(i);
        }
    }

    // ----------------------------------------------------------
    // 7.  PER-NODE POWER MAGNITUDES
    // ----------------------------------------------------------

    Eigen::VectorXd loadPower = Eigen::VectorXd::Zero(N);
    {
        Eigen::ArrayXd lmag = (bus_ac_new.col(2).array().square()
            + bus_ac_new.col(3).array().square()).sqrt();
        for (size_t k = 0; k < idx_ac.size(); ++k)
            loadPower(idx_ac[k]) = lmag(idx_ac[k]);
    }

    Eigen::VectorXd genPower = Eigen::VectorXd::Zero(N);
    {
        Eigen::ArrayXd gmag = (gen_ac_new.col(1).array().square()
            + gen_ac_new.col(2).array().square()).sqrt();
        for (int i = 0; i < numGens; ++i)
        {
            size_t idx = static_cast<size_t>(gen_ac_new(i, 0) - 1);
            genPower(idx) = gmag(i);
        }
    }

    // ----------------------------------------------------------
    // 8.  VOLTAGE LABELS
    // ----------------------------------------------------------

    std::vector<int> orig_idx_ac(numBuses_ac), orig_idx_dc(numBuses_dc);
    for (int i = 0; i < numBuses_ac; ++i)
        orig_idx_ac[i] = static_cast<int>(d.bus_entire_ac(i, 0));
    for (int i = 0; i < numBuses_dc; ++i)
        orig_idx_dc[i] = static_cast<int>(d.bus_dc(i, 0));

    std::unordered_map<int, int> acNodeToRow, dcNodeToRow;
    for (int i = 0; i < acNodesVec.size(); ++i) acNodeToRow[acNodesVec(i)] = i;
    for (int i = 0; i < dcNodesVec.size(); ++i) dcNodeToRow[dcNodesVec(i)] = i;

    Eigen::VectorXd voltMag_ac = Eigen::VectorXd::Zero(N);
    {
        int row = 0;
        for (int ng = 0; ng < d.ngrids; ++ng)
            for (int i = 0; i < d.nbuses_ac[ng]; ++i)
                voltMag_ac(row++) = std::sqrt(d.vn2_ac_k[ng](i));
    }

    Eigen::VectorXd voltMag_dc = Eigen::VectorXd::Zero(numBuses_dc);
    for (int i = 0; i < numBuses_dc; ++i)
    {
        if (i < d.vn2_dc_k.size())
            voltMag_dc(i) = std::sqrt(d.vn2_dc_k(i));
    }

    std::vector<double> voltLabel(N, 0.0);
    for (int i = 0; i < N; ++i)
    {
        int node = allNodes[i];
        if (acNodeToRow.count(node))
            voltLabel[i] = voltMag_ac(acNodeToRow[node]);
        else if (dcNodeToRow.count(node))
            voltLabel[i] = voltMag_dc(dcNodeToRow[node]);
    }

    // ----------------------------------------------------------
    // 9.  PER-EDGE POWER
    // ----------------------------------------------------------

    Eigen::Array<bool, Eigen::Dynamic, 1> isAcNode(N), isDcNode(N);
    isAcNode.setConstant(false);
    isDcNode.setConstant(false);
    for (int i = 0; i < acNodesVec.size(); ++i) isAcNode(acNodesVec(i) - 1) = true;
    for (int i = 0; i < dcNodesVec.size(); ++i) isDcNode(dcNodesVec(i) - 1) = true;

    std::vector<double> edgePower(edges.size(), 0.0);

    for (size_t k = 0; k < edges.size(); ++k)
    {
        auto [u, v] = edges[k];
        int bu = (int)u + 1, bv = (int)v + 1;

        if (isAcNode(u) && isAcNode(v))
        {
            for (int row = 0; row < branch_ac_new.rows(); ++row)
            {
                int fi = (int)branch_ac_new(row, 0);
                int ti = (int)branch_ac_new(row, 1);
                if (!((fi == bu && ti == bv) || (fi == bv && ti == bu))) continue;

                int i = (int)d.branch_entire_ac(row, 0);
                int j = (int)d.branch_entire_ac(row, 1);
                int ng = (int)d.branch_entire_ac(row, d.branch_entire_ac.cols() - 1);
                double P = d.pij_ac_k[ng - 1](i - 1, j - 1);
                double Q = d.qij_ac_k[ng - 1](i - 1, j - 1);
                edgePower[k] = std::hypot(P, Q) * d.baseMVA_ac;
                break;
            }
        }
        else if (isDcNode(u) && isDcNode(v))
        {
            for (int row = 0; row < branch_dc_new.rows(); ++row)
            {
                int fi = (int)branch_dc_new(row, 0);
                int ti = (int)branch_dc_new(row, 1);
                if (!((fi == bu && ti == bv) || (fi == bv && ti == bu))) continue;

                int f = (int)d.branch_dc(row, 0);
                int h = (int)d.branch_dc(row, 1);
                edgePower[k] = std::abs(d.pij_dc_k(f - 1, h - 1)
                    * d.baseMW_dc * d.pol_dc);
                break;
            }
        }
        else
        {
            for (int i = 0; i < d.nconvs_dc; ++i)
            {
                int f = (int)conv_dc_new(i, 0);
                int t = (int)conv_dc_new(i, 1);
                if (!((f == bu && t == bv) || (f == bv && t == bu))) continue;

                edgePower[k] = std::hypot(d.ps_dc_k[i] * d.baseMW_dc,
                    d.qs_dc_k[i] * d.baseMW_dc);
                break;
            }
        }
    }

    const double minPower = *std::min_element(edgePower.begin(), edgePower.end());
    const double maxPower = *std::max_element(edgePower.begin(), edgePower.end());

    // Convert Eigen vectors to std::vector for clean lambda capture
    std::vector<double> loadPow_v(loadPower.data(), loadPower.data() + N);
    std::vector<double> genPow_v(genPower.data(), genPower.data() + N);

    // ----------------------------------------------------------
    // 10.  REGISTER DRAW TAB  (lambda runs every frame)
    // ----------------------------------------------------------

    add_tab("AC/DC OPF", [=]()
        {
            constexpr float CB_W = 65.0f;
            constexpr float LG_W = 170.0f;
            const     float height = ImGui::GetContentRegionAvail().y - 4.0f;
            const     float netW = ImGui::GetContentRegionAvail().x
                - CB_W - LG_W - 18.0f;

            // ---- A) COLORBAR ----
            ImGui::BeginChild("##opf_cb", ImVec2(CB_W, height), false);
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImVec2      pos = ImGui::GetCursorScreenPos();

                const float STRIP_W = 22.0f;
                const float STRIP_H = height - 55.0f;
                constexpr int NSEG = 128;

                for (int i = 0; i < NSEG; ++i)
                {
                    float t = 1.0f - static_cast<float>(i) / (NSEG - 1);
                    auto  rgb = oranges_colormap(t);
                    ImU32 col = IM_COL32((int)(rgb[0] * 255),
                        (int)(rgb[1] * 255),
                        (int)(rgb[2] * 255), 255);
                    float y0 = pos.y + i * (STRIP_H / NSEG);
                    float y1 = pos.y + (i + 1) * (STRIP_H / NSEG);
                    dl->AddRectFilled({ pos.x + 8, y0 },
                        { pos.x + 8 + STRIP_W, y1 }, col);
                }
                dl->AddRect({ pos.x + 8,          pos.y },
                    { pos.x + 8 + STRIP_W, pos.y + STRIP_H },
                    IM_COL32(100, 100, 100, 255));

                char lbl[32];
                snprintf(lbl, 32, "%.1f", maxPower);
                ImGui::SetCursorScreenPos({ pos.x + 32, pos.y });
                ImGui::TextUnformatted(lbl);

                snprintf(lbl, 32, "%.1f", (maxPower + minPower) * 0.5);
                ImGui::SetCursorScreenPos({ pos.x + 32, pos.y + STRIP_H * 0.5f - 7 });
                ImGui::TextUnformatted(lbl);

                snprintf(lbl, 32, "%.1f", minPower);
                ImGui::SetCursorScreenPos({ pos.x + 32, pos.y + STRIP_H - 15 });
                ImGui::TextUnformatted(lbl);

                ImGui::SetCursorScreenPos({ pos.x + 4, pos.y + STRIP_H + 6 });
                ImGui::TextUnformatted("Branch");
                ImGui::SetCursorScreenPos({ pos.x + 4, pos.y + STRIP_H + 22 });
                ImGui::TextUnformatted("(MW)");
            }
            ImGui::EndChild();

            ImGui::SameLine(0, 4);

            // ---- B) NETWORK PLOT ----
            ImPlot::PushStyleVar(ImPlotStyleVar_PlotPadding, ImVec2(14, 14));
            if (ImPlot::BeginPlot("##opf_net",
                ImVec2(netW, height),
                ImPlotFlags_Equal |
                ImPlotFlags_NoLegend |
                ImPlotFlags_NoMenus |
                ImPlotFlags_NoTitle))
            {
                ImPlot::SetupAxes(nullptr, nullptr,
                    ImPlotAxisFlags_NoDecorations,
                    ImPlotAxisFlags_NoDecorations);

                // Edges
                for (size_t k = 0; k < edges.size(); ++k)
                {
                    auto [u, v] = edges[k];
                    float t_n = static_cast<float>(
                        (edgePower[k] - minPower) / (maxPower - minPower + 1e-6));
                    auto rgb = oranges_colormap(t_n);
                    ImPlotSpec edgeSpec;
                    edgeSpec.LineColor = ImVec4(rgb[0], rgb[1], rgb[2], 1.0f);
                    edgeSpec.LineWeight = 3.0f;
                    double ex[2] = { xs[u], xs[v] };
                    double ey[2] = { ys[u], ys[v] };
                    ImPlot::PlotLine("##e", ex, ey, 2, edgeSpec);
                }

                // AC nodes
                for (size_t idx : idx_ac)
                {
                    double px = xs[idx], py = ys[idx];

                    auto sz = [](double mw) -> float {
                        return static_cast<float>(
                            std::min(std::max(6.0 + mw * 0.015, 6.0), 24.0));
                        };

                    float lsz = sz(loadPow_v[idx]);
                    float gsz = sz(genPow_v[idx]);
                    bool  hasGen = genPow_v[idx] > 0.0;

                    if (hasGen && gsz >= lsz)
                    {
                        ImPlotSpec genSpec;
                        genSpec.Marker = ImPlotMarker_Circle;
                        genSpec.MarkerSize = gsz;
                        genSpec.MarkerFillColor = ImVec4(0.01f, 0.5f, 0.5f, 1.f);
                        genSpec.MarkerLineColor = ImVec4(0.01f, 0.5f, 0.5f, 1.f);
                        ImPlot::PlotScatter("##gen", &px, &py, 1, genSpec);

                        ImPlotSpec loadSpec;
                        loadSpec.Marker = ImPlotMarker_Circle;
                        loadSpec.MarkerSize = lsz;
                        loadSpec.MarkerFillColor = ImVec4(0.9f, 0.01f, 0.01f, 1.f);
                        loadSpec.MarkerLineColor = ImVec4(0.9f, 0.01f, 0.01f, 1.f);
                        ImPlot::PlotScatter("##load", &px, &py, 1, loadSpec);
                    }
                    else
                    {
                        ImPlotSpec loadSpec;
                        loadSpec.Marker = ImPlotMarker_Circle;
                        loadSpec.MarkerSize = lsz;
                        loadSpec.MarkerFillColor = ImVec4(0.9f, 0.01f, 0.01f, 1.f);
                        loadSpec.MarkerLineColor = ImVec4(0.9f, 0.01f, 0.01f, 1.f);
                        ImPlot::PlotScatter("##load", &px, &py, 1, loadSpec);

                        if (hasGen)
                        {
                            ImPlotSpec genSpec;
                            genSpec.Marker = ImPlotMarker_Circle;
                            genSpec.MarkerSize = gsz;
                            genSpec.MarkerFillColor = ImVec4(0.01f, 0.5f, 0.5f, 1.f);
                            genSpec.MarkerLineColor = ImVec4(0.01f, 0.5f, 0.5f, 1.f);
                            ImPlot::PlotScatter("##gen", &px, &py, 1, genSpec);
                        }
                    }
                }

                // DC nodes
                for (size_t idx : idx_dc)
                {
                    double px = xs[idx], py = ys[idx];
                    ImPlotSpec dcSpec;
                    dcSpec.Marker = ImPlotMarker_Up;
                    dcSpec.MarkerSize = 14.0f;
                    dcSpec.MarkerFillColor = ImVec4(0.1f, 0.1f, 0.8f, 1.f);
                    dcSpec.MarkerLineColor = ImVec4(0.1f, 0.1f, 0.8f, 1.f);
                    ImPlot::PlotScatter("##dc", &px, &py, 1, dcSpec);
                }

                // Labels
                for (int i = 0; i < N; ++i)
                {
                    int node = allNodes[i];

                    std::string numLbl;
                    if (acNodeToRow.count(node))
                        numLbl = "#" + std::to_string(orig_idx_ac[acNodeToRow.at(node)]);
                    else if (dcNodeToRow.count(node))
                        numLbl = "#" + std::to_string(orig_idx_dc[dcNodeToRow.at(node)]);

                    ImPlot::PlotText(numLbl.c_str(), xs[i], ys[i], ImVec2(0, -18));

                    std::ostringstream oss;
                    oss << std::fixed << std::setprecision(3) << voltLabel[i] << "pu";
                    ImPlot::PlotText(oss.str().c_str(), xs[i], ys[i], ImVec2(0, 14));
                }

                ImPlot::EndPlot();
            }
            ImPlot::PopStyleVar();

            ImGui::SameLine(0, 4);

            // ---- C) LEGEND ----
            ImGui::BeginChild("##opf_lg", ImVec2(LG_W, height), true);
            {
                ImGui::Spacing();
                ImGui::TextUnformatted("  Legend");
                ImGui::Separator();
                ImGui::Spacing();

                ImDrawList* dl = ImGui::GetWindowDrawList();

                auto circle_item = [&](ImVec4 col, const char* label)
                    {
                        ImVec2 p = ImGui::GetCursorScreenPos();
                        dl->AddCircleFilled({ p.x + 10, p.y + 9 }, 8,
                            IM_COL32((int)(col.x * 255), (int)(col.y * 255),
                                (int)(col.z * 255), 255));
                        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 24);
                        ImGui::TextUnformatted(label);
                    };

                {
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    auto mid = oranges_colormap(0.6f);
                    dl->AddLine({ p.x + 2,p.y + 9 }, { p.x + 22,p.y + 9 },
                        IM_COL32((int)(mid[0] * 255), (int)(mid[1] * 255),
                            (int)(mid[2] * 255), 255), 3.0f);
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 26);
                    ImGui::TextUnformatted("Branch Lines");
                }
                ImGui::Spacing();
                circle_item({ 0.9f,0.01f,0.01f,1.f }, "AC Loads");
                ImGui::Spacing();
                circle_item({ 0.01f,0.5f,0.5f,1.f }, "AC Generators");
                ImGui::Spacing();
                {
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    dl->AddTriangleFilled({ p.x + 10,p.y + 1 },
                        { p.x + 2, p.y + 17 },
                        { p.x + 18,p.y + 17 },
                        IM_COL32(25, 25, 200, 255));
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 24);
                    ImGui::TextUnformatted("VSC Converters");
                }
            }
            ImGui::EndChild();
        });
}
