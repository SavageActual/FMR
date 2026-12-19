#pragma once

#include "Motion.h"

namespace amr
{
	class AnimMotionData
	{
	public:
		AnimMotionData() = default;
		explicit AnimMotionData(const hk::Animation* a_animation) :
			animation{ a_animation }
		{}

		void Add(const Translation& a_translation) { translationList.push_back(a_translation); }
		void Add(const Rotation& a_rotation) { rotationList.push_back(a_rotation); }

		void SortListsByTime()
		{
			std::ranges::sort(translationList, {}, &Translation::time);
			std::ranges::sort(rotationList, {}, &Rotation::time);
		}

		[[nodiscard]] bool HasMotion() const noexcept { return !translationList.empty() || !rotationList.empty(); }

		const hk::Animation*     animation = nullptr;
		std::vector<Translation> translationList;
		std::vector<Rotation>    rotationList;
		std::int32_t             activeCount = 1;
	};
}
