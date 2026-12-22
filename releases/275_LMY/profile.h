// Dream Chord: timing measurements, for test builds only.
//
// ComputerCard calls ProcessSample from its audio interrupt, 48000 times a
// second. At 144MHz that leaves 3000 clock cycles per sample for everything:
// ComputerCard's own work, ProcessSample, and the interrupt that runs the CV
// outputs' "precise" mode. If the audio interrupt ever takes longer than one
// sample, the inputs and outputs get out of step (see the AI directive).
//
// Built with -DCARD_PROFILE=ON, the card measures this on the real hardware
// without changing ComputerCard: on the first sample it points the two
// interrupt vectors at small wrappers that count clock cycles with the core's
// SysTick timer, then call ComputerCard's own handlers. Read the results with
// GDB:   print dream_profile
//
// Built with -DCARD_STRESS=ON as well, the card plays more than its worst case
// for the audio core: all five octaves of every voice sounding at once (20
// sine lookups a sample, where playing needs 4 to 8, briefly up to 12), and
// the players' core running flat out to compete for memory as hard as it can.

#pragma once
#ifdef CARD_PROFILE

#include "hardware/structs/systick.h"
#include "hardware/structs/scb.h"
#include "hardware/irq.h"
#include "hardware/sync.h"

struct DreamProfile
{
	uint32_t samples;            // audio interrupts measured
	uint32_t audioMax;           // longest audio interrupt, in cycles (budget 3000)
	uint64_t audioTotal;         // all audio interrupt cycles added up
	uint32_t processMax;         // longest ProcessSample on its own
	uint64_t processTotal;
	uint32_t cvPwmCount;         // CV-output PWM interrupts
	uint32_t cvPwmMax;           // longest of those (not counting time the audio interrupt took over)
	uint64_t cvPwmTotal;
	uint32_t overBudget;         // audio interrupts longer than one sample
	uint32_t intervalMin;        // shortest and longest gap between audio interrupt starts:
	uint32_t intervalMax;        //   both should stay close to 3000
	uint32_t lateStarts;         // starts more than 10% early or late (a backlog or a stall)
	uint64_t elapsed;            // cycles covered by the measurement
	uint32_t budget;             // cycles per sample at this clock
	uint32_t stress;             // 1 if this is a stress build
};

// scripts/read_profile.py reads this struct as raw memory, so its layout is fixed.
#include <cstddef>
static_assert(sizeof(DreamProfile) == 80 && offsetof(DreamProfile, elapsed) == 64,
              "DreamProfile layout changed: update scripts/read_profile.py");

extern volatile DreamProfile dream_profile;

namespace profile {

inline uint32_t Now() { return systick_hw->cvr; }   // counts DOWN, 24 bits
inline uint32_t Since(uint32_t then) { return (then - systick_hw->cvr) & 0xFFFFFF; }

extern irq_handler_t originalAudio, originalCvPwm;
extern volatile bool inCvPwm;
extern volatile uint32_t audioDuringCvPwm;
extern uint32_t lastStart;
extern bool started;

void __not_in_flash_func(TimedAudio)()
{
	uint32_t start = Now();
	if (started)
	{
		uint32_t interval = (lastStart - start) & 0xFFFFFF;
		if (interval < dream_profile.intervalMin) dream_profile.intervalMin = interval;
		if (interval > dream_profile.intervalMax) dream_profile.intervalMax = interval;
		uint32_t b = dream_profile.budget;
		if (interval < b - b / 10 || interval > b + b / 10) dream_profile.lateStarts++;
		dream_profile.elapsed += interval;
	}
	lastStart = start;
	started = true;

	originalAudio();

	uint32_t took = Since(start);
	dream_profile.samples++;
	dream_profile.audioTotal += took;
	if (took > dream_profile.audioMax) dream_profile.audioMax = took;
	if (took > dream_profile.budget) dream_profile.overBudget++;
	if (inCvPwm) audioDuringCvPwm += took;
}

void __not_in_flash_func(TimedCvPwm)()
{
	uint32_t start = Now();
	audioDuringCvPwm = 0;
	inCvPwm = true;
	originalCvPwm();
	inCvPwm = false;
	uint32_t took = Since(start) - audioDuringCvPwm;
	dream_profile.cvPwmCount++;
	dream_profile.cvPwmTotal += took;
	if (took > dream_profile.cvPwmMax) dream_profile.cvPwmMax = took;
}

// Call at the start of the first ProcessSample, on core 0.
inline void Install(uint32_t budget, bool stress)
{
	dream_profile.budget = budget;
	dream_profile.intervalMin = 0xFFFFFFFF;
	dream_profile.stress = stress;
	systick_hw->rvr = 0xFFFFFF;   // count the full 24-bit range...
	systick_hw->cvr = 0;
	systick_hw->csr = 0x5;        // ...at the CPU clock, no interrupt
	irq_handler_t *vectors = (irq_handler_t *)scb_hw->vtor;
	originalAudio = vectors[VTABLE_FIRST_IRQ + DMA_IRQ_0];
	originalCvPwm = vectors[VTABLE_FIRST_IRQ + PWM_IRQ_WRAP];
	vectors[VTABLE_FIRST_IRQ + DMA_IRQ_0] = TimedAudio;
	vectors[VTABLE_FIRST_IRQ + PWM_IRQ_WRAP] = TimedCvPwm;
	__dsb();
}

}  // namespace profile

// Storage for the measurements (this header is included once, by main.cpp).
volatile DreamProfile dream_profile = {};
irq_handler_t profile::originalAudio = nullptr, profile::originalCvPwm = nullptr;
volatile bool profile::inCvPwm = false;
volatile uint32_t profile::audioDuringCvPwm = 0;
uint32_t profile::lastStart = 0;
bool profile::started = false;

#endif  // CARD_PROFILE
