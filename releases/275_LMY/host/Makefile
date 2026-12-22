# Run the Dream Chord tests on a computer (not the card) and write demo.wav.
#   make        build, run the checks, write demo.wav
#   make clean  remove the build output
CXX ?= c++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wdouble-promotion -Wfloat-conversion

test: test_dream
	./test_dream demo.wav

test_dream: test_dream.cpp ../dream_chord.h ../players.h ../voices.h
	$(CXX) $(CXXFLAGS) -o $@ test_dream.cpp

clean:
	rm -f test_dream demo.wav

.PHONY: test clean
