#include "Settings.h"

namespace amr::settings
{
	spdlog::level::level_enum Load()
	{
		constexpr auto path = "Data\\F4SE\\Plugins\\AnimationMotionRevolution.ini";
		auto           level = spdlog::level::err;  // default, as in the original

		std::ifstream file{ path };
		if (!file) {
			logger::warn("Could not read {}, falling back to default options", path);
			return level;
		}

		std::string section;
		std::string line;
		while (std::getline(file, line)) {
			if (const auto comment = line.find_first_of(";#"); comment != std::string::npos) {
				line.erase(comment);
			}
			std::erase_if(line, [](unsigned char c) { return std::isspace(c); });
			if (line.empty()) {
				continue;
			}
			if (line.front() == '[' && line.back() == ']') {
				section = line.substr(1, line.size() - 2);
				std::ranges::transform(section, section.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				continue;
			}

			const auto eq = line.find('=');
			if (eq == std::string::npos || section != "debug") {
				continue;
			}
			std::string key = line.substr(0, eq);
			std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (key != "uloglevel") {
				continue;
			}

			std::uint32_t value = 0;
			const auto    text = std::string_view{ line }.substr(eq + 1);
			if (std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc{} && value <= 5) {
				level = static_cast<spdlog::level::level_enum>(value);  // spdlog uses the same 0..5 order
			} else {
				logger::warn("uLogLevel must be 0-5, keeping default");
			}
		}

		return level;
	}
}
