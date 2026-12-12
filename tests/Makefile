# Host tests for Devices/ and App/. No board, no ARM toolchain.
#
#   make            build and run every test_*.c
#   make coverage   instrumented run, lcov report, line threshold

FW     = $(abspath ../firmware)
BUILD  ?= build
CC     = gcc

# Line coverage required for Devices/ + App/.
COVERAGE_MIN ?= 90

SANITIZE ?= -fsanitize=address,undefined -fno-sanitize-recover=all
COVERAGE_FLAGS ?=

INCLUDES = -Ifakes -Ivendor/unity -I$(FW)/App -I$(FW)/Platform \
           $(addprefix -I,$(patsubst %/,%,$(sort $(dir $(wildcard $(FW)/Devices/*/*.h)))))

# Logic analyzer exports used as test vectors (fakes/capture.c).
CAPTURES_DIR = $(abspath ../docs/captures)
CFLAGS  = -std=c11 -O0 -g $(SANITIZE) $(COVERAGE_FLAGS) $(INCLUDES) -MMD -MP \
          -DCAPTURES_DIR=\"$(CAPTURES_DIR)\"
LDFLAGS = $(SANITIZE) $(COVERAGE_FLAGS)
LDLIBS  = -lm
WARNINGS = -Wall -Wextra -Werror

FW_SOURCES   = $(wildcard $(FW)/Devices/*/*.c) $(wildcard $(FW)/App/*.c) $(FW)/Platform/bus.c \
               $(FW)/Platform/bus_lock.c $(FW)/Platform/mem_scan.c
FAKE_SOURCES = $(wildcard fakes/*.c)
TEST_SOURCES = $(wildcard test_*.c)

FW_OBJECTS    = $(patsubst $(FW)/%.c,$(BUILD)/fw/%.o,$(FW_SOURCES))
FAKE_OBJECTS  = $(patsubst %.c,$(BUILD)/%.o,$(FAKE_SOURCES))
UNITY_OBJECT  = $(BUILD)/vendor/unity/unity.o
TEST_BINARIES = $(patsubst %.c,$(BUILD)/%,$(TEST_SOURCES))
OBJECTS       = $(FW_OBJECTS) $(FAKE_OBJECTS) $(UNITY_OBJECT) $(TEST_BINARIES:=.o)

.PHONY: test coverage clean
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
	$(CC) $^ $(LDFLAGS) $(LDLIBS) -o $@

COV = build/coverage

coverage:
	rm -rf $(COV)
	$(MAKE) test BUILD=$(COV) SANITIZE= COVERAGE_FLAGS=--coverage
	lcov --capture --directory $(COV)/fw --output-file $(COV)/all.info
	lcov --extract $(COV)/all.info '$(FW)/Devices/*' '$(FW)/App/*' \
	     --output-file $(COV)/coverage.info
	genhtml $(COV)/coverage.info --output-directory $(COV)/html
	lcov --list $(COV)/coverage.info
	@lcov --summary $(COV)/coverage.info 2>&1 | awk -v min=$(COVERAGE_MIN) \
	  '/lines\.*:/ { found = 1; pct = $$2; sub(/%/, "", pct); \
	     printf "line coverage %s%% (required %s%%)\n", pct, min; \
	     if (pct + 0 < min) bad = 1 } \
	   END { exit (!found || bad) }'

clean:
	rm -rf build

-include $(OBJECTS:.o=.d)
