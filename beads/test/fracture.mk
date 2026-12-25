TARGET ?= fracture_test
CC_FILES = leds.cc fracture_test.cc beads.cc cv_reader.cc normalization_detector.cc gain_control.cc background_buffer_backup.cc factory_test.cc processor.cc slice_sequencer.cc mu_law.cc ui.cc settings.cc switches.cc resources.cc units.cc random.cc
STUBS = beads/test/firmware_stubs
SUITE_FLAGS = -include cstdio -DSTM32H7XX -Wno-int-to-pointer-cast
include beads/test/suite.mk
$(BUILD_DIR)beads.o: EXTRA_FLAGS = -Dmain=BeadsMain
