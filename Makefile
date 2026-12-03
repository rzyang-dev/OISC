CC ?= cc
ROOT := $(abspath .)
BUILD := $(ROOT)/build
TCC_BUILD := $(BUILD)/tcc
TCC_SRC := $(ROOT)/vendor/tinycc
TCC_BIN := $(TCC_BUILD)/subleq-tcc
SQVM := $(BUILD)/sqvm

TCC_SOURCES := $(wildcard $(TCC_SRC)/*.c $(TCC_SRC)/*.h)

.PHONY: all test clean tcc vm

all: tcc vm

tcc: $(TCC_BIN)

vm: $(SQVM)

$(TCC_BUILD)/config.mak:
	mkdir -p $(TCC_BUILD)
	cd $(TCC_BUILD) && $(TCC_SRC)/configure --cpu=subleq --cc="$(CC)" --disable-static

$(TCC_BIN): $(TCC_BUILD)/config.mak $(TCC_SOURCES)
	$(MAKE) -C $(TCC_BUILD) ONE_SOURCE=yes subleq-tcc

$(SQVM): tools/sqvm.c include/subleq.h
	mkdir -p $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra -I$(ROOT)/include \
		$(ROOT)/tools/sqvm.c -o $@

test: all
	SQVM=$(SQVM) TCC=$(TCC_BIN) ROOT=$(ROOT) sh $(ROOT)/tests/run.sh

clean:
	rm -rf $(BUILD)
