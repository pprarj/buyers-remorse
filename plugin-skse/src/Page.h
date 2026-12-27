#pragma once

// The settings page in SKSE Menu Framework, which is optional.

namespace BR::Page
{
	// Adds the page when the framework is loaded.
	void Register();

	// True while the undo key must do nothing: a framework window is open,
	// which is also where a new key is captured.
	bool Busy();
}
