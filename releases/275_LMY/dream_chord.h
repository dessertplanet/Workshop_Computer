// Dream Chord: the numbers that define the piece.
//
// Everything musical that is fixed lives here: the chord, its tuning, the
// ranges of the Time control and how loud the voices are. The other files
// read these values, so this is the place to experiment.
//
// Nothing in this file depends on the Pico SDK, so the host tests in host/
// can use it too.

#pragma once
#include <cstdint>

namespace dream {

// ---- The chord --------------------------------------------------------------

// La Monte Young's Dream Chord is G, C, C#, D. In his just-intonation tuning
// the four frequencies are in the ratio 12 : 16 : 17 : 18.
//   G -> C   16/12  a pure fourth
//   C -> C#  17/16  a narrow semitone that beats slowly against its neighbours
//   C# -> D  18/17  another narrow semitone
constexpr int kVoices = 4;
constexpr int kRatio[kVoices] = {12, 16, 17, 18};

// The voice on each jack never changes: Voice 1 (Audio Out 1) is always G,
// Voice 2 (Audio Out 2) is C, Voice 3 (CV Out 1) is C# and Voice 4 (CV Out 2)
// is D. Inversion only changes which octave each one sounds in.
enum Voice { kG = 0, kC = 1, kCSharp = 2, kD = 3 };

// With the Inversion knob at noon the chord is in root position with G at
// G3 = 196 Hz, so the four voices are 196, 261.3, 277.7 and 294 Hz.
constexpr double kRootHz = 196.0;

// Inversion goes eight steps each way from root position. Each step moves one
// note by an octave, so at either end every note has moved two octaves:
// fully left is G1 C2 C#2 D2 (49-73 Hz), fully right is G5 C6 C#6 D6
// (784-1176 Hz).
constexpr float kInversionSteps = 8.0f;
constexpr int kOctaveShift = 2;                 // octaves each way from root position
constexpr int kOctaves = 2 * kOctaveShift + 1;  // octaves a voice can sound in

// ---- Audio ------------------------------------------------------------------

constexpr double kSampleRate = 48000.0;   // ComputerCard's fixed audio rate

// Output level at full Intensity. The jacks swing about +-6V for values of
// +-2048, so 1706 is about +-5V: full Eurorack level with some headroom.
constexpr int32_t kOutputPeak = 1706;

// ---- Intensity --------------------------------------------------------------

// Most of the Intensity knob is where the players come in, so partial chords
// are common: each player has its own entry point somewhere in this window
// and fades in over kEntryFade. Only the top 15% of the knob is sure to have
// all four playing.
constexpr float kEntryLowest = 0.02f;
constexpr float kEntryFade = 0.08f;
constexpr float kAllIn = 0.85f;                      // every player is fully in from here up
constexpr float kEntryHighest = kAllIn - kEntryFade;

// Over the first half of the knob the players that are in play at this level
// (about -9 dB). The second half then raises everyone from here to full,
// while the last players are still coming in.
constexpr float kStagedLevel = 0.35f;

// ---- Time -------------------------------------------------------------------

// The Time knob sets how long a typical player takes to follow a change, on an
// exponential scale, within the range picked by the Z switch.
struct TimeRange { float shortest; float longest; };   // seconds
constexpr TimeRange kMinutes = {20.0f, 1800.0f};   // switch up
constexpr TimeRange kSeconds = {0.2f, 30.0f};      // switch middle
constexpr TimeRange kFast    = {0.005f, 1.0f};     // switch held down

// ---- The players' individuality ---------------------------------------------

// Each player hesitates for up to this fraction of the Time setting before it
// responds...
constexpr float kMaxDelayFraction = 0.25f;
// ...and then takes between these multiples of the Time setting to get there.
constexpr float kGlideShortest = 0.5f;
constexpr float kGlideLongest = 1.5f;

// How far apart the players are allowed to drift depends on the Time setting:
// fully loose at this duration and above...
constexpr float kLooseAt = 2.0f;     // seconds
// ...tightening (on a log scale) to this fraction of the spread at kTightAt.
constexpr float kTightAt = 0.02f;    // seconds
constexpr float kTightSpread = 0.1f;

// The players' personalities (delay, glide speed, entry point) drift slowly.
// A player picks a new value roughly once per Time setting, but never faster
// than every kDriftFastest seconds, so short Time settings don't make the
// entry points (and so the balance of the chord) flutter.
constexpr float kDriftFastest = 3.0f;
constexpr float kDriftSlowest = 600.0f;
// Each new entry point is at most this far from the last one, so the balance
// of the chord only shifts a little at a time.
constexpr float kEntryDriftStep = 0.1f;

}  // namespace dream
