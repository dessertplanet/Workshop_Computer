// Dream Chord (card 275): a drone after La Monte Young's Dream Chord.
//
// Four sine voices (G, C, C#, D in just intonation) are played by four
// "players" who follow the knobs loosely, each in its own time.
//
//   Main knob   Intensity   brings the players in, then makes them louder
//   X knob      Inversion   rotates the chord up or down by up to an octave
//   Y knob      Time        how long the players take to follow a change
//   Z switch    Minutes / Seconds / Fast (hold down): the range of Time
//
//   Audio Out 1  Voice 1 (G)       CV Out 1  Voice 3 (C#)
//   Audio Out 2  Voice 2 (C)       CV Out 2  Voice 4 (D)
//
//   LEDs   G   C       each voice's current level
//          C#  D
//          <   >       how far the players have inverted the chord down / up
//
// Version 1: the four inputs (exciters) and the pulse jacks do nothing yet.
//
// How the work is split between the RP2040's two cores:
//   core 0 runs ComputerCard's 48kHz audio interrupt (ProcessSample below):
//          it reads the controls, plays the voices (voices.h) and sets LEDs.
//   core 1 runs the players (players.h) about 1000 times a second and hands
//          their results to core 0 as gains for each voice's octaves.

#include "ComputerCard.h"
#include "pico/multicore.h"
#include "pico/rand.h"

#include "dream_chord.h"
#include "players.h"
#include "voices.h"
#include "profile.h"   // timing measurements: only in -DCARD_PROFILE=ON test builds

#ifdef CARD_STRESS
constexpr bool kStress = true;
#else
constexpr bool kStress = false;
#endif

using namespace dream;

class DreamChord : public ComputerCard
{
public:
	// Start the players on the second core. Call before Run().
	void StartPlayers()
	{
		instance = this;
		multicore_launch_core1(PlayersCore);
	}

	// ---- Core 0: 48kHz audio ------------------------------------------------

	virtual void ProcessSample()
	{
#ifdef CARD_PROFILE
		if (!profiling) { profile::Install(144000000 / 48000, kStress); profiling = true; }
		uint32_t profileStart = profile::Now();
#endif
		// Pass the controls over to the players' core. Knobs must only be
		// read here, inside the audio interrupt.
		knobMain = KnobVal(Knob::Main);
		knobX = KnobVal(Knob::X);
		knobY = KnobVal(Knob::Y);
		switchPos = SwitchVal();
		sampleCount = sampleCount + 1;   // the players' clock

		int32_t out[kVoices];
		voices.Process(out);
		AudioOut1(int16_t(out[kG]));
		AudioOut2(int16_t(out[kC]));
		// The CV outputs have a finer "precise" mode: 128 steps for each
		// step of the normal range, which keeps quiet passages smooth.
		CVOut1Precise(out[kCSharp] * 128);
		CVOut2Precise(out[kD] * 128);

		// LEDs only need updating now and then.
		if ((sampleCount & 63) == 0)
			for (int i = 0; i < 6; i++) LedBrightness(i, uint16_t(led[i]));

#ifdef CARD_PROFILE
		uint32_t took = profile::Since(profileStart);
		dream_profile.processTotal += took;
		if (took > dream_profile.processMax) dream_profile.processMax = took;
#endif
	}

private:
	static DreamChord *instance;
	Voices voices;
	Ensemble ensemble;

	// Shared between the cores. 32-bit reads and writes are atomic on the RP2040.
	volatile int32_t knobMain = 0, knobX = 2048, knobY = 2048;
	volatile int32_t switchPos = Switch::Middle;
	volatile uint32_t sampleCount = 0;
	volatile int32_t led[6] = {0, 0, 0, 0, 0, 0};
	bool profiling = false;   // used by CARD_PROFILE builds only

	// ---- Core 1: the players ------------------------------------------------

	static void PlayersCore() { instance->RunPlayers(); }

	// Knobs read 0..4095 but rarely reach the very ends, so leave a little
	// room at each end to be sure of reaching 0 and 1.
	static float Normalise(int32_t knob)
	{
		return Clamp(float(knob - 16) * (1.0f / float(4079 - 16)), 0.0f, 1.0f);
	}

	Controls ReadControls() const
	{
		Controls c;
		c.intensity = Normalise(knobMain);
		c.inversion = (Normalise(knobX) * 2.0f - 1.0f) * kInversionSteps;
		c.time = Normalise(knobY);
		int32_t s = switchPos;
		c.range = s == Switch::Up ? 0 : (s == Switch::Middle ? 1 : 2);
		return c;
	}

	void RunPlayers()
	{
		// Wait a moment so the knobs have been read before the players start.
		while (sampleCount < 480) tight_loop_contents();

		uint32_t last = sampleCount;
		// Seed from the RP2040's hardware randomness, so every power-on differs.
		ensemble.Start(ReadControls(), last, get_rand_32());

		while (true)
		{
			// Run once every 48 audio samples: 1000 times a second.
			// (A stress build doesn't wait: it runs flat out, to load the
			// memory the two cores share as heavily as possible.)
			uint32_t now;
			while ((now = sampleCount) - last < 48 && !kStress) tight_loop_contents();
			float dt = float(now - last) * (1.0f / float(kSampleRate));
			if (dt <= 0.0f) dt = 1.0f / float(kSampleRate);
			last = now;

			ensemble.Update(ReadControls(), now, dt);

			// Hand the results to the audio core: 65536 means full level.
			for (int v = 0; v < kVoices; v++)
			{
				voices.targetGain[v][0] = int32_t(ensemble.mix[v].down * 65536.0f);
				voices.targetGain[v][1] = int32_t(ensemble.mix[v].home * 65536.0f);
				voices.targetGain[v][2] = int32_t(ensemble.mix[v].up * 65536.0f);
				// Stress build: every octave of every voice at once, the
				// most work the audio core can ever be given.
				if (kStress) for (int o = 0; o < 3; o++) voices.targetGain[v][o] = 65536 / 3;
				led[v] = int32_t(ensemble.players[v].level * 4095.0f);
			}
			float inversion = ensemble.AverageInversion() / kInversionSteps;   // -1..+1
			led[4] = int32_t(Clamp(-inversion, 0.0f, 1.0f) * 4095.0f);
			led[5] = int32_t(Clamp(inversion, 0.0f, 1.0f) * 4095.0f);
		}
	}
};

DreamChord *DreamChord::instance = nullptr;

int main()
{
	// 144MHz reduces ADC noise at the 48kHz audio rate (see the AI directive).
	set_sys_clock_khz(144000, true);

	// The card holds the players' 24KB knob history, too big for the stack,
	// so it is `static`. Declaring it here (not as a global) still constructs
	// it after the clock is set, as ComputerCard expects.
	static DreamChord card;
	card.StartPlayers();
	card.Run();
}
