TARGET = seektime
TYPE = ps-exe

SRCS = \
seektime.cpp \

CXXFLAGS = -std=c++20

include ../book.mk

# A small disc to measure: something to read, then a second of silence as an
# audio track, because the program looks for the start of track 2.
all: seektime.bin

filler.bin silence.raw:
	$(PYTHON) -I -c "open('filler.bin', 'wb').write(bytes(i * i >> 9 & 255 for i in range(700 * 1024)))"
	$(PYTHON) -I -c "open('silence.raw', 'wb').write(bytes(75 * 2352))"

seektime.bin seektime.cue: seektime.ps-exe filler.bin silence.raw ../../tools/make-disc.py
	$(PYTHON) -I ../../tools/make-disc.py seektime.cue --exe seektime.ps-exe \
		--file DATA.BIN=filler.bin --audio silence.raw

clean::
	rm -f filler.bin silence.raw seektime.bin seektime.cue
