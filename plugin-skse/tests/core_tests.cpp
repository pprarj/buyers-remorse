// Host test of the pure layer. Uses its own check macro: assert() vanishes in
// Release builds.

#include "core/Core.h"

#include <cstdio>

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

int main()
{
	Recording();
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
