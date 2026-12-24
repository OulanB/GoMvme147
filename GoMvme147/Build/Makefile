
NAME = GoMvme147

CC = gcc

HEADERS = ../*.h

SOURCES = ../bus.c ../io.c ../lance.c ../main.c ../cpu30_disasm.c ../cpu30_ops.c \
	../cpu30_decode.c ../cpu30_exec.c ../cpu30_exc.c ../cpu30_debug.c ../fpu881.c \
	../microui.c ../net.c ../pcc.c ../mmu30.c ../mmu30_ops.c ../mem30.c ../ea30.c \
	../scsi.c ../scsi_cdrom.c ../scsi_disk.c ../scsi_tape.c ../serial.c ../pty.c \
	../system.c ../term_core.c ../terminal.c ../ui.c ../vmechip.c ../debugger.c ../fb.c ../linux.c ../snapshot.c ../smp.c ../cpu30_mt.c
	
OBJECTS = bus.o io.o lance.o main.o cpu30_disasm.o cpu30_ops.o cpu30_decode.o \
	cpu30_exec.o cpu30_exc.o cpu30_debug.o fpu881.o microui.o net.o pcc.o \
	mem30.o mmu30.o mmu30_ops.o ea30.o scsi.o scsi_cdrom.o scsi_disk.o scsi_tape.o \
	serial.o pty.o system.o term_core.o terminal.o ui.o vmechip.o debugger.o fb.o linux.o snapshot.o smp.o cpu30_mt.o

# for mac os and clang
# CFLAGS = -O3 -I.. -I../Roms -I../../SDL3.xcframework/macos-arm64_x86_64/SDL3.framework/Versions/A/Headers/ 
# CFLAGS = -O3 -I.. -I../Roms -I/usr/local/include -I/usr/local/include/SDL3
# LDFLAGS = -L/usr/local/lib -Wl,-rpath,/usr/local/lib

# for mac os/linux and gcc
CFLAGS = -O3 -I.. -I../Roms -I/usr/local/include -I/usr/local/include/SDL3
LDFLAGS = -L/usr/local/lib 

# for NetBSD and gcc
# CFLAGS = -O3 -I.. -I../Roms -I/usr/pkg/include -I/usr/pkg/include/SDL3
# LDFLAGS = -L/usr/pkg/lib -Wl,-rpath=/usr/pkg/lib

.PHONY : all

all : $(NAME)

%.o : ../%.c 
	$(CC) -c $(CFLAGS) $< -o $@

optim: $(SOURCES)
	$(CC) -flto -fwrapv -fno-strict-aliasing $(CFLAGS) $(SOURCES) $(LDFLAGS) \
	-lSDL3 -lslirp -lz -lm -o optimized

$(NAME) : $(SOURCES) $(OBJECTS) $(HEADERS)	
	$(CC) -o $(NAME) $(OBJECTS) $(LDFLAGS) -lSDL3 -lslirp -lz -lm

# s84: TRACE_MODE build and regression run (headless, unpaced): see tools/regress.sh
regress :
	cd ../.. && CC=$(CC) tools/regress.sh
	
clean :
	rm $(NAME) $(OBJECTS)
