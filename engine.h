#import <Foundation/Foundation.h>

typedef struct EngineLine {
    char move[8];
    bool hasScore;
    bool isMate;
    int  score;
} EngineLine;

typedef void (^EngineResultBlock)(const EngineLine *lines, int count);

#ifdef __cplusplus
extern "C" {
#endif

void EngineStart(void);

// Receives engine output that is not a search line (banner, "info string ..." such as network
// loading problems) and a few lifecycle messages. Rate limited to 200 lines per run.
typedef void (^EngineLogBlock)(const char *line);
void EngineSetLog(EngineLogBlock log);

// Queues a search. At most 4 requests wait; older ones are dropped silently.
void EngineGo(const char *fen, int depth, int elo, int multipv, EngineResultBlock done);

// Aborts the running search (its result block still fires, with what was found so far).
void EngineStop(void);

// Clears the transposition table before the next search (call when a new game starts).
void EngineNewGame(void);

// --- position helpers (pure, no engine thread, safe from any thread) ---------

// `out` receives 6-byte slots ("e2e4\0", "e7e8q\0"); returns the number of legal moves.
int StockfishLegalMoves(const char *fen, char *out, int maxMoves);

bool StockfishFenLegal(const char *fen);

// Plays a UCI move; writes the resulting FEN into out (NUL-terminated). false if illegal.
bool StockfishApplyMove(const char *fen, const char *uci, char *out, int outCap);

// Resolves a SAN token ("Nf3", "exd5+", "O-O", "e8=Q") to UCI. false if no legal move matches.
bool StockfishSanToUci(const char *fen, const char *san, char *out, int outCap);

// SAN for a legal UCI move; false if illegal.
bool StockfishUciToSan(const char *fen, const char *uci, char *out, int outCap);

// Puzzle: next move of the solution line (SAN tokens) for the position currentFen,
// replaying the line from initialFen. false when currentFen is not on the line.
bool StockfishPuzzleNextMove(const char *initialFen, const char *const *san, int sanCount,
                             const char *currentFen, char *outUci, int cap, int *outIndex);

#ifdef __cplusplus
}
#endif
