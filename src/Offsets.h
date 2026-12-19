#pragma once

// Fallout4.exe 1.10.163 (Steam, 65,503,104 bytes). All values are RVAs / struct offsets found by
// disassembling the game and cross-checked against Havok's own hkClass reflection tables.

namespace amr::offsets
{
	// --- Havok 2014 (FO4) -------------------------------------------------------------------
	inline constexpr std::uintptr_t hkbClipGenerator_vtbl = 0x2DCE288;  // RTTI .?AVhkbClipGenerator@@
	inline constexpr std::size_t    kActivateSlot = 7;                  // activate(const hkbContext&)
	inline constexpr std::size_t    kDeactivateSlot = 10;               // deactivate(const hkbContext&)
	inline constexpr std::uintptr_t hkbClipGenerator_activate = 0x18AA790;
	inline constexpr std::uintptr_t hkbClipGenerator_deactivate = 0x18AB260;

	// hkbNode / hkbClipGenerator members (verified via hkClassMember table)
	inline constexpr std::size_t kNode_name = 0x38;              // hkStringPtr
	inline constexpr std::size_t kClip_animationName = 0x90;     // hkStringPtr
	inline constexpr std::size_t kClip_binding = 0xE8;           // hkRefPtr<hkaAnimationBinding>
	inline constexpr std::size_t kBinding_animation = 0x18;      // hkRefPtr<hkaAnimation>
	inline constexpr std::size_t kContext_character = 0x0;       // hkbContext::m_character

	// --- Bethesda motion code ---------------------------------------------------------------
	// Actor root-motion accumulator (FO4 counterpart of Skyrim Character::ProcessMotionData).
	// Called by MovementHandlerAgentAnimationDriven. rbp is its frame pointer throughout and
	// [rbp+0xF0] holds the BSAnimationGraphManager smart pointer; rbx walks the 0x30-byte
	// active-clip entries.
	inline constexpr std::uintptr_t ProcessMotion = 0x800740;
	inline constexpr std::uintptr_t ProcessMotion_lookupCall = 0x80096B;   // call ClipData lookup
	inline constexpr std::uintptr_t ProcessMotion_trans1Call = 0x800A40;   // translation @ prevTime
	inline constexpr std::uintptr_t ProcessMotion_trans2Call = 0x800A52;   // translation @ curTime
	inline constexpr std::uintptr_t ProcessMotion_rot1Call = 0x800AE2;     // rotation @ prevTime
	inline constexpr std::uintptr_t ProcessMotion_rot2Call = 0x800AF3;     // rotation @ curTime
	inline constexpr std::int32_t   kProcessMotion_mgrRbpOffset = 0xF0;

	inline constexpr std::uintptr_t ClipDataLookup = 0x160EA00;         // AnimationClipDataSingleton
	inline constexpr std::uintptr_t SampleTranslation = 0x1610600;      // (motion, time, NiPoint3*)
	inline constexpr std::uintptr_t SampleRotation = 0x1610650;         // (motion, time, NiQuaternion*)

	// BSAnimationGraphManager
	inline constexpr std::size_t kMgr_graphsFlags = 0x40;  // BSTSmallArray: bit31 = inline storage
	inline constexpr std::size_t kMgr_graphsData = 0x48;
	inline constexpr std::size_t kMgr_graphsSize = 0x50;
	inline constexpr std::size_t kMgr_activeGraph = 0xD8;

	// BShkbAnimationGraph
	inline constexpr std::size_t kGraph_character = 0x1C8;  // embedded hkbCharacter

	// Motion data object returned by the lookup (Bethesda MotionDataContainer at +0x08)
	inline constexpr std::size_t kMotion_duration = 0x30;
}
