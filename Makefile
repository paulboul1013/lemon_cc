all: main

main:main.c
	gcc -o main main.c -Wall -Wextra

REGRESSIONS := $(wildcard tests/ch*_regressions.py)
BOOK_TESTS ?= $(HOME)/writing-a-c-compiler-tests
CHAPTER ?= 18

# Supplementary regression tests, including gcc interop; needs only gcc and python3.
test: main
	@set -e; for t in $(REGRESSIONS); do echo "== $$t"; python3 $$t ./main; done

# The book's test suite for chapters 1..CHAPTER with extra credit; clone it to BOOK_TESTS first.
booktest: main
	$(BOOK_TESTS)/test_compiler ./main --chapter $(CHAPTER) --extra-credit

clean:
	rm -f main *.o

.PHONY: all test booktest clean
