# Hearthwall

A Skyrim SE / AE SKSE plugin: word walls don't teach you their word just for walking up. Within reach of a wall's word,
**Read the wall** shows below the crosshair. Press Activate: rake the dragon claw marks into the stone, read the runes
Wordle-style with three breaths, speak the word, and your character shouts it as it flows into you.

The wall is an HTML page drawn by [Magelight UI](https://www.nexusmods.com/skyrimspecialedition/) in the Dear Diary look,
the same page as the browser preview.

## Layout

| Path | What |
| --- | --- |
| `preview/wordwall.html` | The wall page's source, for the browser preview and the game alike |
| `tools/build.py` | Builds `out/preview` and `assets/magelight/Hearthwall/views/wall` from it (run it after editing the page; CI checks) |
| `assets/magelight/Hearthwall` | What goes in `Data\Magelight\Hearthwall`: the wall page, the prompt, the fonts, the cursor |
| `src/Walls.cpp` | Finds the word walls around you, holds a word before the wall's script teaches it, teaches it once read |
| `src/WebUi.cpp` | The two Magelight views: the wall (pauses the game) and the prompt (a HUD view) |
| `src/Audio.cpp` | The page's sounds and the shout, read from the game's archives and played with XAudio2 (xWMA too) |
| `src/Voice.cpp`, `src/VoiceTable.inl` | Which shout line is which word, in which voice type's folder (from `tools/esmshouts.py`) |
| `src/Codex.cpp` | The runes read, in the SKSE co-save |
| `tools/strings.py` | Writes `lang/english.json`, every string a player reads, for translators (run by build.py) |
| `tools/padtest.py` | Plays the game page with a simulated controller only |

## How it works with the wall's script

A word wall teaches through its trigger box's scripts (`WordWallTriggerScript` and the Sanctuary, Dawnguard and
Dragonborn copies, with `WordWallTrigger02Script` and its copies): once you're within its learning radius and looking at
the word, it learns it. Hearthwall gets there first: within 150 units of that radius, while the trigger counts you in, it
sets the script's `wordLearned`, which ends the script's loop without teaching. Reading the wall does what the script's
`StartFX` would have: the learning imagespace, `Game.TeachWord`, the shout's global, the wall's "Learned" animation, the
quest stage, the enabler and the location marker. Walking 380 units past the radius lets go (and restarts the script's
loop); so do a load screen, the map, the console and the journal. A save made with a word held saves it let go. If the
companion script sees you leave its box while the word is held, it takes it as learned: Hearthwall puts it back.

## Building

GitHub Actions builds every push (Windows, VS 2022, vcpkg, CommonLibSSE-NG as a submodule). The installable package is
published to the `dist` branch when the workflow is run by hand or a commit message has `[dist]`; logs go to `ci-logs`.

## Credits

- Magelight UI by Severause (MIT, `src/magelight/LICENSE-MagelightUI.txt`).
- The Dragon Alphabet strokes are drawn from the Dovahzul font data by Dovahlore (dovime) (MIT).
- Barlow Condensed by Jeremy Tribby (SIL OFL).
- The sounds and voices are the game's own, read from the player's archives; none are in this repository.

GPL-3.0 (`LICENSE.txt`).
