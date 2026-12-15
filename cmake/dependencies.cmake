# -----------------------------------------------------------------------------
# Harmony External Dependencies
#
# This file handles all third-party libraries required by Harmony:
#
#   - Eigen      (linear algebra)
#   - SymEngine  (symbolic mathematics)
#   - Sundials   (numerical solvers)
#   - ImPlot     (interactive plotting)
#   - OPF solvers (optimization): Gurobi, Clarabel, SCIP, Ipopt - each optional
#
# Each function below connects ("links") a library to a build target
# (i.e., a program being compiled).
#
# These functions are called from CMakeLists.txt for:
#   - Harmony            (main Harmony executable)
#   - testharmony        (unit tests)
#   - testexamples       (example/test problems)
# -----------------------------------------------------------------------------


# Eigen
function(link_eigen TARGET_NAME)
    find_package(Eigen3 REQUIRED)
    target_link_libraries(
        ${TARGET_NAME}
        PRIVATE
        Eigen3::Eigen
    )
endfunction()

# SymEngine
function(link_symengine TARGET_NAME)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)   #symengine requires this
    find_package(SymEngine CONFIG)
    set(CMAKE_CXX_FLAGS_RELEASE ${CMAKE_CXX_FLAGS_RELEASE})
    target_include_directories(
        ${TARGET_NAME}
        PRIVATE
        ${SYMENGINE_INCLUDE_DIRS}
    )
    target_link_libraries(
        ${TARGET_NAME}
        PRIVATE
        ${SYMENGINE_LIBRARIES}
    )
endfunction()

# Sundials
function(link_sundials TARGET_NAME)
    find_package(SUNDIALS 7.0 REQUIRED)
    target_link_libraries(
        ${TARGET_NAME}
        PRIVATE
        SUNDIALS::kinsol
        SUNDIALS::sunmatrixdense
        SUNDIALS::sunlinsoldense
        SUNDIALS::nvecserial
    )
endfunction()

# Implot
function (link_implot TARGET_NAME)
    # Find Implot (requires various other libraries)
    find_package(imgui REQUIRED)
    find_package(implot REQUIRED)
    find_package(glfw3 REQUIRED)
    find_package(OpenGL REQUIRED)

    # ImGui (needed by Implot)
    include(FetchContent)
    FetchContent_Declare(
        imgui_source
        URL      https://github.com/ocornut/imgui/archive/refs/tags/v1.92.3.zip
    )
    FetchContent_MakeAvailable(imgui_source)
    
    set(IMGUI_BACKEND_DIR "${imgui_source_SOURCE_DIR}/backends")
    set(HARMONY_IMGUI_FONT_PATH "${imgui_source_SOURCE_DIR}/misc/fonts/Cousine-Regular.ttf" CACHE INTERNAL "")
    
    target_include_directories(
        ${TARGET_NAME}
        PRIVATE
        ${IMGUI_BACKEND_DIR}
    )
    if (APPLE)
        message(STATUS "macOS detected: Adding ImGui backend source files to build")
        list(APPEND IMGUI_BACKEND_SOURCES 
            ${IMGUI_BACKEND_DIR}/imgui_impl_glfw.cpp
            ${IMGUI_BACKEND_DIR}/imgui_impl_opengl3.cpp)
        target_sources(
            ${TARGET_NAME}
            PRIVATE
            ${IMGUI_BACKEND_SOURCES})
    endif()

    # Link implot and all its dependencies
    target_link_libraries(
        ${TARGET_NAME}
        PRIVATE
        imgui::imgui
        implot::implot
        glfw
        ${OPENGL_LIBRARIES}
    )
    if(APPLE)
        target_link_libraries(${TARGET_NAME} PRIVATE
            "-framework Cocoa"
            "-framework IOKit"
            "-framework CoreFoundation"
            "-framework OpenGL")
    endif()

    if(EXISTS "${HARMONY_IMGUI_FONT_PATH}")
        target_compile_definitions(${TARGET_NAME} PRIVATE
            "HARMONY_IMGUI_FONT_PATH=\"${HARMONY_IMGUI_FONT_PATH}\"")
    endif()

endfunction()


# nlohmann_json
function(link_nlohmann_json TARGET_NAME)
    find_package(nlohmann_json CONFIG REQUIRED)
    target_link_libraries(
        ${TARGET_NAME}
        PRIVATE
        nlohmann_json::nlohmann_json
    )
endfunction()


# Gurobi
# Gurobi is loaded at run time (src/Solver/OPF/Opf_backend_gurobi.cpp): no Gurobi header or library is needed to
# build, every build starts without Gurobi installed, and uses it when it finds it (GUROBI_HOME, as the Gurobi
# installer sets it, HARMONY_GUROBI_LIBRARY, the usual installation folders). GUROBI_PATH, if given, is one more
# place the build looks in first. HARMONY_WITH_GUROBI=OFF leaves the backend out.
set(GUROBI_PATH "" CACHE PATH "Gurobi installation searched first at run time (optional; Gurobi is loaded at run time)")
option(HARMONY_WITH_GUROBI "Gurobi backend, loaded at run time when Gurobi is installed" ON)
function(link_gurobi TARGET_NAME)
    if(NOT HARMONY_WITH_GUROBI)
        return()
    endif()
    if(GUROBI_PATH AND NOT EXISTS "${GUROBI_PATH}")
        message(WARNING "GUROBI_PATH=\"${GUROBI_PATH}\" does not exist; Gurobi is still searched at run time.")
    endif()
    # dlopen / LoadLibrary
    target_link_libraries(${TARGET_NAME} PRIVATE ${CMAKE_DL_LIBS})
endfunction()


# -----------------------------------------------------------------------------
# OPF solvers
# -----------------------------------------------------------------------------
# The OPF model (src/Solver/OPF/Opf_model.h) is solved by one of four backends, chosen per case
# ("solver" in JSON, PowerFlow::setSolver in C++). A backend is built when its library is found:
#
#   Gurobi    loaded at run time when installed (commercial licence); -DGUROBI_PATH=<installation> is searched first
#   SCIP      find_package(SCIP)                      (conda: scip)
#   Ipopt     header IpIpoptApplication.hpp + library (conda: ipopt)
#   Clarabel  -DCLARABEL_ROOT=<Clarabel.cpp built with cargo>, or fetched and built here when cargo (Rust) is found
#             (conda: rust). -DHARMONY_FETCH_CLARABEL=OFF switches the fetch off.
#
# The result is written to <build>/generated/Harmony_solvers.h (a header instead of -D flags, because the
# targets share one precompiled header).
set(CLARABEL_ROOT "" CACHE PATH "Clarabel.cpp source tree that has been built (include/, rust_wrapper/target/release)")
option(HARMONY_FETCH_CLARABEL "Fetch and build Clarabel.cpp when cargo is available" ON)
option(HARMONY_WITH_SCIP "Use SCIP when found" ON)
option(HARMONY_WITH_IPOPT "Use Ipopt when found" ON)

function(harmony_find_opf_solvers)
    get_property(_searched GLOBAL PROPERTY HARMONY_OPF_SOLVERS_SEARCHED)
    if(_searched)
        return()
    endif()
    set_property(GLOBAL PROPERTY HARMONY_OPF_SOLVERS_SEARCHED TRUE)
    set(_found "")

    # Gurobi: compiled always, loaded at run time
    set(_gurobi 0)
    if(HARMONY_WITH_GUROBI)
        set(_gurobi 1)
        list(APPEND _found "gurobi (at run time, if installed)")
    endif()

    # SCIP
    set(_scip 0)
    if(HARMONY_WITH_SCIP)
        find_package(SCIP CONFIG QUIET)
        if(SCIP_FOUND AND TARGET libscip)
            set(_scip 1)
            list(APPEND _found scip)
        endif()
    endif()

    # Ipopt
    set(_ipopt 0)
    if(HARMONY_WITH_IPOPT)
        find_path(HARMONY_IPOPT_INCLUDE_DIR IpIpoptApplication.hpp PATH_SUFFIXES coin-or coin)
        find_library(HARMONY_IPOPT_LIBRARY NAMES ipopt ipopt-3 libipopt libipopt-3 ipopt.dll)
        if(HARMONY_IPOPT_INCLUDE_DIR AND HARMONY_IPOPT_LIBRARY)
            set(_ipopt 1)
            list(APPEND _found ipopt)
        endif()
    endif()

    # Clarabel (Rust solver with a C/C++ interface, linked statically)
    set(_clarabel 0)
    set(_clarabel_inc "")
    set(_clarabel_lib "")
    if(CLARABEL_ROOT)
        find_library(HARMONY_CLARABEL_LIBRARY NAMES libclarabel_c.a clarabel_c.lib clarabel_c
            PATHS "${CLARABEL_ROOT}/rust_wrapper/target/release" "${CLARABEL_ROOT}/lib" NO_DEFAULT_PATH)
        if(HARMONY_CLARABEL_LIBRARY AND EXISTS "${CLARABEL_ROOT}/include/clarabel.hpp")
            set(_clarabel 1)
            set(_clarabel_inc "${CLARABEL_ROOT}/include")
            set(_clarabel_lib "${HARMONY_CLARABEL_LIBRARY}")
        else()
            message(WARNING "CLARABEL_ROOT=${CLARABEL_ROOT}: include/clarabel.hpp or the built library (rust_wrapper/target/release) not found")
        endif()
    elseif(HARMONY_FETCH_CLARABEL)
        # Rust toolchain, checked once here so that a broken or half-installed toolchain leaves Clarabel out
        # instead of failing the build:
        # - cargo and rustc of the active conda environment first (environment.yml has rust), then the PATH,
        #   then rustup's %USERPROFILE%\.cargo\bin (Visual Studio builds often do not have it on their PATH);
        # - rustc is taken next to cargo and handed to cargo as RUSTC (build scripts such as autocfg call it);
        # - "rustc --version" and "cargo --version" run here, one after the other: a rustup proxy that still has
        #   to install its toolchain does it now, once, and not in the parallel build scripts of the build,
        #   where the downloads collide ("could not rename ... .partial", "detected conflict").
        set(_rust_hints "")
        if(DEFINED ENV{CONDA_PREFIX})
            list(APPEND _rust_hints "$ENV{CONDA_PREFIX}/bin" "$ENV{CONDA_PREFIX}/Library/bin")
        endif()
        if(DEFINED ENV{CARGO_HOME})
            list(APPEND _rust_hints "$ENV{CARGO_HOME}/bin")
        endif()
        if(DEFINED ENV{USERPROFILE})
            list(APPEND _rust_hints "$ENV{USERPROFILE}/.cargo/bin")
        endif()
        if(DEFINED ENV{HOME})
            list(APPEND _rust_hints "$ENV{HOME}/.cargo/bin")
        endif()
        find_program(HARMONY_CARGO cargo HINTS ${_rust_hints})
        if(HARMONY_CARGO)
            get_filename_component(_cargo_dir "${HARMONY_CARGO}" DIRECTORY)
            find_program(HARMONY_RUSTC rustc HINTS "${_cargo_dir}" NO_DEFAULT_PATH)
            if(NOT HARMONY_RUSTC)
                find_program(HARMONY_RUSTC rustc HINTS ${_rust_hints})
            endif()
            set(_rust_ok FALSE)
            if(HARMONY_RUSTC)
                execute_process(COMMAND "${HARMONY_RUSTC}" --version
                    RESULT_VARIABLE _rc_res OUTPUT_VARIABLE _rc_out ERROR_VARIABLE _rc_err
                    OUTPUT_STRIP_TRAILING_WHITESPACE TIMEOUT 900)
                if(_rc_res EQUAL 0)
                    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "RUSTC=${HARMONY_RUSTC}" "${HARMONY_CARGO}" --version
                        RESULT_VARIABLE _cg_res OUTPUT_VARIABLE _cg_out ERROR_VARIABLE _cg_err
                        OUTPUT_STRIP_TRAILING_WHITESPACE TIMEOUT 900)
                    if(_cg_res EQUAL 0)
                        set(_rust_ok TRUE)
                        message(STATUS "Clarabel: ${_cg_out}, ${_rc_out} (${_cargo_dir})")
                    else()
                        message(STATUS "Clarabel: '${HARMONY_CARGO} --version' failed, solver left out: ${_cg_err}")
                    endif()
                else()
                    message(STATUS "Clarabel: '${HARMONY_RUSTC} --version' failed, solver left out: ${_rc_err}\n"
                                   "   A rustup toolchain that is half installed is repaired by: rustup toolchain uninstall "
                                   "stable; rustup toolchain install stable --profile minimal. Or build in the conda "
                                   "environment 'harmony' (environment.yml has rust), or -DHARMONY_FETCH_CLARABEL=OFF.")
                endif()
            else()
                message(STATUS "Clarabel: cargo found (${HARMONY_CARGO}) but no rustc, solver left out "
                               "(conda install -c conda-forge rust, or rustup, or -DCLARABEL_ROOT=...)")
            endif()
            if(NOT _rust_ok)
                set(HARMONY_CARGO "")
            endif()
        endif()
        if(HARMONY_CARGO)
            # Sources only (SOURCE_SUBDIR without a CMakeLists.txt keeps Clarabel's own CMake project, with its
            # examples, out of this build); the Rust library is built by cargo, always optimised.
            include(FetchContent)
            FetchContent_Declare(clarabel_cpp
                GIT_REPOSITORY https://github.com/oxfordcontrol/Clarabel.cpp.git
                GIT_TAG v0.11.1
                GIT_SHALLOW TRUE
                SOURCE_SUBDIR harmony_sources_only)
            FetchContent_MakeAvailable(clarabel_cpp)
            if(EXISTS "${clarabel_cpp_SOURCE_DIR}/include/clarabel.hpp" AND EXISTS "${clarabel_cpp_SOURCE_DIR}/rust_wrapper/Cargo.toml")
                if(WIN32)
                    set(_clarabel_lib "${clarabel_cpp_SOURCE_DIR}/rust_wrapper/target/release/clarabel_c.lib")
                else()
                    set(_clarabel_lib "${clarabel_cpp_SOURCE_DIR}/rust_wrapper/target/release/libclarabel_c.a")
                endif()
                add_custom_command(OUTPUT "${_clarabel_lib}"
                    # --cap-lints allow: Clarabel's own Rust warnings (unused imports, lifetimes) are not ours
                    COMMAND "${CMAKE_COMMAND}" -E env "RUSTC=${HARMONY_RUSTC}" "RUSTFLAGS=--cap-lints allow"
                            "${HARMONY_CARGO}" build --release
                    WORKING_DIRECTORY "${clarabel_cpp_SOURCE_DIR}/rust_wrapper"
                    COMMENT "Building Clarabel (cargo build --release)"
                    VERBATIM)
                add_custom_target(harmony_clarabel DEPENDS "${_clarabel_lib}")
                set(_clarabel 1)
                set(_clarabel_inc "${clarabel_cpp_SOURCE_DIR}/include")
            else()
                message(WARNING "Clarabel: the fetched sources are incomplete, solver left out")
            endif()
        else()
            message(STATUS "Clarabel: cargo (Rust) not found, solver left out (conda install -c conda-forge rust, or -DCLARABEL_ROOT=...)")
        endif()
    endif()
    if(_clarabel)
        list(APPEND _found clarabel)
    endif()

    set(HARMONY_HAVE_GUROBI ${_gurobi} CACHE INTERNAL "")
    set(HARMONY_HAVE_SCIP ${_scip} CACHE INTERNAL "")
    set(HARMONY_HAVE_IPOPT ${_ipopt} CACHE INTERNAL "")
    set(HARMONY_HAVE_CLARABEL ${_clarabel} CACHE INTERNAL "")
    set(HARMONY_CLARABEL_INCLUDE "${_clarabel_inc}" CACHE INTERNAL "")
    set(HARMONY_CLARABEL_LINK "${_clarabel_lib}" CACHE INTERNAL "")

    set(_text "// Generated by cmake/dependencies.cmake: OPF solvers of this build.\n#pragma once\n")
    foreach(_s GUROBI CLARABEL SCIP IPOPT)
        if(HARMONY_HAVE_${_s})
            string(APPEND _text "#define HARMONY_HAVE_${_s} 1\n")
        endif()
    endforeach()
    if(HARMONY_HAVE_GUROBI AND GUROBI_PATH)
        file(TO_CMAKE_PATH "${GUROBI_PATH}" _gp)
        string(APPEND _text "#define HARMONY_GUROBI_HINT \"${_gp}\"\n")
    endif()
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
    set(_file "${CMAKE_BINARY_DIR}/generated/Harmony_solvers.h")
    set(_old "")
    if(EXISTS "${_file}")
        file(READ "${_file}" _old)
    endif()
    if(NOT "${_old}" STREQUAL "${_text}")
        file(WRITE "${_file}" "${_text}")
    endif()

    if(_found)
        string(REPLACE ";" ", " _list "${_found}")
        message(STATUS "OPF solvers in this build: ${_list}")
    else()
        message(WARNING "No OPF solver found: Harmony builds, but every OPF computation will fail.\n"
            "Install one of: SCIP (conda install scip), Ipopt (conda install ipopt), "
            "Clarabel (conda install rust, fetched at configure time).")
    endif()
endfunction()

function(link_opf_solvers TARGET_NAME)
    harmony_find_opf_solvers()
    target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_BINARY_DIR}/generated")
    if(HARMONY_HAVE_SCIP)
        find_package(SCIP CONFIG QUIET)
        # the conda package has the release library only: use it for every configuration
        set_target_properties(libscip PROPERTIES
            MAP_IMPORTED_CONFIG_DEBUG Release
            MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release
            MAP_IMPORTED_CONFIG_MINSIZEREL Release)
        target_link_libraries(${TARGET_NAME} PRIVATE libscip)
    endif()
    if(HARMONY_HAVE_IPOPT)
        target_include_directories(${TARGET_NAME} PRIVATE "${HARMONY_IPOPT_INCLUDE_DIR}")
        target_link_libraries(${TARGET_NAME} PRIVATE "${HARMONY_IPOPT_LIBRARY}")
    endif()
    if(HARMONY_HAVE_CLARABEL)
        if(HARMONY_CLARABEL_INCLUDE)
            target_include_directories(${TARGET_NAME} PRIVATE "${HARMONY_CLARABEL_INCLUDE}")
        endif()
        target_link_libraries(${TARGET_NAME} PRIVATE "${HARMONY_CLARABEL_LINK}")
        if(TARGET harmony_clarabel)
            add_dependencies(${TARGET_NAME} harmony_clarabel)
        endif()
        # system libraries the Rust runtime in the static library needs
        # (synchronization: WaitOnAddress / WakeByAddress*, used by the Rust std since 1.78)
        if(WIN32)
            target_link_libraries(${TARGET_NAME} PRIVATE ws2_32 userenv bcrypt ntdll advapi32 dbghelp synchronization)
        elseif(APPLE)
            target_link_libraries(${TARGET_NAME} PRIVATE "-framework Security" "-framework CoreFoundation")
        else()
            target_link_libraries(${TARGET_NAME} PRIVATE pthread dl m)
        endif()
    endif()
endfunction()
