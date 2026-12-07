# Host-side tests for the gateway firmware. No ESP8266 SDK or hardware needed:
# the firmware sources in ../main are compiled unchanged against stubs/ and mocks/.
#
#   make            unit tests + web page checks
#   make unit       C unit tests only
#   make page       web page checks only (needs node; NODE="docker run -i --rm node:20-alpine node")
#   make cppcheck   static analysis of ../main (needs cppcheck)
#   make clean

MAIN    := ../main
BUILD   ?= build
CC      ?= gcc
PYTHON  ?= python3
NODE    ?= node
CFLAGS  ?= -std=gnu11 -O1 -g -Wall -Wextra
SAN     ?= -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
INC     := -Istubs -Imocks -I. -I$(MAIN) -I$(BUILD)
MOCKS   := mocks/mock_rtos.c mocks/mock_nvs.c
ALL_CFLAGS = $(CFLAGS) $(SAN) $(INC)

TESTS := test_jsonw test_config test_lora test_web_helpers test_mqtt_helpers test_gateway_helpers

.PHONY: all unit page cppcheck clean
all: unit page

unit: $(addprefix $(BUILD)/,$(TESTS))
	@set -e; for t in $^; do echo "== $$t"; TMPDIR=$(BUILD) ./$$t; done

$(BUILD):
	mkdir -p $@

$(BUILD)/test_jsonw: test_jsonw.c $(MAIN)/jsonw.c test.h | $(BUILD)
	$(CC) $(ALL_CFLAGS) -o $@ test_jsonw.c $(MAIN)/jsonw.c

$(BUILD)/test_config: test_config.c $(MAIN)/configuration.c $(MOCKS) test.h | $(BUILD)
	$(CC) $(ALL_CFLAGS) -o $@ test_config.c $(MAIN)/configuration.c $(MOCKS)

$(BUILD)/test_lora: test_lora.c $(MAIN)/lora.c $(MAIN)/configuration.c $(MOCKS) mocks/mock_sx127x.c test.h | $(BUILD)
	$(CC) $(ALL_CFLAGS) -o $@ test_lora.c $(MAIN)/lora.c $(MAIN)/configuration.c $(MOCKS) mocks/mock_sx127x.c -lm

# Static helpers are copied out of the firmware sources (unchanged) by tools/extract.py.
$(BUILD)/web_helpers.inc: $(MAIN)/webserver.c tools/extract.py | $(BUILD)
	$(PYTHON) tools/extract.py $< $@ --define SEND_BUF_SIZE \
	    --func send_raw --func send_escaped --func send_until_token --func send_template_chunk \
	    --func format_freq_mhz --func hex_val --line 'typedef enum { FORM_MISSING' \
	    --func form_get --func form_get_int --func parse_mhz --func hex_encode --func hex_decode_str \
	    --define SETUP_AP_WINDOW_MS --func setup_ap_should_stop

$(BUILD)/mqtt_helpers.inc: $(MAIN)/mqtt_manager.c tools/extract.py | $(BUILD)
	$(PYTHON) tools/extract.py $< $@ --func led_mode_name --func cr_name --func hex_decode

$(BUILD)/gateway_helpers.inc: $(MAIN)/gateway.c tools/extract.py | $(BUILD)
	$(PYTHON) tools/extract.py $< $@ --func format_payload_for_log

$(BUILD)/test_web_helpers: test_web_helpers.c $(BUILD)/web_helpers.inc $(MAIN)/configuration.c $(MOCKS) test.h
	$(CC) $(ALL_CFLAGS) -o $@ test_web_helpers.c $(MAIN)/configuration.c $(MOCKS)

$(BUILD)/test_mqtt_helpers: test_mqtt_helpers.c $(BUILD)/mqtt_helpers.inc test.h
	$(CC) $(ALL_CFLAGS) -o $@ test_mqtt_helpers.c

$(BUILD)/test_gateway_helpers: test_gateway_helpers.c $(BUILD)/gateway_helpers.inc test.h
	$(CC) $(ALL_CFLAGS) -o $@ test_gateway_helpers.c

page:
	@echo "== web page"
	$(PYTHON) tools/check_page.py $(MAIN) --node "$(NODE)"

cppcheck:
	cppcheck --enable=warning,portability,performance --std=c11 --quiet --error-exitcode=1 \
	    --suppressions-list=cppcheck-suppressions.txt --include=cppcheck-config.h -I $(MAIN) $(MAIN)

clean:
	rm -rf $(BUILD)
