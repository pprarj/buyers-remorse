// Engine layer: watches the vendor screen (the game's barter menu or the Grid
// Inventory one), the container events and the undo key, and moves items and
// gold. The rules live in core/.

#include "Engine.h"

#include "BarHint.h"
#include "GridInventory.h"
#include "Page.h"
#include "Settings.h"
#include "core/Core.h"

#include <chrono>
#include <mutex>
#include <thread>

namespace BR::Engine
{
	namespace
	{
		using namespace BR::Core;

		constexpr auto kSpeechSkill = RE::PlayerCharacter::PlayerSkills::Data::Skill::kSpeech;

		// RemoveItem raises the container event on the calling thread, which
		// re-enters this lock.
		std::recursive_mutex lock;

		History   history;
		Assembler assembler;
		Expected  expected;

		bool   menuOpen = false;
		bool   lastIsOpen = false;  // the newest trade may still receive its gold
		bool   noticeShown = false;
		FormID vendor = 0;
		Place  place;

		std::map<FormID, FormID> chests;  // vendor -> chest seen in its trades

		// Grid Inventory, when installed. Its vendor screen is a session of its
		// own: the barter menu is closed all along.
		const Grid::HostServices* gridHost = nullptr;
		bool                      gridAnswered = false;  // a version was logged
		GridAssembler             gridAssembler;
		bool                      gridOpen = false;
		bool                      gridClosing = false;  // closed, last events may still come
		std::uint32_t             gridSession = 0;
		Undone                    undone;  // undos of this grid session
		TypingGate                typing;
		std::uint32_t             epoch = 0;  // changes when the history is cleared

		// The player's side of the last settled moment, to tell which copies
		// moved and how much Speech experience a trade gave.
		struct Snapshot
		{
			std::map<FormID, std::vector<Stack>> special;
			Speech                               speech;
		} snapshot;

		template <class... Args>
		void Detail(fmt::format_string<Args...> a_format, Args&&... a_args)
		{
			if (Settings::DetailedLog()) {
				SKSE::log::info("{}", fmt::format(a_format, std::forward<Args>(a_args)...));
			}
		}

		void Notify(const std::string& a_text)
		{
			if (Settings::Get().notices) {
				RE::SendHUDMessage::ShowHUDMessage(a_text.c_str());
			}
		}

		// ---- reading the game ---------------------------------------------

		RE::TESObjectREFR* Ref(FormID a_id)
		{
			return a_id ? RE::TESForm::LookupByID<RE::TESObjectREFR>(a_id) : nullptr;
		}

		RE::PlayerCharacter::PlayerSkills::Data::SkillData* SpeechData()
		{
			auto player = RE::PlayerCharacter::GetSingleton();
			auto skills = player ? player->GetInfoRuntimeData().skills : nullptr;
			return skills && skills->data ? &skills->data->skills[kSpeechSkill] : nullptr;
		}

		// The level is the base actor value, without potions or clothing: the
		// level kept next to the experience does not follow every level up.
		Speech ReadSpeech()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto data = SpeechData();
			if (!player || !data) {
				return {};
			}
			const auto level = player->AsActorValueOwner()->GetBaseActorValue(RE::ActorValue::kSpeech);
			return { level, data->xp };
		}

		// The level the skill record holds. Logged only, to compare the two.
		float SkillDataLevel()
		{
			const auto data = SpeechData();
			return data ? data->level : 0.0f;
		}

		Instance ReadInstance(RE::ExtraDataList& a_list)
		{
			Instance out;
			if (const auto x = a_list.GetByType<RE::ExtraHealth>()) {
				out.health = x->health;
			}
			if (const auto x = a_list.GetByType<RE::ExtraEnchantment>()) {
				out.enchantment = x->enchantment ? x->enchantment->GetFormID() : 0;
			}
			if (const auto x = a_list.GetByType<RE::ExtraCharge>()) {
				out.charge = x->charge;
			}
			// Only a name somebody chose: the generated "(Fine)" one may be
			// written late, when a list first draws the item.
			if (const auto x = a_list.GetByType<RE::ExtraTextDisplayData>(); x && x->IsPlayerSet()) {
				out.name = std::string(x->displayName.c_str()).substr(0, x->customNameLength);
			}
			if (const auto x = a_list.GetOwner()) {
				out.owner = x->GetFormID();
			}
			if (const auto x = a_list.GetByType<RE::ExtraPoison>()) {
				out.poison = x->poison ? x->poison->GetFormID() : 0;
			}
			if (const auto x = a_list.GetByType<RE::ExtraSoul>()) {
				out.soul = static_cast<int>(x->soul.get());
			}
			return out;
		}

		// Every entry of an inventory. GetInventory() is not used: it keeps only
		// the first entry of an object, and a chest can hold two of one item.
		template <class F>
		void ForEachEntry(RE::TESObjectREFR& a_ref, F&& a_visit)
		{
			const auto changes = a_ref.GetInventoryChanges();
			if (changes && changes->entryList) {
				for (auto entry : *changes->entryList) {
					if (entry && entry->object) {
						a_visit(*entry);
					}
				}
			}
		}

		// One entry of an inventory; a_lists, when given, runs parallel to the
		// special stacks and is valid only until the inventory changes.
		Holding ReadEntry(const RE::InventoryEntryData& a_entry, std::vector<RE::ExtraDataList*>* a_lists)
		{
			Holding out;
			out.total = a_entry.countDelta;
			out.entries = 1;
			if (a_entry.extraLists) {
				for (auto list : *a_entry.extraLists) {
					if (!list) {
						continue;
					}
					auto instance = ReadInstance(*list);
					if (instance.IsPlain()) {
						continue;
					}
					out.special.push_back({ std::move(instance), list->GetCount() });
					if (a_lists) {
						a_lists->push_back(list);
					}
				}
			}
			return out;
		}

		Holding Look(FormID a_container, FormID a_base, std::vector<RE::ExtraDataList*>* a_lists = nullptr)
		{
			Holding    out;
			const auto ref = Ref(a_container);
			if (!ref) {
				return out;
			}
			bool leveled = false;
			ForEachEntry(*ref, [&](RE::InventoryEntryData& a_entry) {
				if (a_entry.object->GetFormID() == a_base) {
					leveled = leveled || a_entry.IsLeveled();
					Append(out, ReadEntry(a_entry, a_lists));
				}
			});
			// What the base object starts with is not in the entry counts.
			if (const auto container = ref->GetContainer(); container && !leveled) {
				container->ForEachContainerObject([&](RE::ContainerObject& a_object) {
					if (a_object.obj && a_object.obj->GetFormID() == a_base) {
						out.total += a_object.count;
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			}
			return out;
		}

		std::string Describe(const Instance& a_instance, std::int32_t a_count)
		{
			return fmt::format("{{health={:.3f} ench={:08X} charge={:.1f} name='{}' owner={:08X} poison={:08X} soul={} "
							   "count={}}}",
				a_instance.health, a_instance.enchantment, a_instance.charge, a_instance.name, a_instance.owner,
				a_instance.poison, a_instance.soul, a_count);
		}

		// The copy a trade looks for, next to every list the source holds now,
		// plain ones included.
		std::string DescribeSearch(const Trade& a_trade, FormID a_container)
		{
			std::string wanted;
			for (const auto& stack : a_trade.moved) {
				wanted += Describe(stack.instance, stack.count);
			}
			std::string found;
			if (const auto ref = Ref(a_container)) {
				ForEachEntry(*ref, [&](RE::InventoryEntryData& a_entry) {
					if (a_entry.object->GetFormID() != a_trade.base || !a_entry.extraLists) {
						return;
					}
					for (auto list : *a_entry.extraLists) {
						if (list) {
							found += Describe(ReadInstance(*list), list->GetCount());
						}
					}
				});
			}
			const auto holding = Look(a_container, a_trade.base);
			return fmt::format("instances item={:08X} source={:08X} entries={} total={} wanted=[{}] found=[{}]",
				a_trade.base, a_container, holding.entries, holding.total, wanted, found);
		}

		std::int32_t Gold(FormID a_container)
		{
			return Look(a_container, kGold).total;
		}

		Snapshot TakeSnapshot()
		{
			Snapshot out;
			out.speech = ReadSpeech();
			if (const auto player = RE::PlayerCharacter::GetSingleton()) {
				ForEachEntry(*player, [&](RE::InventoryEntryData& a_entry) {
					for (auto& stack : ReadEntry(a_entry, nullptr).special) {
						out.special[a_entry.object->GetFormID()].push_back(std::move(stack));
					}
				});
			}
			return out;
		}

		// ---- history --------------------------------------------------------

		void ClearHistory(const char* a_why)
		{
			Detail("history cleared reason={} trades={}", a_why, history.Total());
			history.Clear();
			assembler.Clear();
			gridAssembler.Clear();
			undone.Clear();
			++epoch;
			lastIsOpen = false;
		}

		void EnterPlace(const RE::TESObjectCELL* a_cell)
		{
			if (!a_cell) {
				return;
			}
			Place now{ a_cell->IsInteriorCell(), a_cell->GetFormID() };
			if (!now.interior) {
				const auto world = a_cell->GetRuntimeData().worldSpace;
				now.id = world ? world->GetFormID() : 0;
			}
			if (place.id && now != place) {
				ClearHistory("left_place");
			}
			place = now;
		}

		// Fills what only the inventories can tell; returns them as they are now.
		Snapshot Inspect(Trade& a_trade)
		{
			auto after = TakeSnapshot();
			a_trade.moved = a_trade.sale ? Difference(snapshot.special[a_trade.base], after.special[a_trade.base]) :
			                               Difference(after.special[a_trade.base], snapshot.special[a_trade.base]);
			a_trade.before = snapshot.speech;
			history.CloseGain(vendor, snapshot.speech);
			return after;
		}

		// Puts an inspected trade in the history.
		void Record(Trade a_trade, Snapshot after)
		{
			// In the grid the item may come from the shopkeeper: only the gold
			// tells which the chest is.
			if (const auto chest = a_trade.goldOther || a_trade.grid ? a_trade.goldOther : a_trade.other) {
				chests[vendor] = chest;
			}
			Detail("trade kind={} item={:08X} count={} gold={} other={:08X} gold_other={:08X} special={} "
				   "player_gold={} other_gold={} xp_before={:.4f} xp_now={:.4f} level={:.0f} history={} "
				   "level_base={:.0f} level_data={:.0f} screen={}",
				a_trade.sale ? "sale" : "purchase", a_trade.base, a_trade.count, a_trade.gold, a_trade.other,
				a_trade.goldOther, a_trade.moved.size(), Gold(kPlayer), Gold(chests[vendor]), a_trade.before.xp,
				after.speech.xp, after.speech.level, history.Size(vendor) + 1, after.speech.level, SkillDataLevel(),
				a_trade.grid ? "grid" : "game");
			undone.Traded(a_trade);
			history.Record(vendor, std::move(a_trade));
			snapshot = std::move(after);
			BarHint::Queue();

			if (!noticeShown) {
				noticeShown = true;
				Notify(fmt::format("Buyer's Remorse: press {} to undo a trade", ComboName(Settings::Get())));
			}
		}

		void Reject(Trade a_trade);  // below, with the undo it shares

		void SettleGrid()
		{
			auto       trade = gridAssembler.Settle();
			const auto loose = gridAssembler.TakeLoose();
			// Loose gold came before any item of this moment.
			if (auto finding = undone.CheckGold(loose, chests[vendor]); finding.backing == Backing::kUnbacked) {
				finding.reversal.before = snapshot.speech;
				Reject(std::move(finding.reversal));
			} else if (finding.backing == Backing::kDoubt) {
				SKSE::log::warn("grid gold with no item left alone: {} event(s), first from={:08X} to={:08X} count={}",
					loose.size(), loose.front().from, loose.front().to, loose.front().count);
			}
			if (!trade) {
				return;
			}
			if (trade->gold != trade->chestGold) {
				SKSE::log::warn("grid trade item={:08X}: player gold {} and chest gold {} differ", trade->base,
					trade->gold, trade->chestGold);
			}
			auto after = Inspect(*trade);
			if (undone.Armed()) {
				auto finding = undone.CheckTrade(*trade, Look(kPlayer, trade->base).total);
				if (finding.backing == Backing::kUnbacked) {
					return Reject(std::move(finding.reversal));
				}
				if (finding.backing == Backing::kDoubt) {
					SKSE::log::warn("grid trade item={:08X} moved less than it says: left alone", trade->base);
				}
			}
			Record(std::move(*trade), std::move(after));
		}

		void Settle()
		{
			if (gridOpen) {
				return SettleGrid();
			}
			if (assembler.Empty()) {
				return;
			}
			auto       previous = lastIsOpen ? history.Last(vendor) : nullptr;
			const bool unpaid = previous && previous->gold == 0;
			auto       trade = assembler.Settle(previous);
			if (!trade) {
				if (unpaid && previous->gold != 0) {
					if (previous->goldOther) {
						chests[vendor] = previous->goldOther;
					}
					Detail("trade completed item={:08X} gold={}", previous->base, previous->gold);
					snapshot = TakeSnapshot();
					BarHint::Queue();
				}
				return;
			}

			auto after = Inspect(*trade);
			Record(std::move(*trade), std::move(after));
			lastIsOpen = true;
		}

		// ---- undo -----------------------------------------------------------

		// The quantity slider and the confirmation box keep the trade pending;
		// undoing under them would change what they are about to act on. Both
		// lock the item list and show the buttons of the item card. Returns the
		// reason to ignore the key, or null.
		const char* MenuBusy()
		{
			const auto ui = RE::UI::GetSingleton();
			const auto menu = ui ? ui->GetMenu<RE::BarterMenu>() : nullptr;
			const auto movie = menu ? menu->uiMovie.get() : nullptr;
			if (!movie) {
				return "no_menu_state";
			}
			if (ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME)) {
				return "message_box";
			}

			MenuSignals signals;
			// SkyUI names first, then the names of the game's own menu, whose list
			// is reachable as a property and as a plain member.
			for (const auto path : { "_root.Menu_mc.inventoryLists.itemList.disableInput",
					 "_root.Menu_mc.inventoryLists.itemList.disableSelection",
					 "_root.Menu_mc.InventoryLists_mc.ItemsList.disableInput",
					 "_root.Menu_mc.InventoryLists_mc.ItemsList.disableSelection",
					 "_root.Menu_mc.InventoryLists_mc._ItemsList.disableInput",
					 "_root.Menu_mc.InventoryLists_mc._ItemsList.disableSelection" }) {
				RE::GFxValue value;
				if (movie->GetVariable(&value, path) && value.IsBool()) {
					signals.Lock(value.GetBool());
					Detail("menu state {}={}", path, value.GetBool());
				}
			}
			for (const std::string card : { "_root.Menu_mc.itemCardFadeHolder.ItemCard_mc",
					 "_root.Menu_mc.ItemCardFadeHolder_mc.ItemCard_mc" }) {
				RE::GFxValue value;
				if (!movie->GetVariable(&value, card.c_str()) || value.IsUndefined()) {
					continue;
				}
				for (const auto child : { ".QuantitySlider_mc._alpha", ".ButtonRect._alpha", ".ButtonRect_mc._alpha" }) {
					const auto   path = card + child;
					RE::GFxValue alpha;
					if (movie->GetVariable(&alpha, path.c_str()) && alpha.IsNumber()) {
						signals.Alpha(alpha.GetNumber());
						Detail("menu state {}={}", path, alpha.GetNumber());
					}
				}
			}
			return signals.Reason();
		}

		// The Grid's quantity and confirmation boxes are not in its interface, so
		// only the game's own windows can be told apart.
		const char* GridBusy()
		{
			const auto ui = RE::UI::GetSingleton();
			if (!ui) {
				return "no_menu_state";
			}
			if (ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME)) {
				return "message_box";
			}
			return ui->IsMenuOpen(RE::Console::MENU_NAME) ? "console" : nullptr;
		}

		bool VendorOpen()
		{
			return menuOpen || (gridOpen && !gridClosing);
		}

		void Move(FormID a_from, FormID a_to, RE::TESBoundObject* a_object, std::int32_t a_count,
			RE::ExtraDataList* a_list)
		{
			const auto from = Ref(a_from);
			const auto to = Ref(a_to);
			if (a_count <= 0 || !from || !to) {
				return;
			}
			expected.Add({ a_from, a_to, a_object->GetFormID(), a_count });
			from->RemoveItem(a_object, a_count, RE::ITEM_REMOVE_REASON::kStoreInContainer, a_list, to);
		}

		void RefreshMenu()
		{
			if (const auto player = RE::PlayerCharacter::GetSingleton()) {
				RE::SendUIMessage::SendInventoryUpdateMessage(player, nullptr);
			}
			if (const auto actor = Ref(vendor)) {
				RE::SendUIMessage::SendInventoryUpdateMessage(actor, nullptr);
			}
		}

		void Refuse(Refusal a_why, const Trade& a_trade, const Plan& a_plan)
		{
			Detail("refused reason={} item={:08X} count={} gold={} player_gold={} other_gold={} kept={}",
				ToString(a_why), a_trade.base, a_trade.count, a_trade.gold, Gold(kPlayer),
				Gold(a_plan.goldFrom == kPlayer ? a_plan.goldTo : a_plan.goldFrom), !DiscardsTrade(a_why));
			switch (a_why) {
			case Refusal::kItemGone:
				Notify("Cannot undo: the item is no longer there");
				break;
			case Refusal::kInstanceGone:
				Notify("Cannot undo: that exact item is no longer there");
				break;
			case Refusal::kNoGold:
				Notify("Cannot undo: not enough gold to give back");
				break;
			case Refusal::kNotMoved:
				Notify("Cannot undo: the item did not move");
				break;
			default:
				Notify("Cannot undo: nowhere to return the item");
				break;
			}
			if (DiscardsTrade(a_why)) {
				history.Pop(vendor);
			}
		}

		// The player's totals of the items undone in this session.
		void Reread()
		{
			for (const auto base : undone.Bases()) {
				undone.SetHeld(base, Look(kPlayer, base).total);
			}
		}

		// The inventories changed by our own hand.
		void AfterUndo()
		{
			snapshot = TakeSnapshot();
			Reread();
			// The grid draws from its own cache and the barter menu is closed
			// under it: its rebuild request replaces the inventory messages.
			if (gridOpen && gridHost) {
				gridHost->RequestRebuild();
			} else {
				RefreshMenu();
			}
			// Marks still unmatched after this frame never will be.
			SKSE::GetTaskInterface()->AddTask([] {
				const std::scoped_lock later(lock);
				expected.Expire();
				snapshot = TakeSnapshot();
				BarHint::Refresh();
			});
		}

		// Gives back the item, when one moved, then the gold, then the Speech
		// experience. Nothing moves when it is refused, except for kNotMoved.
		Refusal Revert(const Trade& a_trade, const Plan& a_plan)
		{
			const auto gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGold);
			if (!gold || (a_plan.gold > 0 && (!Ref(a_plan.goldFrom) || !Ref(a_plan.goldTo)))) {
				return Refusal::kNoDestination;
			}
			const auto payerGold = a_plan.gold > 0 ? Gold(a_plan.goldFrom) : 0;
			if (a_trade.count <= 0) {
				if (payerGold < a_plan.gold) {
					return Refusal::kNoGold;
				}
			} else {
				const auto object = RE::TESForm::LookupByID<RE::TESBoundObject>(a_trade.base);
				if (!object || !Ref(a_plan.itemFrom) || !Ref(a_plan.itemTo)) {
					return Refusal::kNoDestination;
				}
				std::vector<RE::ExtraDataList*> lists;
				const auto                      source = Look(a_plan.itemFrom, a_trade.base, &lists);
				const auto                      decision = Decide(a_trade, source, payerGold);
				if (decision.refusal == Refusal::kInstanceGone) {
					SKSE::log::info("{}", DescribeSearch(a_trade, a_plan.itemFrom));
				} else if (decision.refusal == Refusal::kNone && !a_trade.moved.empty() && Settings::DetailedLog()) {
					SKSE::log::info("{}", DescribeSearch(a_trade, a_plan.itemFrom));
				}
				if (decision.refusal != Refusal::kNone) {
					return decision.refusal;
				}
				const auto held = Look(a_plan.itemTo, a_trade.base).total;
				for (const auto& part : decision.parts) {
					Move(a_plan.itemFrom, a_plan.itemTo, object, part.count,
						part.special < 0 ? nullptr : lists[static_cast<std::size_t>(part.special)]);
				}
				// No gold moves for an item that did not arrive.
				if (const auto arrived = Look(a_plan.itemTo, a_trade.base).total - held; arrived < a_trade.count) {
					Detail("move failed item={:08X} wanted={} arrived={}", a_trade.base, a_trade.count, arrived);
					return Refusal::kNotMoved;
				}
			}
			Move(a_plan.goldFrom, a_plan.goldTo, gold, a_plan.gold, nullptr);
			const auto xp = RemoveGain(a_trade, ReadSpeech());
			if (const auto data = SpeechData(); data && xp) {
				data->xp = *xp;
			}
			return Refusal::kNone;
		}

		// A trade the grid should not have made is taken back, one task later:
		// this may be running inside a container event. It never enters the
		// history.
		void Reject(Trade a_trade)
		{
			const auto now = ReadSpeech();
			a_trade.gain = now.level == a_trade.before.level ? std::max(0.0f, now.xp - a_trade.before.xp) : 0.0f;
			a_trade.gainKnown = true;
			history.CloseGain(vendor, a_trade.before);
			SKSE::GetTaskInterface()->AddTask([trade = std::move(a_trade), when = epoch] {
				const std::scoped_lock later(lock);
				if (when != epoch) {
					return;
				}
				const auto refusal = Revert(trade, Route(trade, trade.goldOther));
				if (refusal == Refusal::kNone) {
					SKSE::log::info("grid unbacked trade reversed item={:08X} gold={} kind={}", trade.base, trade.gold,
						trade.sale ? "sale" : "purchase");
				} else {
					SKSE::log::warn("grid unbacked trade not reversed item={:08X} gold={} reason={}", trade.base,
						trade.gold, ToString(refusal));
				}
				AfterUndo();
			});
		}

		// a_input: the device that asked, for the log.
		void Undo(const char* a_input)
		{
			const std::scoped_lock guard(lock);
			if (!VendorOpen()) {
				Detail("key ignored reason=menu_closed input={}", a_input);
				return;
			}
			if (Page::Busy()) {
				Detail("key ignored reason=framework_window input={}", a_input);
				return;
			}
			if (const auto why = gridOpen ? GridBusy() : MenuBusy()) {
				Detail("key ignored reason={} input={}", why, a_input);
				return;
			}
			Settle();
			const auto newest = history.Last(vendor);
			if (!newest) {
				Detail("refused reason=no_history vendor={:08X}", vendor);
				Notify("Nothing to undo");
				return;
			}
			const Trade trade = *newest;
			lastIsOpen = false;

			const auto plan = Route(trade, chests[vendor]);
			const auto object = RE::TESForm::LookupByID<RE::TESBoundObject>(trade.base);
			// A refusal below may drop the trade, and the button with it.
			BarHint::Queue();
			if (plan.refusal != Refusal::kNone) {
				return Refuse(plan.refusal, trade, plan);
			}
			if (!object) {
				return Refuse(Refusal::kNoDestination, trade, plan);
			}

			const auto playerGold = Gold(kPlayer);
			const auto otherID = plan.goldFrom == kPlayer ? plan.goldTo : plan.goldFrom;
			const auto otherGold = Gold(otherID);
			const auto now = ReadSpeech();
			const bool levelKept = RemoveGain(trade, now).has_value();
			if (const auto refusal = Revert(trade, plan); refusal != Refusal::kNone) {
				Refuse(refusal, trade, plan);
				if (refusal == Refusal::kNotMoved) {
					AfterUndo();
				}
				return;
			}
			history.Pop(vendor);
			if (gridOpen) {
				undone.Add(trade, trade.goldOther ? trade.goldOther : chests[vendor], Look(kPlayer, trade.base).total);
			}
			Detail("undo input={} kind={} item={:08X} count={} gold={} special={} player_gold={}->{} other_gold={}->{} "
				   "xp={:.4f}->{:.4f} level_kept={} history={} level_base={:.0f} level_data={:.0f}",
				a_input, trade.sale ? "sale" : "purchase", trade.base, trade.count, trade.gold, trade.moved.size(),
				playerGold,
				Gold(kPlayer), otherGold, Gold(otherID), now.xp, ReadSpeech().xp, levelKept, history.Size(vendor),
				now.level, SkillDataLevel());

			AfterUndo();
			const auto given = GivenName(trade);
			Notify(fmt::format("Undone: {}", given.empty() ? std::string(object->GetName()) : given));
		}

		// ---- sinks ------------------------------------------------------------

		struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event,
				RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
			{
				const std::scoped_lock guard(lock);
				if (!a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const Event event{ a_event->oldContainer, a_event->newContainer, a_event->baseObj, a_event->itemCount };
				if (gridOpen) {
					Detail("grid event from={:08X} to={:08X} base={:08X} count={}", event.from, event.to, event.base,
						event.count);
				}
				if (expected.Consume(event)) {
					return RE::BSEventNotifyControl::kContinue;
				}
				bool first = false;
				if (gridOpen) {
					if (!GridAssembler::IsTradeEvent(event)) {
						undone.Shift(event);
						return RE::BSEventNotifyControl::kContinue;
					}
					if (gridAssembler.NeedsSettle(event)) {
						Settle();
					}
					const bool empty = gridAssembler.Empty();
					gridAssembler.Add(event);
					first = empty && !gridAssembler.Empty();
				} else {
					if (!menuOpen || !Assembler::IsTradeEvent(event)) {
						return RE::BSEventNotifyControl::kContinue;
					}
					if (assembler.NeedsSettle(event)) {
						Settle();
					}
					first = assembler.Empty();
					assembler.Add(event);
				}
				if (first) {
					SKSE::GetTaskInterface()->AddTask([] {
						const std::scoped_lock later(lock);
						Settle();
						Reread();
					});
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		void EndGridSession()
		{
			if (!gridOpen) {
				return;
			}
			Settle();
			history.CloseGain(vendor, ReadSpeech());
			gridOpen = false;
			gridClosing = false;
			gridAssembler.Clear();
			undone.Clear();
			expected.Expire();
			Detail("grid session end vendor={:08X} history={}", vendor, history.Size(vendor));
		}

		void OnGridMenu(bool a_opening)
		{
			if (!a_opening) {
				if (!gridOpen) {
					return;
				}
				// The grid runs its queued transfers while it closes: the session
				// ends one task later, so those still count.
				Settle();
				gridClosing = true;
				SKSE::GetTaskInterface()->AddTask([session = gridSession] {
					const std::scoped_lock later(lock);
					if (gridClosing && session == gridSession) {
						EndGridSession();
					}
				});
				return;
			}
			if (!gridHost) {
				return;
			}
			EndGridSession();
			// Both are cleared before the menu closes, so they are read here.
			const auto kind = gridHost->PartnerKind();
			const auto partner = gridHost->PartnerRef();
			Detail("grid open kind={} partner={:08X}", kind, partner);
			if (kind != Grid::kPartnerMerchant || !partner) {
				return;
			}
			++gridSession;
			gridOpen = true;
			menuOpen = false;
			lastIsOpen = false;
			vendor = partner;
			assembler.Clear();
			gridAssembler.Clear();
			undone.Clear();
			expected.Expire();
			const auto player = RE::PlayerCharacter::GetSingleton();
			EnterPlace(player ? player->GetParentCell() : nullptr);
			snapshot = TakeSnapshot();
			Detail("grid session start vendor={:08X} history={}", vendor, history.Size(vendor));
		}

		void OnMenu(bool a_opening)
		{
			// Grid Inventory closes the barter menu to show its own screen, and
			// later repeats that close: neither one touches a grid session.
			if (!a_opening && gridOpen) {
				return;
			}
			if (a_opening) {
				EndGridSession();
			}
			if (!a_opening) {
				Settle();
				history.CloseGain(vendor, ReadSpeech());
				menuOpen = false;
				lastIsOpen = false;
				expected.Expire();
				BarHint::Closed();
				return;
			}
			menuOpen = true;
			lastIsOpen = false;
			assembler.Clear();
			expected.Expire();
			vendor = 0;
			RE::NiPointer<RE::TESObjectREFR> target;
			if (RE::LookupReferenceByHandle(RE::BarterMenu::GetTargetRefHandle(), target) && target) {
				vendor = target->GetFormID();
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			EnterPlace(player ? player->GetParentCell() : nullptr);
			snapshot = TakeSnapshot();
			Detail("menu open vendor={:08X} history={}", vendor, history.Size(vendor));
			BarHint::Queue();
		}

		struct MenuSink : RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event,
				RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (a_event && a_event->menuName == RE::BarterMenu::MENU_NAME) {
					const std::scoped_lock guard(lock);
					OnMenu(a_event->opening);
				} else if (a_event && a_event->menuName == Grid::kMenuName) {
					const std::scoped_lock guard(lock);
					OnGridMenu(a_event->opening);
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		struct CellSink : RE::BSTEventSink<RE::BGSActorCellEvent>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::BGSActorCellEvent* a_event,
				RE::BSTEventSource<RE::BGSActorCellEvent>*) override
			{
				// kEnter is zero, so this is a comparison and not a bit test.
				if (a_event && a_event->flags.get() == RE::BGSActorCellEvent::CellFlag::kEnter) {
					const std::scoped_lock guard(lock);
					EnterPlace(RE::TESForm::LookupByID<RE::TESObjectCELL>(a_event->cellID));
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		std::int64_t NowMs()
		{
			using namespace std::chrono;
			return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
		}

		// The keyboard in the grid: the undo waits, so that a letter typed in its
		// search field does not undo anything. The wait is on a thread of its
		// own, and the undo runs back on the game's.
		void UndoAfterTyping()
		{
			const auto ticket = typing.Press(NowMs());
			if (!ticket) {
				Detail("key ignored reason=typing input=keyboard");
				return;
			}
			std::thread([ticket = *ticket, session = gridSession] {
				std::this_thread::sleep_for(std::chrono::milliseconds(kTypingWaitMs));
				SKSE::GetTaskInterface()->AddTask([ticket, session] {
					const std::scoped_lock later(lock);
					if (!gridOpen || gridClosing || session != gridSession) {
						Detail("key ignored reason=menu_closed input=keyboard");
					} else if (!typing.Confirm(ticket)) {
						Detail("key ignored reason=typing input=keyboard");
					} else {
						Undo("keyboard");
					}
				});
			}).detach();
		}

		struct InputSink : RE::BSTEventSink<RE::InputEvent*>
		{
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events,
				RE::BSTEventSource<RE::InputEvent*>*) override
			{
				for (auto event = a_events ? *a_events : nullptr; event; event = event->next) {
					const auto button = event->AsButtonEvent();
					if (!button || !button->IsDown()) {
						continue;
					}
					const auto device = event->GetDevice();
					const auto code = button->GetIDCode();
					const std::scoped_lock guard(lock);
					const auto  config = Settings::Get();
					const char* input = nullptr;
					if (device == RE::INPUT_DEVICE::kKeyboard && code != config.key && IsTypingKey(code)) {
						typing.Typed(NowMs());
					}
					if (device == RE::INPUT_DEVICE::kKeyboard && code == config.key) {
						const auto devices = RE::BSInputDeviceManager::GetSingleton();
						const auto keyboard = devices ? devices->GetKeyboard() : nullptr;
						const auto held = HeldModifiers(
							[&](std::uint32_t a_code) {
							return keyboard && (keyboard->GetRuntimeData().curState[a_code] & 0x80) != 0;
						});
						if (!KeyPressMatches(config, code, held)) {
							if (IsTypingKey(code)) {
								typing.Typed(NowMs());
							}
							if (VendorOpen()) {
								Detail("key ignored reason=modifiers input=keyboard held={} wanted={}", held,
									config.modifiers);
							}
							continue;
						}
						input = "keyboard";
					} else if (device == RE::INPUT_DEVICE::kGamepad && code == config.gamepad) {
						input = "gamepad";
					} else {
						continue;
					}
					const auto controls = RE::ControlMap::GetSingleton();
					if (!VendorOpen()) {
						Detail("key ignored reason=menu_closed input={}", input);
					} else if (Page::Busy()) {
						Detail("key ignored reason=framework_window input={}", input);
					} else if (controls && controls->GetRuntimeData().textEntryCount > 0) {
						Detail("key ignored reason=text_entry input={}", input);
					} else if (gridOpen && device == RE::INPUT_DEVICE::kKeyboard) {
						UndoAfterTyping();
					} else {
						SKSE::GetTaskInterface()->AddTask([input] { Undo(input); });
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// Messages from any plugin: their type numbers belong to the sender, so
		// nothing but the Grid's own four-character code is looked at.
		void OnPluginMessage(SKSE::MessagingInterface::Message* a_message)
		{
			if (!a_message || a_message->type != Grid::kMsgHostReady) {
				return;
			}
			const std::scoped_lock guard(lock);
			gridAnswered = true;
			const auto ready = static_cast<const Grid::HostReady*>(a_message->data);
			if (!ready || a_message->dataLen != sizeof(Grid::HostReady) || ready->structSize != sizeof(Grid::HostReady) ||
				ready->abiVersion != Grid::kABIVersion || !ready->services ||
				ready->services->structSize != sizeof(Grid::HostServices) ||
				ready->services->abiVersion != Grid::kABIVersion) {
				SKSE::log::warn("Grid Inventory found with an unknown interface version: its screen is not supported");
				return;
			}
			gridHost = ready->services;
			SKSE::log::info("Grid Inventory interface v{} found", Grid::kABIVersion);
		}

		void OnMessage(SKSE::MessagingInterface::Message* a_message)
		{
			static ContainerSink containerSink;
			static MenuSink      menuSink;
			static CellSink      cellSink;
			static InputSink     inputSink;
			const std::scoped_lock guard(lock);
			switch (a_message->type) {
			case SKSE::MessagingInterface::kDataLoaded:
				// Every plugin DLL is loaded by now, the optional framework too.
				Page::Register();
				RE::ScriptEventSourceHolder::GetSingleton()->AddEventSink<RE::TESContainerChangedEvent>(&containerSink);
				RE::UI::GetSingleton()->AddEventSink<RE::MenuOpenCloseEvent>(&menuSink);
				if (!gridAnswered) {
					SKSE::log::info("no Grid Inventory interface: the game's barter menu only");
				}
				break;
			case SKSE::MessagingInterface::kInputLoaded:
				RE::BSInputDeviceManager::GetSingleton()->AddEventSink(&inputSink);
				break;
			case SKSE::MessagingInterface::kPreLoadGame:
			case SKSE::MessagingInterface::kNewGame:
				menuOpen = false;
				gridOpen = false;
				gridClosing = false;
				place = {};
				chests.clear();
				expected.Expire();
				ClearHistory(a_message->type == SKSE::MessagingInterface::kNewGame ? "new_game" : "load_game");
				break;
			case SKSE::MessagingInterface::kPostLoadGame:
				break;
			default:
				break;
			}
			// The player, and with it the cell event source, exists from here.
			if (a_message->type == SKSE::MessagingInterface::kPostLoadGame ||
				a_message->type == SKSE::MessagingInterface::kNewGame) {
				if (const auto player = RE::PlayerCharacter::GetSingleton()) {
					player->AsBGSActorCellEventSource()->AddEventSink(&cellSink);
					EnterPlace(player->GetParentCell());
				}
			}
		}
	}

	bool Install()
	{
		Settings::Load();
		const auto config = Settings::Get();
		Detail("config key={:#x} modifiers={} gamepad={:#x} notices={}", config.key, config.modifiers, config.gamepad,
			config.notices);
		const auto messaging = SKSE::GetMessagingInterface();
		if (!messaging->RegisterListener(OnMessage)) {
			return false;
		}
		// A second listener, for what other plugins send.
		if (!messaging->RegisterListener(nullptr, OnPluginMessage)) {
			SKSE::log::warn("no plugin message listener: the Grid Inventory screen is not supported");
		}
		return true;
	}

	std::optional<bool> NextUndoIsSale()
	{
		const std::scoped_lock guard(lock);
		const auto             newest = menuOpen ? history.Last(vendor) : nullptr;
		return newest ? std::optional<bool>(newest->sale) : std::nullopt;
	}
}
