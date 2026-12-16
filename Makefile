ifeq ($(OS),Windows_NT)
    SHELL    = cmd.exe
    PLATFORM = windows
    EXE      = .exe
    LDLIBS   = -lws2_32
    MKDIR    = mkdir $(subst /,\,$@)
    CLEAN    = if exist build rmdir /S /Q build
else
    PLATFORM = linux
    EXE      =
    LDLIBS   =
    MKDIR    = mkdir -p $@
    CLEAN    = rm -rf build
endif

BUILD = build/$(PLATFORM)

# Compiler and flags, set once and used everywhere
CXX      = g++
CXXFLAGS = -std=c++17 -Wall -Wshadow -g -MMD -MP

# Optional: build with sanitizers, e.g.  make all run SANITIZE=address,undefined
comma := ,
SANITIZE ?=
ifneq ($(SANITIZE),)
    CXXFLAGS += -fsanitize=$(SANITIZE) -fno-sanitize-recover=all -fno-omit-frame-pointer
    BUILD := $(BUILD)-$(subst $(comma),-,$(SANITIZE))
endif

# Shared code: every reusable .cpp goes in this list, and only this list
LIB_OBJS = $(BUILD)/http.o $(BUILD)/socket.o $(BUILD)/options.o $(BUILD)/connection.o $(BUILD)/epoll.o $(BUILD)/event_loop.o
LIB      = $(BUILD)/libserver.a

# Programs: every *_test.cpp is found automatically and compiled into its own program; the linker will pull in only the pieces of the library that are needed
PROGRAMS = $(patsubst %.cpp,$(BUILD)/%$(EXE),$(wildcard *_test.cpp))
APPS     = $(BUILD)/server$(EXE)

all: $(PROGRAMS) $(APPS)

# Bundle the shared objects into one static library
$(LIB): $(LIB_OBJS)
	ar rcs $@ $^

# Any program = its own .o + the library; the linker takes only the pieces it needs
$(PROGRAMS) $(APPS): $(BUILD)/%$(EXE): $(BUILD)/%.o $(LIB)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# Compile each .cpp into a .o; header dependencies come from the generated .d files
$(BUILD)/%.o: %.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD):
	$(MKDIR)

# Run every program, one after another
RUN_TARGETS = $(addprefix run-,$(PROGRAMS))

run: $(RUN_TARGETS)

$(RUN_TARGETS): run-%: %
	./$<

# Fuzzing (Linux + clang only): make fuzz, make fuzz-request FUZZ_TIME=300, or make fuzzers to only build
# Separate from the rules above: it needs clang++, and -fsanitize=fuzzer supplies its own main()
FUZZ_DIR   = build/fuzz
FUZZ_CXX   = clang++
FUZZ_FLAGS = -std=c++17 -g -O1 -fsanitize=fuzzer,address,undefined
FUZZ_TIME ?= 60

# fuzz/fuzz_date.cpp -> date: the short name picks the seed folder and the corpus folder too
FUZZ_NAMES = $(patsubst fuzz/fuzz_%.cpp,%,$(wildcard fuzz/fuzz_*.cpp))
FUZZERS    = $(addprefix $(FUZZ_DIR)/fuzz_,$(FUZZ_NAMES))
FUZZ_RUNS  = $(addprefix fuzz-,$(FUZZ_NAMES))

fuzzers: $(FUZZERS)

# Each fuzzer = its own file + http.cpp; http.h is listed because there are no .d files here
$(FUZZERS): $(FUZZ_DIR)/fuzz_%: fuzz/fuzz_%.cpp http.cpp http.h | $(FUZZ_DIR)
	$(FUZZ_CXX) $(FUZZ_FLAGS) $< http.cpp -o $@

$(FUZZ_DIR):
	$(MKDIR)

fuzz: $(FUZZ_RUNS)

# $* is the short name: build/fuzz/corpus-date grows over time, fuzz/seeds/date is only read
$(FUZZ_RUNS): fuzz-%: $(FUZZ_DIR)/fuzz_%
	mkdir -p $(FUZZ_DIR)/corpus-$*
	./$< $(FUZZ_DIR)/corpus-$* fuzz/seeds/$* -max_total_time=$(FUZZ_TIME)

# Delete everything that was built
clean:
	$(CLEAN)

.PHONY: all run clean fuzzers fuzz $(RUN_TARGETS) $(FUZZ_RUNS)

# Keep the .o files: make would otherwise delete them as 'intermediate' files
.SECONDARY:

# Pull in the dependency files that g++ generated (if any exist yet)
-include $(wildcard $(BUILD)/*.d)
