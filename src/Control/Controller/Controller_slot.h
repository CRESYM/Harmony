#ifndef CONTROLLER_SLOT_H
#define CONTROLLER_SLOT_H

#include "Controller.h"

#include <memory>
#include <string>
#include <vector>

/**
 * @file Controller_slot.h
 * @brief One controller slot of a packed controller vector, as the converters and plants receive them.
 * @ingroup control
 */

/**
 * @brief Controller slot: [0] (off) or [1, type, Kp, (Ki), n, ref_1 ... ref_n], type 0 PI (Kp, Ki), type 1 P (Kp).
 *
 * The named JSON blocks ("controllers": { name: { type, kp, ki, ref } }) are converted to this layout
 * (json/named_blocks.cpp); every device reads its slots in the order of its controller list.
 */
struct ControllerSlot {
	bool on = false;
	int type = 0;                  ///< 0 PI, 1 P
	std::vector<double> gains;     ///< { Kp, Ki } (PI) or { Kp } (P)
	int channels = 0;              ///< n: references and integrator states
	std::vector<double> refs;      ///< n references (zeros when the vector ends before them)

	/// The controller of this slot (PI or P), named @p name.
	std::unique_ptr<Controller> make(const std::string& name) const;
};

/**
 * @brief Reads the slot that starts at @p i and advances @p i past it.
 * @param p Packed controller vector.
 * @param i Index of the slot's enable flag; on return the index of the next slot.
 * @param owner Device and controller name, for messages (e.g. "WT4 pll").
 * @param allowP Whether the device accepts P controllers (type 1); otherwise only PI.
 */
ControllerSlot readControllerSlot(const std::vector<double>& p, int& i, const std::string& owner, bool allowP);

#endif // CONTROLLER_SLOT_H
