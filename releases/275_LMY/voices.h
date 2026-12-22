// Dream Chord: the sound of the four voices.
//
// This is the 48kHz audio code. It runs in ComputerCard's audio interrupt,
// which must finish in about 20 microseconds, so it only uses integer maths and
// a sine lookup table. Everything slow (the players' decisions) happens on the
// other core; this code just plays what it is told.
//
// Each voice has one phase accumulator running at the note's lowest octave,
// two octaves below root position. Each octave above is that phase doubled
// again (a left shift), so the five octaves of a note are locked together and
// an octave crossfade never drifts in and out of phase.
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
	// Gains for each voice's five octaves, written by the players' core.
	// 65536 means full level. Plain 32-bit writes are atomic on the RP2040,
	// so the audio core always sees a whole value.
	volatile int32_t targetGain[kVoices][kOctaves];   // [voice][0 = two octaves down .. 2 = root position .. 4 = two up]

	Voices()
	{
		// 512-point sine table at full 16-bit range. Built once at start-up,
		// so the slow sin() here doesn't matter. Each entry also carries the
		// step to the next entry, so a lookup with interpolation needs only
		// one memory read: value in the top 16 bits, step in the bottom 16.
		// (No temporary array: this runs on main()'s small stack.)
		for (int i = 0; i < kTableSize; i++)
		{
			int32_t value = SineAt(i), step = SineAt(i + 1) - value;
			table[i] = int32_t(uint32_t(uint16_t(int16_t(value))) << 16 | uint16_t(int16_t(step)));
		}

		for (int v = 0; v < kVoices; v++)
		{
			// Phase increment for this note two octaves down (a quarter of
			// its root-position frequency): 2^32 * frequency / sample rate.
			double lowestHz = kRootHz * kRatio[v] / kRatio[0] / double(1 << kOctaveShift);
			increment[v] = uint32_t(4294967296.0 * lowestHz / kSampleRate + 0.5);
			phase[v] = 0;
			for (int o = 0; o < kOctaves; o++) { gain[v][o] = 0; targetGain[v][o] = 0; }
		}
	}

	// Advance every voice by one sample and work out its output value, in
	// the jacks' units (-2048..2047, with full level at +-kOutputPeak).
	void Process(int32_t out[kVoices])
	{
		// Glide the gains towards their targets over about a millisecond, so
		// the players' 1000-times-a-second updates don't make a zipper noise.
		// To keep every sample's work small, each sample glides just one
		// voice's gains, taking the four voices in turn (so each voice moves
		// 1/16 of the way every 4 samples: about the same as 1/64 every
		// sample). Rounding away from zero makes sure a gain really reaches zero.
		{
			int v = smoothNext;
			smoothNext = (smoothNext + 1) & (kVoices - 1);
			for (int o = 0; o < kOctaves; o++)
			{
				int32_t diff = targetGain[v][o] - gain[v][o];
				gain[v][o] += diff > 0 ? (diff + 15) >> 4 : -((-diff + 15) >> 4);
			}
		}

		for (int v = 0; v < kVoices; v++)
		{
			phase[v] += increment[v];

			int32_t mixed = 0;
			for (int o = 0; o < kOctaves; o++)
			{
				if (gain[v][o] == 0) continue;   // silent octave: skip the lookup

				// Octave o plays at 2^o times the lowest octave's phase.
				int32_t s = Sine(phase[v] << o);
				// s is +-32767 and gain/4 at most 16384. Only two or three
				// octaves sound at once and their gains add up to well under
				// 2, so the sum fits easily in 32 bits.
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
	static_assert((kVoices & (kVoices - 1)) == 0, "the gain glide takes voices in turn with a bit mask");
	int32_t table[kTableSize];   // value << 16 | step to the next value
	int smoothNext = 0;
	uint32_t phase[kVoices];
	uint32_t increment[kVoices];
	int32_t gain[kVoices][kOctaves];

	// Table entry i (wrapping round), before packing.
	static int32_t SineAt(int i)
	{
		return int32_t(lround(32767.0 * sin(2.0 * 3.14159265358979 * (i % kTableSize) / kTableSize)));
	}

	// Sine lookup with linear interpolation between table points.
	// The top 9 bits of the phase pick the table entry; the next 16 the blend.
	int32_t Sine(uint32_t p) const
	{
		int32_t entry = table[p >> 23];
		int32_t value = entry >> 16;          // top half, with its sign
		int32_t step = int16_t(entry);        // bottom half, with its sign
		int32_t frac = int32_t((p >> 7) & 0xFFFF);
		return value + ((step * frac) >> 16);
	}
};

}  // namespace dream
