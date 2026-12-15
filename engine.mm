#import "engine.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <pthread.h>

#include "engine_core.h"
#include "misc.h"
#include "tune.h"
#include "uci.h"

using namespace Stockfish;

// ---- tuning knobs (uncalibrated starting points, change and measure on device) ----
// Search threads: more threads = faster at the same depth but more heat and battery.
#define ENGINE_THREADS_MAX      2
// Transposition table size in MB. Memory is charged to the host app (jetsam limit).
#define ENGINE_HASH_MB          32
// Hard cap per search, on top of the depth limit; 0 disables it.
#define ENGINE_MAX_MOVETIME_MS  4000

namespace {

class InBuf : public std::streambuf {
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::string> q;
    std::string cur;
    size_t pos = 0;
protected:
    int underflow() override {
        std::unique_lock<std::mutex> lk(m);
        while (pos >= cur.size()) {
            while (q.empty()) cv.wait(lk);
            cur = q.front(); q.pop_front(); pos = 0;
        }
        return traits_type::to_int_type(cur[pos]);
    }
    int uflow() override {
        int c = underflow();
        if (c != traits_type::eof()) pos++;
        return c;
    }
public:
    void push(const std::string &s) {
        std::lock_guard<std::mutex> lk(m);
        q.push_back(s);
        cv.notify_one();
    }
};

class OutBuf : public std::streambuf {
    std::mutex m;
    std::string line;
    std::function<void(const std::string &)> onLine;
protected:
    int overflow(int c) override {
        if (c == traits_type::eof()) return c;
        std::string done;
        bool flush = false;
        {
            std::lock_guard<std::mutex> lk(m);
            if (c == '\n') { done.swap(line); flush = true; }
            else line.push_back((char)c);
        }
        if (flush) onLine(done);
        return c;
    }
    std::streamsize xsputn(const char *s, std::streamsize n) override {
        for (std::streamsize i = 0; i < n; i++) overflow((unsigned char)s[i]);
        return n;
    }
public:
    void setHandler(std::function<void(const std::string &)> h) { onLine = std::move(h); }
};

InBuf  gIn;
OutBuf gOut;

#define MAXPV 8
struct Cand { std::string move; bool hasScore = false; bool isMate = false; int score = 0; bool filled = false; };

struct Req { std::string fen; int depth; int elo; int multipv; EngineResultBlock cb; };

std::mutex        gReqMutex;
std::deque<Req>   gQueue;
bool              gBusy = false;
bool              gNewGamePending = false;
EngineResultBlock gPending = nil;
Cand              gCand[MAXPV + 1];
int               gWantPV = 1;

int    gCurElo    = -1;
int    gCurPV     = -1;

std::atomic<bool> gEngineStarted{false};

std::mutex        gLogMutex;
EngineLogBlock    gLogBlock = nil;
std::atomic<int>  gLogBudget{200};

void emitLog(const std::string &s) {
    if (gLogBudget.fetch_sub(1) <= 0) return;
    EngineLogBlock b;
    { std::lock_guard<std::mutex> lk(gLogMutex); b = gLogBlock; }
    if (b) b(s.c_str());
}

void resetCands() {
    for (int i = 0; i <= MAXPV; i++) gCand[i] = Cand();
}

void applyOptions(int elo, int multipv) {
    if (elo != gCurElo) {
        gCurElo = elo;
        if (elo >= 3190) {
            gIn.push("setoption name UCI_LimitStrength value false\n");
            gIn.push("setoption name Skill Level value 20\n");
        } else if (elo >= 1320) {
            gIn.push("setoption name Skill Level value 20\n");
            gIn.push("setoption name UCI_LimitStrength value true\n");
            gIn.push(std::string("setoption name UCI_Elo value ") + std::to_string(elo) + "\n");
        } else {
            int skill = (elo - 400) * 8 / 919;
            if (skill < 0) skill = 0;
            if (skill > 8) skill = 8;
            gIn.push("setoption name UCI_LimitStrength value false\n");
            gIn.push(std::string("setoption name Skill Level value ") + std::to_string(skill) + "\n");
        }
    }
    if (multipv != gCurPV) {
        gCurPV = multipv;
        gIn.push(std::string("setoption name MultiPV value ") + std::to_string(multipv) + "\n");
    }
}

void startNext_locked() {
    if (gBusy || gQueue.empty()) return;
    Req r = gQueue.front(); gQueue.pop_front();
    gBusy = true;
    gPending = r.cb;
    gWantPV = r.multipv;
    resetCands();
    applyOptions(r.elo, r.multipv);
    if (gNewGamePending) {
        gNewGamePending = false;
        gIn.push("ucinewgame\n");
    }
    gIn.push(std::string("position fen ") + r.fen + "\n");
    std::string go = std::string("go depth ") + std::to_string(r.depth);
#if ENGINE_MAX_MOVETIME_MS > 0
    go += " movetime " + std::to_string(ENGINE_MAX_MOVETIME_MS);
#endif
    gIn.push(go + "\n");
}

void handleLine(const std::string &ln) {

    if (ln.compare(0, 5, "info ") == 0) {
        size_t pvp = ln.find(" pv ");
        if (pvp == std::string::npos) { emitLog(ln); return; }
        int idx = 1;
        size_t mp = ln.find(" multipv ");
        if (mp != std::string::npos) { std::istringstream is(ln.substr(mp + 9)); is >> idx; }
        if (idx < 1 || idx > MAXPV) return;

        std::string firstMove;
        { std::istringstream is(ln.substr(pvp + 4)); is >> firstMove; }
        if (firstMove.empty()) return;

        // gCand is shared with startNext_locked()/bestmove handling.
        std::lock_guard<std::mutex> lk(gReqMutex);
        Cand &c = gCand[idx];
        c.move = firstMove; c.filled = true;
        size_t sp = ln.find(" score ");
        if (sp != std::string::npos) {
            std::istringstream is(ln.substr(sp + 7));
            std::string kind; int val = 0;
            if (is >> kind >> val) {
                if (kind == "cp")        { c.hasScore = true; c.isMate = false; c.score = val; }
                else if (kind == "mate") { c.hasScore = true; c.isMate = true;  c.score = val; }
            }
        }
        return;
    }

    if (ln.compare(0, 9, "bestmove ") == 0) {
        std::string bm;
        { std::istringstream is(ln.substr(9)); is >> bm; }

        emitLog(ln);
        EngineResultBlock cb = nil;
        EngineLine out[MAXPV];
        int count = 0;
        {
            std::lock_guard<std::mutex> lk(gReqMutex);
            cb = gPending; gPending = nil;
            gBusy = false;
            for (int i = 1; i <= gWantPV && i <= MAXPV; i++) {
                if (!gCand[i].filled) break;
                EngineLine &l = out[count];
                std::strncpy(l.move, gCand[i].move.c_str(), sizeof(l.move) - 1);
                l.move[sizeof(l.move) - 1] = '\0';
                l.hasScore = gCand[i].hasScore; l.isMate = gCand[i].isMate; l.score = gCand[i].score;
                count++;
            }

            if (count == 0) {
                EngineLine &l = out[0];
                std::strncpy(l.move, bm.c_str(), sizeof(l.move) - 1);
                l.move[sizeof(l.move) - 1] = '\0';
                l.hasScore = false; l.isMate = false; l.score = 0;
                count = 1;
            }
            startNext_locked();
        }
        if (cb) cb(out, count);
    }
}

void engineThread() {
    // Search threads inherit this QoS; without it iOS may park them on efficiency cores.
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);

    static char arg0[] = "stockfish";
    static char *argv[] = { arg0, nullptr };

    EngineCore::ensureInit();

    static UCIEngine uci(CommandLine(1, argv));
    Tune::init(uci.engine_options());

    unsigned hw = std::thread::hardware_concurrency();
    int threads = (int)std::min<unsigned>(ENGINE_THREADS_MAX, std::max(1u, hw / 3));
    gIn.push(std::string("setoption name Threads value ") + std::to_string(threads) + "\n");
    gIn.push(std::string("setoption name Hash value ") + std::to_string(ENGINE_HASH_MB) + "\n");

    emitLog("engine thread up, Threads=" + std::to_string(threads) + " Hash=" + std::to_string(ENGINE_HASH_MB));
    gOut.setHandler([](const std::string &ln) {
        if (ln.compare(0, 5, "info ") != 0 && ln.compare(0, 9, "bestmove ") != 0) emitLog(ln);
        handleLine(ln);
    });
    std::cin.rdbuf(&gIn);
    std::cout.rdbuf(&gOut);

    uci.loop();
}

bool copyOut(const std::string &s, char *out, int cap) {
    if (!out || cap <= 0 || (int)s.size() >= cap) return false;
    std::memcpy(out, s.c_str(), s.size() + 1);
    return true;
}

}  // namespace

extern "C" void EngineSetLog(EngineLogBlock log) {
    std::lock_guard<std::mutex> lk(gLogMutex);
    gLogBlock = [log copy];
}

extern "C" void EngineStart(void) {
    bool expected = false;
    if (gEngineStarted.compare_exchange_strong(expected, true))
        std::thread(engineThread).detach();
}

extern "C" void EngineGo(const char *fen, int depth, int elo, int multipv, EngineResultBlock done) {
    EngineStart();
    if (!fen) return;
    if (multipv < 1) multipv = 1;
    if (multipv > MAXPV) multipv = MAXPV;
    if (depth < 1) depth = 1;

    emitLog(std::string("go depth ") + std::to_string(depth) + " elo " + std::to_string(elo) + " pv " + std::to_string(multipv));
    std::lock_guard<std::mutex> lk(gReqMutex);
    while (gQueue.size() >= 4) gQueue.pop_front();
    gQueue.push_back(Req{ std::string(fen), depth, elo, multipv, [done copy] });
    startNext_locked();
}

extern "C" void EngineStop(void) {
    std::lock_guard<std::mutex> lk(gReqMutex);
    if (gBusy) gIn.push("stop\n");
}

extern "C" void EngineNewGame(void) {
    std::lock_guard<std::mutex> lk(gReqMutex);
    gNewGamePending = true;
}

extern "C" bool StockfishFenLegal(const char *fen) {
    return fen && EngineCore::fenLegal(fen);
}

extern "C" int StockfishLegalMoves(const char *fen, char *out, int maxMoves) {
    if (!fen || !out) return 0;
    int n = 0;
    for (const auto &u : EngineCore::legalMoves(fen)) {
        if (n >= maxMoves) break;
        std::strncpy(out + n * 6, u.c_str(), 5);
        out[n * 6 + 5] = '\0';
        n++;
    }
    return n;
}

extern "C" bool StockfishApplyMove(const char *fen, const char *uci, char *out, int outCap) {
    if (!fen || !uci) return false;
    std::string res;
    return EngineCore::applyMove(fen, uci, res) && copyOut(res, out, outCap);
}

extern "C" bool StockfishSanToUci(const char *fen, const char *san, char *out, int outCap) {
    if (!fen || !san) return false;
    std::string res;
    return EngineCore::sanToUci(fen, san, res) && copyOut(res, out, outCap);
}

extern "C" bool StockfishUciToSan(const char *fen, const char *uci, char *out, int outCap) {
    if (!fen || !uci) return false;
    std::string res = EngineCore::uciToSan(fen, uci);
    return !res.empty() && copyOut(res, out, outCap);
}

extern "C" bool StockfishPuzzleNextMove(const char *initialFen, const char *const *san, int sanCount,
                                        const char *currentFen, char *outUci, int cap, int *outIndex) {
    if (!initialFen || !currentFen || !san || sanCount <= 0 || sanCount > 400) return false;
    std::vector<std::string> line;
    for (int i = 0; i < sanCount; i++) line.emplace_back(san[i] ? san[i] : "");
    std::string uci;
    return EngineCore::nextSolutionMove(initialFen, line, currentFen, uci, outIndex) && copyOut(uci, outUci, cap);
}
