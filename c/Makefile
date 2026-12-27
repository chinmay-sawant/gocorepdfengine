# C corepdf engine — build, test, bench-driver wiring.
# Best-practice defaults: C11, warnings as errors, sanitizers for tests.
CC ?= clang
AR ?= ar

CFLAGS ?= -pthread -std=c11 -O2 -g -Wall -Wextra -Wpedantic -Wshadow -Wconversion \
          -Wsign-conversion -Werror -D_POSIX_C_SOURCE=200809L
CPPFLAGS += -Iinclude
LDLIBS = -lz -lm -pthread

BIN = corepdf
LIB = libcorepdf.a

SRCS = src/buf.c src/types.c src/doc.c src/write.c src/page.c src/content.c \
       src/layout.c src/image.c src/font.c src/color.c src/meta.c src/pdfa.c \
       src/structure.c src/extra.c src/model.c src/render.c src/engine.c src/bench.c
OBJS = $(SRCS:.c=.o)
TEST_SRCS = tests/test_smoke.c tests/test_page_content.c tests/test_layout.c \
            tests/test_image.c tests/test_color.c tests/test_font.c \
            tests/test_meta.c tests/test_structure.c tests/test_extra.c \
            tests/test_model.c tests/test_render.c tests/test_bench.c \
            tests/test_engine.c
TEST_BINS = $(TEST_SRCS:tests/%.c=build/%)

.PHONY: all release test test-asan clean check-format

all: $(BIN)

# -O3 binary the Python bench harnesses drive (bench_pdf.py / bench_x10.py).
release: CFLAGS := $(filter-out -O2,$(CFLAGS)) -O3 -DNDEBUG -flto=auto
release: clean $(BIN)

$(BIN): $(OBJS) src/main.o
	$(CC) $(CFLAGS) $(OBJS) src/main.o -o $@ $(LDLIBS)

$(LIB): $(OBJS)
	$(AR) rcs $@ $(OBJS)

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/%: tests/%.c $(LIB)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -fsanitize=address,undefined $< $(LIB) -o $@ $(LDLIBS)

# All module tests run under ASan+UBSan+LSan from the repo root (some tests
# load sampledata/ JSON by relative path); this is NOT a benchmark run.
test: $(TEST_BINS)
	cd .. && for b in $(TEST_BINS); do echo "== c/$$b"; ASAN_OPTIONS=detect_leaks=1 ./c/$$b || exit 1; done

test-asan: test

clean:
	rm -f $(OBJS) src/main.o $(BIN) $(LIB)
	rm -rf build

check-format:
	@echo "run: clang-format --dry-run --Werror include/*.h src/*.c tests/*.c (if clang-format is installed)"
