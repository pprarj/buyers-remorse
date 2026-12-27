#include "Settings.h"

#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

namespace BR::Settings
{
	namespace
	{
		constexpr auto kIniPath = "Data/SKSE/Plugins/BuyersRemorse.ini";

		// valueLock guards config and nothing else is taken while holding it;
		// fileLock keeps two saves from interleaving.
		std::mutex   valueLock;
		std::mutex   fileLock;
		Core::Config config;
		bool         detailed = false;

		bool Read(std::string& a_text)
		{
			std::ifstream file(kIniPath, std::ios::binary);
			if (!file) {
				return false;
			}
			std::ostringstream text;
			text << file.rdbuf();
			a_text = text.str();
			return true;
		}

		bool Save()
		{
			const std::scoped_lock guard(fileLock);
			std::string            text;
			if (!Read(text)) {
				// A file that is there but cannot be read is not overwritten.
				std::error_code error;
				if (std::filesystem::exists(kIniPath, error) || error) {
					return false;
				}
				text = "[General]\r\n";
			}
			const auto    out = Core::RewriteIni(text, Get());
			std::ofstream file(kIniPath, std::ios::binary | std::ios::trunc);
			file << out;
			file.close();
			return !file.fail();
		}
	}

	void Load()
	{
		std::string text;
		if (!Read(text)) {
			SKSE::log::info("ini not found, using the defaults");
			return;
		}
		std::vector<std::string> warnings;
		const auto               parsed = Core::ParseIni(text, warnings);
		for (const auto& warning : warnings) {
			SKSE::log::warn("ini: {}", warning);
		}
		const std::scoped_lock guard(valueLock);
		config = parsed;
		detailed = parsed.detailedLog;
	}

	Core::Config Get()
	{
		const std::scoped_lock guard(valueLock);
		return config;
	}

	bool DetailedLog()
	{
		return detailed;
	}

	bool Change(const std::function<void(Core::Config&)>& a_change)
	{
		{
			const std::scoped_lock guard(valueLock);
			a_change(config);
		}
		if (Save()) {
			return true;
		}
		SKSE::log::warn("ini: could not write {}, the change holds until the game closes", kIniPath);
		return false;
	}
}
