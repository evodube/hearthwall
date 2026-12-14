// Hearthwall - learn a word wall's word by hand, in Skyrim Special Edition.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "WebUi.h"

#include "GameCursor.h"
#include "Walls.h"

#include "magelight/MagelightUI_API.h"

#include <Xinput.h>  // Magelight UI's public API (MIT, src/magelight/LICENSE-MagelightUI.txt)

namespace WebUi
{
	namespace
	{
		namespace ML = MAGELIGHT_API;
		using json = nlohmann::json;

		const ML::MagelightApi4* g_api = nullptr;
		ML::ModId                g_mod = 0;
		ML::ViewId               g_wall = 0;
		ML::ViewId               g_prompt = 0;
		std::atomic<bool>        g_dead{ false };
		std::atomic<bool>        g_open{ false };
		std::atomic<bool>        g_wantOpen{ false };
		std::string              g_start;  // hwStart's payload for the wall being opened

		bool         g_promptShown = false;  // the page is showing it
		bool         g_promptView = false;   // the view is visible
		std::int64_t g_promptHideAt = 0;     // hide the view once the page's fade is done
		std::string  g_promptJson;

		// ---- the controller: Magelight types the d-pad, A and B as keys; the sticks, triggers, X and Y are read here
		// (XInput, loaded by hand) and handed to the page as hwPad({lx, ly, rt, a, x, y}), for raking with the stick
		void Call(ML::ViewId a_view, const char* a_fn, const std::string& a_arg);

		using XInputGetState_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
		XInputGetState_t  g_xinput = nullptr;
		std::atomic<bool> g_padQueued{ false };

		void PadLoop()
		{
			for (const char* dll : { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" }) {
				if (HMODULE h = ::LoadLibraryA(dll)) {
					if ((g_xinput = reinterpret_cast<XInputGetState_t>(::GetProcAddress(h, "XInputGetState")))) {
						spdlog::info("Controller: reading it with {}", dll);
						break;
					}
				}
			}
			if (!g_xinput) {
				spdlog::info("Controller: no XInput - the wall takes the mouse only");
				return;
			}
			std::string last;
			int         port = -1;
			for (;;) {
				std::this_thread::sleep_for(16ms);
				if (!g_open) {
					if (!last.empty()) {
						last.clear();
					}
					std::this_thread::sleep_for(100ms);
					continue;
				}
				XINPUT_STATE st{};
				bool         ok = port >= 0 && g_xinput(static_cast<DWORD>(port), &st) == ERROR_SUCCESS;
				for (DWORD i = 0; !ok && i < 4; ++i) {
					if (g_xinput(i, &st) == ERROR_SUCCESS) {
						port = static_cast<int>(i);
						ok = true;
					}
				}
				if (!ok) {
					port = -1;
					continue;
				}
				const auto& gp = st.Gamepad;
				auto        axis = [](SHORT a_v) { return std::clamp(a_v / 32767.0f, -1.0f, 1.0f); };
				const float lx = axis(gp.sThumbLX), ly = axis(gp.sThumbLY);
				nlohmann::json j = { { "lx", std::round(lx * 100) / 100 }, { "ly", std::round(ly * 100) / 100 },
					{ "rt", std::round(gp.bRightTrigger / 2.55f) / 100 }, { "a", (gp.wButtons & XINPUT_GAMEPAD_A) != 0 },
					{ "x", (gp.wButtons & XINPUT_GAMEPAD_X) != 0 }, { "y", (gp.wButtons & XINPUT_GAMEPAD_Y) != 0 } };
				std::string msg = j.dump();
				// sent only when it changes: the page keeps moving the hand by the last stick it heard
				if (msg == last || g_padQueued.exchange(true)) {
					continue;
				}
				last = msg;
				SKSE::GetTaskInterface()->AddTask([msg] {
					g_padQueued = false;
					if (g_open) {
						Call(g_wall, "hwPad", msg);
					}
				});
			}
		}

		std::int64_t NowMs()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		bool Host(std::uint32_t a_version) { return g_api && g_api->hostVersionNumber >= a_version; }

		void Call(ML::ViewId a_view, const char* a_fn, const std::string& a_arg)
		{
			if (g_api && a_view) {
				g_api->InteropCall(a_view, a_fn, a_arg.c_str());
			}
		}

		// the wall page's messages, as JSON: {"a": "ready" | "amb" | "trace" | "play" | "voice" | "codex" | "learned" | "close", ...}
		void OnHw(ML::ViewId, const char* a_arg, void*)
		{
			json m = json::parse(a_arg ? a_arg : "{}", nullptr, false);
			if (m.is_discarded() || !m.is_object() || !m.contains("a") || !m["a"].is_string()) {
				return;
			}
			if (m["a"] == "ready") {
				if (g_open) {
					Call(g_wall, "hwStart", g_start);
				}
				return;
			}
			if (m["a"] == "close") {
				Close();
				return;
			}
			Walls::OnPage(m);
		}

		void OnEvent(const ML::EventData* a_ev, void*)
		{
			if (!a_ev) {
				return;
			}
			if (a_ev->type == ML::Event::RenderDead) {
				spdlog::error("Magelight UI turned its overlay off: word walls teach as the game does for the rest of this session");
				g_dead = true;
				if (g_open || g_wantOpen) {
					g_open = false;
					g_wantOpen = false;
					Walls::OnClosed();
				}
				return;
			}
			if (a_ev->view && a_ev->view != g_wall) {
				if (a_ev->view == g_prompt && a_ev->type == ML::Event::ConsoleMessage && a_ev->x >= 1) {
					spdlog::warn("Prompt page{} line {}: {}", a_ev->x >= 2 ? " error" : "", a_ev->y, a_ev->detail ? a_ev->detail : "");
				}
				if (a_ev->view == g_prompt && (a_ev->type == ML::Event::ViewDomReady || a_ev->type == ML::Event::ViewReloaded) && g_promptShown) {
					Call(g_prompt, "hpShow", g_promptJson);
				}
				return;
			}
			switch (a_ev->type) {
			case ML::Event::ViewDomReady:
			case ML::Event::ViewReloaded:
				if (g_open) {
					Call(g_wall, "hwStart", g_start);
				}
				break;
			case ML::Event::ViewLoadFailed:
				spdlog::error("Wall page: couldn't load ({}) - word walls teach as the game does", a_ev->detail ? a_ev->detail : "");
				g_dead = true;
				break;
			case ML::Event::UIModeEntered:
				if (!g_open) {
					g_open = true;
					g_wantOpen = false;
					g_api->ShowView(g_wall, true);
					Call(g_wall, "hwStart", g_start);
					spdlog::info("Wall opened");
				}
				break;
			case ML::Event::UIModeExited:
			case ML::Event::UIModeRefused:
				if (a_ev->type == ML::Event::UIModeRefused) {
					spdlog::info("Wall page: Magelight didn't open it ({})", a_ev->detail ? a_ev->detail : "");
				}
				if (g_open || g_wantOpen) {
					g_open = false;
					g_wantOpen = false;
					Call(g_wall, "hwStop", "");
					g_api->ShowView(g_wall, false);
					Walls::OnClosed();
				}
				break;
			case ML::Event::ConsoleMessage:
				if (a_ev->x >= 1) {
					spdlog::warn("Wall page{} line {}: {}", a_ev->x >= 2 ? " error" : "", a_ev->y, a_ev->detail ? a_ev->detail : "");
				}
				break;
			default:
				break;
			}
		}

		void OnLog(int a_level, const char* a_msg, void*)
		{
			if (a_level >= 1) {
				spdlog::warn("Magelight: {}", a_msg ? a_msg : "");
			}
		}

		std::string PagePath(const wchar_t* a_view)
		{
			wchar_t buf[MAX_PATH]{};
			::GetModuleFileNameW(nullptr, buf, MAX_PATH);
			const auto      p = std::filesystem::path(buf).parent_path() / L"Data" / L"Magelight" / L"Hearthwall" / L"views" / a_view / L"index.html";
			std::error_code ec;
			if (!std::filesystem::exists(p, ec)) {
				return {};
			}
			const auto u = p.u8string();
			return std::string(reinterpret_cast<const char*>(u.data()), u.size());
		}

		ML::ViewId MakeView(const char* a_name, const std::string& a_page, bool a_hud)
		{
			ML::ViewDesc vd{};
			vd.size = sizeof(vd);
			vd.name = a_name;
			vd.htmlPath = a_page.c_str();
			vd.anchor = ML::Anchor::TopLeft;
			vd.fullscreen = true;
			vd.clickThrough = a_hud;
			vd.startVisible = false;
			vd.layer = a_hud ? ML::Layer::Hud : ML::Layer::Panel;
			vd.uiScale = 0.0f;
			vd.onDomReady = nullptr;
			ML::ViewId id = 0;
			if (g_api->CreateViewEx(g_mod, &vd, &id) != ML::Result::Ok || !id) {
				spdlog::warn("Magelight UI: the {} page wasn't made ({})", a_name, g_api->GetLastErrorMessage(g_mod));
				return 0;
			}
			if (Host(3111)) {
				g_api->SetViewPrepaint(id, true);
			}
			return id;
		}
	}

	void Startup()
	{
		g_api = ML::RequestApi4();
		if (!g_api) {
			spdlog::warn("Magelight UI isn't installed: word walls teach as the game does (Hearthwall needs Magelight UI)");
			return;
		}
		const std::string wall = PagePath(L"wall"), prompt = PagePath(L"prompt");
		if (wall.empty() || prompt.empty()) {
			spdlog::warn("Magelight UI {} is there, but Data\\Magelight\\Hearthwall\\views isn't complete: word walls teach as the game does", g_api->hostVersion);
			g_api = nullptr;
			return;
		}
		ML::ModDesc d{};
		d.size = sizeof(d);
		d.modId = "Hearthwall";
		d.displayName = "Hearthwall";
		d.modVersion = 0;
		d.minHostVersion = ML::PackVersion(1, 5, 0);
		d.callbackThread = ML::CallbackThread::GameThread;
		d.onEvent = &OnEvent;
		d.onLog = &OnLog;
		d.user = nullptr;
		d.sessionName = nullptr;
		if (const auto r = g_api->RegisterMod(&d, &g_mod); r != ML::Result::Ok) {
			spdlog::warn("Magelight UI {}: Hearthwall couldn't register (result {}; it needs 1.5.0 or newer): word walls teach as the game does", g_api->hostVersion,
				static_cast<int>(r));
			g_api = nullptr;
			return;
		}
		g_wall = MakeView("wall", wall, false);
		g_prompt = MakeView("prompt", prompt, true);
		if (!g_wall) {
			return;
		}
		g_api->RegisterJSListenerEx(g_wall, "hw", &OnHw, nullptr);
		// the cursor the game shows (a cursor mod's, read from its Interface\cursormenu.swf), else the drawing of the vanilla
		// one the page ships (img/cursor.png)
		if (Host(3100) && g_api->QueryCapability("cursor") == 1) {
			GameCursor::Found gc;
			const bool        own = GameCursor::Read(gc);
			ML::CursorDesc    cd{};
			cd.size = sizeof(cd);
			cd.hotspotX = own ? gc.hotX : 1.0f;
			cd.hotspotY = own ? gc.hotY : 1.0f;
			cd.height = own ? gc.height : 58.0f;
			cd.pressShrink = true;
			for (const auto state : { ML::kCursorArrow, ML::kCursorPointer }) {
				cd.state = state;
				cd.imagePath = !own ? "img/cursor.png" : state == ML::kCursorPointer ? gc.pointer.c_str() : gc.arrow.c_str();
				if (const auto r = g_api->SetViewCursor(g_wall, &cd); r != ML::Result::Ok) {
					spdlog::info("Wall page: the cursor wasn't set ({}): Magelight's arrow", g_api->GetLastErrorMessage(g_mod));
					break;
				}
			}
		}
		// a controller: the d-pad moves the page's focus, A picks, B steps away (as keys); the stick rakes (PadLoop)
		if (Host(10600) && g_api->SetViewGamepad && g_api->QueryCapability("gamepad") == 1) {
			ML::GamepadConfig pad{};
			pad.size = sizeof(pad);
			pad.enabled = true;
			pad.style = ML::kGamepadStyleKeys;  // the d-pad as arrows, A Enter, B Escape; the stick is read by PadLoop
			pad.allowCursor = false;
			if (const auto r = g_api->SetViewGamepad(g_wall, &pad); r != ML::Result::Ok) {
				spdlog::info("Wall page: no gamepad ({})", g_api->GetLastErrorMessage(g_mod));
			}
		}
		std::thread(PadLoop).detach();
		spdlog::info("Magelight UI {}: word walls open as Hearthwall's page", g_api->hostVersion);
	}

	bool Available() { return g_api && g_wall && !g_dead; }
	bool IsOpen() { return g_open || g_wantOpen; }

	bool Open(std::string a_start)
	{
		if (!Available() || IsOpen()) {
			return false;
		}
		Prompt(false);
		g_start = std::move(a_start);
		std::uint32_t flags = ML::kUIModeFlagPause;
		if (Host(10100)) {
			flags |= ML::kUIModeFlagReclaim;
		}
		g_wantOpen = true;
		if (const auto r = g_api->RequestUIMode(g_wall, flags); r != ML::Result::Ok) {
			g_wantOpen = false;
			spdlog::info("Wall page: UI mode refused ({}: {})", static_cast<int>(r), g_api->GetLastErrorMessage(g_mod));
			return false;
		}
		return true;
	}

	void Close()
	{
		if (!g_api || !g_mod || !IsOpen()) {
			return;
		}
		if (!g_open && Host(10100) && g_api->CancelUIModeRequest(g_mod) == ML::Result::Ok) {
			g_wantOpen = false;
			Walls::OnClosed();
			return;
		}
		g_api->ReleaseUIMode(g_mod);
	}

	void Prompt(bool a_show, const std::string& a_json)
	{
		if (!g_api || !g_prompt || g_dead) {
			return;
		}
		if (a_show) {
			if (g_promptShown && a_json == g_promptJson) {
				return;
			}
			g_promptJson = a_json;
			g_promptHideAt = 0;
			if (!g_promptView) {
				g_api->ShowView(g_prompt, true);
				g_promptView = true;
			}
			g_promptShown = true;
			Call(g_prompt, "hpShow", g_promptJson);
		} else if (g_promptShown) {
			g_promptShown = false;
			Call(g_prompt, "hpHide", "");
			g_promptHideAt = NowMs() + 350;
		}
	}

	void Tick()
	{
		if (g_api && g_prompt && g_promptView && !g_promptShown && g_promptHideAt && NowMs() >= g_promptHideAt) {
			g_api->ShowView(g_prompt, false);
			g_promptView = false;
			g_promptHideAt = 0;
		}
	}
}
