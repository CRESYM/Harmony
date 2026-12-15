#ifndef HARMONY_ELEMENTS_TRANSFORMER_TRANSFORMER_REAL_H
#define HARMONY_ELEMENTS_TRANSFORMER_TRANSFORMER_REAL_H

/**
 * @file Transformer_real.h
 * @brief Real transformer model with turns ratio and phase shift.
 */

#include "Transformer_base.h"

/**
 * @class Transformer_real
 * @brief Real transformer with turns ratio and phase shift (paper eq. (2)).
 * @ingroup transformer
 */
class Transformer_real : public Transformer_base {
public:
    /**
     * @brief Construct a real transformer model.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases) per winding.
     * @param values Six values `{R_p, L_p, R_s, L_s, a, φ}` or eight
     *        `{R_p, L_p, R_s, L_s, R_m, L_m, a, φ}`. φ is the paper eq. (1)
     *        phase shift in radians: Vp/Vs = a exp(jφ) (positive sequence; with three pins the
     *        shift is made by the windings, see shiftMatrix()).
     */
    Transformer_real(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values);

    ~Transformer_real() override; 

    double getTurnsRatio() const { return a; }

    /** @brief Paper eq. (1) phase shift φ [rad]. Alias of getPhaseShift(). */
    double getPhaseLag() const { return getPhaseShift(); }

    /** @brief Real winding matrix M of the phase shift, e_p = a M e_s: the rotation by φ about the zero-sequence
     *  axis (positive sequence exp(jφ), negative sequence exp(-jφ), zero sequence 1). */
    Eigen::Matrix3d shiftMatrix() const;

protected:
    bool windingStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C) const override;
private:
    double a = 0.0;  // Turns ratio NP/NS
};

#endif // HARMONY_ELEMENTS_TRANSFORMER_TRANSFORMER_REAL_H
