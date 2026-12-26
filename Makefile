CXX ?= c++
CXXFLAGS := -std=c++20 -Wall -Wextra -Wpedantic -Werror -Iinclude
PYTHON ?= python3
HEADERS := $(wildcard include/ob/*.hpp)

all: build/demo build/bench build/tests

build/demo: examples/demo.cpp $(HEADERS) | build
	$(CXX) $(CXXFLAGS) -O2 $< -o $@

build/bench: bench/bench.cpp $(HEADERS) | build
	$(CXX) $(CXXFLAGS) -O3 -DNDEBUG $< -o $@

# Tests run with address and undefined-behaviour sanitizers.
build/tests: tests/test_books.cpp $(HEADERS) | build
	$(CXX) $(CXXFLAGS) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $< -o $@

python/orderbook/_ob.so: python/orderbook/capi.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) -O3 -DNDEBUG -fPIC -shared -fvisibility=hidden $< -o $@

build:
	mkdir -p build

test: build/tests
	./build/tests
bench: build/bench
	./build/bench
demo: build/demo
	./build/demo
python: python/orderbook/_ob.so
test-python: python
	PYTHONPATH=python $(PYTHON) tests/test_python.py
clean:
	rm -rf build python/orderbook/_ob.so

.PHONY: all test bench demo python test-python clean
