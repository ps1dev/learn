TARGET = loader
TYPE = ps-exe

SRCS = \
loader.cpp \

CXXFLAGS = -std=c++20 -fcoroutines

include ../book.mk

# The disc image is part of a normal build, and is git-ignored. First the
# picture, the tune and the checksum header, then the executable, then a disc
# that carries all three.
all: loader.bin

level.dat music.raw level-sum.hh: assets.py
	$(PYTHON) -I assets.py level.dat music.raw level-sum.hh

# The checksum header has to exist before the sources are scanned or compiled.
dep: level-sum.hh
loader.dep loader.o: level-sum.hh

loader.bin loader.cue: loader.ps-exe level.dat music.raw ../../tools/make-disc.py
	$(PYTHON) -I ../../tools/make-disc.py loader.cue --exe loader.ps-exe \
		--file LEVEL.DAT=level.dat --audio music.raw

clean::
	rm -f level.dat music.raw level-sum.hh loader.bin loader.cue
