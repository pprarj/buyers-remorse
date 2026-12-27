// The framework is used through its exported functions only, resolved at run
// time: nothing of its header is copied and the DLL does not depend on it.

#include "Page.h"

#include "BarHint.h"
#include "Settings.h"

#include <REX/W32/KERNEL32.h>

#include <atomic>
#include <chrono>

namespace BR::Page
{
	namespace
	{
		using namespace BR::Core;

		struct Size
		{
			float x = 0.0f;
			float y = 0.0f;
		};

		using RenderFunction = void (*)();
		using InputCallback = bool (*)(RE::InputEvent*);

		struct Api
		{
			void (*addSectionItem)(const char*, RenderFunction);
			std::int64_t (*registerInput)(InputCallback);
			bool (*windowOpen)();
			void (*text)(const char*, const char*);
			bool (*button)(const char*, Size);
			bool (*checkbox)(const char*, bool*);
			bool (*beginCombo)(const char*, const char*, int);
			void (*endCombo)();
			bool (*selectable)(const char*, bool, int, Size);
			void (*sameLine)(float, float);
			void (*separator)();
		} api{};

		std::atomic<bool> registered = false;
		std::atomic<bool> capturing = false;
		std::atomic<bool> saveFailed = false;

		// A captured key waits for the page to be drawn again, which only
		// happens while the window stays open: a key that closed the window,
		// as the framework's own toggle does, never becomes the undo key.
		constexpr std::int64_t     kPendingMs = 250;
		std::atomic<std::uint32_t> pendingKey = 0;
		std::atomic<std::int64_t>  pendingAt = 0;

		std::int64_t NowMs()
		{
			using namespace std::chrono;
			return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
		}

		void Apply(const std::function<void(Config&)>& a_change)
		{
			saveFailed = !Settings::Change(a_change);
			const auto now = Settings::Get();
			SKSE::log::info("setting changed key={:#x} modifiers={} gamepad={:#x} notices={}", now.key, now.modifiers,
				now.gamepad, now.notices);
			BarHint::Queue();
		}

		void Text(const std::string& a_text)
		{
			api.text(a_text.c_str(), nullptr);
		}

		void ModifierBox(const char* a_label, std::uint32_t a_bit, std::uint32_t a_mask)
		{
			bool on = (a_mask & a_bit) != 0;
			if (api.checkbox(a_label, &on)) {
				Apply([&](Config& a_config) {
					a_config.modifiers = on ? (a_config.modifiers | a_bit) : (a_config.modifiers & ~a_bit);
				});
			}
		}

		void Render()
		{
			if (const auto code = pendingKey.exchange(0); code != 0 && NowMs() - pendingAt <= kPendingMs) {
				Apply([&](Config& a_config) { a_config.key = code; });
			}
			const auto now = Settings::Get();
			Text("Changes apply at once and are saved to BuyersRemorse.ini.");
			api.separator();

			Text("Undo key: " + ComboName(now));
			api.sameLine(0.0f, -1.0f);
			if (capturing) {
				if (api.button("Cancel##brkey", {})) {
					capturing = false;
				}
				Text("Press the new key. Esc cancels.");
			} else if (api.button("Change key##brkey", {})) {
				capturing = true;
			}
			ModifierBox("Ctrl##brmod", kCtrl, now.modifiers);
			api.sameLine(0.0f, -1.0f);
			ModifierBox("Shift##brmod", kShift, now.modifiers);
			api.sameLine(0.0f, -1.0f);
			ModifierBox("Alt##brmod", kAlt, now.modifiers);
			api.separator();

			const auto current = GamepadName(now.gamepad);
			if (api.beginCombo("Gamepad button", current.c_str(), 0)) {
				for (const auto& button : kGamepadButtons) {
					if (api.selectable(std::string(button.name).c_str(), button.mask == now.gamepad, 0, {})) {
						Apply([&](Config& a_config) { a_config.gamepad = button.mask; });
					}
				}
				api.endCombo();
			}

			bool notices = now.notices;
			if (api.checkbox("Show on-screen notices", &notices)) {
				Apply([&](Config& a_config) { a_config.notices = notices; });
			}
			api.separator();

			if (api.button("Restore defaults##br", {})) {
				capturing = false;
				Apply([](Config& a_config) {
					const Config defaults;
					a_config.key = defaults.key;
					a_config.modifiers = defaults.modifiers;
					a_config.gamepad = defaults.gamepad;
					a_config.notices = defaults.notices;
				});
			}
			if (saveFailed) {
				Text("Could not write BuyersRemorse.ini: the change holds until the game closes.");
			}
		}

		// Takes the next key while capturing; true keeps it from the framework
		// and the game.
		bool OnInput(RE::InputEvent* a_event)
		{
			if (!capturing || !a_event) {
				return false;
			}
			// The window can be closed in the middle of a capture: the capture
			// ends there and the key goes to the game.
			if (!api.windowOpen()) {
				capturing = false;
				return false;
			}
			if (a_event->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
				return false;
			}
			const auto button = a_event->AsButtonEvent();
			if (!button || !button->IsDown()) {
				return false;
			}
			const auto code = button->GetIDCode();
			if (code == kEscape) {
				capturing = false;
				return true;
			}
			if (IsModifierKey(code) || code > 0xFF) {
				return true;  // still waiting for the main key
			}
			capturing = false;
			pendingAt = NowMs();
			pendingKey = code;
			return true;
		}

		template <class F>
		bool Resolve(REX::W32::HMODULE a_module, F& a_function, const char* a_name)
		{
			a_function = reinterpret_cast<F>(REX::W32::GetProcAddress(a_module, a_name));
			return a_function != nullptr;
		}
	}

	void Register()
	{
		const auto module = REX::W32::GetModuleHandleW(L"SKSEMenuFramework");
		if (!module) {
			SKSE::log::info("SKSE Menu Framework not loaded, the settings stay in BuyersRemorse.ini");
			return;
		}
		// The misspelled export name is the framework's own.
		if (!(Resolve(module, api.addSectionItem, "AddSectionItem") &&
				Resolve(module, api.registerInput, "RegisterInpoutEvent") &&
				Resolve(module, api.windowOpen, "IsAnyBlockingWindowOpened") &&
				Resolve(module, api.text, "igTextUnformatted") && Resolve(module, api.button, "igButton") &&
				Resolve(module, api.checkbox, "igCheckbox") && Resolve(module, api.beginCombo, "igBeginCombo") &&
				Resolve(module, api.endCombo, "igEndCombo") &&
				Resolve(module, api.selectable, "igSelectable_Bool") &&
				Resolve(module, api.sameLine, "igSameLine") && Resolve(module, api.separator, "igSeparator"))) {
			SKSE::log::info("SKSE Menu Framework lacks a function this page needs, the settings stay in BuyersRemorse.ini");
			return;
		}
		api.addSectionItem("Buyer's Remorse/Settings", &Render);
		api.registerInput(&OnInput);
		registered = true;
		SKSE::log::info("settings page added to SKSE Menu Framework");
	}

	bool Busy()
	{
		if (!registered) {
			return false;
		}
		const bool open = api.windowOpen();
		// A window closed in the middle of a capture ends it.
		if (!open) {
			capturing = false;
		}
		return open;
	}
}
