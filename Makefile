ARCHS = arm64
TARGET = iphone:clang:latest:15.0

THEOS_PACKAGE_SCHEME = rootless

include $(THEOS)/makefiles/common.mk

TWEAK_NAME = Chess

Chess_FILES      = Tweak.xm engine.mm engine_core.cpp board_model.cpp maia.mm
Chess_FRAMEWORKS = UIKit Foundation QuartzCore CoreML
Chess_LIBRARIES  = substrate
# the -D flags must match the ones libstockfish.a is built with (see build.yml): the Stockfish
# headers change inline code and type layout with them
Chess_CFLAGS     = -fobjc-arc -Wno-deprecated-declarations -Isf/src -std=c++17 \
                   -DNDEBUG -DUSE_PTHREADS -DIS_64BIT -DUSE_POPCNT -DUSE_NEON=8
Chess_LDFLAGS    = -Lsf/src -lstockfish -lc++

# embed Maia model into the dylib (files staged at repo root by CI)
ifneq ($(wildcard maia_wghts.bin),)
Chess_LDFLAGS    += -Wl,-sectcreate,__TEXT,__maia_mfst,maia_mfst.json
Chess_LDFLAGS    += -Wl,-sectcreate,__TEXT,__maia_model,maia_model.bin
Chess_LDFLAGS    += -Wl,-sectcreate,__TEXT,__maia_wghts,maia_wghts.bin
endif

include $(THEOS)/makefiles/tweak.mk
