all: main

LOCAL_QBE := $(abspath ../qbe/qbe)
ifneq ($(wildcard $(LOCAL_QBE)),)
CPPFLAGS += -DLOCAL_QBE='"$(LOCAL_QBE)"'
endif

main: main.c qbe_types.inc qbe_emit.inc compiler_driver.inc
	gcc $(CPPFLAGS) $(CFLAGS) -o $@ main.c -Wall -Wextra

clean:
	rm -f main *.o
