# Animation Motion Revolution — Fallout 4 port

F4SE plugin for **Fallout 4 1.10.163** (pre-next-gen). It ports
[alexsylex/AnimationMotionRevolution](https://github.com/alexsylex/AnimationMotionRevolution) (Skyrim SE/AE).

Animations can carry their own root motion in HKX annotations, so you don't need to regenerate
`Meshes\AnimTextData` for them:

```
<time> animmotion <x> <y> <z>     cumulative root translation (game units) at that time
<time> animrotation <yawDegrees>  cumulative root yaw (degrees) at that time
```

Example: a 360° turn over 1.5 s is `0.75 animrotation 180` and `1.5 animrotation 360`. Translation and
rotation keys can be mixed, but they must all be in **one** annotation track, as in the original. As in
Skyrim, motion only applies while the behaviour graph is animation-driven, so actors must be in an
animation-driven or rotation-allowed state (for example attacks that already move the actor).

## How it hooks Fallout4.exe 1.10.163

| Skyrim (original) | Fallout 4 (this port) |
|---|---|
| `hkbClipGenerator::Activate` mid-function hook | vtable `0x2DCE288` slot 7 (`activate`), post-call |
| `hkbClipGenerator::Deactivate` mid-function hook | vtable slot 10 (`deactivate`), pre-call |
| — | vtable slot 8 (`update`): picks up clips whose animation was still streaming in at activate |
| `Character::ProcessMotionData` → `ProcessTranslationData` ×2, `ProcessRotationData` ×2 | `0x800740` (actor root-motion accumulator): calls at `+0x300`, `+0x312` (translation) and `+0x3A2`, `+0x3B3` (rotation) |
| — | `0x800740 + 0x22B` (AnimTextData clip lookup): if an annotated clip has **no** AnimTextData entry, a stand-in is supplied so its motion still runs |

All Havok offsets were checked against the game's own `hkClass` reflection tables. On load the plugin
checks every call site and vtable slot. If anything differs (another plugin already hooks the same
place, or the exe is a different build), it logs a critical error to
`Documents\My Games\Fallout4\F4SE\AnimationMotionRevolution.log` and patches nothing.

### Differences from the Skyrim version

* **Rotation** is interpolated as a yaw angle, not by quaternion slerp. Results match for normal steps,
  and steps of 180° or more (such as 0→180→360) keep a consistent turn direction.
* **Times before 0** are clamped to 0, so the first frame of a clip adds no backward motion.
* **Not ported: the vertical-motion physics override** (`bhkCharacterStateOnGround::SimulateStatePhysics`
  and the `UpdateStateAndMovement` state swap). That code is specific to Skyrim's Havok 2010 character
  controller, and Fallout 4 uses a different (hknp) controller. `z` values are still passed to the engine,
  but grounded actors may not leave the ground from them.

## Requirements

* Fallout 4 1.10.163, F4SE 0.6.23
* Address Library for F4SE Plugins (`version-1-10-163-0.bin`): `F4SE::Init` loads it even though this
  plugin uses raw offsets

## Build

```
git clone --recursive https://github.com/SavageActual/FMR
xmake f -m releasedbg --fallout_f4=y --fallout_f4ng=n --fallout_f4vr=n
xmake
```

Copy `build\windows\x64\releasedbg\AnimationMotionRevolution.dll` and
`dist\Data\F4SE\Plugins\AnimationMotionRevolution.ini` into `Data\F4SE\Plugins\`.

`uLogLevel` in the INI: 0 trace, 1 debug (logs every annotated clip as it activates), 2 info, 3 warning,
4 error (default if the INI is missing), 5 critical.

## Licence

MIT, as the original. Original work © alexsylex.
