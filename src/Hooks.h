#pragma once

namespace amr::hooks
{
	// Returns false (and patches nothing) if any hook site does not hold the expected code.
	bool Install();
}
