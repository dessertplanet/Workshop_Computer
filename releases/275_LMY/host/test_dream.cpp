// Dream Chord: tests and an audio demo that run on a computer, not the card.
//
// The players (players.h) and the voices (voices.h) don't depend on the Pico
// SDK, so this program runs them exactly as the card does: the voices once per
// sample, the players every 48 samples. It checks the behaviour we designed,
// then writes demo.wav so you can hear it before flashing.
//
//   cd host && make        (builds, runs the tests, writes demo.wav)

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <set>
#include <string>
#include <algorithm>
#include "../dream_chord.h"
#include "../players.h"
#include "../voices.h"

using namespace dream;

static int failures = 0;
#define CHECK(cond, ...) do { if (cond) { printf("  ok    "); } else { printf("  FAIL  "); failures++; } printf(__VA_ARGS__); printf("\n"); } while (0)

// The card, minus the hardware: core 0's per-sample work and core 1's players.
struct Card
{
	Voices voices;
	Ensemble ensemble;
	Controls controls;
	uint32_t now = 0;
	int32_t out[kVoices] = {0, 0, 0, 0};

	explicit Card(uint32_t seed, Controls start) : controls(start) { ensemble.Start(start, 0, seed); }

	void Players()
	{
		ensemble.Update(controls, now, 48.0f / float(kSampleRate));
		for (int v = 0; v < kVoices; v++)
			for (int o = 0; o < kOctaves; o++)
				voices.targetGain[v][o] = int32_t(ensemble.mix[v].octave[o] * 65536.0f);
	}
	// One audio sample.
	void Sample()
	{
		now++;
		if (now % 48 == 0) Players();
		voices.Process(out);
	}
	// Players only, no audio: for long time spans.
	void PlayersFor(float seconds)
	{
		int steps = int(seconds * 1000.0f);
		for (int i = 0; i < steps; i++) { now += 48; Players(); }
	}
	void RunFor(float seconds) { int n = int(seconds * float(kSampleRate)); for (int i = 0; i < n; i++) Sample(); }
};

static Controls Make(float intensity, float inversion, float time, int range)
{
	Controls c; c.intensity = intensity; c.inversion = inversion; c.time = time; c.range = range; return c;
}

// ---- 1. Octave crossfades never exceed full level ---------------------------
static void TestPeaks()
{
	printf("Octave crossfades stay within full level\n");
	float worst = 0.0f;
	int mostOctaves = 0;
	for (int i = 0; i <= 400; i++)
	{
		float inv = -kInversionSteps + 2.0f * kInversionSteps * float(i) / 400.0f;
		for (int v = 0; v < kVoices; v++)
		{
			VoiceMix m = MixFor(v, 1.0f, inv);
			int sounding = 0;
			for (int o = 0; o < kOctaves; o++) sounding += m.octave[o] > 0.0f;
			mostOctaves = std::max(mostOctaves, sounding);
			// The wave is the sum of octave[o] * sin(2^o t).
			for (int k = 0; k < 8192; k++)
			{
				float t = 2.0f * kPi * float(k) / 8192.0f, w = 0.0f;
				for (int o = 0; o < kOctaves; o++) w += m.octave[o] * sinf(float(1 << o) * t);
				worst = std::max(worst, fabsf(w));
			}
		}
	}
	CHECK(mostOctaves <= 2, "at most %d octaves of a voice sound at once", mostOctaves);
	CHECK(worst <= 1.002f, "worst peak across all inversions = %.4f of full level", double(worst));

	// And the real integer voices at full Intensity, sweeping Inversion end to end.
	Card card(1, Make(1.0f, -kInversionSteps, 0.0f, 2));
	card.RunFor(1.0f);
	int32_t peak = 0;
	for (int i = 0; i < 60 * 48000; i++)
	{
		card.controls.inversion = -kInversionSteps + 2.0f * kInversionSteps * float(i) / (60.0f * 48000.0f);
		card.Sample();
		for (int v = 0; v < kVoices; v++) peak = std::max(peak, std::abs(card.out[v]));
	}
	CHECK(peak <= kOutputPeak, "highest output during an inversion sweep = %d (limit %d, about +-5V)", peak, kOutputPeak);
}

// ---- 2. Silence when Intensity is down --------------------------------------
static void TestSilence()
{
	printf("Intensity fully down is silent\n");
	Card card(2, Make(1.0f, 0.0f, 0.0f, 2));
	card.RunFor(1.0f);
	card.controls.intensity = 0.0f;
	card.RunFor(1.0f);
	int32_t peak = 0;
	for (int i = 0; i < 48000; i++) { card.Sample(); for (int v = 0; v < kVoices; v++) peak = std::max(peak, std::abs(card.out[v])); }
	CHECK(peak == 0, "after fading out, the largest output value is %d", peak);
}

// ---- 2b. Power-up: silent, then a fade in over the Time setting ------------
// The card powers up with Intensity fully up (Seconds range, Time ~4 s; each
// player's glide is 0.5 to 1.5 times that).
static void TestPowerUp()
{
	printf("Power-up starts silent and swells in over the Time setting\n");
	int32_t firstPeak = 0, biggestJump = 0, last[kVoices] = {0, 0, 0, 0};
	float levelAtQuarterSecond = 0.0f, levelAtOneSecond = 0.0f, levelAtTwentySeconds = 0.0f;
	Card card(77, Make(1.0f, 0.0f, 0.6f, 1));
	for (int i = 0; i < 20 * 48000; i++)
	{
		card.Sample();
		for (int v = 0; v < kVoices; v++)
		{
			if (i < 480) firstPeak = std::max(firstPeak, std::abs(card.out[v]));
			biggestJump = std::max(biggestJump, std::abs(card.out[v] - last[v]));
			last[v] = card.out[v];
		}
		float loudest = 0.0f;
		for (int v = 0; v < kVoices; v++) loudest = std::max(loudest, card.ensemble.players[v].level);
		if (i == 12000) levelAtQuarterSecond = loudest;
		if (i == 48000) levelAtOneSecond = loudest;
		if (i == 20 * 48000 - 1) levelAtTwentySeconds = loudest;
	}
	CHECK(firstPeak == 0, "first 10 ms: largest output %d (silent)", firstPeak);
	CHECK(levelAtQuarterSecond < 0.06f, "after 0.25 s the loudest player is at %.3f of full", double(levelAtQuarterSecond));
	CHECK(levelAtOneSecond < 0.5f, "after 1 s the loudest player is at %.2f of full (still swelling)", double(levelAtOneSecond));
	CHECK(levelAtTwentySeconds > 0.95f, "after 20 s the loudest player is at %.2f of full", double(levelAtTwentySeconds));
	// A 1176 Hz sine at full level moves at most about 260 per sample; a click would be far more.
	CHECK(biggestJump < 300, "largest sample-to-sample step on any jack: %d (no clicks)", biggestJump);
}

// ---- 3. Pitches --------------------------------------------------------------
static void MeasurePitches(float inversion, double expect[kVoices], const char *label)
{
	Card card(3, Make(1.0f, inversion, 0.0f, 2));
	card.RunFor(0.5f);
	int crossings[kVoices] = {0, 0, 0, 0};
	int32_t prev[kVoices] = {0, 0, 0, 0};
	for (int i = 0; i < 48000 * 4; i++)
	{
		card.Sample();
		for (int v = 0; v < kVoices; v++) { if (prev[v] < 0 && card.out[v] >= 0) crossings[v]++; prev[v] = card.out[v]; }
	}
	for (int v = 0; v < kVoices; v++)
	{
		double hz = crossings[v] / 4.0;
		CHECK(fabs(hz - expect[v]) <= 0.5, "%s voice %d: %.2f Hz (expected %.2f)", label, v + 1, hz, expect[v]);
	}
}

static void TestPitches()
{
	printf("Pitches: just ratios 12:16:17:18 with G3 = 196 Hz at noon\n");
	double root[kVoices], up1[kVoices], up2[kVoices], down1[kVoices], down2[kVoices], first[kVoices], fifthDown[kVoices];
	for (int v = 0; v < kVoices; v++)
	{
		root[v] = 196.0 * kRatio[v] / 12.0;
		up1[v] = root[v] * 2.0;  up2[v] = root[v] * 4.0;
		down1[v] = root[v] / 2.0;  down2[v] = root[v] / 4.0;
		first[v] = v == 0 ? root[v] * 2.0 : root[v];         // one step right: only G has moved up
		fifthDown[v] = v == 3 ? root[v] / 4.0 : root[v] / 2.0; // five steps left: D has gone down twice
	}
	MeasurePitches(0.0f, root, "noon (root position)");
	MeasurePitches(1.0f, first, "one step right (G up)");
	MeasurePitches(4.0f, up1, "four steps right (all up one octave)");
	MeasurePitches(8.0f, up2, "fully right (all up two octaves)");
	MeasurePitches(-4.0f, down1, "four steps left (all down one octave)");
	MeasurePitches(-5.0f, fifthDown, "five steps left (D down two)");
	MeasurePitches(-8.0f, down2, "fully left (all down two octaves)");
}

// ---- 4. The players come in in a different order each time ------------------
// Returns the order in which the players' levels reached half of the staged
// level, and how far apart (in seconds) the first and last were.
static std::string EntryOrder(uint32_t seed, int range, float time, float rampSeconds, float target, float *spread)
{
	Card card(seed, Make(0.0f, 0.0f, time, range));
	float reached[kVoices] = {-1, -1, -1, -1};
	std::string order;
	float elapsed = 0.0f;
	float limit = rampSeconds + Ensemble::TimeSetting(card.controls) * 6.0f + 5.0f;
	while (elapsed < limit && order.size() < size_t(kVoices))
	{
		card.controls.intensity = target * Clamp(elapsed / std::max(rampSeconds, 0.001f), 0.0f, 1.0f);
		card.PlayersFor(0.001f);
		elapsed += 0.001f;
		for (int v = 0; v < kVoices; v++)
			if (reached[v] < 0.0f && card.ensemble.players[v].level >= 0.5f * kStagedLevel)
			{
				reached[v] = elapsed;
				order += "GCxD"[v];   // x = C#
			}
	}
	float lo = 1e9f, hi = -1e9f;
	for (int v = 0; v < kVoices; v++) { lo = std::min(lo, reached[v]); hi = std::max(hi, reached[v]); }
	*spread = hi - lo;
	return order;
}

static void TestNoFixedOrder()
{
	printf("No fixed order: a slow sweep up to everyone in (Seconds, Time ~4s), 40 different power-ons\n");
	std::set<std::string> orders;
	int firsts[kVoices] = {0, 0, 0, 0};
	for (uint32_t seed = 1; seed <= 40; seed++)
	{
		float spread;
		std::string o = EntryOrder(seed * 7919u, 1, 0.6f, 10.0f, kAllIn, &spread);
		orders.insert(o);
		if (!o.empty()) firsts[std::string("GCxD").find(o[0])]++;
	}
	CHECK(orders.size() >= 10, "%zu different entry orders out of 40 (x = C#)", orders.size());
	CHECK(firsts[0] && firsts[1] && firsts[2] && firsts[3],
	      "every voice comes in first sometimes: G %d, C %d, C# %d, D %d", firsts[0], firsts[1], firsts[2], firsts[3]);

	// The same card (one seed) sweeping up again and again should vary too,
	// because the players' traits drift.
	Card card(99, Make(0.0f, 0.0f, 0.6f, 1));
	std::set<std::string> repeats;
	for (int sweep = 0; sweep < 12; sweep++)
	{
		std::string order; float reached[kVoices] = {-1, -1, -1, -1};
		for (int ms = 0; ms < 20000; ms++)   // 10s up, then hold
		{
			card.controls.intensity = kAllIn * Clamp(float(ms) / 10000.0f, 0.0f, 1.0f);
			card.PlayersFor(0.001f);
			for (int v = 0; v < kVoices; v++)
				if (reached[v] < 0.0f && card.ensemble.players[v].level >= 0.5f * kStagedLevel) { reached[v] = 1; order += "GCxD"[v]; }
		}
		repeats.insert(order);
		card.controls.intensity = 0.0f;
		card.PlayersFor(40.0f);   // back to silence, and let the traits wander
	}
	CHECK(repeats.size() >= 4, "one power-on, 12 sweeps: %zu different orders", repeats.size());
}

// ---- 5. Partial chords are common across the Intensity knob -----------------
// With Intensity held, count how many players are in, over many power-ons.
static void TestPartialChords()
{
	printf("Partial chords: how often fewer than four players are in, Intensity held\n");
	for (float intensity : {0.3f, 0.5f, 0.7f, 0.9f})
	{
		int partial = 0, total = 0, silent = 0;
		for (uint32_t seed = 1; seed <= 100; seed++)
		{
			Card card(seed * 15485863u, Make(intensity, 0.0f, 0.0f, 2));
			card.PlayersFor(2.0f);
			int in = 0;
			for (int v = 0; v < kVoices; v++) in += card.ensemble.players[v].level > 0.01f;
			partial += in < kVoices; silent += in == 0; total++;
		}
		float share = float(partial) / float(total);
		// Entry points are spread evenly up to kAllIn - kEntryFade, so the
		// chance that all four are in at Intensity i is about
		// ((i - kEntryLowest) / (kEntryHighest - kEntryLowest))^4:
		// roughly a third partial at 70%, nine in ten at 50%.
		float allIn = powf(Clamp((intensity - kEntryLowest) / (kEntryHighest - kEntryLowest), 0.0f, 1.0f), 4.0f);
		bool ok = intensity >= kAllIn ? partial == 0 : fabsf(share - (1.0f - allIn)) < 0.15f;
		CHECK(ok, "Intensity %.0f%%: fewer than four playing in %d of %d power-ons (no one playing in %d)",
		      double(intensity * 100.0f), partial, total, silent);
	}
}

// ---- 6. Loose at long Time settings, together on Fast ------------------------
static void TestLooseness()
{
	printf("Spread between players depends on Time\n");
	float fastSpread = 0.0f, slowSpread = 0.0f, s;
	for (uint32_t seed = 1; seed <= 10; seed++)
	{
		EntryOrder(seed, 2, 0.3f, 0.0f, 1.0f, &s); fastSpread = std::max(fastSpread, s);
		EntryOrder(seed, 1, 1.0f, 0.0f, 1.0f, &s); slowSpread = std::max(slowSpread, s);
	}
	CHECK(fastSpread < 0.05f, "Fast, Time knob at 30%%: players arrive within %.3f s of each other", double(fastSpread));
	CHECK(slowSpread > 5.0f, "Seconds, Time fully up (30 s): players spread up to %.1f s apart", double(slowSpread));
}

// ---- 6. Time ranges ----------------------------------------------------------
// Time for every player to get 90% of the way from silence to full.
static float TimeToArrive(int range, float time)
{
	Card card(5, Make(0.0f, 0.0f, time, range));
	card.controls.intensity = 1.0f;
	float elapsed = 0.0f;
	while (elapsed < 20000.0f)
	{
		card.PlayersFor(0.01f);
		elapsed += 0.01f;
		bool all = true;
		for (int v = 0; v < kVoices; v++) all = all && card.ensemble.players[v].intensity.value >= 0.9f;
		if (all) return elapsed;
	}
	return -1.0f;
}

static void TestTimeRanges()
{
	printf("Time ranges (all players 90%% of the way after a jump from silence to full)\n");
	struct Case { int range; float knob; const char *name; float lo, hi; };
	Case cases[] = {
		{2, 0.0f, "Fast, knob down    (5 ms)", 0.0f, 0.05f},
		{2, 1.0f, "Fast, knob up      (1 s)", 0.5f, 3.0f},
		{1, 0.0f, "Seconds, knob down (0.2 s)", 0.05f, 0.6f},
		{1, 1.0f, "Seconds, knob up   (30 s)", 15.0f, 70.0f},
		{0, 0.0f, "Minutes, knob down (20 s)", 10.0f, 50.0f},
		{0, 1.0f, "Minutes, knob up   (30 min)", 900.0f, 4500.0f},
	};
	for (const Case &c : cases)
	{
		float t = TimeToArrive(c.range, c.knob);
		CHECK(t >= c.lo && t <= c.hi, "%s: %.2f s", c.name, double(t));
	}
}

// ---- 7. Changing Time mid-transition never sends a player backwards ---------
// A gesture (Intensity 0 -> 1 and Inversion 0 -> fully right), then a change of Time
// part-way through. Every player should keep moving the same way: slower or
// faster, never reset and never back towards where the knobs used to be.
static void TestTimeChangeMidTransition()
{
	printf("Changing Time during a transition: players keep going the same way\n");
	struct Case { const char *name; float time0; int range0; float gestureAt; float changeAt; float time1; int range1; float length; };
	Case cases[] = {
		{"switch Seconds -> Minutes", 0.6f, 1, 1.5f, 2.5f, 0.6f, 0, 120.0f},
		{"release Fast -> Seconds", 0.6f, 2, 1.0f, 1.08f, 0.6f, 1, 60.0f},
		{"Time knob turned up", 0.3f, 1, 1.5f, 2.0f, 1.0f, 1, 120.0f},
		{"Time knob turned down", 1.0f, 1, 1.5f, 6.0f, 0.2f, 1, 30.0f},
	};
	for (const Case &k : cases)
	{
		float worstBack = 0.0f, leastGain = 1e9f;
		for (uint32_t seed = 1; seed <= 25; seed++)
		{
			Card card(seed * 104729u, Make(0.0f, 0.0f, k.time0, k.range0));
			float atChange[kVoices] = {0, 0, 0, 0};
			int steps = int(k.length * 1000.0f);
			for (int ms = 0; ms < steps; ms++)
			{
				float t = float(ms) * 0.001f;
				if (t >= k.gestureAt) { card.controls.intensity = 1.0f; card.controls.inversion = kInversionSteps; }
				if (t >= k.changeAt) { card.controls.time = k.time1; card.controls.range = k.range1; }
				float before[kVoices][2];
				for (int v = 0; v < kVoices; v++)
				{
					before[v][0] = card.ensemble.players[v].intensity.value;
					before[v][1] = card.ensemble.players[v].inversion.value;
					if (ms == int(k.changeAt * 1000.0f)) atChange[v] = before[v][0];
				}
				card.PlayersFor(0.001f);
				for (int v = 0; v < kVoices; v++)
				{
					worstBack = std::max(worstBack, before[v][0] - card.ensemble.players[v].intensity.value);
					worstBack = std::max(worstBack, (before[v][1] - card.ensemble.players[v].inversion.value) / (2.0f * kInversionSteps));
				}
			}
			// How much of the distance it still had to go did each player cover
			// afterwards? (Players already there at the change are skipped.)
			for (int v = 0; v < kVoices; v++)
				if (1.0f - atChange[v] > 0.01f)
					leastGain = std::min(leastGain, (card.ensemble.players[v].intensity.value - atChange[v]) / (1.0f - atChange[v]));
		}
		CHECK(worstBack <= 1e-6f && leastGain > 0.01f,
		      "%s: largest step backwards %.2g; afterwards every player covered at least %.0f%% of the way it had left",
		      k.name, double(worstBack), double(100.0f * leastGain));
	}
}

// ---- 8. Reaction delays use the knob history correctly ----------------------
static void TestHistory()
{
	printf("Knob history looks up the past correctly\n");
	static KnobHistory h;
	h.Reset(0, 0.0f, 0.0f);
	// One entry every 0.1 s for 60 s, intensity = time in minutes.
	uint32_t now = 0;
	for (int i = 1; i <= 600; i++) { now = uint32_t(i) * 4800u; h.Record(now, float(i) / 600.0f, 0.0f, 0.1f); }
	float in, inv;
	h.Lookup(now, 30.0f, 1.0f, 0.0f, in, inv);
	CHECK(fabsf(in - 0.5f) < 0.002f, "30 s ago: %.4f (expected 0.5)", double(in));
	h.Lookup(now, 0.05f, 1.0f, 0.0f, in, inv);
	CHECK(fabsf(in - 1.0f) < 0.002f, "50 ms ago: %.4f (expected 1.0)", double(in));
	h.Lookup(now, 1000.0f, 1.0f, 0.0f, in, inv);
	CHECK(fabsf(in - 0.0f) < 0.002f, "older than remembered: %.4f (expected the oldest, 0.0)", double(in));
}

// ---- Demo audio --------------------------------------------------------------
static void Put16(FILE *f, uint16_t v) { fputc(v & 0xFF, f); fputc(v >> 8, f); }
static void Put32(FILE *f, uint32_t v) { Put16(f, uint16_t(v & 0xFFFF)); Put16(f, uint16_t(v >> 16)); }

static void WriteDemo(const char *path)
{
	// 90 seconds on the Seconds range with Time about 4 s:
	//   0-25 s   Intensity slowly up to three quarters
	//   25-50 s  Inversion all the way right
	//   50-70 s  Inversion all the way left
	//   70-90 s  Intensity back down to silence
	// Left channel: G + C#, right channel: C + D.
	const float length = 90.0f;
	Card card(12345, Make(0.0f, 0.0f, 0.6f, 1));
	std::vector<int16_t> audio;
	int n = int(length * float(kSampleRate));
	for (int i = 0; i < n; i++)
	{
		float t = float(i) / float(kSampleRate);
		Controls &c = card.controls;
		if (t < 25.0f) c.intensity = 0.75f * t / 25.0f;
		else if (t < 70.0f) c.intensity = 0.75f;
		else c.intensity = 0.75f * Clamp(1.0f - (t - 70.0f) / 12.0f, 0.0f, 1.0f);
		if (t < 25.0f) c.inversion = 0.0f;
		else if (t < 50.0f) c.inversion = kInversionSteps * Clamp((t - 25.0f) / 20.0f, 0.0f, 1.0f);
		else if (t < 70.0f) c.inversion = kInversionSteps * (1.0f - 2.0f * Clamp((t - 50.0f) / 15.0f, 0.0f, 1.0f));
		else c.inversion = -kInversionSteps;
		card.Sample();
		audio.push_back(int16_t((card.out[kG] + card.out[kCSharp]) * 8));
		audio.push_back(int16_t((card.out[kC] + card.out[kD]) * 8));
	}
	FILE *f = fopen(path, "wb");
	if (!f) { printf("could not write %s\n", path); failures++; return; }
	uint32_t bytes = uint32_t(audio.size() * 2);
	fwrite("RIFF", 1, 4, f); Put32(f, 36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
	Put32(f, 16); Put16(f, 1); Put16(f, 2); Put32(f, 48000); Put32(f, 48000 * 4); Put16(f, 4); Put16(f, 16);
	fwrite("data", 1, 4, f); Put32(f, bytes);
	fwrite(audio.data(), 2, audio.size(), f);
	fclose(f);
	printf("Wrote %s (%.0f s, left = G + C#, right = C + D)\n", path, double(length));
}

int main(int argc, char **argv)
{
	TestPeaks();
	TestSilence();
	TestPowerUp();
	TestPitches();
	TestHistory();
	TestNoFixedOrder();
	TestPartialChords();
	TestLooseness();
	TestTimeRanges();
	TestTimeChangeMidTransition();
	WriteDemo(argc > 1 ? argv[1] : "demo.wav");
	printf(failures ? "\n%d check(s) FAILED\n" : "\nAll checks passed\n", failures);
	return failures ? 1 : 0;
}
