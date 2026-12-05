CC ?= clang
CFLAGS ?= -O2 -Wall -Wextra -Werror -arch x86_64
LDFLAGS ?= -framework CoreFoundation -framework IOKit

TARGET = eric-awdl-rtgd

all: $(TARGET)

$(TARGET): eric_awdl_rtgd.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f $(TARGET)

.PHONY: all clean
