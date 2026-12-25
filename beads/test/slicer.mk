TARGET ?= slicer_test
CC_FILES = slicer_test.cc slice_sequencer.cc processor.cc mu_law.cc resources.cc units.cc random.cc
SUITE_FLAGS = -include cstdio
include beads/test/suite.mk
