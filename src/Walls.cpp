// Hearthwall - learn a word wall's word by hand, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Walls.h"

#include "Audio.h"
#include "Codex.h"
#include "Config.h"
#include "Voice.h"
#include "WebUi.h"

#undef GetObject  // <Windows.h> (wingdi) would turn Variable::GetObject into GetObjectA

namespace Walls
{
	namespace
	{
		using Object = RE::BSScript::Object;
		using ObjectPtr = RE::BSTSmartPointer<Object>;
		using json = nlohmann::json;

		// the trigger's companion script: tracks the player in and out of the trigger box, and picks the wall's word
		constexpr const char* kCompanions[] = { "WordWallTrigger02Script", "WordWallTriggerBleakFallsScript", "DLC1WordWallTrigger02Script",
			"DLC2WordWallTrigger02Script", "DLC2WordWallTriggerBendWillScript" };
		constexpr const char* kLook[] = { "lookTargetWord01", "lookTargetWord02", "lookTargetWord03" };
		constexpr const char* kWord[] = { "myWord01", "myWord02", "myWord03" };
		constexpr const char* kText[] = { "wordWall01", "wordWall02", "wordWall03" };
		constexpr const char* kSound[] = { "word01Sound", "word02Sound", "word03Sound" };

		constexpr float kHoldReach = 150.0f;    // a word is held this far outside its wall's learning radius (300)...
		constexpr float kLetGoReach = 380.0f;   // ...and let go this far outside it
		constexpr float kScanRadius = 4500.0f;  // trigger boxes are up to ~4000 across: the trigger's centre is within this

		// The page's sounds, all the game's own (read from Skyrim - Sounds.bsa). gain: matches the preview's levels;
		// length: the preview's cut (0 = the whole file)
		struct Sfx
		{
			const char* key;
			const char* path;
			float       gain;
			float       length;
		};
		constexpr Sfx kSfx[] = {
			{ "whisper", "sound\\fx\\qst\\qst_wordwall_whisper_2d_lp.wav", 1.0f, 0.0f },
			{ "glow", "sound\\fx\\qst\\qst_wordwall_glow_lp.wav", 1.0f, 0.0f },
			{ "candle", "sound\\fx\\mag\\light\\mag_light_ready_lp.wav", 4.8f, 0.0f },
			{ "learn", "sound\\fx\\ui\\ui_shoutlearn_single_01.wav", 1.0f, 0.0f },
			{ "soul", "sound\\fx\\npc\\dragon\\death\\fx\\npc_dragon_death_fx_2d.wav", 0.9f, 3.5f },
			{ "fail1", "sound\\fx\\mag\\mag_failshout_01.wav", 1.0f, 0.0f },
			{ "fail2", "sound\\fx\\mag\\mag_failshout_02.wav", 1.0f, 0.0f },
			{ "crumble", "sound\\fx\\phy\\boulder\\small\\dirt\\h\\phy_boulder_small_dirt_h_03.wav", 1.5f, 0.0f },
			{ "nope", "sound\\fx\\ui\\ui_activatefail.wav", 3.8f, 0.0f },
			{ "selon", "sound\\fx\\ui\\ui_select_on.wav", 2.36f, 0.0f },
			{ "seloff", "sound\\fx\\ui\\ui_select_off.wav", 2.4f, 0.0f },
			{ "ok", "sound\\fx\\ui\\ui_menu_ok.wav", 1.0f, 0.0f },
			{ "cancel", "sound\\fx\\ui\\ui_menu_cancel.wav", 1.0f, 0.0f },
			{ "focus", "sound\\fx\\ui\\ui_menu_focus.wav", 1.0f, 0.0f },
		};
		constexpr float kTraceBase[] = { 0.38f, 0.9f };  // glow, candle: the hum's level before the stroke's speed
		constexpr float kVoiceGain = 0.85f;
		// the game's shouts ring: the preview's echo (70, 150, 260 ms), as quieter copies of the line
		constexpr std::pair<float, float> kEcho[] = { { 0.07f, 0.40f }, { 0.15f, 0.27f }, { 0.26f, 0.15f } };

		struct Trigger
		{
			RE::ObjectRefHandle ref;     // the trigger box
			RE::FormID          formID = 0;
			ObjectPtr           main;       // WordWallTriggerScript (or the Sanctuary's, Dawnguard's, Dragonborn's copy)
			ObjectPtr           companion;  // WordWallTrigger02Script (or a copy)
		};

		struct Held : Trigger
		{
			RE::ObjectRefHandle look, text;
			RE::TESWordOfPower* word = nullptr;
			int                 n = 0;  // the wall's word: 0, 1, 2
			float               inner = 300.0f;
			double              heldAt = 0.0;
			bool                savedLetGo = false;  // let go for a save: held again on the next tick
		};

		struct Delayed
		{
			double                due;
			std::function<void()> fn;
		};

		std::vector<Trigger>  g_near;
		std::vector<Held>     g_held;
		std::vector<RE::FormID> g_learned;  // read this session: never held again
		std::vector<RE::FormID> g_fixOnLoad;
		std::vector<Delayed>  g_delayed;
		double                g_clock = 0.0;  // seconds of unpaused play
		double                g_scanAt = -1.0;
		RE::TESObjectCELL*    g_scanCell = nullptr;
		RE::FormID            g_open = 0;  // the trigger whose wall is open
		bool                  g_learnedOpen = false;
		std::string           g_voice;
		bool                  g_promptOn = false;
		RE::FormID            g_promptFor = 0;
		std::atomic<int>      g_device{ RE::INPUT_DEVICE::kKeyboard };
		std::atomic<bool>     g_queued{ false };
		bool                  g_soundsLoaded = false;
		bool                  g_soundChanged = false;  // the Sound menu changed something: saved as the wall closes

		// ---------- the trigger scripts' properties ----------

		// (Object::GetProperty doesn't count a parent script's variables; ours walks them)
		RE::BSScript::Variable* Prop(Object* a_obj, const char* a_name)
		{
			if (!a_obj) {
				return nullptr;
			}
			const RE::BSFixedString name(a_name);
			for (auto* cls = a_obj->GetTypeInfo(); cls; cls = cls->GetParent()) {
				const auto idx = cls->GetPropertyIndex(name);
				if (idx != static_cast<std::uint32_t>(-1)) {
					std::uint32_t off = 0;
					for (auto* p = cls->GetParent(); p; p = p->GetParent()) {
						off += p->GetNumVariables();
					}
					return std::addressof(a_obj->variables[off + idx]);
				}
			}
			return nullptr;
		}

		template <class T>
		T* FormProp(Object* a_obj, const char* a_name)
		{
			auto* v = Prop(a_obj, a_name);
			if (!v || !v->IsObject() || v->IsNoneObject()) {
				return nullptr;
			}
			return v->Unpack<T*>();
		}

		ObjectPtr ObjectProp(Object* a_obj, const char* a_name)
		{
			auto* v = Prop(a_obj, a_name);
			if (!v || !v->IsObject() || v->IsNoneObject()) {
				return {};
			}
			return v->GetObject();
		}

		bool BoolProp(Object* a_obj, const char* a_name)
		{
			auto* v = Prop(a_obj, a_name);
			return v && v->IsBool() && v->GetBool();
		}

		// a script's own variable (not a property): the derived script's, when a variant redeclares it
		int IntVar(Object* a_obj, const char* a_name, int a_default)
		{
			auto* v = a_obj ? a_obj->GetVariable(RE::BSFixedString(a_name)) : nullptr;
			return v && v->IsInt() ? v->GetSInt() : a_default;
		}

		int IntProp(Object* a_obj, const char* a_name, int a_default)
		{
			auto* v = Prop(a_obj, a_name);
			return v && v->IsInt() ? v->GetSInt() : a_default;
		}

		void SetBoolProp(Object* a_obj, const char* a_name, bool a_value)
		{
			if (auto* v = Prop(a_obj, a_name)) {
				v->SetBool(a_value);
			}
		}

		bool InState(const ObjectPtr& a_obj, const char* a_state)
		{
			return a_obj && a_obj->currentState.c_str() && _stricmp(a_obj->currentState.c_str(), a_state) == 0;
		}

		void Call(ObjectPtr a_obj, const char* a_fn, RE::BSScript::IFunctionArguments* a_args)
		{
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
			if (!vm || !a_obj || !vm->DispatchMethodCall(a_obj, RE::BSFixedString(a_fn), a_args, cb)) {
				spdlog::warn("Couldn't call {}() on {}", a_fn, a_obj && a_obj->GetTypeInfo() ? a_obj->GetTypeInfo()->GetName() : "None");
			}
		}

		void CallStatic(const char* a_class, const char* a_fn, RE::BSScript::IFunctionArguments* a_args)
		{
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
			if (!vm || !vm->DispatchStaticCall(RE::BSFixedString(a_class), RE::BSFixedString(a_fn), a_args, cb)) {
				spdlog::warn("Couldn't call {}.{}()", a_class, a_fn);
			}
		}

		// the trigger scripts bound to a reference, if it's a word wall's trigger
		bool Bind(RE::TESObjectREFR* a_ref, Trigger& a_out)
		{
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
			if (!a_ref || !policy) {
				return false;
			}
			const auto handle = policy->GetHandleForObject(static_cast<RE::VMTypeID>(a_ref->GetFormType()), a_ref);
			if (handle == policy->EmptyHandle()) {
				return false;
			}
			ObjectPtr main;
			for (const auto& name : Config::Get().scripts) {
				if (vm->FindBoundObject(handle, name.c_str(), main) && main) {
					break;
				}
				main.reset();
			}
			if (!main) {
				return false;
			}
			ObjectPtr companion;
			for (const char* name : kCompanions) {
				if (vm->FindBoundObject(handle, name, companion) && companion) {
					break;
				}
				companion.reset();
			}
			a_out.ref = a_ref->GetHandle();
			a_out.formID = a_ref->GetFormID();
			a_out.main = std::move(main);
			a_out.companion = std::move(companion);
			return true;
		}

		bool SameSpace(RE::TESObjectREFR* a_a, RE::TESObjectREFR* a_b)
		{
			auto* ca = a_a->GetParentCell();
			auto* cb = a_b->GetParentCell();
			if (!ca || !cb) {
				return false;
			}
			if (ca->IsInteriorCell() || cb->IsInteriorCell()) {
				return ca == cb;
			}
			return a_a->GetWorldspace() == a_b->GetWorldspace();
		}

		// the wall's word as the script would pick it as you walk in: by how many of the shout's words you know
		struct Word
		{
			RE::TESObjectREFR*  look = nullptr;
			RE::TESObjectREFR*  text = nullptr;
			RE::TESWordOfPower* word = nullptr;
			int                 n = 0;
		};

		bool WallWord(Object* a_main, Word& a_out)
		{
			// (Bleak Falls Barrow's wall has no shoutGlobal: its script only ever teaches the first word)
			auto*     global = FormProp<RE::TESGlobal>(a_main, "shoutGlobal");
			const int n = global ? static_cast<int>(global->value + 0.01f) : 0;
			if (n < 0 || n > 2) {
				return false;
			}
			a_out.n = n;
			a_out.look = FormProp<RE::TESObjectREFR>(a_main, kLook[n]);
			a_out.text = FormProp<RE::TESObjectREFR>(a_main, kText[n]);
			a_out.word = FormProp<RE::TESWordOfPower>(a_main, kWord[n]);
			return a_out.look && a_out.word;
		}

		// A word's name as the game stores it is for the dragon font, which draws each two-letter rune from a digit: Laas is
		// "L1s", Dah is "D4" (the words' FULL names in Skyrim.esm). Spelled out here as letters for the page.
		std::string DragonWord(RE::TESWordOfPower* a_word)
		{
			static constexpr const char* kDigraphs[] = { "AA", "EI", "II", "AH", "UU", "UR", "IR", "OO", "EY" };
			std::string out;
			const char* name = a_word ? a_word->GetName() : nullptr;
			for (const char* c = name ? name : ""; *c; ++c) {
				if (*c >= '1' && *c <= '9') {
					out += kDigraphs[*c - '1'];
				} else {
					out += static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
				}
			}
			return out;
		}

		void After(double a_seconds, std::function<void()> a_fn) { g_delayed.push_back({ g_clock + a_seconds, std::move(a_fn) }); }

		// ---------- holding and letting go ----------

		void Hold(const Trigger& a_t, const Word& a_w, float a_inner)
		{
			Held h;
			static_cast<Trigger&>(h) = a_t;
			h.look = a_w.look->GetHandle();
			h.text = a_w.text ? a_w.text->GetHandle() : RE::ObjectRefHandle();
			h.word = a_w.word;
			h.n = a_w.n;
			h.inner = a_inner;
			h.heldAt = g_clock;
			auto*      m = h.main.get();
			const bool before = BoolProp(m, "wordLearned");
			SetBoolProp(m, "wordLearned", true);  // the script's loop stops here, and won't teach the word itself
			auto*       player = RE::PlayerCharacter::GetSingleton();
			const float d = player ? player->GetPosition().GetDistance(a_w.look->GetPosition()) : -1.0f;
			spdlog::info("Holding the word at trigger {:08X} ({}, word {}): {} at {:.0f} units (learns within {:.0f}), in the trigger {}, wordLearned {} -> {}, "
						 "state '{}', companion {} '{}'",
				h.formID, DragonWord(a_w.word), a_w.n + 1, m->GetTypeInfo()->GetName(), d, a_inner, IntVar(m, "iInTrigger", -99), before,
				BoolProp(m, "wordLearned"), m->currentState.c_str() ? m->currentState.c_str() : "",
				h.companion && h.companion->GetTypeInfo() ? h.companion->GetTypeInfo()->GetName() : "none",
				h.companion && h.companion->currentState.c_str() ? h.companion->currentState.c_str() : "");
			g_held.push_back(std::move(h));
		}

		void LetGo(Held& a_h, bool a_restartLoop, const char* a_why)
		{
			SetBoolProp(a_h.main.get(), "wordLearned", false);
			// the script's loop stopped when the word was held: start it again (as walking into the trigger does), so the
			// wall glows and draws you in as before. Not straight after holding, when the loop may not have seen it yet.
			if (a_restartLoop && g_clock - a_h.heldAt >= 0.5) {
				Call(a_h.main, "RegisterForSingleUpdate", RE::MakeFunctionArguments(0.5f));
			}
			spdlog::info("Let go of the word at trigger {:08X} ({})", a_h.formID, a_why);
		}

		// The trigger's companion script saw you leave the box while the word was held, and took it as learned: it went
		// to its "done" state and (most walls) disabled the trigger. Undone here: what it does when the word isn't learned.
		void Repair(Held& a_h)
		{
			auto* m = a_h.main.get();
			SetBoolProp(m, "wordLearned", false);
			if (InState(a_h.companion, "done")) {
				Call(a_h.companion, "GotoState", RE::MakeFunctionArguments(RE::BSFixedString("Listening")));
			}
			if (auto ref = a_h.ref.get(); ref && ref->IsDisabled()) {
				ref->Enable(false);
			}
			for (int i = 0; i < 3; ++i) {
				if (auto* t = FormProp<RE::TESObjectREFR>(m, kText[i]); t && t->IsDisabled()) {
					t->Enable(false);
				}
				if (auto* s = FormProp<RE::TESObjectREFR>(m, kSound[i]); s && s->IsDisabled()) {
					s->Enable(false);
				}
			}
			spdlog::warn("Trigger {:08X}: you left its box while its word was held - put back as it was", a_h.formID);
		}

		void LetGoAll(bool a_restartLoops, const char* a_why)
		{
			for (auto& h : g_held) {
				LetGo(h, a_restartLoops, a_why);
			}
			g_held.clear();
		}

		// ---------- reading the wall ----------

		const Sfx* FindSfx(std::string_view a_key)
		{
			for (const auto& s : kSfx) {
				if (a_key == s.key) {
					return &s;
				}
			}
			return nullptr;
		}

		void LoadSounds()
		{
			if (g_soundsLoaded) {
				return;
			}
			g_soundsLoaded = true;
			int n = 0;
			for (const auto& s : kSfx) {
				n += Audio::Load(s.path) ? 1 : 0;
			}
			spdlog::info("Sounds: {} of {} read from the game", n, std::size(kSfx));
		}

		Held* FindHeld(RE::FormID a_id)
		{
			for (auto& h : g_held) {
				if (h.formID == a_id) {
					return &h;
				}
			}
			return nullptr;
		}

		void OpenWall(RE::FormID a_trigger)
		{
			auto* h = FindHeld(a_trigger);
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!h || !player || WebUi::IsOpen() || !WebUi::Available()) {
				return;
			}
			const std::string word = DragonWord(h->word);
			if (word.empty()) {
				return;
			}
			LoadSounds();
			const auto vw = Voice::FindShout(h->word);
			g_voice = Voice::PathFor(vw);  // (looked up even with the shout off: the Sound menu can turn it on)
			if (!g_voice.empty() && !Audio::Load(g_voice)) {
				g_voice.clear();
			}
			std::string loc;
			if (auto* l = player->GetCurrentLocation(); l && l->GetName() && *l->GetName()) {
				loc = l->GetName();
			} else if (auto* c = player->GetParentCell(); c && c->GetName()) {
				loc = c->GetName();
			}
			const auto& cfg = Config::Get();
			json        start;
			start["wall"] = { { "loc", loc }, { "w", word }, { "m", h->word->translation.c_str() ? h->word->translation.c_str() : "" },
				{ "s", vw.shout && vw.shout->GetName() ? vw.shout->GetName() : "" }, { "n", (vw.index >= 0 ? vw.index : h->n) + 1 },
				{ "voice", !g_voice.empty() } };
			json codex = json::parse(Codex::Get(), nullptr, false);
			start["codex"] = codex.is_array() ? codex : json::array();
			start["lang"] = Config::Lang();
			start["opts"] = { { "guides", cfg.guides }, { "fill", cfg.knownRunes }, { "amb", cfg.ambience }, { "trace", cfg.tracing },
				{ "sound", cfg.soundOn }, { "shout", cfg.shoutWord ? "on" : "off" },
				{ "vol", { { "master", cfg.master }, { "amb", cfg.ambienceVolume }, { "fx", cfg.effects }, { "ui", cfg.menu }, { "voice", cfg.voice } } } };
			g_open = h->formID;
			g_learnedOpen = false;
			spdlog::info("Reading the wall at trigger {:08X}: {} ({}), {} word {}, voice {}", h->formID, word, start["wall"]["m"].get<std::string>(),
				start["wall"]["s"].get<std::string>(), start["wall"]["n"].get<int>(), g_voice.empty() ? "none" : g_voice);
			if (!WebUi::Open(start.dump(-1, ' ', false, json::error_handler_t::replace))) {
				g_open = 0;
			}
		}

		// what the trigger script does once you've read its word (WordWallTriggerScript.StartFX), in its order
		void Learn(Held& a_h)
		{
			auto* m = a_h.main.get();
			SetBoolProp(m, "wordLearned", true);
			Call(a_h.main, "GotoState", RE::MakeFunctionArguments(RE::BSFixedString("done")));
			if (auto* imod = FormProp<RE::TESImageSpaceModifier>(m, "wordIMODWordLearned")) {
				RE::ImageSpaceModifierInstanceForm::Trigger(imod, 1.0f, nullptr);
			}
			CallStatic("Game", "TeachWord", RE::MakeFunctionArguments(std::move(a_h.word)));
			if (auto* g = FormProp<RE::TESGlobal>(m, "shoutGlobal")) {
				g->value += 1.0f;
			}
			if (auto* s = FormProp<RE::TESObjectREFR>(m, kSound[a_h.n])) {
				s->Disable();
			}
			if (auto* s = FormProp<RE::TESObjectREFR>(m, "soundWallWhisper")) {
				s->Disable();
			}
			if (auto quest = ObjectProp(m, "myQuest")) {
				Call(quest, "SetStage", RE::MakeFunctionArguments(static_cast<std::int32_t>(IntProp(m, "myStage", 0))));
			}
			if (auto* e = FormProp<RE::TESObjectREFR>(m, "myEnabler")) {
				e->Enable(false);
			}
			if (auto* l = FormProp<RE::TESObjectREFR>(m, "myLocRefMarker")) {
				l->Disable();
			}
			Call(a_h.main, "PokeWordWallListenerQuests", RE::MakeFunctionArguments());
			// the word on the wall dims as it leaves the stone (the script plays it 2 s after the flash; the page's
			// own absorb has already been seen, so sooner)
			const auto text = a_h.text;
			After(0.8, [text] {
				if (auto t = text.get()) {
					t->NotifyAnimationGraph("Learned");
				}
			});
			g_learned.push_back(a_h.formID);
			spdlog::info("Learned the word at trigger {:08X}", a_h.formID);
		}

		// ---------- the watcher ----------

		void Scan(RE::PlayerCharacter* a_player)
		{
			g_near.clear();
			auto* tes = RE::TES::GetSingleton();
			if (!tes) {
				return;
			}
			tes->ForEachReferenceInRange(a_player, kScanRadius, [](RE::TESObjectREFR* a_ref) {
				if (!a_ref) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				auto* base = a_ref->GetBaseObject();
				if (!base || !base->Is(RE::FormType::Activator)) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				Trigger t;
				if (Bind(a_ref, t)) {
					g_near.push_back(std::move(t));
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}

		bool Contains(const std::vector<RE::FormID>& a_v, RE::FormID a_id) { return std::find(a_v.begin(), a_v.end(), a_id) != a_v.end(); }

		const char* KeyName(std::uint32_t a_scan)
		{
			static const std::map<std::uint32_t, const char*> names = { { 0x01, "Esc" }, { 0x02, "1" }, { 0x03, "2" }, { 0x04, "3" }, { 0x05, "4" },
				{ 0x06, "5" }, { 0x07, "6" }, { 0x08, "7" }, { 0x09, "8" }, { 0x0A, "9" }, { 0x0B, "0" }, { 0x0C, "-" }, { 0x0D, "=" },
				{ 0x0E, "Backspace" }, { 0x0F, "Tab" }, { 0x10, "Q" }, { 0x11, "W" }, { 0x12, "E" }, { 0x13, "R" }, { 0x14, "T" }, { 0x15, "Y" },
				{ 0x16, "U" }, { 0x17, "I" }, { 0x18, "O" }, { 0x19, "P" }, { 0x1A, "[" }, { 0x1B, "]" }, { 0x1C, "Enter" }, { 0x1D, "L Ctrl" },
				{ 0x1E, "A" }, { 0x1F, "S" }, { 0x20, "D" }, { 0x21, "F" }, { 0x22, "G" }, { 0x23, "H" }, { 0x24, "J" }, { 0x25, "K" }, { 0x26, "L" },
				{ 0x27, ";" }, { 0x28, "'" }, { 0x29, "`" }, { 0x2A, "L Shift" }, { 0x2B, "\\" }, { 0x2C, "Z" }, { 0x2D, "X" }, { 0x2E, "C" },
				{ 0x2F, "V" }, { 0x30, "B" }, { 0x31, "N" }, { 0x32, "M" }, { 0x33, "," }, { 0x34, "." }, { 0x35, "/" }, { 0x36, "R Shift" },
				{ 0x37, "Num *" }, { 0x38, "L Alt" }, { 0x39, "Space" }, { 0x3A, "Caps" }, { 0x3B, "F1" }, { 0x3C, "F2" }, { 0x3D, "F3" },
				{ 0x3E, "F4" }, { 0x3F, "F5" }, { 0x40, "F6" }, { 0x41, "F7" }, { 0x42, "F8" }, { 0x43, "F9" }, { 0x44, "F10" }, { 0x47, "Num 7" },
				{ 0x48, "Num 8" }, { 0x49, "Num 9" }, { 0x4A, "Num -" }, { 0x4B, "Num 4" }, { 0x4C, "Num 5" }, { 0x4D, "Num 6" }, { 0x4E, "Num +" },
				{ 0x4F, "Num 1" }, { 0x50, "Num 2" }, { 0x51, "Num 3" }, { 0x52, "Num 0" }, { 0x53, "Num ." }, { 0x57, "F11" }, { 0x58, "F12" },
				{ 0x9C, "Num Enter" }, { 0x9D, "R Ctrl" }, { 0xB5, "Num /" }, { 0xB8, "R Alt" }, { 0xC7, "Home" }, { 0xC8, "Up" }, { 0xC9, "Page Up" },
				{ 0xCB, "Left" }, { 0xCD, "Right" }, { 0xCF, "End" }, { 0xD0, "Down" }, { 0xD1, "Page Down" }, { 0xD2, "Insert" }, { 0xD3, "Delete" } };
			const auto it = names.find(a_scan);
			return it != names.end() ? it->second : nullptr;
		}

		// the key the game's Activate is on, as the prompt shows it
		std::string ActivateKey()
		{
			auto* cm = RE::ControlMap::GetSingleton();
			if (!cm) {
				return "E";
			}
			if (g_device == RE::INPUT_DEVICE::kGamepad) {
				return "A";
			}
			const auto key = cm->GetMappedKey("Activate"sv, RE::INPUT_DEVICE::kKeyboard);
			if (const char* n = KeyName(key)) {
				return n;
			}
			const auto mouse = cm->GetMappedKey("Activate"sv, RE::INPUT_DEVICE::kMouse);
			if (mouse != 0xFF && mouse < 8) {
				return fmt::format("Mouse {}", mouse + 1);
			}
			return "Activate";
		}

		void UpdatePrompt(RE::PlayerCharacter* a_player)
		{
			RE::FormID show = 0;
			auto*      ui = RE::UI::GetSingleton();
			const bool menus = !ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::MapMenu::MENU_NAME);
			if (!menus && !WebUi::IsOpen() && !a_player->IsInCombat()) {
				float best = 1e9f;
				for (auto& h : g_held) {
					auto look = h.look.get();
					if (!look) {
						continue;
					}
					bool       unk = false;
					const float d = a_player->GetPosition().GetDistance(look->GetPosition());
					if (d < best && d < h.inner + kHoldReach && a_player->HasLineOfSight(look.get(), unk)) {
						best = d;
						show = h.formID;
					}
				}
			}
			g_promptFor = show;
			if (show) {
				json p = { { "key", ActivateKey() }, { "text", Config::T("Read the wall") }, { "pad", g_device == RE::INPUT_DEVICE::kGamepad } };
				WebUi::Prompt(true, p.dump());
				g_promptOn = true;
			} else if (g_promptOn) {
				WebUi::Prompt(false);
				g_promptOn = false;
			}
		}

		void Tick()
		{
			static auto last = std::chrono::steady_clock::now();
			const auto  now = std::chrono::steady_clock::now();
			const float dt = (std::min)(0.5f, std::chrono::duration<float>(now - last).count());
			last = now;

			WebUi::Tick();
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* ui = RE::UI::GetSingleton();
			if (!player || !ui || !player->Is3DLoaded() || !player->GetParentCell()) {
				return;
			}
			if (WebUi::IsOpen()) {
				return;  // the wall's page holds the game paused
			}
			const bool paused = ui->GameIsPaused() || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
			if (!paused) {
				g_clock += dt;
				for (std::size_t i = 0; i < g_delayed.size();) {
					if (g_delayed[i].due <= g_clock) {
						auto fn = std::move(g_delayed[i].fn);
						g_delayed.erase(g_delayed.begin() + static_cast<std::ptrdiff_t>(i));
						fn();
					} else {
						++i;
					}
				}
			}

			// a save held words let go: hold them again
			for (auto& h : g_held) {
				if (h.savedLetGo) {
					h.savedLetGo = false;
					SetBoolProp(h.main.get(), "wordLearned", true);
				}
			}

			const bool on = Config::Get().enabled && WebUi::Available();
			// the words held: let go when you walk off, put back when the trigger took you leaving as learning
			for (std::size_t i = 0; i < g_held.size();) {
				auto& h = g_held[i];
				auto  ref = h.ref.get();
				auto  look = h.look.get();
				bool  drop = false;
				// (the game can unbind a reference's scripts and bind new ones, as its cell reloads: hold the one bound now)
				if (Trigger now; ref && Bind(ref.get(), now) && now.main && now.main.get() != h.main.get()) {
					spdlog::info("Trigger {:08X}: its script was bound again - holding the new one", h.formID);
					h.main = now.main;
					h.companion = now.companion;
					SetBoolProp(h.main.get(), "wordLearned", true);
				}
				if (InState(h.main, "done")) {
					auto*       global = FormProp<RE::TESGlobal>(h.main.get(), "shoutGlobal");
					const float d = look ? player->GetPosition().GetDistance(look->GetPosition()) : -1.0f;
					spdlog::warn("Trigger {:08X}: the wall's own script taught its word while Hearthwall held it ({:.0f} units away, wordLearned {}, shout "
								 "global now {})",
						h.formID, d, BoolProp(h.main.get(), "wordLearned"), global ? global->value : -1.0f);
					drop = true;
				} else if (!ref || ref->IsDisabled() || InState(h.companion, "done")) {
					Repair(h);
					drop = true;
				} else if (!on) {
					LetGo(h, true, "Hearthwall is off");
					drop = true;
				} else if (!look || !SameSpace(player, look.get())) {
					LetGo(h, true, "you left the wall's cell");
					drop = true;
				} else if (const float d = player->GetPosition().GetDistance(look->GetPosition()); d > h.inner + kLetGoReach) {
					LetGo(h, true, fmt::format("you walked off, {:.0f} units away", d).c_str());
					drop = true;
				} else if (!BoolProp(h.main.get(), "wordLearned")) {
					spdlog::warn("Trigger {:08X}: something set wordLearned back to false while Hearthwall held the word - holding it again", h.formID);
					SetBoolProp(h.main.get(), "wordLearned", true);
				}
				if (drop) {
					g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
				} else {
					++i;
				}
			}

			if (paused || !on) {
				UpdatePrompt(player);
				return;
			}

			if (g_scanAt < 0.0 || g_clock - g_scanAt > 1.0 || player->GetParentCell() != g_scanCell) {
				g_scanAt = g_clock;
				g_scanCell = player->GetParentCell();
				Scan(player);
			}

			// a wall's word comes within reach: hold it before the script teaches it
			for (const auto& t : g_near) {
				if (FindHeld(t.formID) || Contains(g_learned, t.formID)) {
					continue;
				}
				auto ref = t.ref.get();
				auto* m = t.main.get();
				// (only while the trigger counts you in: its companion script takes a held word on the way in as learned)
				if (!ref || !m || ref->IsDisabled() || InState(t.main, "done") || BoolProp(m, "wordLearned") || IntVar(m, "iInTrigger", 1) <= 0) {
					continue;
				}
				Word w;
				if (!WallWord(m, w) || !SameSpace(player, w.look)) {
					continue;
				}
				const float inner = static_cast<float>(IntProp(m, "innerRadius", 300));
				if (player->GetPosition().GetDistance(w.look->GetPosition()) < inner + kHoldReach) {
					Hold(t, w, inner);
				}
			}

			UpdatePrompt(player);
		}

		void Watch()
		{
			for (;;) {
				std::this_thread::sleep_for(100ms);
				if (g_queued.exchange(true)) {
					continue;
				}
				SKSE::GetTaskInterface()->AddTask([] {
					g_queued = false;
					Tick();
				});
			}
		}

		// ---------- the game's events ----------

		class InputSink : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				for (auto* e = *a_event; e; e = e->next) {
					if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) {
						continue;
					}
					auto* b = e->AsButtonEvent();
					if (!b) {
						continue;
					}
					if (e->GetDevice() == RE::INPUT_DEVICE::kGamepad || e->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
						g_device = e->GetDevice();
					}
					if (!b->IsDown() || !g_promptFor) {
						continue;
					}
					auto* ue = RE::UserEvents::GetSingleton();
					if (!ue || b->QUserEvent() != ue->activate) {
						continue;
					}
					const RE::FormID id = g_promptFor;
					SKSE::GetTaskInterface()->AddTask([id] {
						// something the game would activate under the crosshair (a door, an item, a body) comes first
						if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
							if (auto target = pick->GetActiveTarget().get()) {
								const char* name = target->GetDisplayFullName();
								if (name && *name) {
									return;
								}
							}
						}
						OpenWall(id);
					});
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class MenuSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (!a_event || !a_event->opening || g_held.empty()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				// a load, a fast travel, the console's coc or a quit can move you out of the trigger with no tick between:
				// let go first (the next tick holds the word again if you're still at the wall)
				const std::string_view name = a_event->menuName.c_str();
				if (name == RE::LoadingMenu::MENU_NAME || name == RE::MapMenu::MENU_NAME || name.find("Console") != std::string_view::npos ||
					name == RE::JournalMenu::MENU_NAME || name == RE::RaceSexMenu::MENU_NAME) {
					LetGoAll(true, a_event->menuName.c_str());
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Startup()
	{
		static InputSink input;
		static MenuSink  menus;
		if (auto* im = RE::BSInputDeviceManager::GetSingleton()) {
			im->AddEventSink(&input);
		}
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(&menus);
		}
		Audio::Init();
		std::thread(Watch).detach();
	}

	void OnPage(const json& a_msg)
	{
		const std::string a = a_msg.value("a", "");
		auto num = [&](const char* a_key, float a_default) {
			const auto it = a_msg.find(a_key);
			return it != a_msg.end() && it->is_number() ? it->get<float>() : a_default;
		};
		auto bus = [&]() {
			const std::string b = a_msg.value("b", "fx");
			return b == "ui" ? Audio::Bus::Ui : b == "amb" ? Audio::Bus::Ambience : Audio::Bus::Fx;
		};
		if (a == "play") {
			if (const auto* s = FindSfx(a_msg.value("k", ""))) {
				Audio::Play(s->path, num("v", 1.0f) * s->gain, bus(), num("r", 1.0f), num("w", 0.0f), s->length);
			}
		} else if (a == "amb") {
			const std::string k = a_msg.value("k", "off");
			const auto*       s = FindSfx(k);
			if (k == "off" || !s) {
				Audio::LoopStop("amb", 0.15f);
			} else {
				Audio::LoopStart("amb", s->path, num("v", 1.0f) * s->gain, Audio::Bus::Ambience, 1.0f, 0.8f);
			}
		} else if (a == "ambLevel") {
			const auto* s = FindSfx(Config::Get().ambience);
			Audio::LoopLevel("amb", num("v", 1.0f) * (s ? s->gain : 1.0f), num("tc", 0.6f));
		} else if (a == "trace") {
			if (a_msg.value("on", 0) == 1) {
				const std::string k = a_msg.value("k", "glow");
				const auto*       s = FindSfx(k);
				if (s && (k == "glow" || k == "candle")) {
					const float base = kTraceBase[k == "candle" ? 1 : 0];
					Audio::LoopStart("trace", s->path, base * 0.5f * s->gain, Audio::Bus::Fx, 0.9f, 0.04f);
				}
			} else {
				Audio::LoopStop("trace", (std::max)(0.01f, num("tc", 0.08f)));
			}
		} else if (a == "traceMove") {
			const std::string k = Config::Get().tracing;
			if (const auto* s = FindSfx(k); s && (k == "glow" || k == "candle")) {
				const float base = kTraceBase[k == "candle" ? 1 : 0];
				Audio::LoopLevel("trace", base * num("v", 1.0f) * s->gain, 0.06f);
				Audio::LoopRate("trace", num("r", 1.0f), 0.08f);
			}
		} else if (a == "voice") {
			if (!g_voice.empty() && Config::Get().shoutWord) {
				Audio::Play(g_voice, kVoiceGain, Audio::Bus::Voice);
				for (const auto& [delay, level] : kEcho) {
					Audio::Play(g_voice, kVoiceGain * level, Audio::Bus::Voice, 1.0f, delay);
				}
			}
		} else if (a == "codex") {
			if (const auto it = a_msg.find("codex"); it != a_msg.end() && it->is_array()) {
				Codex::Set(it->dump());
			}
		} else if (a == "learned") {
			g_learnedOpen = true;
		} else if (a == "sound") {
			// the wall's Sound menu: heard at once, written to Hearthwall.ini as the wall closes
			const auto it = a_msg.find("s");
			if (it == a_msg.end() || !it->is_object()) {
				return;
			}
			const auto& m = *it;
			auto&       c = Config::Edit();
			if (const auto v = m.find("sound"); v != m.end() && v->is_boolean()) {
				c.soundOn = v->get<bool>();
			}
			if (const auto v = m.find("shout"); v != m.end() && v->is_string()) {
				c.shoutWord = v->get<std::string>() != "off";
			}
			if (const auto v = m.find("amb"); v != m.end() && v->is_string()) {
				const auto k = v->get<std::string>();
				if (k == "whisper" || k == "glow" || k == "off") {
					c.ambience = k;
				}
			}
			if (const auto v = m.find("trace"); v != m.end() && v->is_string()) {
				const auto k = v->get<std::string>();
				if (k == "glow" || k == "candle" || k == "off") {
					c.tracing = k;
				}
			}
			if (const auto vol = m.find("vol"); vol != m.end() && vol->is_object()) {
				auto set = [&](const char* a_key, float& a_out) {
					if (const auto v = vol->find(a_key); v != vol->end() && v->is_number()) {
						a_out = std::clamp(v->get<float>(), 0.0f, 1.0f);
					}
				};
				set("master", c.master);
				set("amb", c.ambienceVolume);
				set("fx", c.effects);
				set("ui", c.menu);
				set("voice", c.voice);
			}
			g_soundChanged = true;
		}
	}

	void OnClosed()
	{
		Audio::StopAll(0.35f);
		if (g_soundChanged) {
			g_soundChanged = false;
			Config::SaveSound();
		}
		const RE::FormID id = g_open;
		g_open = 0;
		if (!id) {
			return;
		}
		auto* h = FindHeld(id);
		if (!h) {
			spdlog::warn("The wall closed, but trigger {:08X} isn't held any more", id);
			return;
		}
		if (g_learnedOpen) {
			g_learnedOpen = false;
			Learn(*h);
			g_held.erase(g_held.begin() + (h - g_held.data()));
		} else {
			spdlog::info("The wall closed unread: its word stays held while you're there");
		}
	}

	void OnSaveGame()
	{
		// the save shouldn't keep a word held: let go for the save, hold again on the next tick
		for (auto& h : g_held) {
			SetBoolProp(h.main.get(), "wordLearned", false);
			h.savedLetGo = true;
		}
	}

	void OnGameLoaded()
	{
		for (auto id : g_fixOnLoad) {
			auto*   ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
			Trigger t;
			if (!ref || !Bind(ref, t)) {
				continue;
			}
			Held h;
			static_cast<Trigger&>(h) = t;
			if (BoolProp(t.main.get(), "wordLearned") && !InState(t.main, "done")) {
				Repair(h);
				spdlog::info("Trigger {:08X} was saved with its word held: let go", id);
			}
		}
		g_fixOnLoad.clear();
		g_near.clear();
		g_scanAt = -1.0;
		g_scanCell = nullptr;
		if (g_promptOn) {
			WebUi::Prompt(false);
			g_promptOn = false;
		}
		g_promptFor = 0;
	}

	std::vector<RE::FormID> HeldTriggers()
	{
		std::vector<RE::FormID> v;
		for (const auto& h : g_held) {
			v.push_back(h.formID);
		}
		return v;
	}

	// a save made with a word held (by a game whose save didn't tell plugins first): noted at load, let go once the game
	// is loaded (OnGameLoaded)
	void FixAfterLoad(std::vector<RE::FormID> a_triggers) { g_fixOnLoad = std::move(a_triggers); }

	void Revert()
	{
		g_held.clear();
		g_near.clear();
		g_learned.clear();
		g_fixOnLoad.clear();
		g_delayed.clear();
		g_open = 0;
		g_learnedOpen = false;
	}
}
