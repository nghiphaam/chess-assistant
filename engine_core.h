// Pure C++ helpers on top of Stockfish's Position/MoveList. No Foundation, no
// threads, no search: everything here can be unit-tested off-device (see tests/).
#pragma once

#include <string>
#include <vector>

namespace EngineCore {

// Initialises Stockfish's static tables (Attacks + Position). Idempotent and
// thread-safe; every entry point below calls it, so callers never need to
// wait for the engine thread.
void ensureInit();

// True when the FEN parses and is safe to hand to the search: exactly one king
// per side, no pawns on the back ranks, side NOT to move is not in check.
bool fenLegal(const std::string &fen);

// Legal moves in UCI notation (e2e4, e7e8q, e1g1 for castling).
std::vector<std::string> legalMoves(const std::string &fen);

// Plays `uci` on `fen`. Returns false (outFen untouched) if the FEN is invalid
// or the move is not legal.
bool applyMove(const std::string &fen, const std::string &uci, std::string &outFen);

// Standard algebraic notation for a legal UCI move, with +/# suffix.
// Returns an empty string if the move is not legal in `fen`.
std::string uciToSan(const std::string &fen, const std::string &uci);

// Resolves a SAN token (annotations such as + # ! ? and "=" are ignored,
// 0-0 is read as O-O) to the matching legal UCI move.
bool sanToUci(const std::string &fen, const std::string &san, std::string &outUci);

// Canonical form used for SAN comparison. Returns "" for tokens that are not
// moves (move numbers such as "12." or "12...", results such as "1-0").
std::string normalizeSan(const std::string &san);

// Puzzle helper. `san` is the puzzle's solution line (tokens such as "12." are
// skipped). Replays it from `initialFen` and, when the replay reaches the
// position `currentFen` (placement + side to move), returns the solution move
// that is due there as UCI, with its index among the moves of the line.
// Returns false when the current position is not on the line (the user
// deviated, or the data is not what we expect) so the caller can fall back to
// the engine.
bool nextSolutionMove(const std::string &initialFen, const std::vector<std::string> &san,
                      const std::string &currentFen, std::string &outUci, int *outIndex);

// Piece placement + side to move. Castling, en passant and the move counters
// are left out on purpose: different producers print them differently (for
// example en passant squares that no pawn can capture on).
std::string positionKey(const std::string &fen);

}  // namespace EngineCore
