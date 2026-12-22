TARGET = seektime
TYPE = ps-exe

SRCS = \
seektime.cpp \

CXXFLAGS = -std=c++20

include ../book.mk

# A small disc to measure against, git-ignored. The data file gives the read
# something to chew on; the executable on the disc is never booted.
all: seektime.bin

filler.bin:
	python3 -I -c "open('filler.bin','wb').write(bytes(320*1024))"

seektime.bin seektime.cue: seektime.ps-exe filler.bin ../../tools/make-disc.py
	python3 -I ../../tools/make-disc.py seektime.cue --exe seektime.ps-exe \
		--file DATA.BIN=filler.bin

clean::
	rm -f filler.bin seektime.bin seektime.cue
