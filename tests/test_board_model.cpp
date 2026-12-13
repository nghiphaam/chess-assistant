// Decoder tests on synthetic memory laid out the way board_model.h derives it. They prove the
// decoder is self-consistent and rejects garbage; they cannot prove the layout matches the app.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>
// Apple's malloc_size() answers 0 for any pointer that is not a heap block. glibc has no safe
// equivalent, so the test keeps its own registry of the blocks it allocates.
static std::map<const void *, size_t> gBlocks;
static size_t heapSize(const void *p) { auto it = gBlocks.find(p); return it == gBlocks.end() ? 0 : it->second; }
#include "../board_model.h"
using namespace BoardModel;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

struct Pc { int file, rank; char c; };

static uint8_t *makePieces(const std::vector<Pc> &pcs, int sqBadAt = -1) {
    size_t sz = 32 + pcs.size() * 80 + 16;
    uint8_t *a = (uint8_t *)calloc(1, sz); gBlocks[a] = sz;
    int64_t n = (int64_t)pcs.size(); std::memcpy(a + 16, &n, 8);
    for (size_t i = 0; i < pcs.size(); i++) {
        uint8_t *e = a + 32 + i * 80;
        e[0] = (uint8_t)(pcs[i].rank * 8 + pcs[i].file + 1);
        if ((int)i == sqBadAt) e[0] = 99;
        char ch = pcs[i].c; bool black = ch >= 'a';
        const char *L = "pnbrqk"; int t = (int)(std::strchr(L, black ? ch : ch + 32) - L) + 1;
        e[32] = black ? 2 : 1; e[48] = (uint8_t)t;
    }
    return a;
}
static uint8_t *makeRights(std::vector<std::pair<int,int>> rs) {   // (color, rookFile)
    size_t sz = 32 + rs.size() * 48 + 16;
    uint8_t *a = (uint8_t *)calloc(1, sz); gBlocks[a] = sz;
    int64_t n = (int64_t)rs.size(); std::memcpy(a + 16, &n, 8);
    for (size_t i = 0; i < rs.size(); i++) { uint8_t *e = a + 32 + i * 48; e[0] = (uint8_t)rs[i].first; e[16] = (uint8_t)rs[i].second; }
    return a;
}

int main() {
    // a pointer must look like a heap pointer to the decoder; skip the test if malloc returned low addresses
    std::vector<Pc> pcs = { {4,0,'K'}, {0,0,'R'}, {7,0,'R'}, {4,7,'k'}, {0,7,'r'}, {7,7,'r'}, {4,1,'P'}, {3,6,'p'} };
    uint8_t *arr = makePieces(pcs);
    uint8_t *rights = makeRights({ {1,8}, {1,1}, {2,8}, {2,1} });
    if ((uint64_t)(uintptr_t)arr < 0x100000000ULL) { std::printf("SKIP: heap below 4GiB on this platform\n"); return 0; }

    uint8_t state[128]; std::memset(state, 0, sizeof state);
    state[0] = 1;                                                 // perspective: black at the bottom
    uint64_t pa = (uint64_t)(uintptr_t)arr, pr = (uint64_t)(uintptr_t)rights;
    std::memcpy(state + 8, &pa, 8);
    state[16] = 2;                                                // activeColor = black
    std::memcpy(state + 32, &pr, 8);

    Position p;
    CHECK(readBoardModel(state, sizeof state, heapSize, p) == Status::Ok);
    CHECK(std::string(p.placement) == "r3k2r/3p4/8/8/8/8/4P3/R3K2R");
    CHECK(p.activeColor == 1 && p.perspective == 1 && p.pieceCount == 8 && p.layoutVariant == 0);
    CHECK(std::string(p.castling) == "KQkq");

    // en passant: white pawn e5, black pawn d5 just advanced, white to move -> d6
    {
        std::vector<Pc> ep = { {4,0,'K'}, {4,7,'k'}, {4,4,'P'}, {3,4,'p'} };
        uint8_t *a3 = makePieces(ep); uint64_t pa3 = (uint64_t)(uintptr_t)a3;
        uint8_t st2[128]; std::memset(st2, 0, sizeof st2);
        std::memcpy(st2 + 8, &pa3, 8); st2[16] = 1;                 // white to move
        st2[8 + 32] = 7; st2[8 + 36] = 23;                          // halfmove 7, fullmove 23 (uint32, little endian)
        st2[8 + 56] = (uint8_t)(5 * 8 + 3 + 1); st2[8 + 64] = 1;    // d6, tag 1
        CHECK(readBoardModel(st2, sizeof st2, heapSize, p) == Status::Ok);
        CHECK(std::string(p.enPassant) == "d6" && p.halfmove == 7 && p.fullmove == 23);
        st2[8 + 64] = 2;                                            // Optional.none
        CHECK(readBoardModel(st2, sizeof st2, heapSize, p) == Status::Ok && std::string(p.enPassant) == "-");
        st2[8 + 64] = 1; st2[8 + 56] = (uint8_t)(5 * 8 + 5 + 1);    // f6: no black pawn on f5
        CHECK(readBoardModel(st2, sizeof st2, heapSize, p) == Status::Ok && std::string(p.enPassant) == "-");
        st2[8 + 56] = (uint8_t)(2 * 8 + 3 + 1);                     // d3 while white is to move: wrong rank
        CHECK(readBoardModel(st2, sizeof st2, heapSize, p) == Status::Ok && std::string(p.enPassant) == "-");
        std::memset(st2 + 8 + 32, 0xFF, 4); std::memset(st2 + 8 + 36, 0, 4);   // implausible counters fall back
        CHECK(readBoardModel(st2, sizeof st2, heapSize, p) == Status::Ok && p.halfmove == 0 && p.fullmove == 1);
    }

    // king moved: rights that no longer have king+rook at home are dropped
    std::vector<Pc> moved = { {5,0,'K'}, {0,0,'R'}, {7,0,'R'}, {4,7,'k'}, {0,7,'r'}, {7,7,'r'} };
    uint8_t *arr2 = makePieces(moved); uint64_t pa2 = (uint64_t)(uintptr_t)arr2;
    std::memcpy(state + 8, &pa2, 8);
    CHECK(readBoardModel(state, sizeof state, heapSize, p) == Status::Ok && std::string(p.castling) == "kq");

    // empty castling array (non-heap pointer) -> "-"
    uint64_t none = 0x0000000100000010ULL; std::memcpy(state + 32, &none, 8);
    CHECK(readBoardModel(state, sizeof state, heapSize, p) == Status::Ok && std::string(p.castling) == "-");

    // fallback scan: pieces pointer 16 bytes further in than derived
    uint8_t shifted[160]; std::memset(shifted, 0, sizeof shifted);
    std::memcpy(shifted + 24, &pa, 8); shifted[24 - 8] = 0; shifted[32] = 1;       // perspective @16, pieces @24, activeColor @32
    shifted[16] = 0;
    CHECK(readBoardModel(shifted, sizeof shifted, heapSize, p) == Status::Ok && p.layoutVariant == 1 && p.activeColor == 0 && p.perspective == 0);

    // rejections
    uint8_t *bad = makePieces(pcs, 3); uint64_t pb = (uint64_t)(uintptr_t)bad; std::memcpy(state + 8, &pb, 8);
    CHECK(readBoardModel(state, sizeof state, heapSize, p) != Status::Ok);
    std::vector<Pc> nokings = { {0,0,'R'}, {0,7,'r'} }; uint8_t *nk = makePieces(nokings); uint64_t pn = (uint64_t)(uintptr_t)nk;
    std::memcpy(state + 8, &pn, 8);
    CHECK(readBoardModel(state, sizeof state, heapSize, p) != Status::Ok);
    std::memcpy(state + 8, &pa, 8); state[16] = 0;                                  // activeColor unspecified
    CHECK(readBoardModel(state, sizeof state, heapSize, p) == Status::BadActiveColor);
    uint8_t zeros[128] = {0};
    CHECK(readBoardModel(zeros, sizeof zeros, heapSize, p) != Status::Ok);
    CHECK(readBoardModel(state, 8, heapSize, p) == Status::StateTooSmall);

    std::printf(fails ? "%d FAILURES\n" : "board_model tests passed\n", fails);
    return fails ? 1 : 0;
}
