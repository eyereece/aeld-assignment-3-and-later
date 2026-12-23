ifeq ($(origin CC),default)
CC = $(CROSS_COMPILE)gcc
endif

CC ?= $(CROSS_COMPILE)gcc
CFLAGS ?= -Wall -Wextra -g

.PHONY: all clean

all: writer

writer: writer.o
	$(CC) $(LDFLAGS) -o writer writer.o $(LDLIBS)

writer.o: writer.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c writer.c -o writer.o

clean:
	rm -f writer *.o
