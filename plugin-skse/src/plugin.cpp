#include "Engine.h"
#include "Version.h"

namespace
{
	void InitLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			return;
		}
		*path /= fmt::format("{}.log", BR::Version::kProjectName);
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto logger = std::make_shared<spdlog::logger>(BR::Version::kProjectName, std::move(sink));
		spdlog::set_default_logger(std::move(logger));
		spdlog::set_level(spdlog::level::info);
		spdlog::flush_on(spdlog::level::info);
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	if (a_skse->IsEditor() || REL::Module::IsVR()) {
		return false;
	}
	InitLog();
	SKSE::Init(a_skse, false);
	SKSE::log::info("{} {} loaded runtime={}", BR::Version::kProjectName, BR::Version::kString, a_skse->RuntimeVersion().string());
	return BR::Engine::Install();
}
