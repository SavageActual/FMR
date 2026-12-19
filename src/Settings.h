#pragma once

namespace amr::settings
{
	// Reads Data\F4SE\Plugins\AnimationMotionRevolution.ini (same format as the Skyrim mod).
	// Returns the log level to use: 0 trace, 1 debug, 2 info, 3 warning, 4 error, 5 critical.
	spdlog::level::level_enum Load();
}
