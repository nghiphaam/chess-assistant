#include "engine_core.h"

#include <cctype>
#include <mutex>
#include <sstream>

#include "attacks.h"
#include "bitboard.h"
#include "misc.h"
#include "movegen.h"
#include "position.h"
#include "types.h"
#include "uci.h"

using namespace Stockfish;

namespace EngineCore {

void ensureInit() {
    static std::once_flag once;
    std::call_once(once, [] {
        Attacks::init();
        Position::init();
    });
}

namespace {

bool loadPosition(Position &pos, StateInfo &si, const std::string &fen) {
    ensureInit();
    if (fen.empty() || fen.size() > 120) return false;
    if (pos.set(fen, false, &si).has_value()) return false;
    if (popcount(pos.pieces(WHITE, KING)) != 1 || popcount(pos.pieces(BLACK, KING)) != 1) return false;
    if (pos.pieces(PAWN) & (Rank1BB | Rank8BB)) return false;
    Color us = pos.side_to_move();
    if (pos.attackers_to(pos.square<KING>(~us)) & pos.pieces(us)) return false;
    return true;
}

char pieceLetter(PieceType pt) {
    switch (pt) {
        case KNIGHT: return 'N';
        case BISHOP: return 'B';
        case ROOK:   return 'R';
        case QUEEN:  return 'Q';
        case KING:   return 'K';
        default:     return 0;
    }
}

std::string sanFor(Position &pos, Move m) {
    std::string s;
    const Square from = m.from_sq(), to = m.to_sq();
    const PieceType pt = type_of(pos.piece_on(from));

    if (m.type_of() == CASTLING) {
        s = (to > from) ? "O-O" : "O-O-O";
    } else {
        const bool capture = pos.capture(m);
        if (pt == PAWN) {
            if (capture) { s += char('a' + file_of(from)); s += 'x'; }
            s += UCIEngine::square(to);
            if (m.type_of() == PROMOTION) { s += '='; s += pieceLetter(m.promotion_type()); }
        } else {
            s += pieceLetter(pt);
            bool sameFile = false, sameRank = false, ambiguous = false;
            for (const auto &o : MoveList<LEGAL>(pos)) {
                if (o == m || o.to_sq() != to || o.from_sq() == from) continue;
                if (type_of(pos.piece_on(o.from_sq())) != pt) continue;
                ambiguous = true;
                if (file_of(o.from_sq()) == file_of(from)) sameFile = true;
                if (rank_of(o.from_sq()) == rank_of(from)) sameRank = true;
            }
            if (ambiguous) {
                if (!sameFile)      s += char('a' + file_of(from));
                else if (!sameRank) s += char('1' + rank_of(from));
                else                { s += char('a' + file_of(from)); s += char('1' + rank_of(from)); }
            }
            if (capture) s += 'x';
            s += UCIEngine::square(to);
        }
    }

    StateInfo st;
    pos.do_move(m, st, nullptr);
    if (pos.checkers()) {
        s += MoveList<LEGAL>(pos).size() == 0 ? '#' : '+';
    }
    pos.undo_move(m);
    return s;
}

}  // namespace

bool fenLegal(const std::string &fen) {
    Position pos; StateInfo si;
    return loadPosition(pos, si, fen);
}

std::vector<std::string> legalMoves(const std::string &fen) {
    std::vector<std::string> out;
    Position pos; StateInfo si;
    if (!loadPosition(pos, si, fen)) return out;
    for (const auto &m : MoveList<LEGAL>(pos)) out.push_back(UCIEngine::move(m, false));
    return out;
}

bool applyMove(const std::string &fen, const std::string &uci, std::string &outFen) {
    Position pos; StateInfo si;
    if (!loadPosition(pos, si, fen)) return false;
    for (const auto &m : MoveList<LEGAL>(pos)) {
        if (UCIEngine::move(m, false) != uci) continue;
        StateInfo st;
        pos.do_move(m, st, nullptr);
        outFen = pos.fen();
        return true;
    }
    return false;
}

std::string uciToSan(const std::string &fen, const std::string &uci) {
    Position pos; StateInfo si;
    if (!loadPosition(pos, si, fen)) return "";
    for (const auto &m : MoveList<LEGAL>(pos))
        if (UCIEngine::move(m, false) == uci) return sanFor(pos, m);
    return "";
}

std::string normalizeSan(const std::string &san) {
    std::string t;
    for (char c : san) {
        if (c == '+' || c == '#' || c == '!' || c == '?' || c == '=' || c == ' ' || c == '\t' || c == '\n' || c == '\r') continue;
        t += c;
    }
    if (t.size() >= 4 && t.compare(t.size() - 4, 4, "e.p.") == 0) t.erase(t.size() - 4);
    if (t == "0-0")   t = "O-O";
    if (t == "0-0-0") t = "O-O-O";
    if (t.empty()) return "";
    if (t == "1-0" || t == "0-1" || t == "1/2-1/2" || t == "*") return "";
    if (std::isdigit((unsigned char)t[0])) {          // "12." / "12..." / "12.e4"
        size_t dot = t.find('.');
        if (dot == std::string::npos) return "";
        size_t k = dot;
        while (k < t.size() && t[k] == '.') k++;
        t = t.substr(k);
        if (t.empty()) return "";
    }
    return t;
}

bool sanToUci(const std::string &fen, const std::string &san, std::string &outUci) {
    const std::string want = normalizeSan(san);
    if (want.empty()) return false;
    Position pos; StateInfo si;
    if (!loadPosition(pos, si, fen)) return false;
    for (const auto &m : MoveList<LEGAL>(pos)) {
        if (normalizeSan(sanFor(pos, m)) == want) {
            outUci = UCIEngine::move(m, false);
            return true;
        }
    }
    return false;
}

bool nextSolutionMove(const std::string &initialFen, const std::vector<std::string> &san,
                      const std::string &currentFen, std::string &outUci, int *outIndex) {
    const std::string want = positionKey(currentFen);
    if (want.empty() || !fenLegal(initialFen)) return false;
    std::string fen = initialFen;
    int idx = 0;
    for (const std::string &tok : san) {
        if (normalizeSan(tok).empty()) continue;            // move numbers, results
        std::string uci;
        if (!sanToUci(fen, tok, uci)) return false;          // not a legal move here: data mismatch
        if (positionKey(fen) == want) {
            outUci = uci;
            if (outIndex) *outIndex = idx;
            return true;
        }
        std::string next;
        if (!applyMove(fen, uci, next)) return false;
        fen = next;
        idx++;
    }
    return false;                                            // line exhausted or position off the line
}

std::string positionKey(const std::string &fen) {
    std::istringstream is(fen);
    std::string placement, stm;
    is >> placement >> stm;
    if (placement.empty()) return "";
    if (stm.empty()) stm = "w";
    return placement + " " + stm;
}

}  // namespace EngineCore
