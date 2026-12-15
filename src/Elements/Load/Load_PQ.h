#ifndef HARMONY_ELEMENTS_LOAD_LOADPQ_H  
#define HARMONY_ELEMENTS_LOAD_LOADPQ_H

/**
 * @file Load_PQ.h
 * @brief Constant active and reactive power (PQ) load model.
 */
  
#include "Load_base.h"  
  
/**
 * @class LoadPQ
 * @brief Constant P-Q load. AC: power-flow (OPF) demand only. DC: also a constant-power circuit model.
 * @ingroup source
 *
 * On a DC network the load takes P at the operating voltage V0 (pole to pole with two pins, the load sits between
 * the poles; pole to ground with one pin). The stability studies see its small-signal conductance
 * g = dI/dV = -P / V0^2 (negative incremental conductance); DQsym the Norton model i = g v + I0 with
 * I0 = 2 P / V0, so i = P / V0 at V0. V0 comes from the OPF (DC voltage of its bus), else from the optional third
 * value, the simulation's dc_nominal_voltage or the DC voltage of a converter on the same DC network.
 */
class LoadPQ : public Load_base {
public:
    /// DC: conductance and Norton current; AC: OPF demand only.
    bool hasTimeDomainModel() const override { return isDcLocation(); }
    /**
     * @brief Construct a constant PQ load.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param values Vector containing active power P and reactive power Q.
     */
    LoadPQ(const std::string& symbol, const std::string& location, int pins, std::vector<double> values);
  
    // Destructor  
    ~LoadPQ() {}  

	// Power flow computation for AC networks
    void computePowerFlow(std::map<std::string, double>& busAC,
		std::map<std::string, double>& global_params) const override;

    double getP() const { return P; }
    /// DC network: set the operating voltage V0 [V] of the constant-power model (0 = no circuit model).
    void setDcOperatingVoltage(double v0);
    double dcOperatingVoltage() const { return v0_; }
    bool onDcNetwork() const;
    /// Small-signal conductance -P / V0^2 [S] (0 without V0 or on an AC network).
    double dcConductance() const;
    /// Norton current 2 P / V0 [A] (0 without V0 or on an AC network).
    double dcNortonCurrent() const;

    // DQsym: conductance stamp and the Norton current as a (constant) virtual input
    void writeMNAmatrix(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices,
        int location, std::map<Element*, std::vector<RCP<const Basic>>>& symbol_map) override;
    std::vector<RCP<const Basic>> getVirtualInputSymbols() const override;
    void simulateInputStep(const std::vector<Eigen::MatrixXcd>& states, int nKeep,
        std::vector<Eigen::MatrixXcd>& out) const override;

private:  
	double P;  // Active power 
	double Q;  // Reactive power
    double v0_ = 0.0;   // DC operating voltage of the constant-power model
  
};  
  
#endif // HARMONY_ELEMENTS_LOAD_LOADPQ_H
