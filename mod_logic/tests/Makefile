# Makefile test độc lập cho mod_logic (không cần Geode).
#   make test   -> build + chạy raycast + spawner + cli cross-check
CXX      ?= g++
CXXFLAGS ?= -std=c++20 -Wall -Wextra -O2
BUILD     = build

all: test

test: raycast spawner cli
	$(BUILD)/raycast_tests
	$(BUILD)/spawner_tests
	@echo 'cli sẵn sàng: echo "..." | $(BUILD)/spawner_from_stdin'

raycast: $(BUILD)
	$(CXX) $(CXXFLAGS) test_raycast.cpp ../raycast_bot.cpp -o $(BUILD)/raycast_tests

spawner: $(BUILD)
	$(CXX) $(CXXFLAGS) test_spawner.cpp ../spawner.cpp ../raycast_bot.cpp -o $(BUILD)/spawner_tests

cli: $(BUILD)
	$(CXX) $(CXXFLAGS) spawner_from_stdin.cpp ../spawner.cpp ../raycast_bot.cpp -o $(BUILD)/spawner_from_stdin

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)

.PHONY: all test raycast spawner cli clean
