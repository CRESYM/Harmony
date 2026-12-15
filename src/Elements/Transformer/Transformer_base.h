#ifndef HARMONY_ELEMENTS_TRANSFORMER_TRANSFORMER_BASE_H
#define HARMONY_ELEMENTS_TRANSFORMER_TRANSFORMER_BASE_H

/**
 * @file Transformer_base.h
 * @brief Base class for transformer models with winding R-L parameters.
 */

#include "Elements/Element.h"

/**
 * @class Transformer_base
 * @brief Base transformer with primary/secondary winding R and L values.
 * @ingroup transformer
 */
class Transformer_base : public Element {
public:
    /**
     * @brief Construct a transformer from a parameter value vector.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases) per winding.
     * @param values Winding R, L, and optional magnetizing branch values.
     */
    Transformer_base(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values);

    ~Transformer_base();

    double getResistance(int winding) const {
        if (winding >= 0 && winding < R.size()) {
            return R[winding];
        }
        throw std::out_of_range("Invalid winding index");
    }

    double getInductance(int winding) const {
        if (winding >= 0 && winding < L.size()) {
            return L[winding];
        }
        throw std::out_of_range("Invalid winding index");
    }
   
    void computePowerFlow(std::map<std::string, double>& branchData,
        std::map<std::string, double>& global) const override;

    double getPhaseShift() const { return phase_shift; }

    /**
     * @brief Ungrounded (floating) star neutral on the primary and/or secondary winding.
     *
     * The neutral carries no current, so the winding takes no zero-sequence current: Kron reduction
     * of the neutral node, Y <- Y - (Y u)(u^T Y)/(u^T Y u) with u = 1 on that winding's pins. When the
     * other winding is a delta or floats too, this equals Y <- P Y P with P = I - J/3 on the floating
     * winding(s), which is used then. The state-space port model applies the same constraint (P on the
     * ports, or the neutral voltage eliminated and one state per floating winding removed).
     * Only for a 3-pin star winding; a delta winding has no neutral.
     */
    void setFloatingNeutral(bool primary, bool secondary);
    bool floatingNeutralPrimary() const { return float_primary_; }
    bool floatingNeutralSecondary() const { return float_secondary_; }

    /// abc state-space port model: winding model (wye-wye equivalent) with the
    /// delta connection matrices applied, B = Bw N2 and C = N1 Cw (same N1/N2 as Y).
    bool portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
        Eigen::MatrixXd& C, Eigen::MatrixXd& D) const override;
    bool usesPortStateSpace() const override { return true; }
    int getNumberOfPlantStates() const override { return portStateCount(); }
    void writeMNAmatrix(SymEngine::DenseMatrix& m, std::unordered_map<Bus*, int>& idx, int loc,
        std::map<Element*, std::vector<RCP<const Basic>>>& syms) override { stampPortStateSpace(m, idx, loc, syms); }

protected:
    /// Wye-wye winding model over ports [primary pins; secondary pins] (D = 0).
    virtual bool windingStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C) const = 0;
    bool delta_primary_ = false;
    bool delta_secondary_ = false;
    bool float_primary_ = false;     ///< star neutral of the primary not grounded
    bool float_secondary_ = false;   ///< star neutral of the secondary not grounded
    /**
     * @brief Apply paper eqs. (9)–(12): Y ← blkdiag(Ti_p, Ti_s) Y' blkdiag(Tv_p, Tv_s).
     * @param deltaPrimary If true, replace the primary 3×3 identity with Ti / Tv.
     * @param deltaSecondary If true, replace the secondary 3×3 identity with Ti / Tv.
     */
    void applyWindingConnection(bool deltaPrimary, bool deltaSecondary);

    std::vector<double> R;  // Resistances for primary and secondary windings, and for magnetization resistance if given
    std::vector<double> L;  // Inductances for primary and secondary windings, and for the magnetization inductance if given
    int m_pins = 0; // Store the pins value passed in the constructor
    double phase_shift = 0.0; // Paper eq. (1) phase shift φ [rad]; unused (0) for classic models
    mutable bool opf_warned_ = false; ///< the OPF warnings (phase shift, voltage levels) are printed once

    //// Voltage variables for primary and secondary windings OPF
};

#endif // HARMONY_ELEMENTS_TRANSFORMER_TRANSFORMER_BASE_H
