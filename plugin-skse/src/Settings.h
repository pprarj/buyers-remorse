#pragma once

// The settings in use: read from the INI at load, changed by the settings page
// and written back. Safe to call from any thread.

#include "core/Core.h"

#include <functional>

namespace BR::Settings
{
	void Load();

	Core::Config Get();

	// Fixed at load.
	bool DetailedLog();

	// Applies a_change at once and writes the INI. False when the file could
	// not be written: the value still holds until the game closes.
	bool Change(const std::function<void(Core::Config&)>& a_change);
}
