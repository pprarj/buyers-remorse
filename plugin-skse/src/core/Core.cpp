#include "core/Core.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>

namespace BR::Core
{
	namespace
	{
		bool Near(float a_left, float a_right)
		{
			return std::abs(a_left - a_right) < 0.001f;
		}
	}

	bool Instance::Matches(const Instance& a_other) const
	{
		return Near(health, a_other.health) && enchantment == a_other.enchantment && Near(charge, a_other.charge) &&
		       name == a_other.name && owner == a_other.owner && poison == a_other.poison && soul == a_other.soul;
	}

	bool Instance::IsPlain() const
	{
		return Matches(Instance{});
	}

	void Append(Holding& a_into, Holding a_entry)
	{
		a_into.total += a_entry.total;
		a_into.entries += a_entry.entries;
		for (auto& stack : a_entry.special) {
			a_into.special.push_back(std::move(stack));
		}
	}

	std::int32_t Copies(std::int32_t a_listCount)
	{
		return a_listCount < 1 ? 1 : a_listCount;
	}

	std::vector<Stack> Difference(const std::vector<Stack>& a_from, const std::vector<Stack>& a_to)
	{
		std::vector<Stack> rest = a_to;
		std::vector<Stack> out;
		for (auto& other : rest) {
			other.count = Copies(other.count);
		}
		for (auto stack : a_from) {
			stack.count = Copies(stack.count);
			for (auto& other : rest) {
				if (stack.count > 0 && other.count > 0 && stack.instance.Matches(other.instance)) {
					const auto n = std::min(stack.count, other.count);
					stack.count -= n;
					other.count -= n;
				}
			}
			if (stack.count > 0) {
				out.push_back(std::move(stack));
			}
		}
		return out;
	}

	bool Assembler::IsTradeEvent(const Event& a_event)
	{
		if (a_event.count <= 0 || a_event.from == a_event.to) {
			return false;
		}
		// A loose item bought off a shelf arrives from no container. An item
		// leaving the player for no container is not a sale.
		if (a_event.to == kPlayer) {
			return true;
		}
		return a_event.from == kPlayer && a_event.to != 0;
	}

	bool Assembler::NeedsSettle(const Event& a_event) const
	{
		return a_event.base != kGold && item_.has_value();
	}

	void Assembler::Add(const Event& a_event)
	{
		if (a_event.base != kGold) {
			item_ = a_event;
		} else if (gold_ && gold_->from == a_event.from && gold_->to == a_event.to) {
			gold_->count += a_event.count;
		} else {
			gold_ = a_event;
		}
	}

	std::optional<Trade> Assembler::Settle(Trade* a_previous)
	{
		if (!item_) {
			if (a_previous && gold_) {
				CompleteWithGold(*a_previous, *gold_);
			}
			gold_.reset();
			return std::nullopt;
		}
		Trade trade;
		trade.sale = item_->from == kPlayer;
		trade.base = item_->base;
		trade.count = item_->count;
		trade.other = trade.sale ? item_->to : item_->from;
		if (gold_) {
			CompleteWithGold(trade, *gold_);
		}
		Clear();
		return trade;
	}

	void Assembler::Clear()
	{
		item_.reset();
		gold_.reset();
	}

	bool GridAssembler::IsTradeEvent(const Event& a_event)
	{
		if (a_event.count <= 0 || a_event.from == a_event.to) {
			return false;
		}
		if (a_event.base == kGold) {
			return a_event.from == 0 || a_event.to == 0;
		}
		return (a_event.to == kPlayer && a_event.from != 0) || (a_event.from == kPlayer && a_event.to != 0);
	}

	void GridAssembler::Add(const Event& a_event)
	{
		if (a_event.base != kGold) {
			Drop();
			item_ = a_event;
			return;
		}
		if (!item_) {
			loose_.push_back(a_event);
			return;
		}
		if (a_event.from == kPlayer) {
			paid_ += a_event.count;
		} else if (a_event.to == kPlayer) {
			received_ += a_event.count;
		} else {
			auto& leg = a_event.from == 0 ? chestIn_ : chestOut_;
			const auto before = leg && leg->from == a_event.from && leg->to == a_event.to ? leg->count : 0;
			leg = a_event;
			leg->count += before;
		}
	}

	std::optional<Trade> GridAssembler::Settle()
	{
		if (!item_) {
			return std::nullopt;
		}
		Trade trade;
		trade.grid = true;
		trade.sale = item_->from == kPlayer;
		trade.base = item_->base;
		trade.count = item_->count;
		trade.other = trade.sale ? item_->to : item_->from;
		trade.gold = trade.sale ? received_ : paid_;
		if (const auto& chest = trade.sale ? chestOut_ : chestIn_) {
			trade.goldOther = trade.sale ? chest->from : chest->to;
			trade.chestGold = chest->count;
		}
		Drop();
		return trade;
	}

	void GridAssembler::Clear()
	{
		Drop();
		loose_.clear();
	}

	void GridAssembler::Drop()
	{
		item_.reset();
		chestIn_.reset();
		chestOut_.reset();
		paid_ = 0;
		received_ = 0;
	}

	void Undone::Add(const Trade& a_trade, FormID a_chest, std::int32_t a_held)
	{
		Entry entry{ a_trade.base, a_trade.sale, a_trade.count, a_trade.gold, a_chest, a_held };
		const auto it = std::ranges::find_if(entries_, [&](const Entry& a_old) {
			return a_old.base == entry.base && a_old.sale == entry.sale;
		});
		// One box can cover what two undos gave back.
		if (it != entries_.end()) {
			entry.count += it->count;
			entry.gold += it->gold;
			entry.chest = entry.chest ? entry.chest : it->chest;
			entries_.erase(it);
		}
		entries_.push_back(entry);
		SetHeld(a_trade.base, a_held);
		unpaid_ = false;
	}

	std::vector<FormID> Undone::Bases() const
	{
		std::vector<FormID> out;
		for (const auto& entry : entries_) {
			out.push_back(entry.base);
		}
		return out;
	}

	void Undone::SetHeld(FormID a_base, std::int32_t a_held)
	{
		for (auto& entry : entries_) {
			if (entry.base == a_base) {
				entry.held = a_held;
			}
		}
	}

	void Undone::Shift(const Event& a_event)
	{
		const auto change = a_event.to == kPlayer ? a_event.count : (a_event.from == kPlayer ? -a_event.count : 0);
		for (auto& entry : entries_) {
			if (entry.base == a_event.base) {
				entry.held += change;
			}
		}
	}

	Finding Undone::CheckGold(const std::vector<Event>& a_loose, FormID a_knownChest) const
	{
		if (entries_.empty() || a_loose.empty()) {
			return {};
		}
		std::int32_t received = 0;
		std::int32_t paid = 0;
		std::int32_t chestIn = 0;
		std::int32_t chestOut = 0;
		FormID       chest = 0;
		bool         oneChest = true;
		for (const auto& event : a_loose) {
			if (event.from == 0 && event.to == kPlayer) {
				received += event.count;
			} else if (event.from == kPlayer && event.to == 0) {
				paid += event.count;
			} else {
				const auto side = event.from == 0 ? event.to : event.from;
				oneChest = oneChest && (!chest || side == chest);
				chest = side;
				(event.from == 0 ? chestIn : chestOut) += event.count;
			}
		}
		const Finding doubt{ Backing::kDoubt, {} };
		const bool    sale = received > 0 && received == chestOut && !paid && !chestIn;
		const bool    purchase = paid > 0 && paid == chestIn && !received && !chestOut;
		if ((!sale && !purchase) || !oneChest || unpaid_) {
			return doubt;
		}
		// What is still open over an undo goes the other way round: a sale box
		// for what was bought, a purchase box for what was sold.
		for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
			if (it->sale == sale) {
				continue;
			}
			const auto known = it->chest ? it->chest : a_knownChest;
			if (known && known != chest) {
				return doubt;
			}
			Finding out{ Backing::kUnbacked, {} };
			out.reversal.grid = true;
			out.reversal.sale = sale;
			out.reversal.base = it->base;
			out.reversal.other = chest;
			out.reversal.gold = sale ? received : paid;
			out.reversal.goldOther = chest;
			out.reversal.chestGold = out.reversal.gold;
			return out;
		}
		return doubt;
	}

	Finding Undone::CheckTrade(const Trade& a_trade, std::int32_t a_held) const
	{
		const auto watched = std::ranges::find(entries_, a_trade.base, &Entry::base);
		if (watched == entries_.end()) {
			return {};
		}
		const auto change = a_trade.sale ? watched->held - a_held : a_held - watched->held;
		const auto moved = std::clamp(change, 0, a_trade.count);
		bool       overpaid = false;
		// Only part of the undone quantity left, at more per unit than it was
		// bought for: no honest sale pays that. The other way round says nothing,
		// since a purchase always costs more than a sale pays. A special copy
		// may be worth anything.
		if (a_trade.sale && a_trade.moved.empty()) {
			for (const auto& entry : entries_) {
				if (entry.base == a_trade.base && !entry.sale && entry.gold > 0 && a_trade.count < entry.count &&
					std::int64_t{ a_trade.gold } * entry.count > std::int64_t{ entry.gold } * a_trade.count) {
					overpaid = true;
				}
			}
		}
		if (moved == a_trade.count && !overpaid) {
			return {};
		}
		if (a_trade.gold <= 0 || a_trade.gold != a_trade.chestGold) {
			return { Backing::kDoubt, {} };
		}
		Finding out{ Backing::kUnbacked, a_trade };
		out.reversal.count = moved;
		return out;
	}

	void Undone::Clear()
	{
		entries_.clear();
		unpaid_ = false;
	}

	bool IsTypingKey(std::uint32_t a_scanCode)
	{
		// Digit row and numpad, the three letter rows, space, backspace, delete.
		constexpr std::pair<std::uint32_t, std::uint32_t> ranges[] = { { 0x02, 0x0B }, { 0x0E, 0x0E },
			{ 0x10, 0x19 }, { 0x1E, 0x26 }, { 0x2C, 0x32 }, { 0x39, 0x39 }, { 0x47, 0x49 }, { 0x4B, 0x4D },
			{ 0x4F, 0x52 }, { 0xD3, 0xD3 } };
		return std::ranges::any_of(ranges, [&](const auto& a_range) {
			return a_scanCode >= a_range.first && a_scanCode <= a_range.second;
		});
	}

	bool CompleteWithGold(Trade& a_trade, const Event& a_event)
	{
		if (a_event.base != kGold || a_trade.gold != 0 || a_event.count <= 0) {
			return false;
		}
		// A sale pays the player; a purchase is paid by the player.
		const auto playerSide = a_trade.sale ? a_event.to : a_event.from;
		if (playerSide != kPlayer) {
			return false;
		}
		a_trade.gold = a_event.count;
		a_trade.goldOther = a_trade.sale ? a_event.from : a_event.to;
		return true;
	}

	bool Expected::Consume(const Event& a_event)
	{
		const auto it = std::ranges::find_if(events_, [&](const Event& a_mark) {
			return a_mark.from == a_event.from && a_mark.to == a_event.to && a_mark.base == a_event.base &&
			       a_mark.count == a_event.count;
		});
		if (it == events_.end()) {
			return false;
		}
		events_.erase(it);
		return true;
	}

	void History::Record(FormID a_vendor, Trade a_trade)
	{
		trades_[a_vendor].push_back(std::move(a_trade));
	}

	Trade* History::Last(FormID a_vendor)
	{
		const auto it = trades_.find(a_vendor);
		return it == trades_.end() || it->second.empty() ? nullptr : &it->second.back();
	}

	void History::Pop(FormID a_vendor)
	{
		if (Last(a_vendor)) {
			trades_[a_vendor].pop_back();
		}
	}

	void History::CloseGain(FormID a_vendor, const Speech& a_now)
	{
		auto trade = Last(a_vendor);
		if (trade && !trade->gainKnown) {
			// Across a level up the difference means nothing; such a trade is
			// left alone by RemoveGain anyway.
			trade->gain = a_now.level == trade->before.level ? std::max(0.0f, a_now.xp - trade->before.xp) : 0.0f;
			trade->gainKnown = true;
		}
	}

	std::size_t History::Size(FormID a_vendor) const
	{
		const auto it = trades_.find(a_vendor);
		return it == trades_.end() ? 0 : it->second.size();
	}

	std::size_t History::Total() const
	{
		std::size_t total = 0;
		for (const auto& [vendor, trades] : trades_) {
			total += trades.size();
		}
		return total;
	}

	const char* ToString(Refusal a_refusal)
	{
		switch (a_refusal) {
		case Refusal::kItemGone:
			return "item_gone";
		case Refusal::kInstanceGone:
			return "instance_gone";
		case Refusal::kNoGold:
			return "no_gold";
		case Refusal::kNoDestination:
			return "no_destination";
		case Refusal::kNotMoved:
			return "not_moved";
		default:
			return "none";
		}
	}

	bool DiscardsTrade(Refusal a_refusal)
	{
		return a_refusal != Refusal::kNone && a_refusal != Refusal::kNoGold && a_refusal != Refusal::kNotMoved;
	}

	Plan Route(const Trade& a_trade, FormID a_knownChest)
	{
		Plan plan;
		plan.gold = a_trade.gold;
		// A loose item has no shelf to return to: it goes to the chest that took
		// the gold, or to the one seen in earlier trades.
		const auto other = a_trade.other ? a_trade.other : (a_trade.goldOther ? a_trade.goldOther : a_knownChest);
		// In the grid the item may sit with the shopkeeper, who does not take the
		// gold: only a chest seen in a gold event will do.
		const auto goldOther = a_trade.goldOther ? a_trade.goldOther : (a_trade.grid ? a_knownChest : other);
		if (!other || (a_trade.grid && a_trade.gold > 0 && !goldOther)) {
			plan.refusal = Refusal::kNoDestination;
			return plan;
		}
		plan.itemFrom = a_trade.sale ? other : kPlayer;
		plan.itemTo = a_trade.sale ? kPlayer : other;
		plan.goldFrom = a_trade.sale ? kPlayer : goldOther;
		plan.goldTo = a_trade.sale ? goldOther : kPlayer;
		return plan;
	}

	Decision Decide(const Trade& a_trade, const Holding& a_source, std::int32_t a_payerGold)
	{
		const auto refuse = [](Refusal a_why) { return Decision{ a_why, {} }; };
		// The total is what counts: single copies in a vendor chest can report
		// numbers that do not add up to it (a count of -32 next to one of 52).
		if (a_source.total < a_trade.count) {
			return refuse(Refusal::kItemGone);
		}
		Decision           out;
		// Lists with a positive count are used first; one that reports less than
		// one copy is still a candidate, or the copy it holds could not come back.
		std::vector<std::int32_t> available;
		for (const auto& stack : a_source.special) {
			available.push_back(Copies(stack.count));
		}
		std::int32_t       left = a_trade.count;
		for (const auto& wanted : a_trade.moved) {
			auto need = std::min(wanted.count, left);
			for (const bool positive : { true, false }) {
				for (std::size_t i = 0; i < available.size() && need > 0; ++i) {
					const auto& have = a_source.special[i];
					if ((have.count > 0) != positive || available[i] <= 0 || !have.instance.Matches(wanted.instance)) {
						continue;
					}
					const auto n = std::min(need, available[i]);
					out.parts.push_back({ static_cast<int>(i), n });
					available[i] -= n;
					need -= n;
					left -= n;
				}
			}
			if (need > 0) {
				return refuse(Refusal::kInstanceGone);
			}
		}
		if (left > 0) {
			std::int32_t special = 0;
			for (const auto& stack : a_source.special) {
				special += std::max(0, stack.count);
			}
			if (a_source.total - special < left) {
				return refuse(Refusal::kInstanceGone);
			}
			out.parts.push_back({ -1, left });
		}
		if (a_payerGold < a_trade.gold) {
			return refuse(Refusal::kNoGold);
		}
		return out;
	}

	std::optional<float> RemoveGain(const Trade& a_trade, const Speech& a_now)
	{
		if (a_now.level != a_trade.before.level) {
			return std::nullopt;
		}
		const auto gain = a_trade.gainKnown ? a_trade.gain : a_now.xp - a_trade.before.xp;
		return std::max(0.0f, a_now.xp - std::max(0.0f, gain));
	}

	namespace
	{
		std::string_view Trim(std::string_view a_text)
		{
			const auto first = a_text.find_first_not_of(" \t\r");
			if (first == std::string_view::npos) {
				return {};
			}
			return a_text.substr(first, a_text.find_last_not_of(" \t\r") - first + 1);
		}

		std::string Lower(std::string_view a_text)
		{
			std::string out(a_text);
			for (auto& c : out) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return out;
		}

		std::optional<std::uint32_t> Number(std::string_view a_text)
		{
			int base = 10;
			if (a_text.starts_with("0x") || a_text.starts_with("0X")) {
				a_text.remove_prefix(2);
				base = 16;
			}
			std::uint32_t value = 0;
			const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value, base);
			if (a_text.empty() || error != std::errc{} || end != a_text.data() + a_text.size()) {
				return std::nullopt;
			}
			return value;
		}

		// "none", or ctrl, shift and alt joined by '+'.
		std::optional<std::uint32_t> Modifiers(std::string_view a_text)
		{
			const auto text = Lower(a_text);
			if (text == "none") {
				return 0u;
			}
			std::uint32_t    mask = 0;
			std::string_view rest = text;
			while (true) {
				const auto plus = rest.find('+');
				const auto name = Trim(rest.substr(0, plus));
				if (name == "ctrl") {
					mask |= kCtrl;
				} else if (name == "shift") {
					mask |= kShift;
				} else if (name == "alt") {
					mask |= kAlt;
				} else {
					return std::nullopt;
				}
				if (plus == std::string_view::npos) {
					return mask;
				}
				rest.remove_prefix(plus + 1);
			}
		}

		constexpr std::pair<std::uint32_t, std::string_view> kModifierNames[] = { { kCtrl, "Ctrl" },
			{ kShift, "Shift" }, { kAlt, "Alt" } };

		std::string ModifierText(std::uint32_t a_mask)
		{
			std::string out;
			for (const auto& [bit, name] : kModifierNames) {
				if (a_mask & bit) {
					out += (out.empty() ? "" : "+") + Lower(name);
				}
			}
			return out.empty() ? "none" : out;
		}

		std::string Hex(std::uint32_t a_value)
		{
			char        buffer[8];
			const auto  end = std::to_chars(buffer, buffer + sizeof(buffer), a_value, 16).ptr;
			std::string out(buffer, end);
			for (auto& c : out) {
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}
			return "0x" + out;
		}

		bool IsGamepadButton(std::uint32_t a_code)
		{
			// XInput masks, plus 9 and 10 for the triggers.
			for (const std::uint32_t known : { 0x1u, 0x2u, 0x4u, 0x8u, 0x10u, 0x20u, 0x40u, 0x80u, 0x100u, 0x200u,
					 0x1000u, 0x2000u, 0x4000u, 0x8000u, 0x9u, 0xAu }) {
				if (known == a_code) {
					return true;
				}
			}
			return false;
		}
	}

	Config ParseIni(std::string_view a_text, std::vector<std::string>& a_warnings)
	{
		Config config;
		while (!a_text.empty()) {
			const auto newline = a_text.find('\n');
			auto       line = a_text.substr(0, newline);
			a_text.remove_prefix(newline == std::string_view::npos ? a_text.size() : newline + 1);
			line = Trim(line.substr(0, line.find(';')));
			const auto equals = line.find('=');
			if (equals == std::string_view::npos) {
				continue;
			}
			const auto key = Lower(Trim(line.substr(0, equals)));
			const auto text = Trim(line.substr(equals + 1));
			const auto value = Number(text);
			const auto reject = [&] {
				a_warnings.push_back("invalid value '" + std::string(text) + "' for " + key + ", using the default");
			};
			if (key == "key") {
				if (value && *value >= 1 && *value <= 0xFF && !IsModifierKey(*value)) {
					config.key = *value;
				} else {
					reject();
				}
			} else if (key == "modifiers") {
				if (const auto mask = Modifiers(text)) {
					config.modifiers = *mask;
				} else {
					reject();
				}
			} else if (key == "gamepadbutton") {
				if (value && IsGamepadButton(*value)) {
					config.gamepad = *value;
				} else {
					reject();
				}
			} else if (key == "shownotices" || key == "detailedlog") {
				if (value && *value <= 1) {
					(key == "shownotices" ? config.notices : config.detailedLog) = *value == 1;
				} else {
					reject();
				}
			}
		}
		return config;
	}

	std::string KeyName(std::uint32_t a_scanCode)
	{
		constexpr std::string_view letters[] = { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
		constexpr std::uint32_t    firsts[] = { 0x10, 0x1E, 0x2C };
		for (int row = 0; row < 3; ++row) {
			if (a_scanCode >= firsts[row] && a_scanCode < firsts[row] + letters[row].size()) {
				return std::string(1, letters[row][a_scanCode - firsts[row]]);
			}
		}
		if (a_scanCode >= 0x02 && a_scanCode <= 0x0B) {
			return std::string(1, "1234567890"[a_scanCode - 0x02]);
		}
		if (a_scanCode >= 0x3B && a_scanCode <= 0x44) {
			return "F" + std::to_string(a_scanCode - 0x3A);
		}
		return "key " + std::to_string(a_scanCode);
	}

	bool IsModifierKey(std::uint32_t a_scanCode)
	{
		return HeldModifiers([&](std::uint32_t a_code) { return a_code == a_scanCode; }) != 0;
	}

	bool KeyPressMatches(const Config& a_config, std::uint32_t a_scanCode, std::uint32_t a_held)
	{
		return a_scanCode == a_config.key && a_held == a_config.modifiers;
	}

	std::string RewriteIni(std::string_view a_text, const Config& a_config)
	{
		const std::pair<std::string_view, std::string> wanted[] = { { "Key", Hex(a_config.key) },
			{ "Modifiers", ModifierText(a_config.modifiers) }, { "GamepadButton", Hex(a_config.gamepad) },
			{ "ShowNotices", a_config.notices ? "1" : "0" } };
		bool              found[std::size(wanted)]{};
		const std::string newline = a_text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";

		std::string out;
		std::size_t afterSection = std::string::npos;
		while (!a_text.empty()) {
			const auto end = a_text.find('\n');
			auto       line = std::string(a_text.substr(0, end == std::string_view::npos ? a_text.size() : end + 1));
			a_text.remove_prefix(line.size());

			const auto code = line.substr(0, std::min(line.find_first_of(";\r\n"), line.size()));
			const auto equals = code.find('=');
			const bool section = Lower(Trim(code)) == "[general]";
			if (equals != std::string::npos) {
				const auto key = Lower(Trim(std::string_view(code).substr(0, equals)));
				for (std::size_t i = 0; i < std::size(wanted); ++i) {
					if (key != Lower(wanted[i].first)) {
						continue;
					}
					found[i] = true;
					auto        first = code.find_first_not_of(" \t", equals + 1);
					std::size_t length = 0;
					if (first == std::string::npos) {
						first = equals + 1;
					} else {
						length = code.find_last_not_of(" \t") + 1 - first;
					}
					line.replace(first, length, wanted[i].second);
					break;
				}
			}
			out += line;
			if (section && afterSection == std::string::npos) {
				if (out.back() != '\n') {
					out += newline;
				}
				afterSection = out.size();
			}
		}

		std::string missing;
		for (std::size_t i = 0; i < std::size(wanted); ++i) {
			if (!found[i]) {
				missing += std::string(wanted[i].first) + "=" + wanted[i].second + newline;
			}
		}
		if (!missing.empty()) {
			if (afterSection != std::string::npos) {
				out.insert(afterSection, missing);
			} else {
				if (!out.empty() && out.back() != '\n') {
					out += newline;
				}
				out += missing;
			}
		}
		return out;
	}

	std::string ComboName(const Config& a_config)
	{
		std::string out;
		for (const auto& [bit, name] : kModifierNames) {
			if (a_config.modifiers & bit) {
				out += std::string(name) + " + ";
			}
		}
		return out + KeyName(a_config.key);
	}

	std::string GamepadName(std::uint32_t a_mask)
	{
		for (const auto& button : kGamepadButtons) {
			if (button.mask == a_mask) {
				return std::string(button.name);
			}
		}
		return Hex(a_mask);
	}

	std::uint32_t GamepadKeyCode(std::uint32_t a_mask)
	{
		// SKSE numbers the gamepad from 266, in this order.
		constexpr std::uint32_t masks[] = { 0x1, 0x2, 0x4, 0x8, 0x10, 0x20, 0x40, 0x80, 0x100, 0x200, 0x1000, 0x2000,
			0x4000, 0x8000, 0x9, 0xA };
		for (std::uint32_t i = 0; i < std::size(masks); ++i) {
			if (masks[i] == a_mask) {
				return 266 + i;
			}
		}
		return 0;
	}

	Hint PlanHint(const Config& a_config, bool a_gamepad)
	{
		if (a_gamepad) {
			return { { GamepadKeyCode(a_config.gamepad) }, {} };
		}
		Hint hint;
		for (const auto& [bit, code] :
			{ std::pair{ kCtrl, kLeftCtrl }, std::pair{ kShift, kLeftShift }, std::pair{ kAlt, kLeftAlt } }) {
			if (a_config.modifiers & bit) {
				hint.keys.push_back(code);
			}
		}
		// A button of the bar draws two icons at most.
		if (hint.keys.size() > 1) {
			return { { a_config.key }, ComboName(a_config) };
		}
		hint.keys.push_back(a_config.key);
		return hint;
	}

	std::string GivenName(const Trade& a_trade)
	{
		for (const auto& stack : a_trade.moved) {
			if (!stack.instance.name.empty()) {
				return stack.instance.name;
			}
		}
		return {};
	}
}
