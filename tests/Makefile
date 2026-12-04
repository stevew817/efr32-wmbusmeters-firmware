# Host unit tests for code that does not depend on the SDK.
#   make -C tests
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined
APP := ../apps/wmbus_efr32

test: test_wmbus_frame test_duty test_zwave_btl
	./test_wmbus_frame
	./test_duty
	./test_zwave_btl
	python3 test_uart_flash.py

test_wmbus_frame: test_wmbus_frame.c $(APP)/wmbus_frame.c $(APP)/wmbus_frame.h
	$(CC) $(CFLAGS) -I$(APP) -o $@ test_wmbus_frame.c $(APP)/wmbus_frame.c

test_duty: test_duty.c $(APP)/duty.c $(APP)/duty.h
	$(CC) $(CFLAGS) -I$(APP) -o $@ test_duty.c $(APP)/duty.c

test_zwave_btl: test_zwave_btl.c ../common/zwave_btl.c ../common/zwave_btl.h
	$(CC) $(CFLAGS) -I../common -o $@ test_zwave_btl.c ../common/zwave_btl.c

clean:
	rm -f test_wmbus_frame test_duty test_zwave_btl

.PHONY: test clean
