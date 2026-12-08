#pragma once

namespace Settings
{
	// Order matches the original plugin's ini keys
	enum class Source : std::uint32_t
	{
		kConstruction,            // crafting at a workbench (weapons, armor, chems, cooking)
		kHacking,
		kKill,
		kLockpicking,
		kLocationDiscovery,
		kQuests,
		kRewardPlayerXPFunction,  // Papyrus Game.RewardPlayerXP (scripts, console cgf)
		kSpeechChallenge,
		kWorkshop,                // building in workshop mode

		kTotal
	};

	// "Construction", "Kill", ...
	const char* Name(Source a_source);

	// [EnableXP] b<Name>: false = this XP is blocked
	bool IsEnabled(Source a_source);

	// [FixedXP] i<Name>: > 0 = always give exactly this much XP, ignoring
	// Intelligence and every other bonus. 0 = the game's normal amount.
	std::int32_t FixedAmount(Source a_source);

	// [GameSettings]: values to force on the game's own XP settings.
	// Empty = keep the game's value (vanilla or whatever another mod set).
	std::optional<float>        XPModMult();    // fXPModMult: XP bonus per Intelligence point (vanilla 0.03)
	std::optional<std::int32_t> XPBase();       // iXPBase
	std::optional<std::int32_t> XPBumpBase();   // iXPBumpBase

	// [FixedXPBonuses]: the only things allowed to raise FIXED XP amounts.
	// Everything else (magazines, Well Rested, Lover's Embrace, food...) is exempt.
	bool IntelligenceBonus();  // + fXPModMult (vanilla 3%) per point of Intelligence
	bool IntelligenceNoPenalty();  // sub toggle: Intelligence debuffs can't lower that bonus
	bool IdiotSavantBonus();   // random 3x / 5x, rank 3 kill streak
	bool GiftOfGabBonus();     // 2x for speech checks and new locations

	// [EnableXP] bUnknown: XP from a call site this mod doesn't recognise.
	// false = blocked (safety net). Missing = allowed (vanilla).
	bool UnknownEnabled();

	// [Debug] bLogXP: log every XP reward (source, game amount, amount given)
	bool LogXP();

	// [Fixes] bExactLevelUp: when XP lands exactly on the next level, level up right
	// away (0/next) instead of waiting at full/full for the next XP
	bool ExactLevelUp();

	// Reads GLXRM_NoExperience.ini next to the DLL
	void Load();
}
