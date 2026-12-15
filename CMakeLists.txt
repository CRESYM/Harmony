cmake_minimum_required(VERSION 4.0)

# -----------------------------------------------------------------------------
# Harmony CMake Configuration
#
# This file configures how Harmony is built. It makes use of:
#
#   - cmake/sources.cmake
#       Defines project source (.cpp) and header files (.h)
#       Groups source files into groups
#
#   - cmake/dependencies.cmake
#       Handles external libraries and dependencies
#
# User-configurable options:
#
#   GUROBI_PATH
#       Path to the local Gurobi installation.
#
#       Example:
#       cmake -DGUROBI_PATH="/path/to/gurobi" ..
#
#       Common default paths:
#         Windows: C:/gurobi1200/win64
#         macOS:   /Library/gurobi1200/macos_universal2
#         Linux:   /opt/gurobi1301/linux64
#
#   USE_PRECOMPILED_HEADERS
#       Enable precompiled headers for Harmony, HarmonyUI and harmony_examples
#       Default: ON
#
#   ENABLE_CLANG_TIDY
#       Enable static analysis with Clang Tidy
#       Default: OFF
#
#   ENABLE_TEST_COVERAGE
#       Enable test coverage tracking
#       Default: OFF
#
# In short:
#   - Build settings are configured here
#   - Source files are listed in sources.cmake
#   - External libraries are configured in dependencies.cmake
# -----------------------------------------------------------------------------

# -----------------------------------------------------------------------------
# 1. Project Setup
# -----------------------------------------------------------------------------

set(VERSION_MAJOR 1)
set(VERSION_MINOR 1)
set(VERSION_PATCH 0)

project(
    Harmony
    VERSION "${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_PATCH}"
)

# Set the C++ Standard (GoogleTest requires >= 14)
# std::variant included in Constants.h requires >= 17)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# -----------------------------------------------------------------------------
# 2. Shared core library + executables
# -----------------------------------------------------------------------------

# Load the list of source and header files.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources.cmake)

add_library(
    harmony_core
    STATIC
    ${HARMONY_HEADER_FILES}
    ${HARMONY_CORE_SOURCE_FILES}
)

# Define user-configurable option (defaults to OFF)
option(BUILD_MACOS_BUNDLE "Configure CPack installer to package Harmony as a macOS .app bundle" OFF)

if(APPLE AND BUILD_MACOS_BUNDLE)
    add_executable(Harmony MACOSX_BUNDLE src/main.cpp)
    add_executable(HarmonyUI MACOSX_BUNDLE ${HARMONY_UI_SOURCE_FILES} ${Ui_Header_Files})
    install(TARGETS Harmony BUNDLE DESTINATION . COMPONENT HelloWorld)
    install(TARGETS HarmonyUI BUNDLE DESTINATION . COMPONENT HarmonyUI)
else()
    add_executable(Harmony src/main.cpp)
    add_executable(HarmonyUI ${HARMONY_UI_SOURCE_FILES} ${Ui_Header_Files})
    install(TARGETS Harmony HarmonyUI RUNTIME DESTINATION bin)
endif()


# C++ examples live outside harmony_core so the library does not rebuild when
# a demonstration case changes. Harmony, HarmonyUI, and testharmony link this.
add_library(
    harmony_examples
    STATIC
    ${Examples_Header_files}
    ${Examples_Source_files}
)

# -----------------------------------------------------------------------------
# 3. Pre-compiled Headers (PCH) and Windows Options
# -----------------------------------------------------------------------------
option(ENABLE_CLANG_TIDY "Enable static analysis with Clang Tidy" OFF)
option(USE_PRECOMPILED_HEADERS "Enable precompiled headers for Harmony, HarmonyUI and harmony_examples" ON)
option(ENABLE_TEST_COVERAGE "Enable test coverage tracking" OFF)

# Slim PCH: Eigen + SymEngine + Constants only. Include_components.h and
# Helper_Functions.h change too often and pull too much to be worth caching.
# PCH is disabled when clang-tidy is ON to prevent analysis of third-party headers.
if (USE_PRECOMPILED_HEADERS AND NOT ENABLE_CLANG_TIDY)
    target_precompile_headers(harmony_core PRIVATE
        <Eigen/Dense>
        <symengine/basic.h>
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core/Constants.h"
    )
    target_precompile_headers(Harmony REUSE_FROM harmony_core)
    target_precompile_headers(HarmonyUI REUSE_FROM harmony_core)
    target_precompile_headers(harmony_examples REUSE_FROM harmony_core)
endif()

if (MSVC)
    # Set Harmony as a startup project on Visual Studio Solution
    set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT Harmony)

    # Add the MP compiler flag for parallel compilation
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /MP")
endif()

# Enable clang-tidy analysis
if(ENABLE_CLANG_TIDY)
    find_program(CLANG_TIDY_EXE NAMES "clang-tidy")
    set(CLANG_TIDY_COMMAND
        "${CLANG_TIDY_EXE}"
        "--allow-no-checks"
        "--header-filter=${CMAKE_SOURCE_DIR}/src/.*"
        "--exclude-header-filter=.*miniconda3.*"            # Skip checks on dependencies
        "--exclude-header-filter=.*stb_image_write\\.h")    # Skip check on third-part header file
    foreach(HARMONY_TARGET IN ITEMS harmony_core harmony_examples Harmony HarmonyUI)
        set_target_properties(${HARMONY_TARGET} PROPERTIES CXX_CLANG_TIDY "${CLANG_TIDY_COMMAND}")
    endforeach()
    # Generate a .clang-tidy in build/_deps to disable analysis for all fetched dependencies
    file(WRITE "${CMAKE_BINARY_DIR}/_deps/.clang-tidy" "Checks: '-*'\n")
endif()

# Enable clang-tidy analysis
if(ENABLE_TEST_COVERAGE)
    foreach(HARMONY_TARGET IN ITEMS harmony_core harmony_examples Harmony HarmonyUI)
        target_compile_options(${HARMONY_TARGET} PRIVATE -O0 -g --coverage)
        target_link_options(${HARMONY_TARGET} PRIVATE --coverage)
    endforeach()
endif()

# -----------------------------------------------------------------------------
# 4. Link Dependencies
# -----------------------------------------------------------------------------

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/dependencies.cmake)

# Single include root: quoted includes are src-relative
# (e.g. "core/Constants.h", "network/network.h", "Elements/Impedance/Resistor.h").
set(HARMONY_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

foreach(HARMONY_TARGET IN ITEMS harmony_core harmony_examples Harmony HarmonyUI)
    link_eigen(${HARMONY_TARGET})
    link_symengine(${HARMONY_TARGET})
    link_sundials(${HARMONY_TARGET})
    link_implot(${HARMONY_TARGET})
    link_gurobi(${HARMONY_TARGET})
    link_nlohmann_json(${HARMONY_TARGET})
    target_include_directories(${HARMONY_TARGET} PRIVATE ${HARMONY_INCLUDE_DIRS})
endforeach()

# Circular static archives: cli in core needs the example registry; examples
# need certificate/element symbols from core. GNU ld does not rescan an
# archive already visited, so list core again after examples.
target_link_libraries(Harmony PRIVATE harmony_core harmony_examples harmony_core)
target_link_libraries(HarmonyUI PRIVATE harmony_core harmony_examples harmony_core)

# -----------------------------------------------------------------------------
# 5. Tests (testharmony links harmony_core + harmony_examples)
# -----------------------------------------------------------------------------
enable_testing()
add_subdirectory(tests)

# -----------------------------------------------------------------------------
# 6. Optional API documentation (Doxygen)
# -----------------------------------------------------------------------------
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/doxygen.cmake)

# -----------------------------------------------------------------------------
# 7. Windows Installer Configuration (CPack + NSIS)
# -----------------------------------------------------------------------------

# Bundle runtime libraries
include(InstallRequiredSystemLibraries)

# CPack metadata
set(CPACK_PACKAGE_NAME "Harmony")
set(CPACK_PACKAGE_VENDOR "CRESYM")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Harmonic stability assessment of PE-penetrated power systems")
set(CPACK_PACKAGE_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Harmony")

# CPack requires LICENSE to have .txt extension
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${CMAKE_CURRENT_BINARY_DIR}/LICENSE.txt" COPYONLY)
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_BINARY_DIR}/LICENSE.txt")
endif()

# Platform-specific installer configuration
if(WIN32)
 
    set(CPACK_GENERATOR "NSIS")
    set(CPACK_NSIS_DISPLAY_NAME "Harmony")
    set(CPACK_NSIS_PACKAGE_NAME "Harmony")
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
    set(CPACK_NSIS_MODIFY_PATH ON)
    # Pairs of "executable_name" "Start Menu Shortcut Label"
    set(CPACK_PACKAGE_EXECUTABLES
        "Harmony" "Harmony"
        "HarmonyUI" "HarmonyUI"
    )

    # Search for NSIS in conda enviornment
    if(DEFINED ENV{CONDA_PREFIX})
        find_program(NSIS_EXEC makensis
            HINTS
                "$ENV{CONDA_PREFIX}/NSIS"
                "$ENV{CONDA_PREFIX}/NSIS/Bin"
                "$ENV{CONDA_PREFIX}/Library/bin"
        )
        if(NSIS_EXEC)
            set(CPACK_NSIS_EXECUTABLE "${NSIS_EXEC}")
        endif()
    endif()

elseif(APPLE AND BUILD_MACOS_BUNDLE)

    set(CPACK_GENERATOR "DragNDrop")
    set(CPACK_DMG_FORMAT "UDZO")
    set(CPACK_DMG_SLA_USE_RESOURCE_FILE_LICENSE ON)
    
    # Enable component-based packaging ONLY on macOS
    set(CPACK_COMPONENTS_ALL Harmony HarmonyUI)
    set(CPACK_COMPONENTS_GROUPING IGNORE)

    set_target_properties(Harmony PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "Harmony"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.CRESYM.Harmony"
    )

    set_target_properties(HarmonyUI PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "HarmonyUI"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.CRESYM.HarmonyUI"
    )

endif()

include(CPack)

#if(WIN32)
#    # 1. Bundle MSVC runtime DLLs (vcruntime140.dll, msvcp140.dll, etc.)
#    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
#    include(InstallRequiredSystemLibraries)
#    install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION bin)
#
#    # 2. Bundle the ImGui font file if fetched by link_implot
#    if(EXISTS "${HARMONY_IMGUI_FONT_PATH}")
#        install(FILES "${HARMONY_IMGUI_FONT_PATH}" DESTINATION share/harmony/fonts)
#    endif()
#
#    # 3. Point CMake to your active Conda environment's DLL directories
#    set(HARMONY_WIN_DEP_DIRS "")
#    if(DEFINED ENV{CONDA_PREFIX})
#        list(APPEND HARMONY_WIN_DEP_DIRS
#            "$ENV{CONDA_PREFIX}/Library/bin" # SymEngine, FLINT, GMP, MPFR, MPC, winpthread, libgcc, SUNDIALS, GLFW, ImPlot
#            "$ENV{CONDA_PREFIX}/bin"
#        )
#    endif()
#    # Uncomment below ONLY if your Gurobi license permits redistributing gurobi*.dll:
#    # if(GUROBI_PATH)
#    #     list(APPEND HARMONY_WIN_DEP_DIRS "${GUROBI_PATH}/bin")
#    # endif()
#
#    # 4. Install executables and recursively copy all required Conda DLLs into bin/
#    install(TARGETS Harmony HarmonyUI
#        RUNTIME_DEPENDENCIES
#            DIRECTORIES ${HARMONY_WIN_DEP_DIRS}
#            PRE_EXCLUDE_REGEXES
#                "api-ms-.*"
#                "ext-ms-.*"
#            POST_EXCLUDE_REGEXES
#                ".*[Ss]ystem32/.*\\.dll"
#                ".*[Ww]indows/.*\\.dll"
#                ".*gurobi.*" # Remove this line if you are licensed to redistribute Gurobi DLLs
#        RUNTIME DESTINATION bin
#    )
#
#    # 5. Copy LICENSE to LICENSE.txt for the installer wizard and include it in the install folder
#    configure_file(
#        "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
#        "${CMAKE_CURRENT_BINARY_DIR}/LICENSE.txt"
#        COPYONLY
#    )
#    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" DESTINATION .)
#
#    # 6. Configure CPack to generate a Windows NSIS .exe installer with a License Agreement screen
#    set(CPACK_GENERATOR "NSIS")
#    set(CPACK_PACKAGE_NAME "Harmony")
#    set(CPACK_PACKAGE_VENDOR "Harmony")
#    set(CPACK_PACKAGE_VERSION "1.0.0")
#    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Harmony Power System Analysis & UI")
#    set(CPACK_PACKAGE_INSTALL_DIRECTORY "Harmony")
#    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_BINARY_DIR}/LICENSE.txt")
#
#    set(CPACK_NSIS_DISPLAY_NAME "Harmony")
#    set(CPACK_NSIS_PACKAGE_NAME "Harmony")
#    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
#    set(CPACK_NSIS_MODIFY_PATH ON) # Offers a checkbox to add Harmony\bin to the user's PATH
#
#    # Add a Start Menu shortcut for HarmonyUI
#    set(CPACK_NSIS_CREATE_ICONS_EXTRA
#        "CreateShortCut '$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\Harmony UI.lnk' '$INSTDIR\\\\bin\\\\HarmonyUI.exe'"
#    )
#    set(CPACK_NSIS_DELETE_ICONS_EXTRA
#        "Delete '$SMPROGRAMS\\\\$STARTMENU_FOLDER\\\\Harmony UI.lnk'"
#    )
#
#    include(CPack)
#endif()

