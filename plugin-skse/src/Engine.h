#pragma once

#include <optional>

namespace BR::Engine
{
	// Reads the INI and subscribes to the SKSE messages that start everything.
	bool Install();

	// Whether the trade the key would undo now is a sale; empty with nothing to
	// undo at this vendor.
	std::optional<bool> NextUndoIsSale();
}
