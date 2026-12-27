#include "BarHint.h"

#include "Engine.h"
#include "Settings.h"

#include <optional>

namespace BR::BarHint
{
	namespace
	{
		// The function of the menu, kept on the menu itself so that nothing of
		// the movie is held here.
		constexpr auto kOriginal = "_brUpdateBottomBar";

		std::optional<bool> lastSelected;  // argument of the last updateBottomBar
		bool                missingLogged = false;
		std::string         logged;  // last label written to the log

		void Missing(const char* a_what)
		{
			if (!missingLogged && Settings::DetailedLog()) {
				SKSE::log::info("hint not shown, missing={}", a_what);
			}
			missingLogged = true;
		}

		bool Member(const RE::GFxValue& a_object, const char* a_name, RE::GFxValue& a_value)
		{
			return a_object.GetMember(a_name, &a_value) && !a_value.IsUndefined();
		}

		// Appends our button to the bar the menu has just rebuilt.
		void Add(RE::GFxValue& a_menu, RE::GFxMovie& a_movie)
		{
			const auto sale = Engine::NextUndoIsSale();
			if (!sale) {
				return;
			}
			RE::GFxValue panel, add, update, platform;
			if (!Member(a_menu, "navPanel", panel) || !panel.IsObject()) {
				return Missing("navPanel");
			}
			if (!Member(panel, "addButton", add) || !Member(panel, "updateButtons", update)) {
				return Missing("button_panel");
			}
			if (!Member(a_menu, "_platform", platform) || !platform.IsNumber()) {
				return Missing("platform");
			}
			const auto plan = Core::PlanHint(Settings::Get(), platform.GetNumber() != 0.0);

			std::string label = *sale ? "Undo Sale" : "Undo Purchase";
			if (!plan.text.empty()) {
				label += " (" + plan.text + ")";
			}
			const auto key = [&](std::uint32_t a_code) {
				RE::GFxValue out;
				a_movie.CreateObject(&out);
				out.SetMember("keyCode", RE::GFxValue(static_cast<double>(a_code)));
				return out;
			};
			RE::GFxValue data, controls;
			a_movie.CreateObject(&data);
			if (plan.keys.size() == 1) {
				controls = key(plan.keys.front());
			} else {
				a_movie.CreateArray(&controls);
				for (const auto code : plan.keys) {
					controls.PushBack(key(code));
				}
			}
			data.SetMember("text", RE::GFxValue(label.c_str()));
			data.SetMember("controls", controls);

			RE::GFxValue button;
			if (!panel.Invoke("addButton", &button, &data, 1) || button.IsUndefined()) {
				return Missing("free_button");
			}
			const RE::GFxValue instant(true);
			panel.Invoke("updateButtons", nullptr, &instant, 1);
			if (Settings::DetailedLog() && label != logged) {
				logged = label;
				SKSE::log::info("hint shown text='{}' icons={}", label, plan.keys.size());
			}
		}

		struct Handler : RE::GFxFunctionHandler
		{
			void Call(Params& a_params) override
			{
				const auto menu = a_params.thisPtr;
				if (!menu || !menu->IsObject()) {
					return;
				}
				if (a_params.argCount > 0 && a_params.args[0].IsBool()) {
					lastSelected = a_params.args[0].GetBool();
				}
				menu->Invoke(kOriginal, a_params.retVal, a_params.args, a_params.argCount);
				if (a_params.movie) {
					Add(*menu, *a_params.movie);
				}
			}
		};

		// Puts our function in front of the menu's, once per movie.
		bool Hook(RE::GFxValue& a_menu, RE::GFxMovie& a_movie)
		{
			RE::GFxValue original;
			if (Member(a_menu, kOriginal, original)) {
				return true;
			}
			if (!Member(a_menu, "updateBottomBar", original)) {
				Missing("updateBottomBar");
				return false;
			}
			// Never released: a movie may call it for as long as it lives.
			static Handler* const handler = new Handler();
			RE::GFxValue          function;
			a_movie.CreateFunction(&function, handler);
			return a_menu.SetMember(kOriginal, original) && a_menu.SetMember("updateBottomBar", function);
		}
	}

	void Queue()
	{
		SKSE::GetTaskInterface()->AddTask(Refresh);
	}

	void Refresh()
	{
		const auto ui = RE::UI::GetSingleton();
		const auto menu = ui ? ui->GetMenu<RE::BarterMenu>() : nullptr;
		const auto movie = menu ? menu->uiMovie.get() : nullptr;
		if (!movie) {
			return;
		}
		RE::GFxValue root;
		if (!movie->GetVariable(&root, "_root.Menu_mc") || !root.IsObject()) {
			return Missing("menu");
		}
		if (!Hook(root, *movie)) {
			return;
		}
		// Redrawn through the menu's own function, so the button is replaced
		// and never stacked. Before the menu has called it once, there is
		// nothing to replace: redraw only to show a button, and only when the
		// list says whether something is selected, so that the menu's own
		// buttons are never guessed.
		if (!lastSelected) {
			RE::GFxValue index;
			if (!Engine::NextUndoIsSale() ||
				!movie->GetVariable(&index, "_root.Menu_mc.inventoryLists.itemList.selectedIndex") || !index.IsNumber()) {
				return;
			}
			lastSelected = index.GetNumber() >= 0.0;
		}
		const RE::GFxValue argument(*lastSelected);
		root.Invoke("updateBottomBar", nullptr, &argument, 1);
	}

	void Closed()
	{
		lastSelected.reset();
		missingLogged = false;
		logged.clear();
	}
}
