CC ?= gcc

CPPFLAGS := -D_POSIX_C_SOURCE=200809L
CFLAGS := -std=c11 \
          -Wall \
          -Wextra \
          -Wpedantic \
          -Wformat=2 \
          -Wshadow \
          -Wconversion \
          -O2 \
          -g
LDLIBS := -lcrypto

SERVER_OBJS := \
    server.o \
    socket_manager.o \
    command.o \
    auth.o \
    inventory.o \
    auction.o \
    bidding.o \
    storage.o \
    shutdown.o \
    error_handler.o \
    validation.o \
    notifications.o

.PHONY: all clean run-server check format

all: auction_server auction_admin auction_client

auction_server: $(SERVER_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

auction_admin: admin.o net_client.o validation.o
	$(CC) $(CFLAGS) -o $@ $^

auction_client: client.o net_client.o
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c common.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

server.o socket_manager.o command.o auth.o inventory.o auction.o bidding.o \
storage.o shutdown.o notifications.o: server.h

net_client.o admin.o client.o: net_client.h

run-server: auction_server
	./auction_server

check: all
	python3 tests/smoke_test.py
	python3 tests/client_flow_test.py
	python3 tests/admin_profile_test.py
	python3 tests/admin_live_stream_test.py
	python3 tests/admin_presence_test.py
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/schedule_input_test.c net_client.c validation.c -o tests/schedule_input_test
	./tests/schedule_input_test
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/item_validation_test.c validation.c -o tests/item_validation_test
	./tests/item_validation_test
	rm -f tests/schedule_input_test tests/item_validation_test

format:
	clang-format -i --style=file *.c *.h

clean:
	rm -f *.o auction_server auction_admin auction_client tests/schedule_input_test tests/item_validation_test
