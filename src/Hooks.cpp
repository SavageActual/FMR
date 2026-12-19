#include "Hooks.h"

#include "AnimMotionData.h"
#include "Motion.h"
#include "Offsets.h"

namespace amr::hooks
{
	namespace
	{
		namespace off = amr::offsets;

		template <class T>
		T read(const void* a_base, std::size_t a_offset) noexcept
		{
			T value;
			std::memcpy(&value, static_cast<const std::byte*>(a_base) + a_offset, sizeof(T));
			return value;
		}

		std::string MakeKey(std::string_view a_name)
		{
			std::string key{ a_name };
			std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return key;
		}

		const char* NodeName(const void* a_clip) noexcept
		{
			return read<hk::StringPtr>(a_clip, off::kNode_name).c_str();
		}

		const char* AnimationName(const void* a_clip) noexcept
		{
			return read<hk::StringPtr>(a_clip, off::kClip_animationName).c_str();
		}

		const hk::Animation* BoundAnimation(const void* a_clip) noexcept
		{
			const auto binding = read<const void*>(a_clip, off::kClip_binding);
			return binding ? read<const hk::Animation*>(binding, off::kBinding_animation) : nullptr;
		}

		const void* ContextCharacter(const void* a_context) noexcept
		{
			return a_context ? read<const void*>(a_context, off::kContext_character) : nullptr;
		}

		// BSAnimationGraphManager -> active BShkbAnimationGraph -> embedded hkbCharacter.
		// That is the same hkbCharacter the behaviour graph passes in hkbContext.
		const void* ManagerCharacter(const void* a_manager) noexcept
		{
			if (!a_manager) {
				return nullptr;
			}

			const auto flags = read<std::uint32_t>(a_manager, off::kMgr_graphsFlags);
			const auto size = read<std::uint32_t>(a_manager, off::kMgr_graphsSize);
			const auto active = read<std::uint32_t>(a_manager, off::kMgr_activeGraph);
			if (active >= size) {
				return nullptr;
			}

			const auto* data = (flags & 0x80000000u) ?
			                       reinterpret_cast<const void* const*>(static_cast<const std::byte*>(a_manager) + off::kMgr_graphsData) :
			                       read<const void* const*>(a_manager, off::kMgr_graphsData);
			const void* graph = data ? data[active] : nullptr;

			return graph ? static_cast<const std::byte*>(graph) + off::kGraph_character : nullptr;
		}

		// One 0x30-byte entry of Bethesda's active-clip list; the clip generator's name is at +0x08.
		const RE::BSFixedString& EntryClipName(const void* a_entry) noexcept
		{
			static_assert(sizeof(RE::BSFixedString) == 0x8);
			return *reinterpret_cast<const RE::BSFixedString*>(static_cast<const std::byte*>(a_entry) + 0x8);
		}

		// Stand-in for clips that have annotations but no AnimTextData entry. The engine only reads
		// the motion container counts (+0x10, +0x20: zero means "no vanilla motion") and the
		// duration (+0x30) from it inside ProcessMotion, and our sampler hooks run first anyway.
		struct alignas(16) FakeMotionData
		{
			std::byte bytes[0x40]{};

			void SetDuration(float a_duration) noexcept { std::memcpy(bytes + off::kMotion_duration, &a_duration, sizeof(float)); }
		};

		alignas(16) std::byte g_fakeClipData[0x40]{};

		// Every character instance playing an animation with custom motion data.
		class Registry
		{
		public:
			static Registry& Get()
			{
				static Registry singleton;
				return singleton;
			}

			AnimMotionData* Find(const void* a_character, const std::string& a_key)
			{
				const auto charIt = data.find(a_character);
				if (charIt == data.end()) {
					return nullptr;
				}
				const auto clipIt = charIt->second.find(a_key);
				return clipIt != charIt->second.end() ? &clipIt->second : nullptr;
			}

			AnimMotionData& Set(const void* a_character, const std::string& a_key, AnimMotionData&& a_data)
			{
				return data[a_character][a_key] = std::move(a_data);
			}

			void Remove(const void* a_character, const std::string& a_key)
			{
				const auto charIt = data.find(a_character);
				if (charIt == data.end()) {
					return;
				}
				charIt->second.erase(a_key);
				if (charIt->second.empty()) {
					data.erase(charIt);
				}
			}

			FakeMotionData& Fake(const hk::Animation* a_animation) { return fakes[a_animation]; }

			std::mutex lock;

			// Clip generators that activated before their animation finished streaming in.
			std::unordered_map<const void*, const void*> pending;  // clip -> character
			std::atomic<std::size_t>                     pendingCount{ 0 };

		private:
			std::map<const void*, std::map<std::string, AnimMotionData>> data;
			std::unordered_map<const hk::Animation*, FakeMotionData>     fakes;  // never erased: pointers stay valid
		};

		// Reads the annotations of the clip's bound animation. Caller holds Registry::lock.
		void Register(Registry& a_registry, const void* a_clip, const void* a_character, const hk::Animation* a_animation)
		{
			const auto key = MakeKey(NodeName(a_clip) ? NodeName(a_clip) : "");

			if (auto existing = a_registry.Find(a_character, key); existing && existing->animation == a_animation) {
				// Activation is multithreaded; count how many times this clip is live
				existing->activeCount++;
				return;
			}

			AnimMotionData motion{ a_animation };

			for (const auto& track : a_animation->annotationTracks) {
				for (const auto& annotation : track.annotations) {
					auto parsed = ParseAnnotation(annotation);
					if (const auto t = std::get_if<Translation>(&parsed)) {
						motion.Add(*t);
					} else if (const auto r = std::get_if<Rotation>(&parsed)) {
						motion.Add(*r);
					}
				}

				// As in the original: only annotations from one track are supported
				if (motion.HasMotion()) {
					break;
				}
			}

			if (!motion.HasMotion()) {
				// A previous animation under this clip name may still be recorded
				a_registry.Remove(a_character, key);
				return;
			}

			motion.SortListsByTime();

			const char* animName = AnimationName(a_clip) ? AnimationName(a_clip) : "?";

			if (!motion.translationList.empty() && motion.translationList.back().time != a_animation->duration) {
				logger::warn("Animation={} of hkbCharacter=0x{:X} ends at {}, while custom translation ends at {}",
					animName, reinterpret_cast<std::uintptr_t>(a_character), a_animation->duration, motion.translationList.back().time);
			}
			if (!motion.rotationList.empty() && motion.rotationList.back().time != a_animation->duration) {
				logger::warn("Animation={} of hkbCharacter=0x{:X} ends at {}, while custom rotation ends at {}",
					animName, reinterpret_cast<std::uintptr_t>(a_character), a_animation->duration, motion.rotationList.back().time);
			}

			logger::debug("Clip {} ({}) on hkbCharacter=0x{:X}: {} translation and {} rotation keys",
				key, animName, reinterpret_cast<std::uintptr_t>(a_character), motion.translationList.size(), motion.rotationList.size());

			a_registry.Set(a_character, key, std::move(motion));
		}

		// ------------------------------------------------------------------------------------
		// hkbClipGenerator virtuals
		// ------------------------------------------------------------------------------------

		using Activate_t = void (*)(void*, const void*);
		using Update_t = void (*)(void*, const void*, float);
		using Deactivate_t = void (*)(void*, const void*);

		Activate_t   g_activate = nullptr;
		Update_t     g_update = nullptr;
		Deactivate_t g_deactivate = nullptr;

		void ClipActivate_Hook(void* a_clip, const void* a_context)
		{
			g_activate(a_clip, a_context);  // binds the animation

			const void* character = ContextCharacter(a_context);
			if (!character) {
				return;
			}

			auto&                  registry = Registry::Get();
			const std::scoped_lock guard{ registry.lock };

			if (const auto animation = BoundAnimation(a_clip)) {
				Register(registry, a_clip, character, animation);
			} else if (registry.pending.emplace(a_clip, character).second) {
				// Animation still streaming in; pick it up in update
				registry.pendingCount.fetch_add(1, std::memory_order_relaxed);
			}
		}

		void ClipUpdate_Hook(void* a_clip, const void* a_context, float a_timestep)
		{
			g_update(a_clip, a_context, a_timestep);

			auto& registry = Registry::Get();
			if (registry.pendingCount.load(std::memory_order_relaxed) == 0) {
				return;  // fast path: nothing waiting
			}

			const std::scoped_lock guard{ registry.lock };

			const auto it = registry.pending.find(a_clip);
			if (it == registry.pending.end()) {
				return;
			}
			if (const auto animation = BoundAnimation(a_clip)) {
				Register(registry, a_clip, it->second, animation);
				registry.pending.erase(it);
				registry.pendingCount.fetch_sub(1, std::memory_order_relaxed);
			}
		}

		void ClipDeactivate_Hook(void* a_clip, const void* a_context)
		{
			if (const void* character = ContextCharacter(a_context)) {
				auto&                  registry = Registry::Get();
				const std::scoped_lock guard{ registry.lock };

				if (registry.pending.erase(a_clip)) {
					registry.pendingCount.fetch_sub(1, std::memory_order_relaxed);
				}

				if (const auto animation = BoundAnimation(a_clip)) {
					const auto key = MakeKey(NodeName(a_clip) ? NodeName(a_clip) : "");
					if (auto motion = registry.Find(character, key); motion && motion->animation == animation) {
						// Erase once deactivated as many times as activated
						if (--motion->activeCount <= 0) {
							registry.Remove(character, key);
						}
					}
				}
			}

			g_deactivate(a_clip, a_context);
		}

		// ------------------------------------------------------------------------------------
		// ProcessMotion call-site hooks (reached through the stubs built in Install)
		// ------------------------------------------------------------------------------------

		using Lookup_t = bool (*)(void*, const void*, const void*, const void*, void**);
		using SampleT_t = void (*)(void*, float, Vec3*);
		using SampleR_t = void (*)(void*, float, Quat*);

		Lookup_t  g_lookup = nullptr;
		SampleT_t g_sampleTranslation = nullptr;
		SampleR_t g_sampleRotation = nullptr;

		AnimMotionData* FindForEntry(Registry& a_registry, const void* a_entry, const void* a_manager)
		{
			const void* character = ManagerCharacter(a_manager);
			if (!character) {
				return nullptr;
			}
			const auto& name = EntryClipName(a_entry);
			return a_registry.Find(character, MakeKey(name.c_str() ? name.c_str() : ""));
		}

		bool ClipDataLookup_Hook(void* a_singleton, const void* a_entry, const void* a_name, const void* a_key2,
			void** a_out, const void* a_manager)
		{
			const bool found = g_lookup(a_singleton, a_entry, a_name, a_key2, a_out);
			if (found && a_out[0] && a_out[1]) {
				return true;
			}

			// No AnimTextData for this clip: if it carries annotations, give it a stand-in so the
			// engine still runs the motion code for it (the Skyrim cache always had an entry).
			auto&                  registry = Registry::Get();
			const std::scoped_lock guard{ registry.lock };

			const auto motion = FindForEntry(registry, a_entry, a_manager);
			if (!motion || !motion->HasMotion()) {
				return found;
			}

			auto& fake = registry.Fake(motion->animation);
			fake.SetDuration(motion->animation->duration);

			a_out[0] = g_fakeClipData;
			a_out[1] = fake.bytes;
			return true;
		}

		template <class T>
		std::size_t FindSegment(const std::vector<Motion<T>>& a_list, float a_time, float& a_progress)
		{
			// a_time already clamped to [0, last.time]; returns 1-based index as in the original
			for (std::size_t segIndex = 1; segIndex <= a_list.size(); ++segIndex) {
				const float segTime = a_list[segIndex - 1].time;
				if (a_time <= segTime) {
					const float prevTime = segIndex > 1 ? a_list[segIndex - 2].time : 0.0f;
					const float duration = segTime - prevTime;
					a_progress = duration > std::numeric_limits<float>::epsilon() ? (a_time - prevTime) / duration : 1.0f;
					return segIndex;
				}
			}
			a_progress = 1.0f;
			return a_list.size();
		}

		void SampleTranslation_Hook(void* a_motion, float a_time, Vec3* a_out, const void* a_entry, const void* a_manager)
		{
			{
				auto&                  registry = Registry::Get();
				const std::scoped_lock guard{ registry.lock };

				const auto motion = FindForEntry(registry, a_entry, a_manager);
				if (motion && !motion->translationList.empty()) {
					const auto& list = motion->translationList;
					const float time = std::clamp(a_time, 0.0f, list.back().time);

					float      progress = 1.0f;
					const auto segIndex = FindSegment(list, time, progress);

					const Vec3& cur = list[segIndex - 1].delta;
					const Vec3  prev = segIndex > 1 ? list[segIndex - 2].delta : Vec3{};

					a_out->x = cur.x * progress + prev.x * (1.0f - progress);
					a_out->y = cur.y * progress + prev.y * (1.0f - progress);
					a_out->z = cur.z * progress + prev.z * (1.0f - progress);
					return;
				}
			}

			g_sampleTranslation(a_motion, a_time, a_out);  // vanilla AnimTextData motion (or none)
		}

		void SampleRotation_Hook(void* a_motion, float a_time, Quat* a_out, const void* a_entry, const void* a_manager)
		{
			{
				auto&                  registry = Registry::Get();
				const std::scoped_lock guard{ registry.lock };

				const auto motion = FindForEntry(registry, a_entry, a_manager);
				if (motion && !motion->rotationList.empty()) {
					const auto& list = motion->rotationList;
					const float time = std::clamp(a_time, 0.0f, list.back().time);

					float      progress = 1.0f;
					const auto segIndex = FindSegment(list, time, progress);

					// Interpolating the angle rather than slerping quaternions keeps the turn
					// direction for steps of 180 degrees or more (e.g. 360 in two keys).
					const float cur = list[segIndex - 1].delta;
					const float prev = segIndex > 1 ? list[segIndex - 2].delta : 0.0f;

					*a_out = YawToQuat(cur * progress + prev * (1.0f - progress));
					return;
				}
			}

			g_sampleRotation(a_motion, a_time, a_out);
		}

		// ------------------------------------------------------------------------------------
		// Installation
		// ------------------------------------------------------------------------------------

		bool CheckCall(std::uintptr_t a_base, std::uintptr_t a_site, std::uintptr_t a_expectedTarget)
		{
			const auto* p = reinterpret_cast<const std::uint8_t*>(a_base + a_site);
			if (p[0] != 0xE8) {
				logger::critical("Unexpected code at Fallout4.exe+0x{:X} (not a call). Is another plugin hooking it?", a_site);
				return false;
			}
			std::int32_t rel;
			std::memcpy(&rel, p + 1, sizeof(rel));
			const auto target = a_base + a_site + 5 + static_cast<std::intptr_t>(rel);
			if (target != a_base + a_expectedTarget) {
				// Another plugin may already have redirected this call. Chaining would need its target
				// to keep the original register state, so refuse rather than guess.
				logger::critical("Call at Fallout4.exe+0x{:X} goes to 0x{:X}, expected Fallout4.exe+0x{:X}. Another plugin hooks it.",
					a_site, target, a_expectedTarget);
				return false;
			}
			return true;
		}

		bool CheckVfunc(std::uintptr_t a_base, std::size_t a_slot, std::uintptr_t a_expected)
		{
			const auto* vtbl = reinterpret_cast<const std::uintptr_t*>(a_base + off::hkbClipGenerator_vtbl);
			if (vtbl[a_slot] != a_base + a_expected) {
				logger::critical("hkbClipGenerator vtable slot {} is 0x{:X}, expected Fallout4.exe+0x{:X}",
					a_slot, vtbl[a_slot], a_expected);
				return false;
			}
			return true;
		}

		void* WriteStub(F4SE::Trampoline& a_trampoline, std::span<const std::uint8_t> a_code, const void* a_target)
		{
			auto* mem = static_cast<std::uint8_t*>(a_trampoline.allocate(a_code.size() + sizeof(std::uintptr_t)));
			std::memcpy(mem, a_code.data(), a_code.size());
			const auto target = reinterpret_cast<std::uintptr_t>(a_target);
			std::memcpy(mem + a_code.size(), &target, sizeof(target));
			return mem;
		}

		// For the four sampler calls: (rcx = motion, xmm1 = time, r8 = out) as the game set them up;
		// we add r9 = rbx (active-clip entry) and a 5th stack argument = [rbp+0xF0] (graph manager).
		constexpr std::uint8_t kSamplerStub[] = {
			0x48, 0x83, 0xEC, 0x28,                    // sub  rsp, 28h
			0x4C, 0x8B, 0xCB,                          // mov  r9, rbx
			0x48, 0x8B, 0x85, 0xF0, 0x00, 0x00, 0x00,  // mov  rax, [rbp+0F0h]
			0x48, 0x89, 0x44, 0x24, 0x20,              // mov  [rsp+20h], rax
			0xFF, 0x15, 0x05, 0x00, 0x00, 0x00,        // call [rip+5]
			0x48, 0x83, 0xC4, 0x28,                    // add  rsp, 28h
			0xC3                                       // ret
		};                                             // dq   hook

		// For the lookup call (4 register args + out pointer at [rsp+20h]): copies the out pointer
		// to the new frame and adds the graph manager as a 6th argument.
		constexpr std::uint8_t kLookupStub[] = {
			0x48, 0x83, 0xEC, 0x38,                    // sub  rsp, 38h
			0x48, 0x8B, 0x44, 0x24, 0x60,              // mov  rax, [rsp+60h]   ; caller's [rsp+20h]
			0x48, 0x89, 0x44, 0x24, 0x20,              // mov  [rsp+20h], rax
			0x48, 0x8B, 0x85, 0xF0, 0x00, 0x00, 0x00,  // mov  rax, [rbp+0F0h]
			0x48, 0x89, 0x44, 0x24, 0x28,              // mov  [rsp+28h], rax
			0xFF, 0x15, 0x05, 0x00, 0x00, 0x00,        // call [rip+5]
			0x48, 0x83, 0xC4, 0x38,                    // add  rsp, 38h
			0xC3                                       // ret
		};                                             // dq   hook
	}

	bool Install()
	{
		const auto base = REL::Module::get().base();

		// Verify every site before touching anything
		const bool ok =
			CheckCall(base, off::ProcessMotion_lookupCall, off::ClipDataLookup) &&
			CheckCall(base, off::ProcessMotion_trans1Call, off::SampleTranslation) &&
			CheckCall(base, off::ProcessMotion_trans2Call, off::SampleTranslation) &&
			CheckCall(base, off::ProcessMotion_rot1Call, off::SampleRotation) &&
			CheckCall(base, off::ProcessMotion_rot2Call, off::SampleRotation) &&
			CheckVfunc(base, off::kActivateSlot, off::hkbClipGenerator_activate) &&
			CheckVfunc(base, off::kActivateSlot + 1, 0x18AAE20) &&  // update
			CheckVfunc(base, off::kDeactivateSlot, off::hkbClipGenerator_deactivate);
		if (!ok) {
			return false;
		}

		g_lookup = reinterpret_cast<Lookup_t>(base + off::ClipDataLookup);
		g_sampleTranslation = reinterpret_cast<SampleT_t>(base + off::SampleTranslation);
		g_sampleRotation = reinterpret_cast<SampleR_t>(base + off::SampleRotation);

		F4SE::AllocTrampoline(512);
		auto& trampoline = F4SE::GetTrampoline();

		const auto lookupStub = WriteStub(trampoline, kLookupStub, reinterpret_cast<const void*>(&ClipDataLookup_Hook));
		const auto transStub = WriteStub(trampoline, kSamplerStub, reinterpret_cast<const void*>(&SampleTranslation_Hook));
		const auto rotStub = WriteStub(trampoline, kSamplerStub, reinterpret_cast<const void*>(&SampleRotation_Hook));

		trampoline.write_call<5>(base + off::ProcessMotion_lookupCall, reinterpret_cast<std::uintptr_t>(lookupStub));
		trampoline.write_call<5>(base + off::ProcessMotion_trans1Call, reinterpret_cast<std::uintptr_t>(transStub));
		trampoline.write_call<5>(base + off::ProcessMotion_trans2Call, reinterpret_cast<std::uintptr_t>(transStub));
		trampoline.write_call<5>(base + off::ProcessMotion_rot1Call, reinterpret_cast<std::uintptr_t>(rotStub));
		trampoline.write_call<5>(base + off::ProcessMotion_rot2Call, reinterpret_cast<std::uintptr_t>(rotStub));

		REL::Relocation<std::uintptr_t> vtbl{ REL::Offset(off::hkbClipGenerator_vtbl) };
		g_activate = reinterpret_cast<Activate_t>(vtbl.write_vfunc(off::kActivateSlot, &ClipActivate_Hook));
		g_update = reinterpret_cast<Update_t>(vtbl.write_vfunc(off::kActivateSlot + 1, &ClipUpdate_Hook));
		g_deactivate = reinterpret_cast<Deactivate_t>(vtbl.write_vfunc(off::kDeactivateSlot, &ClipDeactivate_Hook));

		logger::info("Hooks installed (trampoline used {} bytes)", trampoline.allocated_size());
		return true;
	}
}
