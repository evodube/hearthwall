Hearthwall
==========

Word walls don't teach you their word just for walking up any more. Within reach of a wall's word, "Read the wall"
shows below the crosshair: press Activate. Rake the dragon claw marks into the stone, read the runes Wordle-style with
three breaths, speak the word, and your character shouts it as it flows into you.

Requires
  SKSE64
  Address Library for SKSE Plugins
  Magelight UI 1.5.0 or newer (it draws the wall). Without it, walls teach as the game does.

Works on Skyrim SE 1.5.97, AE 1.6.x and 1.7.

Install with a mod manager. The Sound button at the wall's top right sets its volumes, loops and the shout; they're
kept in Data\SKSE\Plugins\Hearthwall.ini with the other settings. Log: Documents\My Games\Skyrim Special
Edition\SKSE\Hearthwall.log.

Translations: copy Data\Magelight\Hearthwall\lang\english.json to your language's name (german.json, french.json,
spanish.json, russian.json...: the game's language) and translate each value, keeping {0}, {1} where they are.
Hearthwall uses the game's language on its own; Language in Hearthwall.ini picks another. Names of shouts, words and
places come from the game, already in your language. Translators are welcome to share their file as their own upload.

The sounds and the shout voices are the game's own: Hearthwall reads them from your game's archives (Skyrim - Sounds.bsa
and Skyrim - Voices_en0.bsa), in your character's voice. None of them are in this download.

How it works with the game's own wall script: when you come within reach of a wall's word, Hearthwall marks the word
as held, which stops the wall's script teaching it for you. If you read it, Hearthwall does what the script would have
done: the flash, the wall's word dimming, the word learned, the quest stage. If you walk away, it lets go and the wall
is as it was. Saves made while a word is held save it let go. Uninstalling is safe away from a wall.

Credits
  Magelight UI by Severause (MIT).
  The Dragon Alphabet strokes are drawn from the Dovahzul font data by Dovahlore (dovime) (MIT).
  Barlow Condensed by Jeremy Tribby (SIL Open Font License, Data\Magelight\Hearthwall\fonts).

Hearthwall is GPL-3.0 (LICENSE.txt). Source: github.com/evodube/hearthwall
