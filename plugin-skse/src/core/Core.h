#pragma once

// Pure layer: trade history, event pairing, undo decision, instance matching,
// Speech experience and INI parsing. No engine header may be included here.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace BR::Core
{
	using FormID = std::uint32_t;

	inline constexpr FormID kGold = 0xF;
	inline constexpr FormID kPlayer = 0x14;

	// What tells one copy of an item from another. A copy with every value at
	// its default is a "plain" copy; plain copies are interchangeable.
	struct Instance
	{
		float       health = 1.0f;
		FormID      enchantment = 0;
		float       charge = -1.0f;  // -1: none stored
		std::string name;            // only a name the player or a script set
		FormID      owner = 0;
		FormID      poison = 0;
		int         soul = 0;

		bool IsPlain() const;
		bool Matches(const Instance& a_other) const;
	};

	struct Stack
	{
		Instance     instance;
		std::int32_t count = 0;
	};

	// One item in one container. `special` lists the non-plain copies only; the
	// plain ones are total minus those.
	struct Holding
	{
		std::int32_t       total = 0;
		std::vector<Stack> special;
		int                entries = 0;  // inventory entries read for the item
	};

	// A container may keep more than one entry for the same item: they add up.
	// The special stacks keep the order in which the entries were appended.
	void Append(Holding& a_into, Holding a_entry);

	// Copies a non-plain list stands for. The game may report zero or a negative
	// number for a list that is there, which then counts as one copy.
	std::int32_t Copies(std::int32_t a_listCount);

	// Non-plain copies found in a_from and not (or in smaller number) in a_to.
	std::vector<Stack> Difference(const std::vector<Stack>& a_from, const std::vector<Stack>& a_to);

	struct Event
	{
		FormID       from = 0;
		FormID       to = 0;
		FormID       base = 0;
		std::int32_t count = 0;
	};

	struct Speech
	{
		float level = 0.0f;
		float xp = 0.0f;
	};

	struct Trade
	{
		bool               sale = false;  // the player sold
		FormID             base = 0;
		std::int32_t       count = 0;
		FormID             other = 0;  // other side of the item; 0: loose item in the shop
		std::int32_t       gold = 0;
		FormID             goldOther = 0;
		std::vector<Stack> moved;  // non-plain copies that changed hands
		Speech             before;
		float              gain = 0.0f;
		bool               gainKnown = false;
	};

	// Turns container events seen with the barter menu open into trades.
	class Assembler
	{
	public:
		// True when the event belongs to a trade (the player is on one side).
		static bool IsTradeEvent(const Event& a_event);

		// True when an item is already waiting: it must be settled before a_event.
		bool NeedsSettle(const Event& a_event) const;

		void Add(const Event& a_event);

		// The trade waiting to be recorded, if an item event arrived. Gold that
		// came without an item completes a_previous when that one is still
		// unpaid, and is dropped otherwise. Call once all events of a
		// transaction are in: gold may be raised before or after its item.
		std::optional<Trade> Settle(Trade* a_previous = nullptr);

		bool Empty() const { return !item_ && !gold_; }
		void Clear();

	private:
		std::optional<Event> item_;
		std::optional<Event> gold_;
	};

	// Gold that arrived after its trade was recorded completes that trade.
	bool CompleteWithGold(Trade& a_trade, const Event& a_event);

	// Events our own undo is about to raise, so they are not read as trades.
	class Expected
	{
	public:
		void Add(const Event& a_event) { events_.push_back(a_event); }
		bool Consume(const Event& a_event);
		// Marks that never matched must not swallow a later real trade.
		void        Expire() { events_.clear(); }
		std::size_t Size() const { return events_.size(); }

	private:
		std::vector<Event> events_;
	};

	// History per vendor, newest last.
	class History
	{
	public:
		void   Record(FormID a_vendor, Trade a_trade);
		Trade* Last(FormID a_vendor);
		void   Pop(FormID a_vendor);
		// Fixes the Speech gain of the newest trade, once.
		void        CloseGain(FormID a_vendor, const Speech& a_now);
		std::size_t Size(FormID a_vendor) const;
		std::size_t Total() const;
		void        Clear() { trades_.clear(); }

	private:
		std::map<FormID, std::vector<Trade>> trades_;
	};

	// An interior is its own place; exterior cells of one worldspace are one.
	struct Place
	{
		bool   interior = false;
		FormID id = 0;  // cell when interior, worldspace otherwise

		bool operator==(const Place&) const = default;
	};

	enum class Refusal
	{
		kNone,
		kItemGone,      // the item left the other side
		kInstanceGone,  // only a different copy is there now
		kNoGold,        // whoever must give the gold back does not have it
		kNoDestination,  // loose item and no known vendor chest
		kNotMoved        // the game did not move the item: no gold moves either
	};

	const char* ToString(Refusal a_refusal);

	// A refused trade leaves the history unless it may succeed later.
	bool DiscardsTrade(Refusal a_refusal);

	struct Plan
	{
		Refusal      refusal = Refusal::kNone;
		FormID       itemFrom = 0;
		FormID       itemTo = 0;
		FormID       goldFrom = 0;
		FormID       goldTo = 0;
		std::int32_t gold = 0;
	};

	// Where the item and the gold go back to. a_knownChest is the vendor's chest
	// as seen in earlier events (0: never seen).
	Plan Route(const Trade& a_trade, FormID a_knownChest);

	struct Part
	{
		int          special = -1;  // index into Holding::special; -1: plain copies
		std::int32_t count = 0;
	};

	struct Decision
	{
		Refusal           refusal = Refusal::kNone;
		std::vector<Part> parts;  // what to take from the source, special copies first
	};

	// a_source: the item as held now by whoever gives it back. a_payerGold: gold
	// held now by whoever returns the gold.
	Decision Decide(const Trade& a_trade, const Holding& a_source, std::int32_t a_payerGold);

	// New Speech experience after removing a_trade's gain. Empty: leave it alone.
	std::optional<float> RemoveGain(const Trade& a_trade, const Speech& a_now);

	// What the barter menu says about its quantity and confirmation boxes. Only
	// a value really read from the movie counts: with none, the key does
	// nothing.
	class MenuSignals
	{
	public:
		void Lock(bool a_locked) { Add(a_locked); }
		void Alpha(double a_alpha) { Add(a_alpha > 0.0); }

		// Why the key must be ignored, or null.
		const char* Reason() const { return !read_ ? "no_menu_state" : busy_ ? "box_open" : nullptr; }

	private:
		void Add(bool a_busy)
		{
			read_ = true;
			busy_ = busy_ || a_busy;
		}

		bool read_ = false;
		bool busy_ = false;
	};

	// Modifier bits of the undo combination; left and right count the same.
	inline constexpr std::uint32_t kCtrl = 1;
	inline constexpr std::uint32_t kShift = 2;
	inline constexpr std::uint32_t kAlt = 4;

	// Left-hand scan codes, the ones used to draw the icons.
	inline constexpr std::uint32_t kLeftCtrl = 0x1D;
	inline constexpr std::uint32_t kLeftShift = 0x2A;
	inline constexpr std::uint32_t kLeftAlt = 0x38;
	inline constexpr std::uint32_t kEscape = 0x01;

	bool IsModifierKey(std::uint32_t a_scanCode);

	// The modifiers held right now. a_isHeld answers for one scan code and must
	// read the device state of this moment: nothing is remembered between keys,
	// so a modifier released while the game was not looking cannot stay down.
	template <class F>
	std::uint32_t HeldModifiers(F&& a_isHeld)
	{
		std::uint32_t held = 0;
		if (a_isHeld(kLeftCtrl) || a_isHeld(0x9Du)) {
			held |= kCtrl;
		}
		if (a_isHeld(kLeftShift) || a_isHeld(0x36u)) {
			held |= kShift;
		}
		if (a_isHeld(kLeftAlt) || a_isHeld(0xB8u)) {
			held |= kAlt;
		}
		return held;
	}

	struct Config
	{
		std::uint32_t key = 0x2C;  // keyboard scan code (Z)
		std::uint32_t modifiers = 0;  // none
		std::uint32_t gamepad = 0x10;  // XInput button mask (Start)
		bool          notices = true;
		bool          detailedLog = false;
	};

	// The combination is exact: the modifiers held are the ones configured, no
	// more and no fewer.
	bool KeyPressMatches(const Config& a_config, std::uint32_t a_scanCode, std::uint32_t a_held);

	// a_warnings gets one line per value that was rejected.
	Config ParseIni(std::string_view a_text, std::vector<std::string>& a_warnings);

	// a_text with the values the settings page can change replaced; comments,
	// unknown keys and line endings stay, and a missing key is added.
	std::string RewriteIni(std::string_view a_text, const Config& a_config);

	std::string KeyName(std::uint32_t a_scanCode);

	// "Ctrl + Z".
	std::string ComboName(const Config& a_config);

	struct GamepadButton
	{
		std::uint32_t    mask;
		std::string_view name;
	};

	// The buttons the settings page offers, named as in the INI.
	inline constexpr GamepadButton kGamepadButtons[] = { { 0x10, "Start" }, { 0x20, "Back" }, { 0x40, "Left stick" },
		{ 0x80, "Right stick" }, { 0x100, "LB" }, { 0x200, "RB" }, { 0x9, "LT" }, { 0xA, "RT" } };

	std::string GamepadName(std::uint32_t a_mask);

	// SKSE key code of an XInput button, the one button art is drawn from.
	std::uint32_t GamepadKeyCode(std::uint32_t a_mask);

	// What the button of the vendor's bar shows: one or two icons, and the
	// combination spelled out when two icons are not enough for it.
	struct Hint
	{
		std::vector<std::uint32_t> keys;
		std::string                text;
	};

	Hint PlanHint(const Config& a_config, bool a_gamepad);

	// The name somebody gave to a copy this trade moved, or empty.
	std::string GivenName(const Trade& a_trade);
}
