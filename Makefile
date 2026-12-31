# NOPS for Linux
#   make            build ./nops
#   make test       run the tests against a fake PS1 (no hardware needed)
#   make install    install to $(PREFIX)/bin (default /usr/local)

CXX      ?= g++
CXXFLAGS ?= -O2 -g
PREFIX   ?= /usr/local

override CXXFLAGS += -std=c++20 -Wall -Wextra -Wshadow -MMD -MP

SRCS := $(wildcard src/*.cpp)
OBJS := $(SRCS:src/%.cpp=build/%.o)

nops: $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $^

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -c -o $@ $<

build:
	mkdir -p build

test: nops
	python3 tests/test_nops.py

install: nops
	install -Dm755 nops $(DESTDIR)$(PREFIX)/bin/nops

clean:
	rm -rf build nops

.PHONY: test install clean
-include $(OBJS:.o=.d)
