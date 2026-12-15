# -----------------------------------------------------------------------------
# cmake/sources.cmake
#
# This file keeps track of all Harmony source files (.cpp) and header
# files (.h).
#
# If you add, remove, or rename files in the project, this is the place
# to update them.
#
# The file also organizes the project structure shown in Visual Studio
# (folders/groups in the Solution Explorer) to keep the workspace tidy.
#
# CMakeLists.txt includes this file and uses the variables defined here
# (HARMONY_SOURCE_FILES and HARMONY_HEADER_FILES) to build Harmony.
#
# The file is organized into five sections:
#   1. Group header files (.h)
#   2. Group source files (.cpp)
#   3. Collect all header files into HARMONY_HEADER_FILES
#   4. Collect all source files into HARMONY_SOURCE_FILES
#   5. Define Visual Studio project groups (filters)
#
# In short:
# - Add new source/header files here
# - Keep project file organization here
# - No compiler settings or external library configuration are handled here
#
# Build settings are configured in CMakeLists.txt
# External libraries are configured in cmake/dependencies.cmake
# -----------------------------------------------------------------------------


# -----------------------------------------------------------------------------
# 1. Group header files (.h)
# -----------------------------------------------------------------------------
set(Element_Header_Files src/Elements/Element.h src/Elements/Dynamic_device.h)
set(Element_Converter_Header_Files
    src/Elements/Converter/Converter.h
    src/Elements/Converter/MMC.h
    src/Elements/Converter/TwoLC.h
)
set(Element_Impedance_Header_Files
    src/Elements/Impedance/Impedance_base.h
    src/Elements/Impedance/Impedance.h
    src/Elements/Impedance/Resistor.h
    src/Elements/Impedance/Admittance.h
    src/Elements/Impedance/Capacitor.h
    src/Elements/Impedance/Inductor.h
)
set(Element_Load_Header_Files
    src/Elements/Load/Load_base.h
    src/Elements/Load/Load.h
    src/Elements/Load/Load_PQ.h
)
set(Element_Switch_Header_Files
    src/Elements/Switch/Switch.h
)
set(Element_Source_Header_Files 
    src/Elements/Source/Source_base.h
    src/Elements/Source/AC_source.h
    src/Elements/Machine/Generator.h
    src/Elements/Machine/Sg_controls.h
    src/Elements/Source/DC_source.h
)
set(Element_Transformer_Header_Files
    src/Elements/Transformer/Transformer_base.h
    src/Elements/Transformer/Transformer_classic.h
    src/Elements/Transformer/Transformer_Delta_Delta.h
    src/Elements/Transformer/Transformer_Delta_Delta_real.h
    src/Elements/Transformer/Transformer_Delta_Y.h
    src/Elements/Transformer/Transformer_Delta_Y_real.h
    src/Elements/Transformer/Transformer_real.h
    src/Elements/Transformer/Transformer_Y_Delta.h
    src/Elements/Transformer/Transformer_Y_Delta_real.h
    src/Elements/Transformer/Transformer_Y_Y.h
    src/Elements/Transformer/Transformer_Y_Y_real.h
)
set(Element_Transmission_Line_Header_Files
    src/Elements/Transmission_Line/Cable.h
    src/Elements/Transmission_Line/overhead_line.h
    src/Elements/Transmission_Line/Transmissionline.h
    src/Elements/Transmission_Line/Pi_line.h
    src/Elements/Transmission_Line/Line_ladder.h
)
set(Element_RES_Header_Files
    src/Elements/RES/RES_base.h
    src/Elements/RES/WT4_plant.h
    src/Elements/RES/WT3_plant.h
    src/Elements/RES/PV_plant.h
)
set(Solver_State_Space_Model_Header_Files
    src/Solver/State_Space_Model/State_Space_Model.h
)
set(Solver_OPF_Header_Files
    src/Solver/OPF/Powerflow.h
)
set(Solver_DQsym_Header_Files
    src/Solver/DQsym/DQsym.h
    src/Solver/DQsym/DQsym_detail.h
)
set(Solver_Stability_Estimate_Header_Files
    src/Solver/Stability_Estimate/Stability_estimate.h
    src/Solver/Stability_Estimate/Stability_scan.h
)
set(Solver_Certificate_Header_Files
    src/Solver/Certificate/Certificate_spec.h
    src/Solver/Certificate/Geometric_certificates.h
    src/Solver/Certificate/Stability_certificate.h
    src/Solver/Certificate/Device_gate.h
    src/Solver/Certificate/PnP_library.h
    src/Solver/Certificate/Operating_region.h
    src/Solver/Certificate/Tuning_assistant.h
    src/Solver/Certificate/Local_vs_system.h
)
set(Solver_Helper_Functions_Header_Files
    src/Solver/Helper_Functions/Helper_Functions.h
    src/Solver/Helper_Functions/Standard_functions.h
    src/Solver/Helper_Functions/Differential_equations.h
    src/Solver/Helper_Functions/Symbolic_functions.h
    src/Solver/Helper_Functions/Writer.h
    src/Solver/Helper_Functions/DQsym_Conversion_Functions.h
    src/Solver/Helper_Functions/StateSpace_response.h
)
set(Control_Header_Files
    src/Control/Control_block.h
    src/Control/Filter.h
    src/Control/Integrator.h
    src/Control/Phase_locked_loop.h
    src/Control/Grid_forming.h
)
set(Controller_Header_Files
    src/Control/Controller/Controller.h
    src/Control/Controller/Controller_slot.h
    src/Control/Controller/ProportionalIntegral_controller.h
    src/Control/Controller/Proportional_controller.h
)
set(Core_Header_Files
    src/core/Constants.h
    src/core/Output_paths.h
    src/core/Repo_paths.h
    src/core/Include_components.h
    src/core/Include_control_blocks.h
    src/core/Location.h
)
set(Network_Header_Files
    src/network/Bus.h
    src/network/network.h
    src/network/SubNetwork.h
)
set(Ui_Shared_Header_Files
    src/ui/cli.h
    src/ui/harmony_banner.h
    src/ui/harmony_banner_gui.h
    src/ui/Visualization.h
    src/ui/stb_image_write.h
)
set(Ui_Header_Files
    src/ui/harmony_launcher.h
    src/ui/log_capture.h
)
set(Examples_Header_files
    src/examples/Examples.h
    src/examples/example_registry.h
)

# -----------------------------------------------------------------------------
# 2. Group source files (.cpp)
# -----------------------------------------------------------------------------
set(Element_Source_Files src/Elements/Element.cpp src/Elements/Dynamic_device.cpp src/Elements/Dynamic_device_hss.cpp)
set(Element_Converter_Source_Files
    src/Elements/Converter/Converter.cpp
    src/Elements/Converter/MMC.cpp
    src/Elements/Converter/MMC_dynamics.cpp
    src/Elements/Converter/MMC_linearisation.cpp
    src/Elements/Converter/MMC_hss.cpp
    src/Elements/Converter/MMC_time_domain.cpp
    src/Elements/Converter/TwoLC.cpp
    src/Elements/Converter/GridConverterCore.cpp
)
# Outside the unity units: the batches of the other sources stay as they are.
set_source_files_properties(src/Elements/Converter/MMC_hss.cpp src/Elements/Dynamic_device_hss.cpp
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
set(Element_Impedance_Source_Files
    src/Elements/Impedance/Impedance_base.cpp
    src/Elements/Impedance/Impedance.cpp
    src/Elements/Impedance/Resistor.cpp
    src/Elements/Impedance/Admittance.cpp
    src/Elements/Impedance/Capacitor.cpp
    src/Elements/Impedance/Inductor.cpp
)
set(Element_Load_Source_Files
    src/Elements/Load/Load_base.cpp
    src/Elements/Load/Load.cpp
    src/Elements/Load/Load_PQ.cpp
)
set(Element_Switch_Source_Files
    src/Elements/Switch/Switch.cpp
)
set(Element_Source_Source_Files 
    src/Elements/Source/Source_base.cpp
    src/Elements/Source/AC_source.cpp
    src/Elements/Machine/Generator.cpp
    src/Elements/Machine/Sg_controls.cpp
    src/Elements/Source/DC_source.cpp
)
set(Element_Transformer_Source_Files
    src/Elements/Transformer/Transformer_base.cpp
    src/Elements/Transformer/Transformer_classic.cpp
    src/Elements/Transformer/Transformer_Delta_Delta.cpp
    src/Elements/Transformer/Transformer_Delta_Delta_real.cpp
    src/Elements/Transformer/Transformer_Delta_Y.cpp
    src/Elements/Transformer/Transformer_Delta_Y_real.cpp
    src/Elements/Transformer/Transformer_real.cpp
    src/Elements/Transformer/Transformer_Y_Delta.cpp
    src/Elements/Transformer/Transformer_Y_Delta_real.cpp
    src/Elements/Transformer/Transformer_Y_Y.cpp
    src/Elements/Transformer/Transformer_Y_Y_real.cpp
)
set(Element_Transmission_Line_Source_Files
    src/Elements/Transmission_Line/Cable.cpp
    src/Elements/Transmission_Line/overhead_line.cpp
    src/Elements/Transmission_Line/Transmissionline.cpp
    src/Elements/Transmission_Line/Pi_line.cpp
    src/Elements/Transmission_Line/Line_ladder.cpp
)
set(Element_RES_Source_Files
    src/Elements/RES/RES_base.cpp
    src/Elements/RES/WT4_plant.cpp
    src/Elements/RES/WT3_plant.cpp
    src/Elements/RES/PV_plant.cpp
)
set(Solver_State_Space_Model_Source_Files
    src/Solver/State_Space_Model/State_Space_Model.cpp
)
set(Solver_Stability_Estimate_Source_Files
    src/Solver/Stability_Estimate/Stability_estimate.cpp
    src/Solver/Stability_Estimate/Stability_scan.cpp
)
set(Solver_Certificate_Source_Files
    src/Solver/Certificate/Geometric_certificates.cpp
    src/Solver/Certificate/Stability_certificate.cpp
    src/Solver/Certificate/Device_gate.cpp
    src/Solver/Certificate/PnP_library.cpp
    src/Solver/Certificate/Operating_region.cpp
    src/Solver/Certificate/Tuning_assistant.cpp
    src/Solver/Certificate/Local_vs_system.cpp
)
set(Solver_OPF_Source_Files
    src/Solver/OPF/Powerflow_data.cpp
    src/Solver/OPF/Powerflow_network_params.cpp
    src/Solver/OPF/Powerflow_solver.cpp
    src/Solver/OPF/Opf_model.cpp
    src/Solver/OPF/Opf_backend_gurobi.cpp
    src/Solver/OPF/Opf_backend_clarabel.cpp
    src/Solver/OPF/Opf_backend_scip.cpp
    src/Solver/OPF/Opf_backend_ipopt.cpp
    src/Solver/OPF/Opf_results_csv.cpp
)
set(Solver_DQsym_Source_Files
    src/Solver/DQsym/DQsym.cpp
    src/Solver/DQsym/DQsym_power_flow.cpp
    src/Solver/DQsym/DQsym_results.cpp
)
set(Solver_Helper_Functions_Source_Files
    src/Solver/Helper_Functions/Standard_functions.cpp
    src/Solver/Helper_Functions/Differential_equations.cpp
    src/Solver/Helper_Functions/Symbolic_functions.cpp
    src/Solver/Helper_Functions/Writer.cpp
    src/Solver/Helper_Functions/DQsym_Conversion_Functions.cpp
    src/Solver/Helper_Functions/StateSpace_response.cpp
)
set(Control_Source_Files
    src/Control/Control_block.cpp
    src/Control/Filter.cpp
    src/Control/Integrator.cpp
)
set(Controller_Source_Files
    src/Control/Controller/Controller.cpp
    src/Control/Controller/Controller_slot.cpp
    src/Control/Controller/ProportionalIntegral_controller.cpp
    src/Control/Controller/Proportional_controller.cpp
)
set(Core_Source_Files
    src/core/Constants.cpp
    src/core/Output_paths.cpp
    src/core/Repo_paths.cpp
)
set(Network_Source_Files
    src/network/Bus.cpp
    src/network/network.cpp
    src/network/SubNetwork.cpp
)
set(Source_Files
    src/main.cpp
)
set(Json_Source_Files
    src/json/analysis_computations.cpp
    src/json/Input_schema.cpp
    src/json/component_builder.cpp
    src/json/computation_runner.cpp
    src/json/json_parameters.cpp
    src/json/json_overrides.cpp
    src/json/json_validator.cpp
    src/json/named_blocks.cpp
    src/json/simulation_builder.cpp
)
set(Json_Header_Files
    src/json/analysis_computations.h
    src/json/Input_schema.h
    src/json/component_builder.h
    src/json/computation_runner.h
    src/json/json_parameters.h
    src/json/json_overrides.h
    src/json/json_validator.h
    src/json/named_blocks.h
    src/json/simulation_builder.h
)
set(Examples_Source_files
    src/examples/example_registry.cpp
    src/examples/example_OPF_single_area.cpp
    src/examples/example_json_counterparts.cpp
    src/examples/example_stability_cuts.cpp
    src/examples/example_OPF_csv.cpp
    src/examples/example_OPF_ac.cpp
    src/examples/example_OPF_SLO.cpp
    src/examples/example_IEEE14_cgmes.cpp
    src/examples/example_IEEE118.cpp
    src/examples/example_IEEE14_hvdc_cgmes.cpp
    src/examples/example_OPF_double_area.cpp
    src/examples/example_OPF_all_components.cpp
    src/examples/example_OPF_csv_1.cpp
    src/examples/example_OPF_ieee.cpp
    src/examples/example_OPF_PV.cpp
    src/examples/example_OPF_WT.cpp
    src/examples/example_DQsym_math_operations.cpp
    src/examples/example_generator.cpp
    src/examples/example_gfl_gfm_share.cpp
    src/examples/example_sg_pss_tuning.cpp
    src/examples/example_MMC.cpp
    src/examples/example_MMC_gfm.cpp
    src/examples/example_certificate_figures.cpp
    src/examples/example_WT4_plant.cpp
    src/examples/example_2LC.cpp
    src/examples/example_2LC_LCL.cpp
    src/examples/example_WT4_plant_pscad.cpp
    src/examples/example_WT3_plant.cpp
    src/examples/example_PV_plant.cpp
    src/examples/example_PV_ydq_compare.cpp
    src/examples/example_OHL.cpp
    src/examples/example_cable.cpp
    src/examples/example_transformer.cpp
    src/examples/example_constructors.cpp
    src/examples/example_visuals.cpp
    src/examples/example_stability_check.cpp
    src/examples/example_admittance_parameters.cpp
    src/examples/example_point2point_case.cpp
    src/examples/example_DQsym_DSSS2.cpp
    src/examples/example_DQsym_RLC.cpp
    src/examples/example_DQsym_Simple_MMC.cpp
    src/examples/example_DQsym_MMC_controlled.cpp
    src/examples/example_state_space.cpp   
    src/examples/example_PLL_test.cpp
)
# The command-line interface (and the example registry it calls) is its own library, harmony_cli.
set(Cli_Source_Files
    src/ui/cli.cpp
)
set(Ui_Shared_Source_Files
    src/ui/harmony_banner.cpp
    src/ui/harmony_banner_gui.cpp
    src/ui/Visualization.cpp
)
set(Ui_Source_Files
    src/ui/harmony_launcher.cpp
    src/ui/log_capture.cpp
    src/ui/harmony_ui_main.cpp
)

# -----------------------------------------------------------------------------
# 3. Define HARMONY_HEADER_FILES variable
# -----------------------------------------------------------------------------
set(HARMONY_HEADER_FILES
    ${Core_Header_Files}
    ${Network_Header_Files}
    ${Element_Header_Files}
    ${Element_Converter_Header_Files}
    ${Element_Impedance_Header_Files}
    ${Element_Load_Header_Files}
    ${Element_Source_Header_Files}
    ${Element_Transformer_Header_Files}
    ${Element_Transmission_Line_Header_Files}
    ${Element_Switch_Header_Files}
    ${Element_RES_Header_Files}
    ${Control_Header_Files}
    ${Controller_Header_Files}
    ${Solver_OPF_Header_Files}
    ${Solver_DQsym_Header_Files}
    ${Solver_Stability_Estimate_Header_Files}
    ${Solver_Certificate_Header_Files}
    ${Solver_Helper_Functions_Header_Files}
    ${Solver_State_Space_Model_Header_Files}
    ${Json_Header_Files}
    ${Ui_Shared_Header_Files}
    ${Ui_Header_Files}
)

# -----------------------------------------------------------------------------
# 4. Define HARMONY_SOURCE_FILES variable
# -----------------------------------------------------------------------------
set(HARMONY_SOURCE_FILES
    ${Core_Source_Files}
    ${Network_Source_Files}
    ${Source_Files}
    ${Element_Source_Files}
    ${Element_Converter_Source_Files}
    ${Element_Impedance_Source_Files}
    ${Element_Load_Source_Files}
    ${Element_Source_Source_Files}
    ${Element_Transformer_Source_Files}
    ${Element_Transmission_Line_Source_Files}
    ${Element_Switch_Source_Files}
    ${Element_RES_Source_Files}
    ${Control_Source_Files}
    ${Controller_Source_Files}
    ${Solver_OPF_Source_Files}
    ${Solver_DQsym_Source_Files}
    ${Solver_Stability_Estimate_Source_Files}
    ${Solver_Certificate_Source_Files}
    ${Solver_Helper_Functions_Source_Files}
    ${Solver_State_Space_Model_Source_Files}
    ${Json_Source_Files}
    ${Ui_Shared_Source_Files}
)

# Shared library sources: solver/elements/UI, not examples or src/main.cpp.
set(HARMONY_CORE_SOURCE_FILES ${HARMONY_SOURCE_FILES})
list(REMOVE_ITEM HARMONY_CORE_SOURCE_FILES src/main.cpp)

# HarmonyUI entry point only; links against harmony_core and harmony_examples.
set(HARMONY_UI_SOURCE_FILES ${Ui_Source_Files})

# -----------------------------------------------------------------------------
# 5. Define Visual Studio project filters
# -----------------------------------------------------------------------------
if(MSVC)
    source_group("Header Files\\Core" FILES ${Core_Header_Files})
    source_group("Header Files\\Network" FILES ${Network_Header_Files})
    source_group("Header Files\\Elements" FILES ${Element_Header_Files})
    source_group("Header Files\\Elements\\Converter" FILES ${Element_Converter_Header_Files})
    source_group("Header Files\\Elements\\Impedance" FILES ${Element_Impedance_Header_Files})
    source_group("Header Files\\Elements\\Load" FILES ${Element_Load_Header_Files})
    source_group("Header Files\\Elements\\Source" FILES ${Element_Source_Header_Files})
    source_group("Header Files\\Elements\\Transformer" FILES ${Element_Transformer_Header_Files})
    source_group("Header Files\\Elements\\Transmission Line" FILES ${Element_Transmission_Line_Header_Files})
    source_group("Header Files\\Elements\\Switch" FILES ${Element_Switch_Header_Files})
    source_group("Header Files\\Elements\\RES" FILES ${Element_RES_Header_Files})
    source_group("Header Files\\Control" FILES ${Control_Header_Files})
    source_group("Header Files\\Control\\Controller" FILES ${Controller_Header_Files})
    source_group("Header Files\\Solver" FILES)
    source_group("Header Files\\Solver\\OPF" FILES ${Solver_OPF_Header_Files})
    source_group("Header Files\\Solver\\DQsym" FILES ${Solver_DQsym_Header_Files})
    source_group("Header Files\\Solver\\Stability Estimate" FILES ${Solver_Stability_Estimate_Header_Files})
    source_group("Header Files\\Solver\\Certificate" FILES ${Solver_Certificate_Header_Files})
    source_group("Header Files\\Solver\\State Space Model" FILES ${Solver_State_Space_Model_Header_Files})
    source_group("Header Files\\Solver\\Helper Functions" FILES ${Solver_Helper_Functions_Header_Files})
    source_group("Header Files\\Examples" FILES ${Examples_Header_files})
    source_group("Header Files\\JSON" FILES ${Json_Header_Files})
    source_group("Header Files\\UI" FILES ${Ui_Shared_Header_Files} ${Ui_Header_Files})


    source_group("Source Files" FILES ${Source_Files})
    source_group("Source Files\\Core" FILES ${Core_Source_Files})
    source_group("Source Files\\Network" FILES ${Network_Source_Files})
    source_group("Source Files\\Elements" FILES ${Element_Source_Files})
    source_group("Source Files\\Elements\\Converter" FILES ${Element_Converter_Source_Files})
    source_group("Source Files\\Elements\\Impedance" FILES ${Element_Impedance_Source_Files})
    source_group("Source Files\\Elements\\Load" FILES ${Element_Load_Source_Files})
    source_group("Source Files\\Elements\\Source" FILES ${Element_Source_Source_Files})
    source_group("Source Files\\Elements\\Transformer" FILES ${Element_Transformer_Source_Files})
    source_group("Source Files\\Elements\\Transmission_Line" FILES ${Element_Transmission_Line_Source_Files})
    source_group("Source Files\\Elements\\Switch" FILES ${Element_Switch_Source_Files})
    source_group("Source Files\\Elements\\RES" FILES ${Element_RES_Source_Files})
    source_group("Source Files\\Control" FILES ${Control_Source_Files})
    source_group("Source Files\\Control\\Controller" FILES ${Controller_Source_Files})
    source_group("Source Files\\Solver" FILES)
    source_group("Source Files\\Solver\\OPF" FILES ${Solver_OPF_Source_Files})
    source_group("Source Files\\Solver\\DQsym" FILES ${Solver_DQsym_Source_Files})
    source_group("Source Files\\Solver\\Stability Estimate" FILES ${Solver_Stability_Estimate_Source_Files})
    source_group("Source Files\\Solver\\Certificate" FILES ${Solver_Certificate_Source_Files})
    source_group("Source Files\\Solver\\State Space Model" FILES ${Solver_State_Space_Model_Source_Files})
    source_group("Source Files\\Solver\\Helper Functions" FILES ${Solver_Helper_Functions_Source_Files})
    source_group("Source Files\\Examples" FILES ${Examples_Source_files})
    source_group("Source Files\\JSON" FILES ${Json_Source_Files})
    source_group("Source Files\\UI" FILES ${Ui_Shared_Source_Files} ${Ui_Source_Files})
endif()
