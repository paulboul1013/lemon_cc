all: main

main:main.c
	gcc -o main main.c -Wall -Wextra -Werror

REGRESSIONS := $(wildcard tests/ch*_regressions.py)
BOOK_TESTS ?= $(HOME)/writing-a-c-compiler-tests
CHAPTER ?= 18

# Supplementary regression tests, including gcc interop; needs only gcc and python3.
test: main check-docs check-tests
	@set -e; for t in $(REGRESSIONS); do echo "== $$t"; python3 $$t ./main; done

# Every file, commit and lemon_cc identifier the docs name must exist.
check-docs:
	python3 scripts/check_doc_refs.py

# Compiler changes need a regression test in the chapter's tests/chNN_regressions.py.
check-tests:
	python3 scripts/check_tests.py

# The book's test suite for chapters 1..CHAPTER with extra credit; clone it to BOOK_TESTS first.
booktest: main
	$(BOOK_TESTS)/test_compiler ./main --chapter $(CHAPTER) --extra-credit

clean:
	rm -f main *.o

.PHONY: all test check-docs check-tests booktest clean
