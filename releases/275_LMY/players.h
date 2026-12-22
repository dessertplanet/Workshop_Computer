// Dream Chord: the four players.
//
// Each of the four voices is played by a "player" who follows the Intensity
// and Inversion knobs the way a musician follows a conductor: not exactly.
// Every player
//   - hesitates for its own reaction delay before responding,
//   - then glides to the new position at its own speed, with an eased start
//     and finish, and
//   - comes in at its own point on the Intensity knob (anywhere up to 85%
//     of the way, so fewer than four are often playing).
// Those three traits drift slowly and independently for each player, so no
// player is reliably first and the same gesture never plays out the same way
// twice. How far apart the players are allowed to be depends on the Time
// setting: loose at long settings, almost together on Fast.
//
// This code runs on the RP2040's second core about 1000 times a second, where
// there is plenty of time to spare, so it uses floating point and plain
// seconds to stay readable. The 48kHz audio code on the first core only ever
// sees the finished results (see voices.h).
//
// Nothing here depends on the Pico SDK, so host/ can test it on a computer.

#pragma once
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include "dream_chord.h"

namespace dream {

constexpr float kPi = 3.14159265f;

inline float Clamp(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

// Smoothstep: an S-shaped 0..1 curve, used for gentle fades.
inline float Smooth01(float x) { x = Clamp(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); }

// ---- Random numbers ---------------------------------------------------------

// A tiny, fast random number generator (xorshift32). The firmware seeds it from
// the RP2040's hardware entropy at start-up, so each power-on is different.
struct Random
{
	uint32_t state = 2463534242u;
	void Seed(uint32_t s) { state = s ? s : 2463534242u; }
	uint32_t Next() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; }
	// Uniform random number between lo and hi.
	float Between(float lo, float hi) { return lo + (hi - lo) * float(Next() >> 8) * (1.0f / 16777216.0f); }
};

// ---- Smoothing --------------------------------------------------------------

// Fraction of the remaining distance a one-pole smoother covers in dt seconds
// when its time constant is tau seconds. This is the classic "slew" or
// "lag" used everywhere below.
inline float SmoothingStep(float dt, float tau)
{
	if (tau <= dt * 0.01f) return 1.0f;   // effectively instant
	return 1.0f - expf(-dt / tau);
}

// A glide: two smoothers in a row. One smoother on its own jumps off the mark
// at full speed; two in a row start gently, speed up, then ease into place,
// which sounds more like a player than a machine.
struct Glide
{
	float first = 0.0f, value = 0.0f;
	void Reset(float v) { first = value = v; }
	// glideTime is roughly how long it takes to get 95% of the way there.
	void Follow(float target, float glideTime, float dt)
	{
		// Two smoothers in a row get 95% of the way in about 4.74 time constants.
		float step = SmoothingStep(dt, glideTime * (1.0f / 4.74f));
		first += (target - first) * step;
		value += (first - value) * step;
	}
};

// One of a player's traits, drifting slowly between random values. Now and then
// it picks a new value to head for, and glides there gradually.
struct Drift
{
	float value = 0.0f, heading = 0.0f, untilNext = 0.0f;
	void Reset(float v) { value = heading = v; untilNext = 0.0f; }
	// period: roughly how often to pick a new value, in seconds.
	// Returns true when it is time for the caller to pick a new heading.
	bool Update(float period, float dt)
	{
		value += (heading - value) * SmoothingStep(dt, period * 0.5f);
		untilNext -= dt;
		return untilNext <= 0.0f;
	}
};

// ---- What the knobs said, and when -----------------------------------------

// The controls as the players see them, already scaled to useful units.
struct Controls
{
	float intensity = 0.0f;   // 0 (silent) .. 1 (full)
	float inversion = 0.0f;   // -8 (two octaves down) .. 0 (root position) .. +8 (two octaves up)
	float time = 0.5f;        // Time knob, 0..1
	int range = 1;            // 0 = Minutes (switch up), 1 = Seconds (middle), 2 = Fast (held down)
};

// A record of recent Intensity and Inversion knob positions, so that each
// player can respond to where the knobs were a moment ago: that is the
// player's reaction delay. A reaction delay can be up to a quarter of the Time
// setting (over seven minutes), so rather than storing every millisecond the
// spacing between entries stretches to fit the longest delay currently needed.
// Each entry is stamped with its time, so delays stay correct even when the
// spacing changes.
class KnobHistory
{
public:
	static constexpr int kSize = 2048;

	void Reset(uint32_t now, float intensity, float inversion)
	{
		count = 0; head = 0;
		Push(now, intensity, inversion);
	}

	// Record the knobs if it has been at least `spacing` seconds since the last entry.
	void Record(uint32_t now, float intensity, float inversion, float spacingSeconds)
	{
		uint32_t spacing = uint32_t(spacingSeconds * float(kSampleRate));
		if (now - Newest().when >= spacing) Push(now, intensity, inversion);
	}

	// Where were the knobs `delay` seconds ago? Between entries, blend the two
	// nearest. `nowIntensity`/`nowInversion` are the knobs right now, which are
	// newer than any entry.
	void Lookup(uint32_t now, float delay, float nowIntensity, float nowInversion,
	            float &intensity, float &inversion) const
	{
		float age = delay * float(kSampleRate);           // in samples
		float newestAge = float(now - Newest().when);
		if (age <= newestAge)
		{
			// Between the newest entry and the present moment.
			float t = newestAge > 0.0f ? age / newestAge : 0.0f;
			intensity = nowIntensity + (Newest().intensity - nowIntensity) * t;
			inversion = nowInversion + (Newest().inversion - nowInversion) * t;
			return;
		}
		if (age >= float(now - At(0).when))
		{
			// Older than anything remembered: use the oldest entry.
			intensity = At(0).intensity; inversion = At(0).inversion;
			return;
		}
		// Binary search for the two entries either side of that age.
		int lo = 0, hi = count - 1;   // At(lo) is older than `age`, At(hi) is newer
		while (hi - lo > 1)
		{
			int mid = (lo + hi) / 2;
			if (float(now - At(mid).when) > age) lo = mid; else hi = mid;
		}
		float ageLo = float(now - At(lo).when), ageHi = float(now - At(hi).when);
		float t = (ageLo - age) / (ageLo - ageHi);
		intensity = At(lo).intensity + (At(hi).intensity - At(lo).intensity) * t;
		inversion = At(lo).inversion + (At(hi).inversion - At(lo).inversion) * t;
	}

private:
	struct Entry { uint32_t when; float intensity, inversion; };   // `when` counts audio samples
	Entry entries[kSize];
	int count = 0, head = 0;   // head is where the next entry goes

	void Push(uint32_t now, float intensity, float inversion)
	{
		entries[head] = {now, intensity, inversion};
		head = (head + 1) % kSize;
		if (count < kSize) count++;
	}
	// Entry i, counting from the oldest (0) to the newest (count - 1).
	const Entry &At(int i) const { return entries[(head - count + i + kSize) % kSize]; }
	const Entry &Newest() const { return At(count - 1); }
};

// ---- How a player's position becomes sound ----------------------------------

// What one voice should sound like right now: how loud each of its five
// octaves is (0..1), from two octaves below root position to two above.
// Only two neighbouring octaves are ever playing at once: the player is
// crossfading from one to the next.
struct VoiceMix { float octave[kOctaves] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}; };

// How strongly a player's note sounds, given where that player has got to on
// the Intensity knob and where its entry point is.
inline float LevelFor(float intensity, float entry)
{
	// Coming in: a smooth fade starting at this player's entry point.
	float in = Smooth01((intensity - entry) / kEntryFade);
	// Second half of the knob: everybody gets louder together, from the
	// staged level up to full.
	float louder = Smooth01((intensity - 0.5f) / 0.5f);
	return in * (kStagedLevel + (1.0f - kStagedLevel) * louder);
}

// Crossfading two sines an octave apart with an equal-power fade keeps the
// loudness steady, but their peaks can add up: halfway through, the combined
// wave peaks about 24% higher than either alone. This works out exactly how
// high the wave lower*sin(t) + higher*sin(2t) goes, so the level can be
// turned down by just that much and the output never goes above kOutputPeak.
// (The two octaves share one phase accumulator, so their alignment is fixed
// and this peak is exact. See voices.h.)
inline float OctavePairPeak(float lower, float higher)
{
	if (higher <= 0.0f) return lower;
	// The peaks are where the slope lower*cos(t) + 2*higher*cos(2t) is zero.
	// With c = cos(t) that is 4*higher*c^2 + lower*c - 2*higher = 0.
	float root = sqrtf(lower * lower + 32.0f * higher * higher);
	float peak = 0.0f;
	for (float c : {(-lower + root) / (8.0f * higher), (-lower - root) / (8.0f * higher)})
	{
		if (c < -1.0f || c > 1.0f) continue;
		// Height of the wave there: sin(t) * (lower + 2*higher*cos(t)).
		float height = sqrtf(1.0f - c * c) * fabsf(lower + 2.0f * higher * c);
		peak = height > peak ? height : peak;
	}
	return peak;
}

// How many octaves voice v is shifted from root position (-2..+2, continuous)
// when a player has got to `inversion` (-8..+8).
//
// Inversion moves one note per step. Turning right, the lowest note goes up an
// octave first (G), then C, then C#, then D, and then round again: G goes up
// a second octave, then C, C#, D. Turning left, the highest note goes down
// first (D), then C#, then C, then G, and round again. So voice v moves up
// between inversion v and v+1 and again between v+4 and v+5, and down between
// -(4-v) and -(3-v) and again between -(8-v) and -(7-v).
inline float OctaveShift(int voice, float inversion)
{
	float up = Clamp(inversion - float(voice), 0.0f, 1.0f)
	         + Clamp(inversion - float(voice + kVoices), 0.0f, 1.0f);
	float downFrom = float(kVoices - 1 - voice);
	float down = Clamp(-inversion - downFrom, 0.0f, 1.0f)
	           + Clamp(-inversion - downFrom - float(kVoices), 0.0f, 1.0f);
	return up - down;
}

// Turn a player's inversion position into its voice's octave mix.
inline VoiceMix MixFor(int voice, float level, float inversion)
{
	// Between two whole octaves, crossfade from the lower to the upper.
	float shift = OctaveShift(voice, inversion);
	int lower = int(floorf(shift));
	if (lower >= kOctaveShift) lower = kOctaveShift - 1;   // at the very top, blend = 1 into the top octave
	float blend = Clamp(shift - float(lower), 0.0f, 1.0f);

	// Equal-power crossfade: cos/sin keeps the total power constant.
	float angle = blend * (kPi * 0.5f);
	float low = cosf(angle), high = sinf(angle);
	// Then trim so the combined wave peaks no higher than one sine alone.
	// The audio core smooths each octave's gain separately, so during a fast
	// sweep the pair can briefly sit a hair above the exact trim: half a
	// percent of headroom covers that.
	float peak = OctavePairPeak(low, high);
	float peakTrim = level / (peak > 1.0f ? peak * 1.005f : 1.0f);

	VoiceMix mix;
	mix.octave[lower + kOctaveShift] = low * peakTrim;
	mix.octave[lower + kOctaveShift + 1] = high * peakTrim;
	return mix;
}

// ---- The ensemble -----------------------------------------------------------

struct Player
{
	Glide intensity, inversion;      // where this player has got to
	uint32_t heardUpTo = 0;          // the latest moment (in samples) of the knobs it has responded to
	Glide swell;                     // power-up fade-in, 0 -> 1 over this player's glide time
	Drift delayFraction;             // its reaction delay, as a fraction of the Time setting
	Drift glideFactor;               // how much slower or faster than the Time setting it moves
	Drift entry;                     // where on the Intensity knob it comes in
	float level = 0.0f;              // how loud its note is right now, 0..1
};

class Ensemble
{
public:
	Player players[kVoices];
	VoiceMix mix[kVoices];

	// Start with everyone silent, sitting at the current inversion, each with
	// its own random personality. When the card powers up with Intensity
	// turned up, each player swells in over its own glide time.
	void Start(const Controls &c, uint32_t now, uint32_t seed)
	{
		random.Seed(seed);
		history.Reset(now, c.intensity, c.inversion);
		for (int v = 0; v < kVoices; v++)
		{
			Player &p = players[v];
			p.intensity.Reset(0.0f);
			p.inversion.Reset(c.inversion);
			p.heardUpTo = now;
			p.swell.Reset(0.0f);
			p.delayFraction.Reset(random.Between(0.0f, kMaxDelayFraction));
			p.glideFactor.Reset(random.Between(kGlideShortest, kGlideLongest));
			p.entry.Reset(random.Between(kEntryLowest, kEntryHighest));
			// Stagger the first change of heart so the players don't all
			// change at once.
			p.delayFraction.untilNext = random.Between(0.0f, kDriftFastest);
			p.glideFactor.untilNext = random.Between(0.0f, kDriftFastest);
			p.entry.untilNext = random.Between(0.0f, kDriftFastest);
			p.level = 0.0f;
			mix[v] = VoiceMix();
		}
	}

	// The typical time a player takes to follow a change, in seconds.
	static float TimeSetting(const Controls &c)
	{
		const TimeRange &r = c.range == 0 ? kMinutes : (c.range == 1 ? kSeconds : kFast);
		// Exponential: each equal turn of the knob multiplies the time by the same amount.
		return r.shortest * powf(r.longest / r.shortest, Clamp(c.time, 0.0f, 1.0f));
	}

	// How loose the players are allowed to be (kTightSpread..1) at this Time
	// setting: at long settings they wander apart; on Fast they keep together.
	static float Looseness(float timeSetting)
	{
		float x = (logf(timeSetting) - logf(kTightAt)) / (logf(kLooseAt) - logf(kTightAt));
		return kTightSpread + (1.0f - kTightSpread) * Clamp(x, 0.0f, 1.0f);
	}

	// Called about 1000 times a second. dt is the time since the last call,
	// in seconds; `now` is the audio sample count.
	void Update(const Controls &c, uint32_t now, float dt)
	{
		float time = TimeSetting(c);
		float loose = Looseness(time);

		// Keep a record of the knobs, spaced so it reaches back as far as the
		// longest reaction delay currently possible.
		float longestDelay = time * kMaxDelayFraction * loose;
		history.Record(now, c.intensity, c.inversion, longestDelay / float(KnobHistory::kSize - 64));

		// How often the players' traits wander: about once per Time setting,
		// within limits.
		float driftPeriod = Clamp(time, kDriftFastest, kDriftSlowest);

		for (int v = 0; v < kVoices; v++)
		{
			Player &p = players[v];

			// Traits drift: each picks a new random heading now and then.
			if (p.delayFraction.Update(driftPeriod, dt))
			{
				p.delayFraction.heading = random.Between(0.0f, kMaxDelayFraction);
				p.delayFraction.untilNext = driftPeriod * random.Between(0.5f, 1.5f);
			}
			if (p.glideFactor.Update(driftPeriod, dt))
			{
				p.glideFactor.heading = random.Between(kGlideShortest, kGlideLongest);
				p.glideFactor.untilNext = driftPeriod * random.Between(0.5f, 1.5f);
			}
			if (p.entry.Update(driftPeriod, dt))
			{
				// Entry points move only a little at a time.
				float e = p.entry.heading + random.Between(-kEntryDriftStep, kEntryDriftStep);
				p.entry.heading = Clamp(e, kEntryLowest, kEntryHighest);
				p.entry.untilNext = driftPeriod * random.Between(0.5f, 1.5f);
			}

			// This player's delay and glide time. The looseness pulls them
			// towards the plain Time setting when the Time setting is short.
			float delay = time * p.delayFraction.value * loose;
			float glide = time * (1.0f + (p.glideFactor.value - 1.0f) * loose);

			// Respond to where the knobs were `delay` seconds ago...
			//
			// ...but never to an earlier moment than the player has already
			// responded to. If Time is turned up mid-transition the delay
			// suddenly gets longer, and looking that far back could reach
			// before the gesture and send the player back the way it came.
			// Instead its view of the knobs pauses until the longer delay
			// has caught up, while its glide carries on towards what it last
			// saw. (When Time is turned down, the view jumps forward and the
			// hesitation simply ends sooner.)
			uint32_t moment = now - uint32_t(delay * float(kSampleRate));
			if (int32_t(moment - p.heardUpTo) < 0) moment = p.heardUpTo;
			p.heardUpTo = moment;
			float wasIntensity, wasInversion;
			history.Lookup(now, float(now - moment) * (1.0f / float(kSampleRate)),
			               c.intensity, c.inversion, wasIntensity, wasInversion);

			// ...gliding there at this player's own speed.
			p.intensity.Follow(wasIntensity, glide, dt);
			p.inversion.Follow(wasInversion, glide, dt);

			// At power-up each player also swells in over its own glide
			// time, so the chord fades in over the whole Time setting rather
			// than each player popping in over a fraction of it. After that
			// the swell stays at 1 and has no effect.
			p.swell.Follow(1.0f, glide, dt);
			p.level = LevelFor(p.intensity.value, p.entry.value) * p.swell.value;
			mix[v] = MixFor(v, p.level, p.inversion.value);
		}
	}

	// Where the ensemble as a whole has got to on the Inversion knob (-8..+8),
	// for the LEDs.
	float AverageInversion() const
	{
		float sum = 0.0f;
		for (int v = 0; v < kVoices; v++) sum += players[v].inversion.value;
		return sum / float(kVoices);
	}

private:
	Random random;
	KnobHistory history;
};

}  // namespace dream
