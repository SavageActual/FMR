#pragma once

// Havok 2014 layouts used by Fallout 4 (offsets verified against the game's hkClass tables)
// and the annotation parser, ported from the Skyrim version of Animation Motion Revolution.

namespace amr
{
	struct Vec3
	{
		float x{ 0.0f };
		float y{ 0.0f };
		float z{ 0.0f };
	};

	struct Quat  // same member order as RE::NiQuaternion: w, x, y, z
	{
		float w{ 1.0f };
		float x{ 0.0f };
		float y{ 0.0f };
		float z{ 0.0f };
	};

	namespace hk
	{
		// hkStringPtr keeps an ownership flag in bit 0
		struct StringPtr
		{
			std::uintptr_t raw;

			[[nodiscard]] const char* c_str() const noexcept
			{
				return reinterpret_cast<const char*>(raw & ~static_cast<std::uintptr_t>(1));
			}
		};
		static_assert(sizeof(StringPtr) == 0x8);

		template <class T>
		struct Array
		{
			T*            data;
			std::int32_t  size;
			std::uint32_t capacityAndFlags;

			[[nodiscard]] const T* begin() const noexcept { return data; }
			[[nodiscard]] const T* end() const noexcept { return data + (size > 0 ? size : 0); }
		};
		static_assert(sizeof(Array<int>) == 0x10);

		struct Annotation
		{
			float         time;  // 00
			std::uint32_t pad04;
			StringPtr     text;  // 08
		};
		static_assert(sizeof(Annotation) == 0x10);

		struct AnnotationTrack
		{
			StringPtr         trackName;    // 00
			Array<Annotation> annotations;  // 08
		};
		static_assert(sizeof(AnnotationTrack) == 0x18);

		struct Animation
		{
			void*                  vtbl;                      // 00
			std::uint16_t          memSizeAndFlags;           // 08
			std::int16_t           referenceCount;            // 0A
			std::uint32_t          pad0C;                     // 0C
			std::int32_t           type;                      // 10
			float                  duration;                  // 14
			std::int32_t           numberOfTransformTracks;   // 18
			std::int32_t           numberOfFloatTracks;       // 1C
			void*                  extractedMotion;           // 20
			Array<AnnotationTrack> annotationTracks;          // 28
		};
		static_assert(offsetof(Animation, duration) == 0x14);
		static_assert(offsetof(Animation, annotationTracks) == 0x28);
	}

	template <class T>
	struct Motion
	{
		float time;
		T     delta;
	};

	using Translation = Motion<Vec3>;
	using Rotation = Motion<float>;  // cumulative yaw in radians (annotations are yaw-only)

	// Rotation about the up (Z) axis. Same result as the original's Euler formula with
	// roll = pitch = 0.
	inline Quat YawToQuat(float a_yaw)
	{
		return Quat{ std::cos(a_yaw / 2.0f), 0.0f, 0.0f, std::sin(a_yaw / 2.0f) };
	}

	namespace detail
	{
		inline std::string_view skip_ws(std::string_view a_s)
		{
			while (!a_s.empty() && std::isspace(static_cast<unsigned char>(a_s.front()))) {
				a_s.remove_prefix(1);
			}
			return a_s;
		}

		// Reads one float, advancing a_s. Returns false if no number could be read.
		inline bool read_float(std::string_view& a_s, float& a_out)
		{
			a_s = skip_ws(a_s);
			if (a_s.empty()) {
				return false;
			}
			const char* first = a_s.data();
			if (*first == '+') {  // from_chars does not accept a leading '+'
				++first;
			}
			const auto [ptr, ec] = std::from_chars(first, a_s.data() + a_s.size(), a_out);
			if (ec != std::errc{}) {
				return false;
			}
			a_s.remove_prefix(static_cast<std::size_t>(ptr - a_s.data()));
			return true;
		}

		inline bool starts_with_ci(std::string_view a_s, std::string_view a_prefix)
		{
			if (a_s.size() < a_prefix.size()) {
				return false;
			}
			for (std::size_t i = 0; i < a_prefix.size(); ++i) {
				if (std::tolower(static_cast<unsigned char>(a_s[i])) != a_prefix[i]) {
					return false;
				}
			}
			return true;
		}
	}

	// Annotation text formats, same as the Skyrim mod:
	//   animmotion <x> <y> <z>     cumulative root translation (game units) at the annotation time
	//   animrotation <yawDegrees>  cumulative root yaw at the annotation time
	inline std::variant<std::monostate, Translation, Rotation> ParseAnnotation(const hk::Annotation& a_annotation)
	{
		constexpr std::string_view motionPrefix = "animmotion ";
		constexpr std::string_view rotationPrefix = "animrotation ";

		const char* raw = a_annotation.text.c_str();
		if (!raw) {
			return {};
		}

		std::string_view text = detail::skip_ws(raw);

		if (detail::starts_with_ci(text, motionPrefix)) {
			text.remove_prefix(motionPrefix.size());

			Vec3 t;
			if (!detail::read_float(text, t.x) || !detail::read_float(text, t.y) || !detail::read_float(text, t.z)) {
				logger::warn("Malformed annotation \"{}\" at {}s, ignored", raw, a_annotation.time);
				return {};
			}
			return Translation{ a_annotation.time, t };
		}

		if (detail::starts_with_ci(text, rotationPrefix)) {
			text.remove_prefix(rotationPrefix.size());

			float yawDegrees = 0.0f;
			if (!detail::read_float(text, yawDegrees)) {
				logger::warn("Malformed annotation \"{}\" at {}s, ignored", raw, a_annotation.time);
				return {};
			}

			return Rotation{ a_annotation.time, yawDegrees * std::numbers::pi_v<float> / 180.0f };
		}

		return {};
	}
}
