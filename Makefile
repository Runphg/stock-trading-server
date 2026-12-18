CC = gcc
CFLAGS = -O2 -Wall -Icommon
LDLIBS = -lpthread

BIN = event_server thread_server stockclient multiclient

all: $(BIN)

# Task 1: select() 기반 이벤트 서버
event_server: task1_event/stockserver.c common/csapp.c common/csapp.h
	$(CC) $(CFLAGS) task1_event/stockserver.c common/csapp.c -o $@ $(LDLIBS)

# Task 2: 스레드 풀 서버
thread_server: task2_thread/stockserver.c common/csapp.c common/csapp.h
	$(CC) $(CFLAGS) task2_thread/stockserver.c common/csapp.c -o $@ $(LDLIBS)

stockclient: client/stockclient.c common/csapp.c common/csapp.h
	$(CC) $(CFLAGS) client/stockclient.c common/csapp.c -o $@ $(LDLIBS)

multiclient: client/multiclient.c common/csapp.c common/csapp.h
	$(CC) $(CFLAGS) client/multiclient.c common/csapp.c -o $@ $(LDLIBS)

clean:
	rm -f $(BIN)

.PHONY: all clean
