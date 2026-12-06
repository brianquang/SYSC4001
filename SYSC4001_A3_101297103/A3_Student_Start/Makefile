CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -O2
CPPFLAGS ?= -Iinclude

STUDENT_SOURCES := $(filter-out src/main.c src/io.c src/unit_driver.c,$(wildcard src/*.c))

.PHONY: all clean

all: vm_simulator vm_unit

vm_simulator: src/main.c src/io.c $(STUDENT_SOURCES) include/vm.h
	$(CC) $(CPPFLAGS) $(CFLAGS) src/main.c src/io.c $(STUDENT_SOURCES) -o $@

vm_unit: src/unit_driver.c src/io.c $(STUDENT_SOURCES) include/vm.h
	$(CC) $(CPPFLAGS) $(CFLAGS) src/unit_driver.c src/io.c $(STUDENT_SOURCES) -o $@

clean:
	rm -f vm_simulator vm_unit vm_simulator.exe vm_unit.exe
