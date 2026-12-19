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

# LR5: QP/C with its POSIX-QV port, so the active objects of App/ build and
# run on the host; the tests dispatch events to them directly.
QPC = $(FW)/Middlewares/qpc
QPC_INCLUDES = -isystem $(QPC)/include -isystem $(QPC)/ports/posix-qv

# App/ with -iquote: App/sched.h must not hide <sched.h>, which pthread.h of
# the QP/C POSIX port includes.
INCLUDES = -Ifakes -Ivendor/unity -iquote $(FW)/App -I$(FW)/Platform $(QPC_INCLUDES) \
           $(addprefix -I,$(patsubst %/,%,$(sort $(dir $(wildcard $(FW)/Devices/*/*.h)))))

# Logic analyzer exports used as test vectors (fakes/capture.c).
CAPTURES_DIR = $(abspath ../docs/captures)
CFLAGS  = -std=c11 -O0 -g $(SANITIZE) $(COVERAGE_FLAGS) $(INCLUDES) -MMD -MP \
          -DCAPTURES_DIR=\"$(CAPTURES_DIR)\"
LDFLAGS = $(SANITIZE) $(COVERAGE_FLAGS)
LDLIBS  = -lm -lpthread
WARNINGS = -Wall -Wextra -Werror

# App/aos.c only wires the AOs to FreeRTOS tasks (QActive_start with the
# FreeRTOS port attributes): it is the board start, not product logic.
APP_SOURCES  = $(filter-out $(FW)/App/aos.c,$(wildcard $(FW)/App/*.c))
FW_SOURCES   = $(wildcard $(FW)/Devices/*/*.c) $(APP_SOURCES) $(FW)/Platform/bus.c \
               $(FW)/Platform/mem_scan.c $(FW)/Platform/line_edit.c \
               $(FW)/Platform/metrics.c $(FW)/Platform/experiments.c
FAKE_SOURCES = $(wildcard fakes/*.c)
QPC_SOURCES  = $(wildcard $(QPC)/src/qf/*.c) $(QPC)/ports/posix-qv/qf_port.c
TEST_SOURCES = $(wildcard test_*.c)

FW_OBJECTS    = $(patsubst $(FW)/%.c,$(BUILD)/fw/%.o,$(FW_SOURCES))
FAKE_OBJECTS  = $(patsubst %.c,$(BUILD)/%.o,$(FAKE_SOURCES))
QPC_OBJECTS   = $(patsubst $(FW)/%.c,$(BUILD)/fw/%.o,$(QPC_SOURCES))
UNITY_OBJECT  = $(BUILD)/vendor/unity/unity.o
TEST_BINARIES = $(patsubst %.c,$(BUILD)/%,$(TEST_SOURCES))
OBJECTS       = $(FW_OBJECTS) $(FAKE_OBJECTS) $(QPC_OBJECTS) $(UNITY_OBJECT) $(TEST_BINARIES:=.o)

.PHONY: test coverage clean
.SECONDARY: $(OBJECTS)

test: $(TEST_BINARIES)
	@test -n "$(TEST_BINARIES)" || { echo "no tests found"; exit 1; }
	@failed=0; for t in $(TEST_BINARIES); do ./$$t || failed=1; done; \
	if [ $$failed -ne 0 ]; then echo "TESTS FAILED"; exit 1; fi; echo "ALL TESTS PASSED"

$(UNITY_OBJECT): WARNINGS = -w
$(QPC_OBJECTS): WARNINGS = -w
# The POSIX port needs pthread scheduling names that -std=c11 hides.
$(QPC_OBJECTS): CFLAGS += -D_GNU_SOURCE

$(BUILD)/fw/%.o: $(FW)/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(WARNINGS) -c $< -o $@

$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(WARNINGS) -c $< -o $@

$(BUILD)/test_%: $(BUILD)/test_%.o $(FW_OBJECTS) $(FAKE_OBJECTS) $(QPC_OBJECTS) $(UNITY_OBJECT)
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
