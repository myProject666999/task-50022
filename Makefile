CC ?= gcc
CFLAGS ?= -O3 -std=c11 -Wall -Wextra -Wno-unused-parameter -pthread \
          -march=x86-64-v3 -flto -fno-semantic-interposition
CPPFLAGS = -Iinclude -Isrc -Igenerated
LDLIBS = -lm -lpthread
ARFLAGS = rcs

GEN_H = generated/ryu_tables.h
SRCS = src/ryu_double.c src/ryu_float.c src/dump.c src/dump_mt.c
OBJS = $(SRCS:src/%.c=build/%.o)

.PHONY: all clean test bench tables crosscheck

all: build/libfjson.a

tables: $(GEN_H)

$(GEN_H): tools/gen_tables.py
	python3 -I tools/gen_tables.py

build/%.o: src/%.c $(GEN_H)
	@mkdir -p build
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

build/libfjson.a: $(OBJS)
	ar rcs $@ $^

build/test_correct: tests/test_correct.c build/libfjson.a
	$(CC) $(CFLAGS) $(CPPFLAGS) $< build/libfjson.a -o $@ $(LDLIBS)

build/test_concurrency: tests/test_concurrency.c build/libfjson.a
	$(CC) $(CFLAGS) $(CPPFLAGS) $< build/libfjson.a -o $@ $(LDLIBS)

build/test_edge: tests/test_edge.c build/libfjson.a
	$(CC) $(CFLAGS) $(CPPFLAGS) $< build/libfjson.a -o $@ $(LDLIBS)

build/bench_main: bench/bench.c build/libfjson.a
	$(CC) $(CFLAGS) $(CPPFLAGS) $< build/libfjson.a -o $@ $(LDLIBS)

build/cli: tools/fjson_cli.c build/libfjson.a
	$(CC) $(CFLAGS) $(CPPFLAGS) $< build/libfjson.a -o $@ $(LDLIBS)

build/crossgen: tests/crossgen.c build/libfjson.a
	$(CC) $(CFLAGS) $(CPPFLAGS) $< build/libfjson.a -o $@ $(LDLIBS)

test: build/test_correct build/test_edge build/test_concurrency
	./build/test_edge
	./build/test_correct
	./build/test_concurrency

bench: build/bench_main
	./build/bench_main

clean:
	rm -rf build

# Cross-validate rendered text against Go's strconv (independent shortest
# round-trip implementation). Requires the Go toolchain.
crosscheck: build/crossgen
	mkdir -p build/xcheck
	cp tests/crosscheck.go build/xcheck/
	cd build/xcheck && go mod init xcheck >/dev/null 2>&1 || true
	./build/crossgen d64 5000000 12345 > build/xcheck/d64.txt
	./build/crossgen f32 5000000 12345 > build/xcheck/f32.txt
	cd build/xcheck && go run crosscheck.go d64 < d64.txt
	cd build/xcheck && go run crosscheck.go f32 < f32.txt
