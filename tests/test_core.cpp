// Off-device checks for engine_core. Needs the Stockfish sources only (no NNUE net).
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "../engine_core.h"
using namespace EngineCore;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (!(_a == _b)) { std::printf("FAIL line %d: %s == %s  (got '%s')\n", __LINE__, #a, #b, std::string(_a).c_str()); fails++; } } while (0)

static const char *START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

static unsigned long perft(const std::string &fen, int depth) {
    auto mv = legalMoves(fen);
    if (depth == 1) return mv.size();
    unsigned long n = 0;
    for (auto &m : mv) { std::string nf; if (!applyMove(fen, m, nf)) { std::printf("applyMove failed %s %s\n", fen.c_str(), m.c_str()); fails++; continue; } n += perft(nf, depth - 1); }
    return n;
}

int main() {
    ensureInit();
    // legality
    CHECK(fenLegal(START));
    CHECK(!fenLegal(""));
    CHECK(!fenLegal("garbage"));
    CHECK(!fenLegal("8/8/8/8/8/8/8/8 w - - 0 1"));                       // no kings
    CHECK(!fenLegal("4k3/8/8/8/8/8/8/4K2P w - - 0 1"));                   // pawn on rank 1
    CHECK(!fenLegal("4k3/8/8/8/8/8/4q3/4K3 b - - 0 1"));                  // side not to move in check
    CHECK(fenLegal("4k3/8/8/8/8/8/4q3/4K3 w - - 0 1"));                   // side to move in check is fine
    // perft (known values)
    CHECK(perft(START, 1) == 20);
    CHECK(perft(START, 3) == 8902);
    const char *KIWI = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1";
    CHECK(perft(KIWI, 1) == 48);
    CHECK(perft(KIWI, 2) == 2039);
    // SAN
    CHECK_EQ(uciToSan(START, "e2e4"), "e4");
    CHECK_EQ(uciToSan(START, "g1f3"), "Nf3");
    CHECK_EQ(uciToSan(START, "e2e5"), "");                                // illegal
    CHECK_EQ(uciToSan("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "e1g1"), "O-O");
    CHECK_EQ(uciToSan("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "e1c1"), "O-O-O");
    CHECK_EQ(uciToSan("4k3/8/8/8/8/2N3N1/8/4K3 w - - 0 1", "c3e4"), "Nce4");
    CHECK_EQ(uciToSan("4k3/8/8/8/8/2N3N1/8/4K3 w - - 0 1", "g3e4"), "Nge4");
    CHECK_EQ(uciToSan("4k3/8/8/8/8/8/8/R3K2R w - - 0 1", "a1a8"), "Ra8+");
    CHECK_EQ(uciToSan("4k3/8/8/8/8/8/8/4K3 w - - 0 1", "e1e2"), "Ke2");
    CHECK_EQ(uciToSan("3k4/8/8/8/8/8/8/R3K3 w Q - 0 1", "e1c1"), "O-O-O+");   // rook lands on d1 and checks the king on d8
    // fool's mate
    CHECK_EQ(uciToSan("rnbqkbnr/pppp1ppp/8/4p3/6P1/5P2/PPPPP2P/RNBQKBNR b KQkq - 0 2", "d8h4"), "Qh4#");
    // promotion + en passant
    CHECK_EQ(uciToSan("8/P6k/8/8/8/8/8/K7 w - - 0 1", "a7a8q"), "a8=Q");
    CHECK_EQ(uciToSan("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 2", "e5d6"), "exd6");
    // normalisation
    CHECK_EQ(normalizeSan("Qh4#"), "Qh4");
    CHECK_EQ(normalizeSan("e8=Q+"), "e8Q");
    CHECK_EQ(normalizeSan("0-0-0"), "O-O-O");
    CHECK_EQ(normalizeSan("12."), "");
    CHECK_EQ(normalizeSan("12..."), "");
    CHECK_EQ(normalizeSan("12.Nf3"), "Nf3");
    CHECK_EQ(normalizeSan("1-0"), "");
    // SAN -> UCI, exhaustive round-trip on a few positions
    const char *FENS[] = { START, KIWI,
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
        "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8" };
    for (const char *f : FENS) {
        for (auto &m : legalMoves(f)) {
            std::string san = uciToSan(f, m), back;
            CHECK(!san.empty());
            CHECK(sanToUci(f, san, back));
            CHECK(back == m);
            // annotations must not matter
            CHECK(sanToUci(f, san + "!?", back) && back == m);
        }
    }
    std::string nf;
    CHECK(applyMove(START, "e2e4", nf));
    CHECK(positionKey(nf) == "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b");
    CHECK(!applyMove(START, "e2e5", nf));
    // puzzle line replay
    {
        std::vector<std::string> line = { "1.", "e4", "e5", "2.", "Nf3", "Nc6+", "1-0" };
        std::string u; int ix = -1;
        CHECK(nextSolutionMove(START, line, START, u, &ix) && u == "e2e4" && ix == 0);
        CHECK(nextSolutionMove(START, line, "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2", u, &ix) && u == "g1f3" && ix == 2);
        // different move counters / ep square printing must not matter
        CHECK(nextSolutionMove(START, line, "rnbqkbnr/pppp1ppp/8/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R b KQkq - 9 9", u, &ix) && u == "b8c6" && ix == 3);
        CHECK(!nextSolutionMove(START, line, "rnbqkbnr/pppppppp/8/8/3P4/8/PPP1PPPP/RNBQKBNR b KQkq - 0 1", u, &ix));  // off the line
        CHECK(!nextSolutionMove(START, line, "rnbqkb1r/pppp1ppp/2n2n2/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 0 1", u, &ix));
        std::vector<std::string> bad = { "Qh5" };                                  // illegal from the start position
        CHECK(!nextSolutionMove(START, bad, START, u, &ix));
    }
    std::printf(fails ? "%d FAILURES\n" : "all tests passed\n", fails);
    return fails ? 1 : 0;
}
