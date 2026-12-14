// Hearthwall - learn a word wall's word by hand, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Config.h"

namespace Config
{
	namespace
	{
		Values g_v;

		std::string Trim(std::string a_s)
		{
			const auto b = a_s.find_first_not_of(" \t\r\n");
			if (b == std::string::npos) {
				return {};
			}
			const auto e = a_s.find_last_not_of(" \t\r\n");
			return a_s.substr(b, e - b + 1);
		}

		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}

		// [Section] key = value ; comment  (read with std::ifstream, so MO2's virtual Data folder works)
		std::map<std::string, std::string> Read(const std::filesystem::path& a_path)
		{
			std::map<std::string, std::string> kv;
			std::ifstream                      f(a_path);
			std::string                        line, section;
			while (std::getline(f, line)) {
				if (const auto c = line.find_first_of(";#"); c != std::string::npos) {
					line.resize(c);
				}
				line = Trim(line);
				if (line.empty()) {
					continue;
				}
				if (line.front() == '[' && line.back() == ']') {
					section = Lower(Trim(line.substr(1, line.size() - 2)));
					continue;
				}
				const auto eq = line.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				kv[section + "." + Lower(Trim(line.substr(0, eq)))] = Trim(line.substr(eq + 1));
			}
			return kv;
		}
	}

	void Load()
	{
		const auto kv = Read("Data/SKSE/Plugins/Hearthwall.ini");
		auto       str = [&](const char* a_key, std::string& a_out) {
            if (auto it = kv.find(a_key); it != kv.end() && !it->second.empty()) {
                a_out = Lower(it->second);
            }
		};
		auto boolean = [&](const char* a_key, bool& a_out) {
			if (auto it = kv.find(a_key); it != kv.end() && !it->second.empty()) {
				const auto v = Lower(it->second);
				a_out = v == "1" || v == "true" || v == "on" || v == "yes";
			}
		};
		auto number = [&](const char* a_key, float& a_out, float a_lo, float a_hi) {
			if (auto it = kv.find(a_key); it != kv.end() && !it->second.empty()) {
				char* end = nullptr;
				const float v = std::strtof(it->second.c_str(), &end);
				if (end != it->second.c_str()) {
					a_out = std::clamp(v, a_lo, a_hi);
				}
			}
		};
		boolean("general.enabled", g_v.enabled);
		boolean("general.strokeguides", g_v.guides);
		boolean("general.knownrunesfilledin", g_v.knownRunes);
		boolean("sound.soundon", g_v.soundOn);
		boolean("sound.shoutthelearnedword", g_v.shoutWord);
		str("sound.ambience", g_v.ambience);
		str("sound.tracing", g_v.tracing);
		number("sound.master", g_v.master, 0.0f, 1.0f);
		number("sound.ambiencevolume", g_v.ambienceVolume, 0.0f, 1.0f);
		number("sound.effects", g_v.effects, 0.0f, 1.0f);
		number("sound.menu", g_v.menu, 0.0f, 1.0f);
		number("sound.voice", g_v.voice, 0.0f, 1.0f);
		number("general.promptdistance", g_v.promptDistance, 0.0f, 1000.0f);
		str("general.language", g_v.language);
		if (g_v.ambience != "whisper" && g_v.ambience != "glow" && g_v.ambience != "off") {
			g_v.ambience = "whisper";
		}
		if (g_v.tracing != "glow" && g_v.tracing != "candle" && g_v.tracing != "off") {
			g_v.tracing = "glow";
		}
		// the game's own trigger scripts (Skyrim, the Dark Brotherhood sanctuary's, Dawnguard's, Dragonborn's), then any
		// a mod's walls use: [General] ExtraScripts = MyWallTriggerScript, OtherScript
		g_v.scripts = { "DBSanctuaryWordWallTriggerScript", "WordWallTriggerScript", "DLC1WordWallTriggerScript", "DLC2WordWallTriggerScript" };
		if (auto it = kv.find("general.extrascripts"); it != kv.end()) {
			std::string s = it->second, cur;
			for (char c : s + ",") {
				if (c == ',') {
					if (auto t = Trim(cur); !t.empty()) {
						g_v.scripts.push_back(t);
					}
					cur.clear();
				} else {
					cur += c;
				}
			}
		}
		spdlog::info("Settings: {}, guides {}, known runes filled {}, ambience {}, tracing {}, shout the word {}, volumes {:.2f}/{:.2f}/{:.2f}/{:.2f}/{:.2f}",
			g_v.enabled ? "on" : "OFF (walls teach as the game does)", g_v.guides, g_v.knownRunes, g_v.ambience, g_v.tracing, g_v.shoutWord, g_v.master,
			g_v.ambienceVolume, g_v.effects, g_v.menu, g_v.voice);
	}

	const Values& Get() { return g_v; }
	Values&       Edit() { return g_v; }

	const nlohmann::json& Lang()
	{
		static nlohmann::json lang;
		static bool           read = false;
		if (read) {
			return lang;
		}
		read = true;
		lang = nlohmann::json::object();
		std::string want = g_v.language;
		if (want.empty()) {
			if (auto* ini = RE::INISettingCollection::GetSingleton()) {
				if (auto* s = ini->GetSetting("sLanguage:General"); s && s->GetString()) {
					want = Lower(s->GetString());
				}
			}
		}
		if (want.empty() || want == "english") {
			spdlog::info("Text: English");
			return lang;
		}
		const std::filesystem::path path = std::filesystem::path("Data/Magelight/Hearthwall/lang") / (want + ".json");
		std::ifstream               f(path, std::ios::binary);
		if (!f) {
			spdlog::info("Text: no {} translation (lang\\{}.json): English", want, want);
			return lang;
		}
		const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		auto              j = nlohmann::json::parse(text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? text.substr(3) : text, nullptr, false);
		if (j.is_discarded() || !j.is_object()) {
			spdlog::warn("Text: lang\\{}.json isn't valid JSON: English", want);
			return lang;
		}
		lang = std::move(j);
		spdlog::info("Text: {} ({} strings)", want, lang.size());
		return lang;
	}

	std::string T(const std::string& a_english)
	{
		const auto& l = Lang();
		if (const auto it = l.find(a_english); it != l.end() && it->is_string() && !it->get<std::string>().empty()) {
			return it->get<std::string>();
		}
		return a_english;
	}

	// [Sound]'s keys rewritten in place (comments and the other sections kept), any missing added to its end
	void SaveSound()
	{
		const std::filesystem::path path = "Data/SKSE/Plugins/Hearthwall.ini";
		auto num = [](float a_v) { return fmt::format("{:.2f}", a_v); };
		const std::vector<std::pair<std::string, std::string>> keys = { { "SoundOn", g_v.soundOn ? "1" : "0" }, { "Ambience", g_v.ambience },
			{ "Tracing", g_v.tracing }, { "ShoutTheLearnedWord", g_v.shoutWord ? "1" : "0" }, { "Master", num(g_v.master) },
			{ "AmbienceVolume", num(g_v.ambienceVolume) }, { "Effects", num(g_v.effects) }, { "Menu", num(g_v.menu) }, { "Voice", num(g_v.voice) } };
		std::vector<std::string> lines;
		{
			std::ifstream f(path);
			for (std::string l; std::getline(f, l);) {
				if (!l.empty() && l.back() == '\r') {
					l.pop_back();
				}
				lines.push_back(std::move(l));
			}
		}
		std::vector<bool> done(keys.size(), false);
		std::string       section;
		std::size_t       soundEnd = std::string::npos;  // the line after [Sound]'s last
		for (std::size_t i = 0; i < lines.size(); ++i) {
			const std::string t = Trim(lines[i]);
			if (!t.empty() && t.front() == '[' && t.back() == ']') {
				section = Lower(Trim(t.substr(1, t.size() - 2)));
				if (section == "sound") {
					soundEnd = i + 1;
				}
				continue;
			}
			if (section != "sound") {
				continue;
			}
			if (!t.empty()) {
				soundEnd = i + 1;
			}
			const auto eq = lines[i].find('=');
			if (eq == std::string::npos || t.front() == ';' || t.front() == '#') {
				continue;
			}
			const std::string key = Lower(Trim(lines[i].substr(0, eq)));
			for (std::size_t k = 0; k < keys.size(); ++k) {
				if (key == Lower(keys[k].first)) {
					std::string rest = lines[i].substr(eq + 1);
					const auto  c = rest.find_first_of(";#");
					const std::string comment = c == std::string::npos ? std::string() : " " + rest.substr(c);
					lines[i] = lines[i].substr(0, eq + 1) + " " + keys[k].second + comment;
					done[k] = true;
				}
			}
		}
		std::vector<std::string> add;
		for (std::size_t k = 0; k < keys.size(); ++k) {
			if (!done[k]) {
				add.push_back(keys[k].first + " = " + keys[k].second);
			}
		}
		if (!add.empty()) {
			if (soundEnd == std::string::npos) {
				lines.push_back("");
				lines.push_back("[Sound]");
				soundEnd = lines.size();
			}
			lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(soundEnd), add.begin(), add.end());
		}
		std::ofstream out(path, std::ios::trunc);
		for (const auto& l : lines) {
			out << l << "\n";
		}
		if (out) {
			spdlog::info("Sound settings saved to Hearthwall.ini: on {}, ambience {}, tracing {}, shout {}, volumes {:.2f}/{:.2f}/{:.2f}/{:.2f}/{:.2f}",
				g_v.soundOn, g_v.ambience, g_v.tracing, g_v.shoutWord, g_v.master, g_v.ambienceVolume, g_v.effects, g_v.menu, g_v.voice);
		} else {
			spdlog::warn("Couldn't write Hearthwall.ini: the sound settings last until the game closes");
		}
	}
}
