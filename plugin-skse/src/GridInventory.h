#pragma once

// The part of the Grid Inventory public interface this plugin reads. Names and
// layouts follow GridInventoryAPI.h, extension ABI v1, of Grid Inventory,
// commit 3d2bb3f (GPL-3.0, with the modding and linking exceptions of its
// EXCEPTIONS.txt):
//   https://github.com/skypia0147-dev/grid-inventory
// Only the host handshake is declared here; see D025.

#include <cstdint>

namespace BR::Grid
{
	inline constexpr std::uint32_t kABIVersion = 1;
	inline constexpr std::uint32_t kMsgHostReady = 0x47494852;  // 'GIHR'
	inline constexpr const char*   kMenuName = "GridInventoryMenu";
	inline constexpr std::uint32_t kPartnerMerchant = 2;

	struct HostServices
	{
		std::uint32_t structSize;
		std::uint32_t abiVersion;
		void (*RequestRebuild)();  // safe from any thread
		bool (*IsMenuOpen)();      // main thread only
		std::uint32_t (*CellSpanOf)(std::uint32_t a_base);
		std::uint32_t (*PartnerKind)();  // valid while the grid menu is open
		std::uint32_t (*PartnerRef)();
	};
	static_assert(sizeof(HostServices) == 48, "HostServices is part of the ABI");

	struct HostReady
	{
		std::uint32_t       structSize;
		std::uint32_t       abiVersion;
		const HostServices* services;  // valid for the process lifetime
	};
	static_assert(sizeof(HostReady) == 16, "HostReady is part of the ABI");
}
