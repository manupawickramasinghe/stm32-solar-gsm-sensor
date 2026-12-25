# Builds the same sources, with the same settings, as the STM32CubeIDE project.
# For CI and for people without the IDE: make            (Release)
#                                        make DEBUG=1    (log on USART1)
#                                        make test       (logic tests on the PC)
PREFIX ?= arm-none-eabi-
CC      = $(PREFIX)gcc
NAME    = solar-gsm-stm32cubeide

ifeq ($(DEBUG),1)
OUT  = build/Debug
OPT  = -Og -g3 -DDEBUG
else
OUT  = build/Release
OPT  = -Os -g
endif

# Made-up phone numbers, for the emulator test only.
ifeq ($(PHONES),1)
OUT := $(OUT)-test
TESTINC = -ITests/host
endif

CPU  = -mcpu=cortex-m3 -mthumb
DEFS = -DUSE_HAL_DRIVER -DSTM32F103xB
INC  = $(TESTINC) -ICore/Inc -IApp/Inc -isystem Drivers/STM32F1xx_HAL_Driver/Inc \
       -isystem Drivers/STM32F1xx_HAL_Driver/Inc/Legacy \
       -isystem Drivers/CMSIS/Device/ST/STM32F1xx/Include -isystem Drivers/CMSIS/Include
CFLAGS  = $(CPU) $(OPT) $(DEFS) $(INC) -std=gnu11 -Wall -Wextra -ffunction-sections \
          -fdata-sections -fstack-usage --specs=nano.specs -MMD -MP
LDFLAGS = $(CPU) -TSTM32F103C8TX_FLASH.ld --specs=nosys.specs --specs=nano.specs \
          -Wl,--gc-sections -Wl,-Map=$(OUT)/$(NAME).map -static

SRC  = $(wildcard Core/Src/*.c App/Src/*.c Drivers/STM32F1xx_HAL_Driver/Src/*.c)
ASM  = $(wildcard Core/Startup/*.s)
OBJ  = $(SRC:%.c=$(OUT)/%.o) $(ASM:%.s=$(OUT)/%.o)

all: $(OUT)/$(NAME).hex $(OUT)/$(NAME).bin
	$(PREFIX)size $(OUT)/$(NAME).elf

# ST's own files trigger -Wextra notes that are not ours to fix.
$(OUT)/Drivers/%.o: CFLAGS += -w

$(OUT)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) -c $(CFLAGS) $< -o $@
$(OUT)/%.o: %.s
	@mkdir -p $(@D)
	$(CC) -c $(CPU) -x assembler-with-cpp $< -o $@
$(OUT)/$(NAME).elf: $(OBJ) STM32F103C8TX_FLASH.ld
	$(CC) $(OBJ) $(LDFLAGS) -o $@
%.hex: %.elf
	$(PREFIX)objcopy -O ihex $< $@
%.bin: %.elf
	$(PREFIX)objcopy -O binary $< $@

test:
	$(MAKE) -C Tests/host

clean:
	rm -rf build

-include $(OBJ:.o=.d)
.PHONY: all test clean
