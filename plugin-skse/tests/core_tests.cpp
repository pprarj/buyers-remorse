// Host test of the pure layer. Uses its own check macro: assert() vanishes in
// Release builds.

#include "core/Core.h"

#include <cstdio>
#include <optional>
#include <vector>

using namespace BR::Core;

namespace
{
	int total = 0;
	int failed = 0;

	void Count(bool a_ok, const char* a_what, int a_line)
	{
		++total;
		if (!a_ok) {
			++failed;
			std::printf("FAIL line %d: %s\n", a_line, a_what);
		}
	}
#define CHECK(x) Count(static_cast<bool>(x), #x, __LINE__)

	constexpr FormID kChest = 0x9CAF9;
	constexpr FormID kSword = 0x12EB7;

	Instance Tempered()
	{
		Instance i;
		i.health = 1.5f;
		return i;
	}

	Trade Sale(std::int32_t a_count = 1, std::int32_t a_gold = 3)
	{
		Trade t;
		t.sale = true;
		t.base = kSword;
		t.count = a_count;
		t.other = kChest;
		t.gold = a_gold;
		t.goldOther = a_gold ? kChest : 0;
		return t;
	}

	void Recording()
	{
		Assembler a;
		a.Add({ kPlayer, kChest, kSword, 1 });
		a.Add({ kChest, kPlayer, kGold, 3 });
		auto t = a.Settle();
		CHECK(t && t->sale && t->other == kChest && t->gold == 3 && t->goldOther == kChest && t->count == 1);
		CHECK(a.Empty());

		// Gold first, then the item.
		a.Add({ kPlayer, kChest, kGold, 7 });
		a.Add({ kChest, kPlayer, kSword, 1 });
		t = a.Settle();
		CHECK(t && !t->sale && t->other == kChest && t->gold == 7 && t->goldOther == kChest);

		// A stack sold for nothing raises no gold event.
		a.Add({ kPlayer, kChest, kSword, 20 });
		t = a.Settle();
		CHECK(t && t->gold == 0 && t->count == 20);
		CHECK(!CompleteWithGold(*t, { kPlayer, kChest, kGold, 5 }));  // wrong direction
		CHECK(CompleteWithGold(*t, { kChest, kPlayer, kGold, 5 }) && t->gold == 5);
		CHECK(!CompleteWithGold(*t, { kChest, kPlayer, kGold, 5 }));  // already complete

		// Late gold completes the unpaid trade before it, once.
		a.Add({ kPlayer, kChest, kSword, 20 });
		t = a.Settle();
		a.Add({ kChest, kPlayer, kGold, 11 });
		CHECK(t && !a.Settle(&*t) && t->gold == 11 && t->goldOther == kChest && a.Empty());

		// Gold alone is not a trade and does not linger.
		a.Add({ kChest, kPlayer, kGold, 9 });
		CHECK(!a.Settle() && a.Empty());

		a.Add({ kPlayer, kChest, kSword, 1 });
		CHECK(a.NeedsSettle({ kPlayer, kChest, kSword, 1 }));
		CHECK(!a.NeedsSettle({ kChest, kPlayer, kGold, 1 }));

		CHECK(Assembler::IsTradeEvent({ 0, kPlayer, kSword, 1 }));
		CHECK(!Assembler::IsTradeEvent({ kPlayer, 0, kSword, 1 }));
		CHECK(!Assembler::IsTradeEvent({ kChest, 0x99, kSword, 1 }));
	}

	void Undoing()
	{
		History h;
		h.Record(1, Sale(1, 3));
		h.Record(1, Sale(1, 4));
		CHECK(h.Size(1) == 2 && h.Last(1)->gold == 4);
		h.Pop(1);
		CHECK(h.Last(1)->gold == 3);
		h.Pop(1);
		CHECK(!h.Last(1));
		h.Pop(1);
		CHECK(h.Total() == 0);

		auto t = Sale(2, 6);
		auto d = Decide(t, { 2, {} }, 6);
		CHECK(d.refusal == Refusal::kNone && d.parts.size() == 1 && d.parts[0].special == -1 && d.parts[0].count == 2);
		CHECK(Decide(t, { 1, {} }, 6).refusal == Refusal::kItemGone);
		d = Decide(t, { 2, {} }, 5);
		CHECK(d.refusal == Refusal::kNoGold && d.parts.empty());
		CHECK(!DiscardsTrade(Refusal::kNoGold));
		CHECK(DiscardsTrade(Refusal::kItemGone) && DiscardsTrade(Refusal::kInstanceGone));
		CHECK(!DiscardsTrade(Refusal::kNone));

		// The total decides, whatever single lists claim.
		Instance other = Tempered();
		other.health = 1.2f;
		CHECK(Decide(Sale(1, 0), { 20, { { other, -32 } } }, 0).refusal == Refusal::kNone);
	}

	void Instances()
	{
		auto t = Sale();
		t.moved = { { Tempered(), 1 } };
		auto d = Decide(t, { 2, { { Tempered(), 1 } } }, 3);
		CHECK(d.refusal == Refusal::kNone && d.parts.size() == 1 && d.parts[0].special == 0);
		// Only a common copy left: never hand it back in place of the tempered one.
		CHECK(Decide(t, { 1, {} }, 3).refusal == Refusal::kInstanceGone);

		Instance named = Tempered();
		named.name = "Mine";
		CHECK(!named.Matches(Tempered()) && !named.IsPlain() && Instance{}.IsPlain());
		Instance owned;
		owned.owner = 0x13BA1;
		CHECK(!owned.IsPlain());

		// A plain sale must not take the tempered copy that stayed behind.
		CHECK(Decide(Sale(), { 1, { { Tempered(), 1 } } }, 3).refusal == Refusal::kInstanceGone);

		const auto diff = Difference({ { Tempered(), 2 }, { named, 1 } }, { { Tempered(), 1 } });
		CHECK(diff.size() == 2 && diff[0].count == 1 && diff[1].instance.name == "Mine");
	}

	// The vendor chest that already holds a copy of the item being given back.
	void ChestWithSameItem()
	{
		Instance other = Tempered();
		other.health = 1.2f;
		auto t = Sale();
		t.moved = { { Tempered(), 1 } };

		// A list that matches is used whatever count it reports.
		for (const std::int32_t reported : { 0, -32 }) {
			const auto d = Decide(t, { 2, { { Tempered(), reported } } }, 3);
			CHECK(d.refusal == Refusal::kNone && d.parts.size() == 1 && d.parts[0].special == 0 && d.parts[0].count == 1);
			CHECK(Difference({ { Tempered(), reported } }, {}).size() == 1);
			CHECK(Difference({ { Tempered(), reported } }, { { Tempered(), reported } }).empty());
		}

		// Between two matching lists, the one with a real count goes first.
		auto d = Decide(t, { 2, { { Tempered(), 0 }, { Tempered(), 1 } } }, 3);
		CHECK(d.refusal == Refusal::kNone && d.parts.size() == 1 && d.parts[0].special == 1);

		// Two different special copies: only the sold one.
		d = Decide(t, { 2, { { other, 1 }, { Tempered(), 1 } } }, 3);
		CHECK(d.refusal == Refusal::kNone && d.parts.size() == 1 && d.parts[0].special == 1);

		// The special copy really left: a common or another special one stays.
		CHECK(Decide(t, { 1, {} }, 3).refusal == Refusal::kInstanceGone);
		CHECK(Decide(t, { 2, { { other, 1 } } }, 3).refusal == Refusal::kInstanceGone);
		CHECK(Decide(t, { 2, { { other, -32 } } }, 3).refusal == Refusal::kInstanceGone);

		// Two entries of one item add up, common copy first.
		Holding chest;
		Append(chest, { 1, {}, 1 });
		Append(chest, { 1, { { Tempered(), 1 } }, 1 });
		CHECK(chest.total == 2 && chest.entries == 2 && chest.special.size() == 1);
		d = Decide(t, chest, 3);
		CHECK(d.refusal == Refusal::kNone && d.parts.size() == 1 && d.parts[0].special == 0);

		CHECK(!DiscardsTrade(Refusal::kNotMoved));
	}

	void Routes()
	{
		auto p = Route(Sale(), 0);
		CHECK(p.itemFrom == kChest && p.itemTo == kPlayer && p.goldFrom == kPlayer && p.goldTo == kChest);

		Trade loose;
		loose.base = kSword;
		loose.count = 1;
		loose.gold = 15;
		loose.goldOther = kChest;
		p = Route(loose, 0);
		CHECK(p.itemFrom == kPlayer && p.itemTo == kChest && p.goldFrom == kChest && p.goldTo == kPlayer);
		loose.gold = 0;
		loose.goldOther = 0;
		CHECK(Route(loose, 0).refusal == Refusal::kNoDestination);
		CHECK(Route(loose, kChest).itemTo == kChest);
	}

	void Experience()
	{
		auto t = Sale();
		t.before = { 15.0f, 10.0f };
		CHECK(RemoveGain(t, { 15.0f, 19.0f }) == 10.0f);
		CHECK(!RemoveGain(t, { 16.0f, 2.0f }));

		History h;
		h.Record(1, t);
		h.CloseGain(1, { 15.0f, 19.0f });
		h.CloseGain(1, { 15.0f, 100.0f });  // only the first call counts
		CHECK(h.Last(1)->gain == 9.0f);
		CHECK(RemoveGain(*h.Last(1), { 15.0f, 30.0f }) == 21.0f);
		CHECK(RemoveGain(*h.Last(1), { 15.0f, 4.0f }) == 0.0f);

		// Two trades, the second one raises the level: undoing either of them
		// leaves the experience of the new level alone.
		History up;
		auto    first = Sale();
		first.before = { 20.0f, 100.0f };
		up.Record(1, first);
		up.CloseGain(1, { 20.0f, 105.0f });
		auto second = Sale();
		second.before = { 20.0f, 105.0f };
		up.Record(1, second);
		const Speech raised{ 22.0f, 7.0f };
		up.CloseGain(1, raised);
		CHECK(!RemoveGain(*up.Last(1), raised));
		up.Pop(1);
		CHECK(up.Last(1)->gain == 5.0f);
		CHECK(!RemoveGain(*up.Last(1), raised));
	}

	void Places()
	{
		History h;
		h.Record(1, Sale());
		h.Record(2, Sale());
		CHECK(h.Total() == 2);
		h.Clear();
		CHECK(h.Total() == 0);
		CHECK((Place{ false, 0x3C } == Place{ false, 0x3C }));
		CHECK(!(Place{ true, 0x3C } == Place{ false, 0x3C }));
	}

	void Marks()
	{
		Expected e;
		e.Add({ kChest, kPlayer, kSword, 1 });
		CHECK(!e.Consume({ kChest, kPlayer, kSword, 2 }));
		CHECK(e.Consume({ kChest, kPlayer, kSword, 1 }));
		CHECK(!e.Consume({ kChest, kPlayer, kSword, 1 }));
		// A leftover mark expires instead of swallowing the next real trade.
		e.Add({ kChest, kPlayer, kSword, 1 });
		e.Expire();
		CHECK(!e.Consume({ kChest, kPlayer, kSword, 1 }) && e.Size() == 0);
	}

	void Ini()
	{
		std::vector<std::string> warnings;
		auto                     c = ParseIni("", warnings);
		CHECK(c.key == 0x2C && c.gamepad == 0x10 && c.notices && !c.detailedLog && warnings.empty());
		c = ParseIni("; note\r\n[General]\r\nKey = 0x2D ; X\r\nGamepadButton=32\r\nShowNotices=0\r\nDetailedLog=1\r\n",
			warnings);
		CHECK(c.key == 0x2D && c.gamepad == 0x20 && !c.notices && c.detailedLog && warnings.empty());
		c = ParseIni("Key=banana\nGamepadButton=3\nShowNotices=7\nDetailedLog=\n", warnings);
		CHECK(c.key == 0x2C && c.gamepad == 0x10 && c.notices && !c.detailedLog && warnings.size() == 4);
		CHECK(KeyName(0x2C) == "Z" && KeyName(0x10) == "Q" && KeyName(0x3B) == "F1" && KeyName(0xC8) == "key 200");
	}

	void Signals()
	{
		MenuSignals nothing;
		CHECK(nothing.Reason() && std::string_view(nothing.Reason()) == "no_menu_state");

		MenuSignals idle;
		idle.Lock(false);
		idle.Alpha(0.0);
		CHECK(!idle.Reason());

		MenuSignals locked;
		locked.Lock(true);
		locked.Alpha(0.0);
		CHECK(locked.Reason() && std::string_view(locked.Reason()) == "box_open");

		MenuSignals shown;
		shown.Alpha(100.0);
		shown.Lock(false);
		CHECK(shown.Reason() && std::string_view(shown.Reason()) == "box_open");
	}

	void Combinations()
	{
		const Config plain;
		CHECK(plain.key == 0x2C && plain.modifiers == 0);
		CHECK(KeyPressMatches(plain, 0x2C, 0));
		CHECK(!KeyPressMatches(plain, 0x2C, kCtrl));
		CHECK(ComboName(plain) == "Z");

		Config config;
		config.modifiers = kCtrl;
		CHECK(KeyPressMatches(config, 0x2C, kCtrl));
		CHECK(!KeyPressMatches(config, 0x2C, 0));
		CHECK(!KeyPressMatches(config, 0x2C, kCtrl | kShift));
		CHECK(!KeyPressMatches(config, 0x2D, kCtrl));

		// Left and right count the same; only what is held now counts.
		bool       keys[0x100]{};
		const auto held = [&] { return HeldModifiers([&](std::uint32_t c) { return keys[c]; }); };
		keys[0x1D] = true;
		CHECK(held() == kCtrl);
		keys[0x1D] = false;
		keys[0x9D] = true;
		CHECK(held() == kCtrl);
		keys[0x9D] = false;
		CHECK(held() == 0);
		keys[0x36] = keys[0xB8] = true;
		CHECK(held() == (kShift | kAlt));
		CHECK(IsModifierKey(0x1D) && IsModifierKey(0x2A) && IsModifierKey(0x38) && !IsModifierKey(0x2C));

		Config other;
		other.modifiers = kCtrl;
		CHECK(ComboName(other) == "Ctrl + Z");
		other.modifiers = kCtrl | kShift | kAlt;
		CHECK(ComboName(other) == "Ctrl + Shift + Alt + Z");
		other.modifiers = 0;
		CHECK(ComboName(other) == "Z");
	}

	void IniModifiers()
	{
		std::vector<std::string> warnings;
		CHECK(ParseIni("Key=0x2C\n", warnings).modifiers == 0 && warnings.empty());
		CHECK(ParseIni("Modifiers=ctrl\n", warnings).modifiers == kCtrl);
		CHECK(ParseIni("Modifiers=none\n", warnings).modifiers == 0);
		CHECK(ParseIni("Modifiers = Shift + alt ; x\n", warnings).modifiers == (kShift | kAlt));
		CHECK(warnings.empty());
		CHECK(ParseIni("Modifiers=ctrl+banana\n", warnings).modifiers == 0 && warnings.size() == 1);
		CHECK(ParseIni("Modifiers=\n", warnings).modifiers == 0 && warnings.size() == 2);
		CHECK(ParseIni("Modifiers=ctrl+\n", warnings).modifiers == 0 && warnings.size() == 3);
		// The main key cannot be a modifier.
		CHECK(ParseIni("Key=0x1D\n", warnings).key == 0x2C && warnings.size() == 4);
	}

	void IniRewrite()
	{
		Config config;
		config.key = 0x2D;
		config.modifiers = kCtrl | kShift;
		config.gamepad = 0x100;
		config.notices = false;
		const auto out = RewriteIni("; head\r\n[General]\r\n; Key=old comment\r\nKey = 0x2C ; mine\r\nUnknown=7\r\n"
									"GamepadButton=0x10\r\nShowNotices=1\r\nDetailedLog=1\r\n",
			config);
		CHECK(out == "; head\r\n[General]\r\nModifiers=ctrl+shift\r\n; Key=old comment\r\nKey = 0x2D ; mine\r\n"
					 "Unknown=7\r\nGamepadButton=0x100\r\nShowNotices=0\r\nDetailedLog=1\r\n");
		std::vector<std::string> warnings;
		const auto               back = ParseIni(out, warnings);
		CHECK(warnings.empty() && back.key == 0x2D && back.modifiers == (kCtrl | kShift) && back.gamepad == 0x100 &&
			  !back.notices && back.detailedLog);
		CHECK(RewriteIni(out, config) == out);

		// No section and no newline at the end.
		CHECK(RewriteIni("Key=1", Config{}) == "Key=0x2C\nModifiers=none\nGamepadButton=0x10\nShowNotices=1\n");
		// An empty value is filled and the comment stays.
		CHECK(RewriteIni("Modifiers=;c\n", Config{}).starts_with("Modifiers=none;c\n"));
	}

	void HintPlan()
	{
		Config config;
		auto   hint = PlanHint(config, false);
		CHECK((hint.keys == std::vector<std::uint32_t>{ 0x2C }) && hint.text.empty());
		config.modifiers = kCtrl;
		hint = PlanHint(config, false);
		CHECK((hint.keys == std::vector<std::uint32_t>{ 0x1D, 0x2C }) && hint.text.empty());
		config.modifiers = kCtrl | kShift;
		hint = PlanHint(config, false);
		CHECK((hint.keys == std::vector<std::uint32_t>{ 0x2C }) && hint.text == "Ctrl + Shift + Z");
		hint = PlanHint(config, true);
		CHECK((hint.keys == std::vector<std::uint32_t>{ 270 }) && hint.text.empty());
		CHECK(GamepadKeyCode(0x20) == 271 && GamepadKeyCode(0x100) == 274 && GamepadKeyCode(0x9) == 280 &&
			  GamepadKeyCode(0xA) == 281 && GamepadKeyCode(3) == 0);
		CHECK(GamepadName(0x10) == "Start" && GamepadName(0x1000) == "0x1000");

		Trade trade = Sale();
		CHECK(GivenName(trade).empty());
		Instance named;
		named.name = "My Precious";
		trade.moved = { { Tempered(), 1 }, { named, 1 } };
		CHECK(GivenName(trade) == "My Precious");
	}
}

namespace
{
	constexpr FormID kShopkeeper = 0x1A6A4;
	constexpr FormID kCoin = 0xFE000800;  // a coin item drawn for the gold

	std::optional<Trade> Feed(GridAssembler& a_grid, const std::vector<Event>& a_events,
		std::vector<Trade>& a_done)
	{
		for (const auto& event : a_events) {
			if (!GridAssembler::IsTradeEvent(event)) {
				continue;
			}
			if (a_grid.NeedsSettle(event)) {
				a_done.push_back(*a_grid.Settle());
			}
			a_grid.Add(event);
		}
		auto last = a_grid.Settle();
		if (last) {
			a_done.push_back(*last);
		}
		return last;
	}

	void GridTrades()
	{
		GridAssembler      g;
		std::vector<Trade> done;

		// Purchase from the chest.
		auto t = Feed(g, { { kChest, kPlayer, kSword, 1 }, { kPlayer, 0, kGold, 10 }, { 0, kChest, kGold, 10 } }, done);
		CHECK(t && t->grid && !t->sale && t->other == kChest && t->gold == 10 && t->goldOther == kChest);
		CHECK(t && t->chestGold == 10);
		CHECK(g.Empty());

		// Purchase of something the shopkeeper holds: the gold is the chest's.
		t = Feed(g, { { kShopkeeper, kPlayer, kSword, 1 }, { kPlayer, 0, kGold, 8 }, { 0, kChest, kGold, 8 } }, done);
		CHECK(t && t->other == kShopkeeper && t->goldOther == kChest && t->gold == 8);
		auto plan = Route(*t, 0);
		CHECK(plan.itemTo == kShopkeeper && plan.goldFrom == kChest && plan.goldTo == kPlayer);

		// Sale.
		t = Feed(g, { { kPlayer, kChest, kSword, 2 }, { 0, kPlayer, kGold, 6 }, { kChest, 0, kGold, 6 } }, done);
		CHECK(t && t->sale && t->other == kChest && t->count == 2 && t->gold == 6 && t->goldOther == kChest);
		plan = Route(*t, 0);
		CHECK(plan.itemFrom == kChest && plan.goldFrom == kPlayer && plan.goldTo == kChest);

		// Several trades in one step.
		done.clear();
		Feed(g,
			{ { kChest, kPlayer, kSword, 1 }, { kPlayer, 0, kGold, 10 }, { 0, kChest, kGold, 10 },
				{ kPlayer, kChest, kSword, 1 }, { 0, kPlayer, kGold, 4 }, { kChest, 0, kGold, 4 } },
			done);
		CHECK(done.size() == 2);
		CHECK(done.size() == 2 && !done[0].sale && done[0].gold == 10 && done[1].sale && done[1].gold == 4);

		// Coin items in the middle: from nothing is never a purchase.
		CHECK(!GridAssembler::IsTradeEvent({ 0, kPlayer, kCoin, 5 }));
		CHECK(!GridAssembler::IsTradeEvent({ kPlayer, 0, kCoin, 5 }));
		done.clear();
		Feed(g,
			{ { kChest, kPlayer, kSword, 1 }, { kPlayer, 0, kGold, 10 }, { 0, kPlayer, kCoin, 2 },
				{ 0, kChest, kGold, 10 }, { kPlayer, 0, kCoin, 1 } },
			done);
		CHECK(done.size() == 1 && done[0].base == kSword && done[0].gold == 10 && done[0].goldOther == kChest);

		// Price 0: no gold events, and the item goes back with no chest known.
		t = Feed(g, { { kShopkeeper, kPlayer, kSword, 1 } }, done);
		CHECK(t && t->gold == 0 && t->goldOther == 0);
		plan = Route(*t, 0);
		CHECK(plan.refusal == Refusal::kNone && plan.gold == 0 && plan.itemTo == kShopkeeper);

		// Gold with no item waiting is dropped and does not reach the next trade.
		done.clear();
		t = Feed(g, { { kPlayer, 0, kGold, 99 }, { kChest, kPlayer, kSword, 1 } }, done);
		CHECK(t && t->gold == 0);

		// An item leaving for no container, a potion used, is not a trade.
		CHECK(!GridAssembler::IsTradeEvent({ kPlayer, 0, kSword, 1 }));
		CHECK(!GridAssembler::IsTradeEvent({ 0, kPlayer, kSword, 1 }));
		CHECK(!GridAssembler::IsTradeEvent({ kPlayer, kChest, kGold, 1 }));
	}

	void GridLegs()
	{
		GridAssembler      g;
		std::vector<Trade> done;

		// The legs differ: what the player paid is kept.
		auto t = Feed(g, { { kChest, kPlayer, kSword, 1 }, { kPlayer, 0, kGold, 10 }, { 0, kChest, kGold, 7 } }, done);
		CHECK(t && t->gold == 10 && t->chestGold == 7 && t->goldOther == kChest);

		// The player's leg is missing: nothing was paid.
		t = Feed(g, { { kChest, kPlayer, kSword, 1 }, { 0, kChest, kGold, 7 } }, done);
		CHECK(t && t->gold == 0 && t->chestGold == 7);

		// The chest's leg is missing: without a known chest the undo is refused,
		// even when the item's side is known.
		t = Feed(g, { { kShopkeeper, kPlayer, kSword, 1 }, { kPlayer, 0, kGold, 10 } }, done);
		CHECK(t && t->gold == 10 && t->goldOther == 0);
		CHECK(Route(*t, 0).refusal == Refusal::kNoDestination);
		const auto plan = Route(*t, kChest);
		CHECK(plan.refusal == Refusal::kNone && plan.goldFrom == kChest && plan.itemTo == kShopkeeper);

		// The same for a sale.
		t = Feed(g, { { kPlayer, kChest, kSword, 1 }, { 0, kPlayer, kGold, 5 } }, done);
		CHECK(t && t->sale && t->gold == 5 && Route(*t, 0).refusal == Refusal::kNoDestination);
	}
}

namespace
{
	// An undone purchase (or sale) of a_count swords for a_gold, the player now
	// holding a_held of them.
	Undone AfterUndoOf(bool a_sale, std::int32_t a_count, std::int32_t a_gold, std::int32_t a_held)
	{
		Trade t = Sale(a_count, a_gold);
		t.sale = a_sale;
		t.grid = true;
		Undone u;
		u.Add(t, kChest, a_held);
		return u;
	}

	// One step of the grid: what a_events leave behind.
	std::pair<std::vector<Event>, std::optional<Trade>> Step(const std::vector<Event>& a_events)
	{
		GridAssembler g;
		for (const auto& event : a_events) {
			if (GridAssembler::IsTradeEvent(event)) {
				g.Add(event);
			}
		}
		auto trade = g.Settle();
		return { g.TakeLoose(), trade };
	}

	void Unbacked()
	{
		const std::vector<Event> phantomSale{ { 0, kPlayer, kGold, 5 }, { kChest, 0, kGold, 5 } };
		const std::vector<Event> phantomBuy{ { kPlayer, 0, kGold, 40 }, { 0, kChest, kGold, 40 } };

		// Gold alone is set aside, never merged into a later trade.
		auto [loose, trade] = Step(phantomSale);
		CHECK(loose.size() == 2 && !trade);
		GridAssembler g;
		g.Add(phantomSale[0]);
		CHECK(!g.Empty());
		g.Add({ kChest, kPlayer, kSword, 1 });
		auto next = g.Settle();
		CHECK(next && next->gold == 0 && g.TakeLoose().size() == 1 && g.Empty());

		// No undo before: nothing happens.
		CHECK(Undone{}.CheckGold(phantomSale, kChest).backing == Backing::kBacked);
		CHECK(Undone{}.CheckGold(phantomBuy, kChest).backing == Backing::kBacked);

		// Case A, both ways: a sale box after an undone purchase, and a purchase
		// box after an undone sale.
		auto bought = AfterUndoOf(false, 1, 40, 0);
		auto found = bought.CheckGold(phantomSale, kChest);
		CHECK(found.backing == Backing::kUnbacked && found.reversal.sale && found.reversal.gold == 5);
		CHECK(found.reversal.count == 0 && found.reversal.base == kSword);
		auto plan = Route(found.reversal, 0);
		CHECK(plan.refusal == Refusal::kNone && plan.goldFrom == kPlayer && plan.goldTo == kChest);
		auto sold = AfterUndoOf(true, 1, 5, 1);
		found = sold.CheckGold(phantomBuy, kChest);
		CHECK(found.backing == Backing::kUnbacked && !found.reversal.sale && found.reversal.gold == 40);
		plan = Route(found.reversal, 0);
		CHECK(plan.goldFrom == kChest && plan.goldTo == kPlayer);

		// Two confirmations in a row, in separate moments or in the same one.
		CHECK(bought.CheckGold(phantomSale, kChest).backing == Backing::kUnbacked);
		CHECK(bought.CheckGold(phantomSale, kChest).backing == Backing::kUnbacked);
		auto twice = phantomSale;
		twice.insert(twice.end(), phantomSale.begin(), phantomSale.end());
		found = bought.CheckGold(twice, kChest);
		CHECK(found.backing == Backing::kUnbacked && found.reversal.gold == 10);

		// One leg only, or legs that differ: left alone. So is any other gold:
		// a purse, a script, coins.
		CHECK(bought.CheckGold({ { 0, kPlayer, kGold, 5 } }, kChest).backing == Backing::kDoubt);
		CHECK(bought.CheckGold({ { kChest, 0, kGold, 5 } }, kChest).backing == Backing::kDoubt);
		CHECK(bought.CheckGold({ { kPlayer, 0, kGold, 100 } }, kChest).backing == Backing::kDoubt);
		CHECK(bought.CheckGold({ { 0, kPlayer, kGold, 5 }, { kChest, 0, kGold, 4 } }, kChest).backing ==
			  Backing::kDoubt);
		CHECK(!GridAssembler::IsTradeEvent({ 0, kPlayer, kCoin, 3 }));
		CHECK(Step({ { 0, kPlayer, kCoin, 3 }, { kPlayer, 0, kCoin, 3 } }).first.empty());

		// The same direction as the undone trade, or another chest: left alone.
		CHECK(bought.CheckGold(phantomBuy, kChest).backing == Backing::kDoubt);
		CHECK(bought.CheckGold({ { 0, kPlayer, kGold, 5 }, { kShopkeeper, 0, kGold, 5 } }, kChest).backing ==
			  Backing::kDoubt);

		// The trade just recorded had no gold: it may still be coming.
		auto late = AfterUndoOf(false, 1, 40, 0);
		Trade free = Sale(1, 0);
		free.sale = false;
		late.Traded(free);
		CHECK(late.CheckGold(phantomBuy, kChest).backing == Backing::kDoubt);
		CHECK(late.CheckGold(phantomSale, kChest).backing == Backing::kDoubt);

		// Case B: the event says one left and the player's total did not move.
		Trade t = Sale(1, 5);
		t.grid = true;
		t.chestGold = 5;
		found = bought.CheckTrade(t, 0);
		CHECK(found.backing == Backing::kUnbacked && found.reversal.count == 0 && found.reversal.gold == 5);
		// Three asked, one there: it comes back with all the gold.
		auto three = AfterUndoOf(false, 3, 120, 1);
		t = Sale(3, 15);
		t.chestGold = 15;
		found = three.CheckTrade(t, 0);
		CHECK(found.backing == Backing::kUnbacked && found.reversal.count == 1 && found.reversal.gold == 15);
		// The game reports what left, but at more per unit than the purchase.
		t = Sale(1, 50);
		t.chestGold = 50;
		CHECK(three.CheckTrade(t, 0).backing == Backing::kUnbacked);
		// The same with legs that differ: left alone.
		t.chestGold = 49;
		CHECK(three.CheckTrade(t, 0).backing == Backing::kDoubt);
		// A special copy may be worth that much.
		t.chestGold = 50;
		t.moved = { { Tempered(), 1 } };
		CHECK(three.CheckTrade(t, 0).backing == Backing::kBacked);

		// An extra copy in the inventory: the sale is real and stays.
		t = Sale(1, 5);
		t.chestGold = 5;
		CHECK(AfterUndoOf(false, 1, 40, 1).CheckTrade(t, 0).backing == Backing::kBacked);
		CHECK(three.CheckTrade(t, 0).backing == Backing::kBacked);

		// Buying after undoing a sale costs more per unit than the sale paid:
		// that alone is no reason.
		Trade buy = Sale(1, 40);
		buy.sale = false;
		buy.chestGold = 40;
		auto soldThree = AfterUndoOf(true, 3, 15, 3);
		CHECK(soldThree.CheckTrade(buy, 4).backing == Backing::kBacked);
		// But nothing arriving is.
		CHECK(soldThree.CheckTrade(buy, 3).backing == Backing::kUnbacked);

		// Another item is nobody's business.
		t = Sale(1, 5);
		t.base = kSword + 1;
		t.chestGold = 5;
		CHECK(bought.CheckTrade(t, 0).backing == Backing::kBacked);

		// An item gained outside a trade does not make the next sale look empty.
		auto gained = AfterUndoOf(false, 1, 40, 0);
		gained.Shift({ 0, kPlayer, kSword, 1 });
		t = Sale(1, 5);
		t.chestGold = 5;
		CHECK(gained.CheckTrade(t, 0).backing == Backing::kBacked);

		// The session ends: forgotten.
		bought.Clear();
		CHECK(!bought.Armed() && bought.CheckGold(phantomSale, kChest).backing == Backing::kBacked);
	}

	void Typing()
	{
		TypingGate gate;
		auto ticket = gate.Press(5000);
		CHECK(ticket && gate.Confirm(*ticket));
		// Another letter during the wait.
		ticket = gate.Press(6000);
		gate.Typed(6100);
		CHECK(ticket && !gate.Confirm(*ticket));
		// A letter up to one second before.
		CHECK(!gate.Press(6200));
		CHECK(!gate.Press(7100));
		CHECK(gate.Press(7101).has_value());
		// The undo key pressed again is not typing.
		TypingGate twice;
		const auto first = twice.Press(100);
		const auto second = twice.Press(200);
		CHECK(first && second && twice.Confirm(*first) && twice.Confirm(*second));
		// Letters, digits, space and erasing type; the rest does not.
		for (const std::uint32_t code : { 0x02u, 0x0Bu, 0x0Eu, 0x10u, 0x19u, 0x1Eu, 0x2Cu, 0x32u, 0x39u, 0x52u, 0xD3u }) {
			CHECK(IsTypingKey(code));
		}
		for (const std::uint32_t code : { 0x01u, 0x0Fu, 0x1Cu, 0x1Du, 0x2Au, 0x3Bu, 0x4Au, 0xC8u }) {
			CHECK(!IsTypingKey(code));
		}
	}
}

int main()
{
	Recording();
	GridTrades();
	GridLegs();
	Unbacked();
	Typing();
	Undoing();
	Instances();
	ChestWithSameItem();
	Routes();
	Experience();
	Places();
	Marks();
	Ini();
	Signals();
	Combinations();
	IniModifiers();
	IniRewrite();
	HintPlan();
	std::printf("%d/%d passed\n", total - failed, total);
	return failed == 0 ? 0 : 1;
}
