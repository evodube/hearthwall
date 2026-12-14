// Hearthwall - learn a word wall's word by hand, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#pragma once

// Data\SKSE\Plugins\Hearthwall.ini
namespace Config
{
	struct Values
	{
		bool        enabled = true;        // off: word walls teach as the game does
		bool        guides = true;         // the next mark's guide on the wall
		bool        knownRunes = true;     // runes you've read before are filled in
		std::string ambience = "whisper";  // the wall's loop: whisper, glow, off
		std::string tracing = "glow";      // the hum while raking: glow, candle, off
		bool        soundOn = true;        // the wall's sounds at all
		bool        shoutWord = true;      // your character shouts the word as it's learned
		float       master = 0.8f;         // the preview's Sound menu, as numbers
		float       ambienceVolume = 0.22f;
		float       effects = 0.75f;
		float       menu = 0.55f;
		float       voice = 1.0f;
		float       promptDistance = 160.0f;  // how far past the wall's own learning radius the prompt shows
		std::vector<std::string> scripts;     // the word wall trigger scripts to look for (mods add their own)
		std::string language;                 // the translation file: lang\<language>.json ("" = the game's language)
	};

	void          Load();
	const Values& Get();
	Values&       Edit();
	// The translation (Data\Magelight\Hearthwall\lang\<language>.json: English -> translation), read once; {} in English
	const nlohmann::json& Lang();
	std::string           T(const std::string& a_english);       // the wall's Sound menu changes the sound settings while it's open...
	void          SaveSound();  // ...and they're written back to Hearthwall.ini's [Sound] as it closes
}
