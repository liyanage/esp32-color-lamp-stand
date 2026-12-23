IDF_PY ?= $(IDF_PATH)/tools/idf.py
PYTHON ?= python3
BATCH_COUNT ?= 10

.PHONY: build flash monitor flash-monitor flash-batch test-quote

build:
	$(PYTHON) "$(IDF_PY)" build

flash:
	$(PYTHON) "$(IDF_PY)" flash

monitor:
	$(PYTHON) "$(IDF_PY)" monitor

flash-monitor:
	$(PYTHON) "$(IDF_PY)" flash monitor

flash-batch:
	$(PYTHON) tools/flash_batch.py --idf-py "$(IDF_PY)" --count $(BATCH_COUNT)

CJSON_DIR := managed_components/espressif__cjson/cJSON

test-quote:
	mkdir -p build
	$(CC) -std=c11 -Wall -Wextra -Imain -I$(CJSON_DIR) -DCJSON_NESTING_LIMIT=16 \
		tools/test_cnbc_quote.c main/cnbc_quote.c main/quote_schedule.c $(CJSON_DIR)/cJSON.c -lm -o build/test_cnbc_quote
	build/test_cnbc_quote
