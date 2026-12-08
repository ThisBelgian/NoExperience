#include "pch.h"
#include "Settings.h"

// No Experience (AE port)
// -----------------------
// The game gives the player XP through one function, Actor::RewardExperience.
// The original OG plugin redirected individual calls to it. This port hooks the
// function once and looks at where each call came from (its return address):
//
//   * source turned off in the ini     -> the XP is dropped
//   * source has a fixed amount (> 0)  -> that amount is given with the game's
//                                         "direct" flag set, so no game bonus
//                                         changes it; only the bonuses allowed in
//                                         [FixedXPBonuses] are added back
//   * otherwise                        -> vanilla, untouched
//
// No game code is patched at the call sites. Every known call site is verified
// at startup. If one doesn't point back at RewardExperience (a different game
// version, another mod...), that source is left vanilla and the log says so.

#pragma intrinsic(_ReturnAddress)

namespace
{
	using RewardExperience_t = void (*)(RE::Actor*, float, bool, RE::TESObjectREFR*, RE::TESObjectREFR*);
	RewardExperience_t g_original = nullptr;
	std::uintptr_t     g_rewardFunc = 0;
	std::uintptr_t     g_base = 0;

	enum class CallKind
	{
		kDirect,  // E8 rel32 call straight to RewardExperience: verified exactly
		kOther    // indirect/virtual call (Papyrus): can't be verified
	};

	struct Site
	{
		std::uint64_t    id;
		std::uint64_t    returnOffset;  // offset of the return address from the ID
		Settings::Source source;
		CallKind         kind;
	};

	// Fallout 4 1.11.240 (AE): found in game with the diagnostic build
	constexpr std::array kSitesAE{
		Site{ 2230339, 0x1031, Settings::Source::kKill, CallKind::kDirect },
		Site{ 2249271, 0x4B, Settings::Source::kLockpicking, CallKind::kDirect },
		Site{ 2224662, 0xD4, Settings::Source::kHacking, CallKind::kDirect },
		Site{ 2233253, 0x24A, Settings::Source::kLocationDiscovery, CallKind::kDirect },
		Site{ 2230178, 0x508, Settings::Source::kSpeechChallenge, CallKind::kDirect },
		Site{ 2232995, 0x40, Settings::Source::kQuests, CallKind::kDirect },
		Site{ 2232995, 0x57, Settings::Source::kQuests, CallKind::kDirect },
		Site{ 2252640, 0x92, Settings::Source::kRewardPlayerXPFunction, CallKind::kOther },
		Site{ 2223013, 0x525, Settings::Source::kConstruction, CallKind::kDirect },  // crafting at a workbench
		Site{ 2223013, 0xCBA, Settings::Source::kConstruction, CallKind::kDirect },  // cooking (found in v2.3 logs)
		Site{ 2195155, 0x5C2, Settings::Source::kWorkshop, CallKind::kDirect },      // building in workshop mode
	};

	// Functions searched at startup for direct calls to RewardExperience
	// (AE ID, source). TryUnlockObject = second lockpicking site in the original.
	constexpr std::array<std::pair<std::uint64_t, Settings::Source>, 2> kScanAE{ {
		{ 2233040, Settings::Source::kLockpicking },
		{ 2223013, Settings::Source::kConstruction },  // every crafting / cooking reward
	} };

	// Fallout 4 1.10.163 (OG): the original plugin's call sites (call + 5 bytes)
	constexpr std::array kSitesOG{
		Site{ 302193, 0x98 + 5, Settings::Source::kConstruction, CallKind::kDirect },
		Site{ 558441, 0xCA + 5, Settings::Source::kHacking, CallKind::kDirect },
		Site{ 319011, 0xBDC + 5, Settings::Source::kKill, CallKind::kDirect },
		Site{ 1341574, 0x2B0 + 5, Settings::Source::kLockpicking, CallKind::kDirect },
		Site{ 842405, 0x46 + 5, Settings::Source::kLockpicking, CallKind::kDirect },
		Site{ 475782, 0x21B + 5, Settings::Source::kLocationDiscovery, CallKind::kDirect },
		Site{ 431359, 0x3B + 5, Settings::Source::kQuests, CallKind::kDirect },
		Site{ 431359, 0x57 + 5, Settings::Source::kQuests, CallKind::kDirect },
		Site{ 1160883, 0x503 + 5, Settings::Source::kSpeechChallenge, CallKind::kDirect },
		Site{ 528566, 0x92 + 5, Settings::Source::kWorkshop, CallKind::kDirect },
	};

	// Verified return addresses -> source. Filled once at startup, then read-only.
	struct Entry
	{
		std::uintptr_t   ret;
		Settings::Source source;
	};
	std::vector<Entry> g_entries;

	// Unknown call sites already logged
	std::mutex                  g_unknownLock;
	std::vector<std::uintptr_t> g_unknownLogged;

	// ---- [GameSettings]: fXPModMult, iXPBase, iXPBumpBase ----
	//
	// The game's own value is remembered the first time, so clearing a line in
	// the ini (and loading a save) puts the game's value back.

	template <class T>
	void ApplyGameSetting(const char* a_name, const std::optional<T>& a_value, std::optional<T>& a_original)
	{
		auto gsc = RE::GameSettingCollection::GetSingleton();
		auto setting = gsc ? gsc->GetSetting(a_name) : nullptr;
		if (!setting) {
			REX::WARN("  Game setting {} not found", a_name);
			return;
		}

		auto get = [&]() -> T {
			if constexpr (std::is_same_v<T, float>) {
				return setting->GetFloat();
			} else {
				return setting->GetInt();
			}
		};
		auto set = [&](T a_new) {
			if constexpr (std::is_same_v<T, float>) {
				setting->SetFloat(a_new);
			} else {
				setting->SetInt(a_new);
			}
		};

		if (!a_original) {
			a_original = get();
		}
		const T target = a_value ? *a_value : *a_original;
		set(target);
		REX::INFO("  {:<12} {} ({})", a_name, target, a_value ? "set by ini" : "game's value");
	}

	// Live value of fXPModMult (Intelligence XP bonus per point), read after the
	// ini is applied. Used for the Intelligence bonus on fixed XP.
	std::atomic<float> g_intXPPerPoint{ 0.03F };

	void ApplyGameSettings()
	{
		static std::optional<float>        origModMult;
		static std::optional<std::int32_t> origBase;
		static std::optional<std::int32_t> origBump;

		REX::INFO("Game settings:");
		ApplyGameSetting<float>("fXPModMult", Settings::XPModMult(), origModMult);
		ApplyGameSetting<std::int32_t>("iXPBase", Settings::XPBase(), origBase);
		ApplyGameSetting<std::int32_t>("iXPBumpBase", Settings::XPBumpBase(), origBump);

		if (auto gsc = RE::GameSettingCollection::GetSingleton()) {
			if (auto setting = gsc->GetSetting("fXPModMult"); setting && setting->GetType() == RE::Setting::SETTING_TYPE::kFloat) {
				g_intXPPerPoint.store(setting->GetFloat(), std::memory_order_relaxed);
			}
		}
	}

	// ---- [FixedXPBonuses]: Intelligence, Idiot Savant, Gift of Gab ----
	//
	// Fixed XP is given with the game's "direct" flag, which skips every XP
	// bonus. These three are then added back on our side, using the game's own
	// rules, and nothing else:
	//   Intelligence: + fXPModMult per point (vanilla 0.03 = 3%), current Intelligence
	//                 (bIntelligenceNoPenalty: debuffs to Intelligence are ignored)
	//   Idiot Savant: chance max(1, 12 - Intelligence)% per reward
	//                 rank 1: 3x, rank 2+: 5x
	//                 rank 3: separate roll starts 60 s of 3x kill XP
	//                 (no 3x/5x roll while that streak is running)
	//   Gift of Gab:  2x for speech checks and discovering locations

	constexpr RE::TESFormID kIdiotSavant1 = 0x1D245E;
	constexpr RE::TESFormID kIdiotSavant2 = 0x1D245F;
	constexpr RE::TESFormID kIdiotSavant3 = 0x1D2460;
	constexpr RE::TESFormID kGiftOfGab = 0x08428D;

	bool HasPerk(RE::Actor* a_actor, RE::TESFormID a_id)
	{
		auto perk = RE::TESForm::GetFormByID<RE::BGSPerk>(a_id);
		return perk && a_actor->GetPerkRank(perk) > 0;
	}

	float Roll()
	{
		thread_local std::mt19937                          rng{ std::random_device{}() };
		thread_local std::uniform_real_distribution<float> dist{ 0.0F, 1.0F };
		return dist(rng);
	}

	float FixedWithAllowedBonuses(RE::Actor* a_actor, Settings::Source a_source, float a_fixed)
	{
		using Source = Settings::Source;
		float amount = a_fixed;

		auto        avs = RE::ActorValue::GetSingleton();
		const float intel = (avs && avs->intelligence) ? a_actor->GetActorValue(*avs->intelligence) : 0.0F;

		if (Settings::IntelligenceBonus()) {
			float bonusIntel = intel;
			if (Settings::IntelligenceNoPenalty() && avs && avs->intelligence) {
				// Debuffs ignored: base Intelligence plus only the positive parts of the
				// permanent and temporary modifiers. Damage (always negative) is dropped.
				// Thirst, hunger, alcohol, chem withdrawal and any other debuff can't
				// lower the bonus; bobbleheads, chems, gear and other buffs still raise it.
				const auto& info = *avs->intelligence;
				const float base = a_actor->GetBaseActorValue(info);
				const float perm = a_actor->GetModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, info);
				const float temp = a_actor->GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, info);
				bonusIntel = std::max(intel, base + std::max(perm, 0.0F) + std::max(temp, 0.0F));
			}
			amount *= 1.0F + g_intXPPerPoint.load(std::memory_order_relaxed) * std::max(bonusIntel, 0.0F);
		}

		if (Settings::GiftOfGabBonus() &&
			(a_source == Source::kSpeechChallenge || a_source == Source::kLocationDiscovery) &&
			HasPerk(a_actor, kGiftOfGab)) {
			amount *= 2.0F;
		}

		if (Settings::IdiotSavantBonus()) {
			const int rank = HasPerk(a_actor, kIdiotSavant3) ? 3 : HasPerk(a_actor, kIdiotSavant2) ? 2 : HasPerk(a_actor, kIdiotSavant1) ? 1 : 0;
			if (rank > 0) {
				const float chance = std::max(1.0F, 12.0F - intel) / 100.0F;

				using clock = std::chrono::steady_clock;
				static std::atomic<clock::rep> streakEnd{ 0 };
				const auto now = clock::now().time_since_epoch().count();
				const bool streak = now < streakEnd.load(std::memory_order_relaxed);

				if (streak) {
					if (a_source == Source::kKill) {
						amount *= 3.0F;
					}
				} else {
					if (Roll() < chance) {
						amount *= rank >= 2 ? 5.0F : 3.0F;
					}
					if (rank >= 3 && Roll() < chance) {
						const auto end = clock::now() + std::chrono::seconds(60);
						streakEnd.store(end.time_since_epoch().count(), std::memory_order_relaxed);
					}
				}
			}
		}

		return amount;
	}

	bool IsDirectCallToReward(std::uintptr_t a_ret)
	{
		const auto p = reinterpret_cast<const std::uint8_t*>(a_ret);
		if (p[-5] != 0xE8) {
			return false;
		}
		const auto rel = *reinterpret_cast<const std::int32_t*>(p - 4);
		return a_ret + rel == g_rewardFunc;
	}

	void AddEntry(std::uintptr_t a_ret, Settings::Source a_source, const char* a_how)
	{
		for (const auto& e : g_entries) {
			if (e.ret == a_ret) {
				return;
			}
		}
		g_entries.push_back({ a_ret, a_source });
		REX::INFO("  {:<22} return RVA {:X} ({})", Settings::Name(a_source), a_ret - g_base, a_how);
	}

	template <std::size_t N>
	void AddSites(const std::array<Site, N>& a_sites)
	{
		for (const auto& site : a_sites) {
			const auto ret = REL::Relocation<std::uintptr_t>{ REL::ID(site.id) }.address() + site.returnOffset;
			const bool ok = site.kind == CallKind::kDirect ? IsDirectCallToReward(ret) : true;
			if (ok) {
				AddEntry(ret, site.source, site.kind == CallKind::kDirect ? "verified" : "indirect call");
			} else {
				REX::WARN("  {:<22} ID {} + 0x{:X} doesn't call RewardExperience on this game version: left vanilla",
					Settings::Name(site.source), site.id, site.returnOffset);
			}
		}
	}

	// Find direct calls to RewardExperience inside a function. The function's
	// bounds come from the game's own exception table, so the scan stays inside it.
	template <std::size_t N>
	void ScanFunctions(const std::array<std::pair<std::uint64_t, Settings::Source>, N>& a_funcs)
	{
		for (const auto& [id, source] : a_funcs) {
			const auto func = REL::Relocation<std::uintptr_t>{ REL::ID(id) }.address();
			DWORD64    imageBase = 0;
			const auto entry = ::RtlLookupFunctionEntry(func, &imageBase, nullptr);
			if (!entry) {
				continue;
			}
			const auto begin = imageBase + entry->BeginAddress;
			const auto end = imageBase + entry->EndAddress;
			for (auto p = begin; p + 5 <= end; ++p) {
				if (IsDirectCallToReward(p + 5)) {
					AddEntry(p + 5, source, "found by scan");
				}
			}
		}
	}

	// "ID + offset" of an address, for the log, so a new source is easy to add
	std::string Describe(std::uintptr_t a_addr)
	{
		static bool loaded = false;
		auto        o2i = REL::Offset2ID::GetSingleton();
		if (!loaded) {
			loaded = true;
			try {
				o2i->load_v2();
			} catch (...) {
				try {
					o2i->load_v5();
				} catch (...) {
				}
			}
		}
		const auto rva = a_addr - g_base;
		if (o2i->size() > 0) {
			auto it = std::upper_bound(o2i->begin(), o2i->end(), rva, [](std::uintptr_t a_value, const auto& a_elem) {
				return a_value < a_elem.offset;
			});
			if (it != o2i->begin()) {
				--it;
				return std::format("return RVA {:X} = ID {} + 0x{:X}", rva, it->id, rva - it->offset);
			}
		}
		return std::format("return RVA {:X}", rva);
	}

	const char* SourceName(const std::optional<Settings::Source>& a_source)
	{
		return a_source ? Settings::Name(*a_source) : "Unknown";
	}

	void Hook(RE::Actor* a_actor, float a_amount, bool a_direct, RE::TESObjectREFR* a_target, RE::TESObjectREFR* a_weapon)
	{
		const auto ret = reinterpret_cast<std::uintptr_t>(_ReturnAddress());

		std::optional<Settings::Source> source;
		for (const auto& e : g_entries) {
			if (e.ret == ret) {
				source = e.source;
				break;
			}
		}

		// A reward of 0 XP or less is the game checking for a level up (it happens when
		// XP lands exactly on the next level). It must reach the game untouched: a fixed
		// amount would turn it into real XP, and blocking it would skip the level up.
		//
		// With bExactLevelUp the check gets a tiny 0.01 XP instead, so XP goes just past
		// the threshold and the level up happens right away: the next level starts at
		// 0/next (0.01 really) instead of sitting at full/full until the next XP.
		if (a_amount <= 0.0F) {
			if (a_amount == 0.0F && Settings::ExactLevelUp()) {
				constexpr float kNudge = 0.01F;
				if (Settings::LogXP()) {
					REX::INFO("XP {:<22} game 0.0 -> level-up check, nudged by {}", SourceName(source), kNudge);
				}
				g_original(a_actor, kNudge, true, a_target, a_weapon);
				return;
			}
			if (Settings::LogXP()) {
				REX::INFO("XP {:<22} game {:.1f} -> passed through (level-up check)", SourceName(source), a_amount);
			}
			g_original(a_actor, a_amount, a_direct, a_target, a_weapon);
			return;
		}

		if (!source) {
			const bool allowed = Settings::UnknownEnabled();
			{
				// Log each unknown call site once, so it can be added as a source
				std::scoped_lock lock(g_unknownLock);
				if (std::find(g_unknownLogged.begin(), g_unknownLogged.end(), ret) == g_unknownLogged.end()) {
					g_unknownLogged.push_back(ret);
					REX::INFO("XP {:.1f} from an unrecognised source ({}), {}", a_amount, Describe(ret), allowed ? "allowed" : "blocked by bUnknown = 0");
				}
			}
			if (allowed) {
				g_original(a_actor, a_amount, a_direct, a_target, a_weapon);
			}
			return;
		}

		if (!Settings::IsEnabled(*source)) {
			if (Settings::LogXP()) {
				REX::INFO("XP {:<22} game {:.1f} -> blocked", Settings::Name(*source), a_amount);
			}
			return;
		}
		if (const auto fixed = Settings::FixedAmount(*source); fixed > 0 && a_actor) {
			// Fixed XP: "direct" skips every game bonus; only the ones allowed
			// in [FixedXPBonuses] are added back
			const float amount = FixedWithAllowedBonuses(a_actor, *source, static_cast<float>(fixed));
			if (Settings::LogXP()) {
				REX::INFO("XP {:<22} game {:.1f} -> fixed {:.1f}", Settings::Name(*source), a_amount, amount);
			}
			g_original(a_actor, amount, true, a_target, a_weapon);
			return;
		}
		if (Settings::LogXP()) {
			REX::INFO("XP {:<22} game {:.1f} -> vanilla", Settings::Name(*source), a_amount);
		}
		g_original(a_actor, a_amount, a_direct, a_target, a_weapon);
	}

	void Install()
	{
		static bool installed = false;
		if (installed) {
			return;
		}
		installed = true;

		g_base = REX::FModule::GetExecutingModule().GetBaseAddress();
		g_rewardFunc = REL::Relocation<std::uintptr_t>{ RE::ID::Actor::RewardExperience }.address();

		REX::INFO("XP sources:");
		if (REX::FModule::IsRuntimeOG()) {
			AddSites(kSitesOG);
		} else {
			AddSites(kSitesAE);
			ScanFunctions(kScanAE);
		}

		if (MH_Initialize() != MH_OK ||
			MH_CreateHook(reinterpret_cast<void*>(g_rewardFunc), reinterpret_cast<void*>(&Hook), reinterpret_cast<void**>(&g_original)) != MH_OK ||
			MH_EnableHook(reinterpret_cast<void*>(g_rewardFunc)) != MH_OK) {
			REX::WARN("Could not hook RewardExperience: nothing will be changed");
			return;
		}
		REX::INFO("Hooked RewardExperience");
	}

	void MessageHandler(F4SE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case F4SE::MessagingInterface::kGameDataReady:
			Settings::Load();
			ApplyGameSettings();
			Install();
			break;
		case F4SE::MessagingInterface::kPostLoadGame:
		case F4SE::MessagingInterface::kNewGame:
			Settings::Load();  // ini changes apply on the next save load
			ApplyGameSettings();
			break;
		default:
			break;
		}
	}
}

// OG F4SE (0.6.x) calls Query before Load. NG/AE F4SE use F4SEPlugin_Version instead.
F4SE_PLUGIN_QUERY(const F4SE::QueryInterface* a_f4se, F4SE::PluginInfo* a_info)
{
	a_info->infoVersion = F4SE::PluginInfo::kVersion;
	a_info->name = "GLXRM_NoExperience";
	a_info->version = 250;  // 2.5.0

	if (a_f4se->IsEditor()) {
		return false;
	}
	return a_f4se->RuntimeVersion() == F4SE::RUNTIME_1_10_163;
}

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se)
{
	F4SE::Init(a_f4se);

	if (!F4SE::GetMessagingInterface()->RegisterListener(MessageHandler)) {
		REX::WARN("Could not register message listener");
		return false;
	}

	REX::INFO("NoExperience loaded on Fallout 4 {}", a_f4se->RuntimeVersion().string());
	return true;
}
