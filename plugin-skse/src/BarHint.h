#pragma once

// The "Undo" button in the button bar of the vendor's menu. It is added through
// Scaleform, after the menu's own updateBottomBar: no SWF is edited.

namespace BR::BarHint
{
	// Redraws on the next frame. Safe from any thread.
	void Queue();

	// Main thread only.
	void Refresh();

	// The barter menu closed.
	void Closed();
}
