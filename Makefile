CC      ?= cc
CFLAGS  ?= -O2 -g -Wall -Wextra -std=gnu11
CFLAGS  += -pthread -Icommon
LDFLAGS += -pthread

COMMON_SRC = common/net.c common/proto.c common/sha256.c common/util.c
COMMON_HDR = common/net.h common/proto.h common/sha256.h common/util.h
SERVER_SRC = server/main.c server/db.c server/handlers.c server/fsops.c server/log.c
SERVER_HDR = server/db.h server/handlers.h server/fsops.h server/log.h
CLIENT_SRC = client/main.c

all: fs_server fs_client

fs_server: $(SERVER_SRC) $(SERVER_HDR) $(COMMON_SRC) $(COMMON_HDR)
	$(CC) $(CFLAGS) -o $@ $(SERVER_SRC) $(COMMON_SRC) $(LDFLAGS)

fs_client: $(CLIENT_SRC) $(COMMON_SRC) $(COMMON_HDR)
	$(CC) $(CFLAGS) -o $@ $(CLIENT_SRC) $(COMMON_SRC) $(LDFLAGS)

# Chạy bộ kiểm thử + chấm điểm tự động theo thang điểm của đề
test: all
	python3 tests/grader.py

clean:
	rm -f fs_server fs_client
	rm -rf fs_server.dSYM fs_client.dSYM

.PHONY: all test clean
