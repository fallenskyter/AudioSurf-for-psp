TARGET = AudioRush
OBJS = main.o

CFLAGS = -O2 -G0 -Wall
CXXFLAGS = $(CFLAGS)
ASFLAGS = $(CFLAGS)

LIBS = -lpspmp3 -lpsputility -lpspaudio -lpspgu -lpspge -lpspdisplay -lpspdebug -lpspctrl -lpspiofilemgr -lm

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = AudioRush PSP v0.3

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
