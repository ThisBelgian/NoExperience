#include "pch.h"
#include "Settings.h"

namespace Settings
{
	namespace
	{
		constexpr std::array<const char*, static_cast<std::size_t>(Source::kTotal)> kNames{
			"Construction", "Hacking", "Kill", "Lockpicking", "LocationDiscovery",
			"Quests", "RewardPlayerXPFunction", "SpeechChallenge", "Workshop"
		};

		// Read by the XP hook on any thread, written on load: atomics keep that safe
		std::array<std::atomic<bool>, kNames.size()>         g_enabled{};
		std::array<std::atomic<std::int32_t>, kNames.size()> g_fixed{};

		std::atomic<bool> g_bonusInt{ false };
		std::atomic<bool> g_bonusIntNoPenalty{ false };
		std::atomic<bool> g_bonusIdiot{ false };
		std::atomic<bool> g_bonusGab{ false };
		std::atomic<bool> g_unknownEnabled{ true };
		std::atomic<bool> g_logXP{ false };
		std::atomic<bool> g_exactLevelUp{ false };

		// Game settings: only read on the main thread (load / data ready)
		std::optional<float>        g_xpModMult;
		std::optional<std::int32_t> g_xpBase;
		std::optional<std::int32_t> g_xpBumpBase;

		std::string Trim(std::string s)
		{
			const auto ws = " \t\r\n"sv;
			s.erase(0, s.find_first_not_of(ws));
			s.erase(s.find_last_not_of(ws) + 1);
			return s;
		}

		// Lowercase, without spaces, dashes or underscores
		std::string Normalize(const std::string& s)
		{
			std::string out;
			for (const char c : s) {
				if (c != ' ' && c != '-' && c != '_' && c != '\t') {
					out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				}
			}
			return out;
		}

		bool ParseBool(const std::string& a_value, bool& a_out)
		{
			const auto v = Normalize(a_value);
			if (v == "1" || v == "true" || v == "yes" || v == "on") {
				a_out = true;
				return true;
			}
			if (v == "0" || v == "false" || v == "no" || v == "off") {
				a_out = false;
				return true;
			}
			return false;
		}

		bool ParseFloat(const std::string& a_value, float& a_out)
		{
			try {
				std::size_t used = 0;
				const float v = std::stof(a_value, &used);
				if (used == 0 || !std::isfinite(v)) {
					return false;
				}
				a_out = v;
				return true;
			} catch (...) {
				return false;
			}
		}

		// Any whole number (game settings can legitimately be large)
		bool ParseRawInt(const std::string& a_value, std::int32_t& a_out)
		{
			try {
				std::size_t     used = 0;
				const long long v = std::stoll(a_value, &used);
				if (used == 0) {
					return false;
				}
				a_out = static_cast<std::int32_t>(std::clamp<long long>(v, INT32_MIN, INT32_MAX));
				return true;
			} catch (...) {
				return false;
			}
		}

		bool ParseInt(const std::string& a_value, std::int32_t& a_out)
		{
			try {
				std::size_t used = 0;
				const long  v = std::stol(a_value, &used);
				if (used == 0) {
					return false;
				}
				a_out = static_cast<std::int32_t>(std::clamp<long>(v, 0, 1000000));
				return true;
			} catch (...) {
				return false;
			}
		}

		std::filesystem::path GetIniPath()
		{
			std::wstring buf(1024, L'\0');
			const auto   len = REX::W32::GetModuleFileNameW(REX::W32::GetCurrentModule(), buf.data(), static_cast<std::uint32_t>(buf.size()));
			if (len > 0 && len < buf.size()) {
				buf.resize(len);
				return std::filesystem::path(buf).replace_extension(L".ini");
			}
			return L"Data/F4SE/Plugins/GLXRM_NoExperience.ini";
		}

		std::size_t Index(Source a_source) { return static_cast<std::size_t>(a_source); }
	}

	const char* Name(Source a_source) { return kNames[Index(a_source)]; }

	bool IsEnabled(Source a_source) { return g_enabled[Index(a_source)].load(std::memory_order_relaxed); }

	std::int32_t FixedAmount(Source a_source) { return g_fixed[Index(a_source)].load(std::memory_order_relaxed); }

	std::optional<float>        XPModMult() { return g_xpModMult; }
	std::optional<std::int32_t> XPBase() { return g_xpBase; }
	std::optional<std::int32_t> XPBumpBase() { return g_xpBumpBase; }

	bool IntelligenceBonus() { return g_bonusInt.load(std::memory_order_relaxed); }
	bool IntelligenceNoPenalty() { return g_bonusIntNoPenalty.load(std::memory_order_relaxed); }
	bool UnknownEnabled() { return g_unknownEnabled.load(std::memory_order_relaxed); }
	bool LogXP() { return g_logXP.load(std::memory_order_relaxed); }
	bool ExactLevelUp() { return g_exactLevelUp.load(std::memory_order_relaxed); }
	bool IdiotSavantBonus() { return g_bonusIdiot.load(std::memory_order_relaxed); }
	bool GiftOfGabBonus() { return g_bonusGab.load(std::memory_order_relaxed); }

	void Load()
	{
		// Defaults: a setting that's missing keeps that XP vanilla
		std::array<bool, kNames.size()>         enabled;
		std::array<std::int32_t, kNames.size()> fixed{};
		std::array<bool, kNames.size()>         seen{};
		enabled.fill(true);

		bool                        bonusInt = false, bonusIntNoPenalty = false, bonusIdiot = false, bonusGab = false;
		bool                        unknownEnabled = true, logXP = false, exactLevelUp = false;
		std::optional<float>        xpModMult;
		std::optional<std::int32_t> xpBase, xpBumpBase;

		const auto    path = GetIniPath();
		std::ifstream file{ path };
		if (!file.is_open()) {
			REX::WARN("Ini not found at {}: all XP stays vanilla", path.string());
		} else {
			REX::INFO("Reading ini: {}", path.string());
		}

		std::string section;
		std::string line;
		bool        firstLine = true;
		while (std::getline(file, line)) {
			if (firstLine && line.size() >= 3 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
				line.erase(0, 3);  // Notepad BOM
			}
			firstLine = false;

			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#') {
				continue;
			}
			if (line.front() == '[' && line.back() == ']') {
				section = Normalize(line.substr(1, line.size() - 2));
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto key = Normalize(Trim(line.substr(0, eq)));
			auto       value = Trim(line.substr(eq + 1));
			if (const auto c = value.find_first_of(";#"); c != std::string::npos) {
				value = Trim(value.substr(0, c));
			}

			bool matched = false;

			if (section == "gamesettings") {
				// Empty value = leave the game's setting alone
				if (key == "fxpmodmult") {
					matched = true;
					float v = 0.0F;
					if (value.empty()) {
						xpModMult.reset();
					} else if (ParseFloat(value, v)) {
						xpModMult = v;
					} else {
						REX::WARN("Could not read '{}', leaving fXPModMult as the game has it", line);
					}
				} else if (key == "ixpbase" || key == "ixpbumpbase") {
					matched = true;
					auto&        target = key == "ixpbase" ? xpBase : xpBumpBase;
					std::int32_t v = 0;
					if (value.empty()) {
						target.reset();
					} else if (ParseRawInt(value, v)) {
						target = v;
					} else {
						REX::WARN("Could not read '{}', leaving it as the game has it", line);
					}
				}
			} else if (section == "enablexp" && key == "bunknown") {
				matched = true;
				if (!ParseBool(value, unknownEnabled)) {
					REX::WARN("Could not read '{}', allowing unknown XP", line);
					unknownEnabled = true;
				}
			} else if (section == "fixes" && key == "bexactlevelup") {
				matched = true;
				if (!ParseBool(value, exactLevelUp)) {
					exactLevelUp = false;
				}
			} else if (section == "debug" && key == "blogxp") {
				matched = true;
				if (!ParseBool(value, logXP)) {
					logXP = false;
				}
			} else if (section == "fixedxpbonuses") {
				bool* target = key == "bintelligence" ? &bonusInt : key == "bintelligencenopenalty" ? &bonusIntNoPenalty : key == "bidiotsavant" ? &bonusIdiot : key == "bgiftofgab" ? &bonusGab : nullptr;
				if (target) {
					matched = true;
					if (!ParseBool(value, *target)) {
						REX::WARN("Could not read '{}', treating it as 0", line);
						*target = false;
					}
				}
			}

			for (std::size_t i = 0; i < kNames.size(); ++i) {
				const auto name = Normalize(kNames[i]);
				if (section == "enablexp" && key == "b" + name) {
					matched = true;
					seen[i] = true;
					if (!ParseBool(value, enabled[i])) {
						REX::WARN("Could not read '{}', keeping {} XP vanilla", line, kNames[i]);
						enabled[i] = true;
					}
				} else if (section == "fixedxp" && key == "i" + name) {
					matched = true;
					if (!ParseInt(value, fixed[i])) {
						REX::WARN("Could not read '{}', using the game's amount for {}", line, kNames[i]);
						fixed[i] = 0;
					}
				}
			}
			if (!matched) {
				REX::WARN("Unknown ini setting ignored: [{}] {}", section, line);
			}
		}

		g_bonusInt.store(bonusInt, std::memory_order_relaxed);
		g_bonusIntNoPenalty.store(bonusIntNoPenalty, std::memory_order_relaxed);
		g_bonusIdiot.store(bonusIdiot, std::memory_order_relaxed);
		g_bonusGab.store(bonusGab, std::memory_order_relaxed);
		g_unknownEnabled.store(unknownEnabled, std::memory_order_relaxed);
		g_logXP.store(logXP, std::memory_order_relaxed);
		g_exactLevelUp.store(exactLevelUp, std::memory_order_relaxed);
		g_xpModMult = xpModMult;
		g_xpBase = xpBase;
		g_xpBumpBase = xpBumpBase;

		bool anyFixed = false;
		for (std::size_t i = 0; i < kNames.size(); ++i) {
			anyFixed = anyFixed || (enabled[i] && fixed[i] > 0);
		}
		REX::INFO("  Fixed XP bonuses: Intelligence {}{}, Idiot Savant {}, Gift of Gab {}",
			bonusInt ? "on" : "off", bonusInt && bonusIntNoPenalty ? " (debuffs ignored)" : "", bonusIdiot ? "on" : "off", bonusGab ? "on" : "off");
		if (anyFixed) {
			REX::INFO("  Note: fixed XP ignores every other XP bonus (Live & Love magazines, Lessons in Blood,");
			REX::INFO("  Well Rested, Lover's Embrace, food and recipe buffs, difficulty...). Those are exempt.");
		}

		for (std::size_t i = 0; i < kNames.size(); ++i) {
			g_enabled[i].store(enabled[i], std::memory_order_relaxed);
			g_fixed[i].store(fixed[i], std::memory_order_relaxed);

			const char* state = !enabled[i] ? "blocked" : (fixed[i] > 0 ? "fixed" : "vanilla");
			if (file.is_open() && !seen[i]) {
				REX::WARN("b{} missing from [EnableXP]: vanilla", kNames[i]);
			}
			if (fixed[i] > 0 && enabled[i]) {
				REX::INFO("  {:<22} {} ({} XP)", kNames[i], state, fixed[i]);
			} else {
				REX::INFO("  {:<22} {}", kNames[i], state);
			}
		}
		REX::INFO("  {:<22} {}", "Unknown", unknownEnabled ? "vanilla" : "blocked");
		REX::INFO("  Exact level up fix {}", exactLevelUp ? "on" : "off");
		if (logXP) {
			REX::INFO("  Logging every XP reward (bLogXP)");
		}
	}
}
