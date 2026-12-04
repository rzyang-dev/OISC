CC ?= cc
ROOT := $(abspath .)
BUILD := $(ROOT)/build
EXEEXT := $(if $(filter Windows_NT,$(OS)),.exe)
TCC_BUILD := $(BUILD)/tcc
TCC_SRC := $(ROOT)/vendor/tinycc
TCC_BIN := $(TCC_BUILD)/subleq-tcc$(EXEEXT)
SQVM := $(BUILD)/sqvm$(EXEEXT)
SAN_SQVM := $(BUILD)/sqvm-sanitize$(EXEEXT)
RUNTIME_OBJ := $(TCC_BUILD)/subleq/oisc.o
C4_SOURCE ?= $(BUILD)/c4.c

QEMU ?=
LLVM_MC ?=
LLVM_OBJCOPY ?=
PYTHON ?=
PYTHON_ARGS ?=
NODE ?= node
PYTHON_CMD = $(if $(strip $(PYTHON)),"$(PYTHON)" $(PYTHON_ARGS),python3)

TCC_SOURCES := $(wildcard $(TCC_SRC)/*.c $(TCC_SRC)/*.h)

.PHONY: all test demo web-test web-design-data web-design-check trace-examples fuzz bench profile-bench lane-sweep ternary-sweep ternary-lane-sweep ternary-structure-sweep compiler-sweep research-test hardware-envelope hardware-model hardware-model-test paper-data report sanitize-test streamed-tcc-test forth-hardening-test \
	sanitize-streamed-tcc-test \
	c4-fetch c4-smoke c4-streamed-smoke c4-streamed-self \
	c4-streamed-context-smoke c4-streamed-bootstrap \
	c4-self c4-bootstrap qemu-flat-check qemu-flat-smoke clean tcc runtime vm

all: tcc runtime vm

tcc: $(TCC_BIN)

vm: $(SQVM)

runtime: $(RUNTIME_OBJ)

$(TCC_BUILD)/config.mak:
	mkdir -p $(TCC_BUILD)
	cd $(TCC_BUILD) && sh $(TCC_SRC)/configure --cpu=subleq --cc="$(CC)" --disable-static

$(TCC_BIN): $(TCC_BUILD)/config.mak $(TCC_SOURCES)
	$(MAKE) -C $(TCC_BUILD) ONE_SOURCE=yes subleq-tcc$(EXEEXT)

$(RUNTIME_OBJ): $(TCC_BIN) runtime/oisc.c include/oisc.h
	mkdir -p $(dir $@)
	$(TCC_BIN) -B$(TCC_BUILD) -I$(ROOT)/include -nostdlib \
		-c $(ROOT)/runtime/oisc.c -o $@

$(SQVM): tools/sqvm.c include/subleq.h
	mkdir -p $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -idirafter $(ROOT)/include \
		$(ROOT)/tools/sqvm.c -o $@

$(SAN_SQVM): tools/sqvm.c include/subleq.h
	mkdir -p $(BUILD)
	$(CC) -std=c11 -O1 -g -fsanitize=address,undefined \
		-fno-omit-frame-pointer -Wall -Wextra -idirafter $(ROOT)/include \
		$(ROOT)/tools/sqvm.c -o $@

test: all demo research-test
	SQVM=$(SQVM) TCC=$(TCC_BIN) ROOT=$(ROOT) sh $(ROOT)/tests/run.sh

demo: all
	$(PYTHON_CMD) $(ROOT)/tools/tour.py --tcc $(TCC_BIN) --sqvm $(SQVM) \
		--root $(ROOT)

web-design-data: profile-bench
	$(PYTHON_CMD) $(ROOT)/tools/make_web_design_data.py \
		--profile $(ROOT)/benchmarks/results/profile_bench.json \
		--configs $(ROOT)/benchmarks/configs/tiny.json \
			$(ROOT)/benchmarks/configs/balanced.json \
			$(ROOT)/benchmarks/configs/wide_simd.json \
			$(ROOT)/benchmarks/configs/compute_bound.json \
		--output $(ROOT)/web/design-data.js

web-design-check: web-design-data
	$(NODE) --check $(ROOT)/web/design.js
	$(NODE) --check $(ROOT)/web/design-data.js

web-test: all web-design-check
	$(NODE) $(ROOT)/web/selftest.js
	$(NODE) $(ROOT)/web/streams_selftest.js
	$(PYTHON_CMD) $(ROOT)/tools/web_conformance.py --node "$(NODE)" \
		--sqvm $(SQVM) --root $(ROOT)

trace-examples: vm
	$(PYTHON_CMD) $(ROOT)/tools/make_trace_examples.py --sqvm $(SQVM) \
		--root $(ROOT)

fuzz: all
	$(PYTHON_CMD) $(ROOT)/tests/fuzz_expr.py --tcc $(TCC_BIN) --sqvm $(SQVM) \
		--root $(ROOT) --seed 1 --count 8
	$(PYTHON_CMD) $(ROOT)/tests/fuzz_streamed.py --sqvm $(SQVM) \
		--seed 1 --count 16
	$(PYTHON_CMD) $(ROOT)/tests/fuzz_simd.py --sqvm $(SQVM) \
		--seed 1 --count 64
	$(PYTHON_CMD) $(ROOT)/tests/fuzz_mailbox.py --sqvm $(SQVM) \
		--seed 1 --count 24
	$(PYTHON_CMD) $(ROOT)/tests/fuzz_shared.py --tcc $(TCC_BIN) --sqvm $(SQVM) \
		--root $(ROOT) --seed 1 --count 12
	$(PYTHON_CMD) $(ROOT)/tests/fuzz_scheduler.py --sqvm $(SQVM) \
		--seed 1 --count 64
	$(PYTHON_CMD) $(ROOT)/tests/fuzz_ring.py --tcc $(TCC_BIN) --sqvm $(SQVM) \
		--root $(ROOT) --seed 1 --count 16

bench: all
	$(PYTHON_CMD) $(ROOT)/tests/bench.py --tcc $(TCC_BIN) --sqvm $(SQVM) \
		--root $(ROOT)

profile-bench: all
	$(PYTHON_CMD) $(ROOT)/tools/profile_bench.py --tcc $(TCC_BIN) \
		--sqvm $(SQVM) --root $(ROOT) --cc "$(CC)"

lane-sweep: all
	$(PYTHON_CMD) $(ROOT)/tools/simd_lane_sweep.py --sqvm $(SQVM) \
		--root $(ROOT)

ternary-sweep: all
	$(PYTHON_CMD) $(ROOT)/tools/ternary_kernel_sweep.py --sqvm $(SQVM) \
		--root $(ROOT)

ternary-lane-sweep: all
	$(PYTHON_CMD) $(ROOT)/tools/ternary_lane_sweep.py --sqvm $(SQVM) \
		--root $(ROOT)

ternary-structure-sweep: all
	$(PYTHON_CMD) $(ROOT)/tools/ternary_structure_sweep.py \
		--sqvm $(SQVM) --root $(ROOT)

compiler-sweep: all
	$(PYTHON_CMD) $(ROOT)/tools/compiler_sweep.py --root $(ROOT) \
		--tcc $(TCC_BIN) --sqvm $(SQVM)

research-test: all
	$(PYTHON_CMD) -m unittest discover -s $(ROOT)/tests \
		-p 'test_hardware_model.py' -v
	$(PYTHON_CMD) -m unittest discover -s $(ROOT)/tests \
		-p 'test_ternary_kernel_sweep.py' -v
	$(PYTHON_CMD) -m unittest discover -s $(ROOT)/tests \
		-p 'test_ternary_lane_sweep.py' -v
	$(PYTHON_CMD) -m unittest discover -s $(ROOT)/tests \
		-p 'test_ternary_structure_sweep.py' -v
	$(PYTHON_CMD) -m unittest discover -s $(ROOT)/tests \
		-p 'test_hardware_envelope.py' -v
	$(PYTHON_CMD) -m unittest discover -s $(ROOT)/tests \
		-p 'test_compiler_sweep.py' -v
	$(PYTHON_CMD) -m unittest discover -s $(ROOT)/tests \
		-p 'test_web_design_data.py' -v

hardware-envelope: profile-bench
	$(PYTHON_CMD) $(ROOT)/tools/hardware_envelope.py \
		--profile $(ROOT)/benchmarks/results/profile_bench.json \
		--target-time-us 1000 --frequency-hz 1000000000 \
		--format json \
		--output $(ROOT)/benchmarks/results/hardware_envelope.json
	$(PYTHON_CMD) $(ROOT)/tools/hardware_envelope.py \
		--profile $(ROOT)/benchmarks/results/profile_bench.json \
		--target-time-us 1000 --frequency-hz 1000000000 \
		--format csv \
		--output $(ROOT)/benchmarks/results/hardware_envelope.csv

hardware-model: profile-bench
	$(PYTHON_CMD) $(ROOT)/tools/hardware_model.py \
		--profile $(ROOT)/benchmarks/results/profile_bench.json \
		--config $(ROOT)/benchmarks/configs/tiny.json \
			$(ROOT)/benchmarks/configs/balanced.json \
			$(ROOT)/benchmarks/configs/wide_simd.json \
			$(ROOT)/benchmarks/configs/compute_bound.json \
		--format json \
		--output $(ROOT)/benchmarks/results/hardware_projection.json
	$(PYTHON_CMD) $(ROOT)/tools/hardware_model.py \
		--profile $(ROOT)/benchmarks/results/profile_bench.json \
		--config $(ROOT)/benchmarks/configs/tiny.json \
			$(ROOT)/benchmarks/configs/balanced.json \
			$(ROOT)/benchmarks/configs/wide_simd.json \
			$(ROOT)/benchmarks/configs/compute_bound.json \
		--format csv \
		--output $(ROOT)/benchmarks/results/hardware_projection.csv

hardware-model-test:
	$(PYTHON_CMD) -m unittest discover -s $(ROOT)/tests \
		-p 'test_hardware_model.py' -v

paper-data:
	$(PYTHON_CMD) $(ROOT)/tools/make_paper_data.py --root $(ROOT)

report: profile-bench lane-sweep ternary-sweep ternary-lane-sweep ternary-structure-sweep compiler-sweep hardware-envelope hardware-model web-design-data paper-data
	cd $(ROOT)/paper && latexmk -xelatex -interaction=nonstopmode \
		-halt-on-error -file-line-error main.tex
	mkdir -p $(ROOT)/output/pdf
	cp $(ROOT)/paper/main.pdf \
		$(ROOT)/output/pdf/OISC_Lab_Workload_Hardware_Report.pdf

sanitize-test: all $(SAN_SQVM)
	SQVM=$(SAN_SQVM) TCC=$(TCC_BIN) ROOT=$(ROOT) sh $(ROOT)/tests/run.sh

sanitize-streamed-tcc-test: all $(SAN_SQVM)
	TCC=$(TCC_BIN) SQVM=$(SAN_SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/streamed_tcc.sh

c4-fetch:
	sh $(ROOT)/tests/fetch_c4.sh "$(C4_SOURCE)"

streamed-tcc-test: all
	TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/streamed_tcc.sh

forth-hardening-test: all
	TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/forth/text_key_hardening.sh

c4-smoke: all
	C4_SOURCE=$(C4_SOURCE) TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/c4_smoke.sh

c4-streamed-smoke: all
	C4_SOURCE=$(C4_SOURCE) TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/c4_streamed.sh smoke

c4-streamed-context-smoke: all
	C4_SOURCE=$(C4_SOURCE) TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/c4_streamed.sh context0

c4-streamed-self: all
	C4_SOURCE=$(C4_SOURCE) TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/c4_streamed.sh self

c4-streamed-bootstrap: all
	C4_SOURCE=$(C4_SOURCE) TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/c4_streamed.sh bootstrap

c4-self: all
	C4_SOURCE=$(C4_SOURCE) TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/c4_self.sh

c4-bootstrap: all
	C4_SOURCE=$(C4_SOURCE) TCC=$(TCC_BIN) SQVM=$(SQVM) ROOT=$(ROOT) \
		sh $(ROOT)/tests/c4_bootstrap.sh

qemu-flat-check:
	ROOT="$(ROOT)" QEMU="$(QEMU)" LLVM_MC="$(LLVM_MC)" \
		LLVM_OBJCOPY="$(LLVM_OBJCOPY)" PYTHON="$(PYTHON)" \
		PYTHON_ARGS="$(PYTHON_ARGS)" \
		sh "$(ROOT)/tests/qemu_flat_smoke.sh" --check-tools

qemu-flat-smoke: qemu-flat-check
	$(MAKE) all
	TCC="$(TCC_BIN)" ROOT="$(ROOT)" QEMU="$(QEMU)" \
		LLVM_MC="$(LLVM_MC)" LLVM_OBJCOPY="$(LLVM_OBJCOPY)" \
		PYTHON="$(PYTHON)" PYTHON_ARGS="$(PYTHON_ARGS)" \
		sh "$(ROOT)/tests/qemu_flat_smoke.sh"

clean:
	rm -rf $(BUILD)
