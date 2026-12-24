TARGET = styles
TYPE = ps-exe

SRCS = \
styles.cpp \

CXXFLAGS = -std=c++20 -fcoroutines

include ../book.mk

# The smallest disc there is: SYSTEM.CNF and the program.
all: styles.bin

styles.bin styles.cue: styles.ps-exe ../../tools/make-disc.py
	$(PYTHON) -I ../../tools/make-disc.py styles.cue --exe styles.ps-exe

clean::
	rm -f styles.bin styles.cue
