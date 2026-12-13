# Off-device tests for engine_core.cpp, built against the real Stockfish sources.
#
#   git clone --depth 1 --branch sf_19 https://github.com/official-stockfish/Stockfish.git sf
#   make -C tests -j4 run
#
# The NNUE net is not needed (NNUE_EMBEDDING_OFF): move generation, FEN handling and SAN do not
# evaluate. Search and the UCI plumbing in engine.mm are not covered here; they need the net.
SF  ?= ../sf/src
OBJ ?= obj

SF_SRCS := $(filter-out $(SF)/main.cpp,$(shell find $(SF) -name '*.cpp' -not -path '*/universal/*'))
SF_OBJS := $(patsubst $(SF)/%.cpp,$(OBJ)/sf/%.o,$(SF_SRCS))

CXXFLAGS ?= -std=c++17 -O1 -pthread -w -DNDEBUG -DIS_64BIT -DUSE_POPCNT -DNNUE_EMBEDDING_OFF -I$(SF) -I..

run: test_bm test_core
	./test_bm
	./test_core

# board_model has no Stockfish dependency
test_bm: ../board_model.cpp test_board_model.cpp ../board_model.h
	$(CXX) -std=c++17 -O1 -Wall -I.. ../board_model.cpp test_board_model.cpp -o $@

test_core: $(SF_OBJS) $(OBJ)/engine_core.o $(OBJ)/test_core.o
	$(CXX) -pthread $^ -o $@

$(OBJ)/sf/%.o: $(SF)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OBJ)/engine_core.o: ../engine_core.cpp ../engine_core.h
	@mkdir -p $(OBJ)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OBJ)/test_core.o: test_core.cpp ../engine_core.h
	@mkdir -p $(OBJ)
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(OBJ) test_core test_bm

.PHONY: run clean
