PRESET ?= debug
TEST_PRESET ?= debug-test
JOBS ?= $(shell nproc)
SOURCES = $(shell find include lib tests \( -name '*.hpp' -o -name '*.cpp' \))

.PHONY: all build test sanitize format format-check distclean

all: build

build:
	cmake --preset $(PRESET)
	cmake --build --preset $(PRESET) -j $(JOBS)

test:
	cmake --preset $(TEST_PRESET)
	cmake --build --preset $(TEST_PRESET) -j $(JOBS)
	ctest --preset $(TEST_PRESET) -j $(JOBS) $(TEST_ARGS)

# The tests with address and undefined behavior sanitizers.
sanitize:
	$(MAKE) test TEST_PRESET=sanitize-test

format:
	clang-format -i $(SOURCES)

format-check:
	clang-format --dry-run -Werror $(SOURCES)

distclean:
	rm -rf build
