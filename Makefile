CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -pthread
SRC      := main.cpp SystemEmulator.cpp Scheduler.cpp MemoryManager.cpp Instruction.cpp

csopesy: $(SRC) $(wildcard *.h)
	$(CXX) $(CXXFLAGS) $(SRC) -o csopesy

clean:
	rm -f csopesy csopesy.exe

test: tests/sim_test.cpp Scheduler.cpp MemoryManager.cpp Instruction.cpp $(wildcard *.h)
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined tests/sim_test.cpp Scheduler.cpp MemoryManager.cpp Instruction.cpp -o sim_test
	./sim_test
