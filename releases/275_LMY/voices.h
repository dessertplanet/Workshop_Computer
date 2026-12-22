// Dream Chord: the sound of the four voices.
//
// This is the 48kHz audio code. It runs in ComputerCard's audio interrupt,
// which must finish in about 20 microseconds, so it only uses integer maths and
// a sine lookup table. Everything slow (the players' decisions) happens on the
// other core; this code just plays what it is told.
//
// Each voice has one phase accumulator running at the note's lowest octave.
// The home octave is that phase doubled and the octave above is it doubled
// again, so the three octaves of a note are locked together and an octave
// crossfade never drifts in and out of phase.
//
// Nothing here depends on the Pico SDK, so host/ can test it on a computer.

#pragma once
#include <cmath>
#include <cstdint>
#include "dream_chord.h"

namespace dream {

class Voices
{
public:
	// Gains for each voice's three octaves, written by the players' core.
	// 65536 means full level. Plain 32-bit writes are atomic on the RP2040,
	// so the audio core always sees a whole value.
	volatile int32_t targetGain[kVoices][3];   // [voice][0 = octave below, 1 = home, 2 = octave above]

	Voices()
	{
		// 512-point sine table at full 16-bit range. Built once at start-up,
		// so the slow sin() here doesn't matter.
		for (int i = 0; i < kTableSize; i++)
			sine[i] = int16_t(lround(32767.0 * sin(2.0 * 3.14159265358979 * i / kTableSize)));

		for (int v = 0; v < kVoices; v++)
		{
			// Phase increment for the octave below this note (half its
			// root-position frequency): 2^32 * frequency / sample rate.
			double lowestHz = kRootHz * kRatio[v] / kRatio[0] / 2.0;
			increment[v] = uint32_t(4294967296.0 * lowestHz / kSampleRate + 0.5);
			phase[v] = 0;
			for (int o = 0; o < 3; o++) { gain[v][o] = 0; targetGain[v][o] = 0; }
		}
	}

	// Advance every voice by one sample and work out its output value, in
	// the jacks' units (-2048..2047, with full level at +-kOutputPeak).
	void Process(int32_t out[kVoices])
	{
		for (int v = 0; v < kVoices; v++)
		{
			phase[v] += increment[v];

			// Glide each gain towards its target over about a millisecond, so
			// the players' 1000-times-a-second updates don't make a zipper noise.
			// Rounding away from zero makes sure a gain really reaches zero.
			int32_t mixed = 0;
			for (int o = 0; o < 3; o++)
			{
				int32_t diff = targetGain[v][o] - gain[v][o];
				gain[v][o] += diff > 0 ? (diff + 63) >> 6 : -((-diff + 63) >> 6);
				if (gain[v][o] == 0) continue;   // silent octave: skip the lookup

				// Octave o plays at 2^o times the lowest octave's phase.
				int32_t s = Sine(phase[v] << o);
				// s is +-32767 and gain/4 at most 16384, so this fits easily in 32 bits.
				mixed += s * (gain[v][o] >> 2);
			}
			// mixed / 2^14 is the voice at +-32767 for full level; scale that to
			// the jacks. Two octaves at once never add above full level,
			// because the players' code trims the gains (see MixFor in players.h).
			out[v] = ((mixed >> 14) * kOutputPeak) >> 15;
		}
	}

private:
	static constexpr int kTableSize = 512;
	int16_t sine[kTableSize];
	uint32_t phase[kVoices];
	uint32_t increment[kVoices];
	int32_t gain[kVoices][3];

	// Sine lookup with linear interpolation between table points.
	// The top 9 bits of the phase pick the table entry; the next 16 the blend.
	int32_t Sine(uint32_t p) const
	{
		uint32_t index = p >> 23;
		int32_t frac = int32_t((p >> 7) & 0xFFFF);
		int32_t a = sine[index];
		int32_t b = sine[(index + 1) & (kTableSize - 1)];
		return a + (((b - a) * frac) >> 16);
	}
};

}  // namespace dream
