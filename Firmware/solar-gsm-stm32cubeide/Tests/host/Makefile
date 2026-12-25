SRC = test.c sim.c $(filter-out %power.c %port_stm32.c,$(wildcard ../../App/Src/*.c))
CFLAGS = -std=gnu11 -g -O1 -Wall -Wextra -Wno-format-truncation -fsanitize=address,undefined -I. -I../../App/Inc
all: ../../build/host/test
	../../build/host/test
../../build/host/test: $(SRC) $(wildcard *.h ../../App/Inc/*.h)
	mkdir -p $(@D) && $(CC) $(CFLAGS) $(SRC) -lm -o $@
