# Buyer's Remorse

Undo trades in Skyrim Special Edition: sold or bought the wrong thing? Press a
key while the vendor's menu is open and the last trade is reversed, item and
gold.

Tested on Skyrim Special Edition 1.5.97, 1.6.1170 and 1.7.104. VR is not
supported.

## Use

With a vendor's menu open, press **Z** (gamepad: **Start**). The newest trade
with that vendor is reversed: the item goes back where it was and the gold
returns. Press again for the one before.

- Either everything goes back or nothing moves. If the item was taken from the
  other side, or only a different copy of it is there (not the tempered,
  enchanted or renamed one you traded), or the gold is not there, a short notice
  says so.
- The Speech experience of the trade is taken back, unless your Speech level
  went up in the meantime.
- An item bought off a shop shelf goes to the vendor's chest, not back to the
  shelf.
- The history is kept per vendor and is dropped when you leave the place, load a
  save or start a new game. Nothing is written to the save.
- The key does nothing while a text field, the quantity slider or a confirmation
  box is open.
- The vendor screen of [Grid Inventory](https://www.nexusmods.com/skyrimspecialedition/mods/188733) works too, but shows no button hint. There the keyboard key acts after a short pause and is ignored while you are typing, so it does not fire from its search field.
- Grid Inventory's own quantity and confirmation boxes do not hold the key back. If you confirm one that was open over an undo, the gold it moves for items you no longer have is given back. A box for more items than you still have may not always be caught: closing it before undoing is the safe way.
- With a trade to undo, the vendor's button bar shows "Undo Sale" or "Undo
  Purchase" with the key. This needs a menu that builds its bar the way SkyUI's
  does; on any other it is simply not shown.

Requirements: SKSE and Address Library.

Optional: with SKSE Menu Framework installed, the key, the modifiers, the
gamepad button and the notices can be changed in game, under "Buyer's Remorse".

## Settings

`SKSE/Plugins/BuyersRemorse.ini`, read when the game starts and written by the
in-game page. A missing file or an invalid value means the default.

| Key | Default | Meaning |
|---|---|---|
| `Key` | `0x2C` (Z) | Keyboard scan code of the main key, never a modifier |
| `Modifiers` | `none` | `none`, or `ctrl`, `shift`, `alt` joined by `+`; the combination is exact |
| `GamepadButton` | `0x10` (Start) | XInput button mask; `0x9` and `0xA` are the triggers |
| `ShowNotices` | `1` | On-screen notices |
| `DetailedLog` | `0` | One line per trade, undo, refusal and ignored key in `BuyersRemorse.log` |

With STB Hotkey System, Ctrl as a modifier also assigns a hotkey there; pick another.

## License

Buyer's Remorse is released under the GNU General Public License v3.0 (GPL-3.0). See [LICENSE](LICENSE).

The DLL links [CommonLibSSE-NG](https://github.com/alandtse/CommonLibVR), which is GPL-3.0-or-later
with its own exceptions; the exact version is the submodule under `plugin-skse/extern/`.

## What is in this repository, and what is not

```
plugin-skse/        SKSE plugin source (C++), with its host tests in tests/
```

**This repository holds the source of what players receive.** The development
records - design notes, phase logs, decision history - and the development
tools live in a separate private repository, on purpose.

## Building

See [DEVELOPMENT.md](DEVELOPMENT.md).

## Contributing

Issues and patches are welcome. Because the development history lives
elsewhere, a pull request is judged on the code alone - explain the why in the
description rather than assuming shared context.
