# The SGI machines' tests (make -C components/sgi/test test)
SGI     := ..
BUILD   := build
CFLAGS  := -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(SGI)/include

all: $(BUILD)/prom_test

$(BUILD)/prom_test: prom_test.c $(SGI)/sgi.c $(SGI)/include/sgi.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) prom_test.c $(SGI)/sgi.c -o $@

test: all
	$(BUILD)/prom_test

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
