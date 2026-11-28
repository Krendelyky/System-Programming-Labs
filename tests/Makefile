# Host tests for Devices/ and App/. No board, no ARM toolchain.
#
#   make            build and run every test_*.c

FW     = $(abspath ../firmware)
BUILD  ?= build
CC     = gcc

SANITIZE ?= -fsanitize=address,undefined -fno-sanitize-recover=all
COVERAGE_FLAGS ?=

INCLUDES = -Ifakes -Ivendor/unity -I$(FW)/App \
           $(addprefix -I,$(patsubst %/,%,$(sort $(dir $(wildcard $(FW)/Devices/*/*.h)))))

CFLAGS  = -std=c11 -O0 -g $(SANITIZE) $(COVERAGE_FLAGS) $(INCLUDES) -MMD -MP
LDFLAGS = $(SANITIZE) $(COVERAGE_FLAGS)
WARNINGS = -Wall -Wextra -Werror

FW_SOURCES   = $(wildcard $(FW)/Devices/*/*.c) $(wildcard $(FW)/App/*.c)
FAKE_SOURCES = $(wildcard fakes/*.c)
TEST_SOURCES = $(wildcard test_*.c)

FW_OBJECTS    = $(patsubst $(FW)/%.c,$(BUILD)/fw/%.o,$(FW_SOURCES))
FAKE_OBJECTS  = $(patsubst %.c,$(BUILD)/%.o,$(FAKE_SOURCES))
UNITY_OBJECT  = $(BUILD)/vendor/unity/unity.o
TEST_BINARIES = $(patsubst %.c,$(BUILD)/%,$(TEST_SOURCES))
OBJECTS       = $(FW_OBJECTS) $(FAKE_OBJECTS) $(UNITY_OBJECT) $(TEST_BINARIES:=.o)

.PHONY: test clean
.SECONDARY: $(OBJECTS)

test: $(TEST_BINARIES)
	@test -n "$(TEST_BINARIES)" || { echo "no tests found"; exit 1; }
	@failed=0; for t in $(TEST_BINARIES); do ./$$t || failed=1; done; \
	if [ $$failed -ne 0 ]; then echo "TESTS FAILED"; exit 1; fi; echo "ALL TESTS PASSED"

$(UNITY_OBJECT): WARNINGS = -w

$(BUILD)/fw/%.o: $(FW)/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(WARNINGS) -c $< -o $@

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(WARNINGS) -c $< -o $@

$(BUILD)/test_%: $(BUILD)/test_%.o $(FW_OBJECTS) $(FAKE_OBJECTS) $(UNITY_OBJECT)
	$(CC) $^ $(LDFLAGS) -o $@

clean:
	rm -rf build

-include $(OBJECTS:.o=.d)
