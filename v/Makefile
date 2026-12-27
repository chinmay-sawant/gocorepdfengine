# V corepdf engine — build, test, bench-driver wiring. NO benchmark targets
# here by design: bench_pdf.py / bench_x10.py are run only on explicit request.
V ?= v

.PHONY: all release test fmt vet clean

all: corepdf

corepdf:
	$(V) -o corepdf .

# Optimized binary the Python bench harnesses drive (build only; running the
# harnesses is a separate, explicit step).
release:
	$(V) -prod -o corepdf .

# `v test .` needs cwd = v/ for the sampledata-relative test paths it resolves;
# tests that load ../sampledata handle both cwds (see model/bench tests).
test:
	$(V) test .

fmt:
	$(V) fmt -w .

vet:
	$(V) vet .

clean:
	rm -f corepdf
