# Rust corepdf engine — build, test, bench-driver wiring. NO benchmark
# targets here by design: bench_pdf.py / bench_pages.py / bench_x10.py
# are run only on explicit request.
CARGO ?= cargo

.PHONY: all release test fmt clippy clean

all:
	$(CARGO) build

# Optimized binary the Python bench harnesses drive (build only; running
# the harnesses is a separate, explicit step).
release:
	$(CARGO) build --release

test:
	$(CARGO) test

fmt:
	$(CARGO) fmt

clippy:
	$(CARGO) clippy --all-targets

clean:
	rm -rf target
