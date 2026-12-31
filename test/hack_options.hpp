#pragma once

#include "options.h"

namespace devilution {

/** Several hacks are enabled by default, but most tests expect the original game behavior. */
inline void UseVanillaHackOptions()
{
	HackOptions &hacks = GetOptions().Hacks;
	hacks.expMultiplier.SetValue(1);
	hacks.goldMultiplier.SetValue(1);
	hacks.maximizeRandomItemValues.SetValue(false);
	hacks.maxPlayerResistance.SetValue(75);
	hacks.freeMovement.SetValue(false);
	hacks.noMeleeAutoChase.SetValue(false);
	hacks.preventMonsterEscape.SetValue(false);
	hacks.disableBlackDeathHpPenalty.SetValue(false);
	hacks.spawnInTownCenter.SetValue(false);
	hacks.moveTownersToCenter.SetValue(false);
	hacks.griswoldUnlimitedItemLevel.SetValue(false);
	hacks.griswoldUnlimitedItemValue.SetValue(false);
	hacks.griswoldNumberOfItems.SetValue(6);
	hacks.griswoldItemType.SetValue(ItemType::None);
	hacks.griswoldFixedItemLevel.SetValue(0);
	hacks.griswoldItemValueMin.SetValue(0);
	hacks.griswoldItemValueMax.SetValue(0);
}

} // namespace devilution
