#include "board_model.h"

#include <cstring>

namespace BoardModel {

namespace {

// ---- layout (see board_model.h for provenance) ----
// ChessBoardGameState: perspective @0 (1 byte), position @8
constexpr size_t kPerspectiveOff = 0;
constexpr size_t kPositionOff    = 8;
// Chesscom_Chess_V1_Position: pieces @0 (Array), activeColor @8 (enum with Int payload, 9 bytes),
// castlingRights @24 (Array)
constexpr size_t kActiveColorRel = 8;
constexpr size_t kCastlingRel    = 24;
// halfmoveClock (Int32) @32, fullmoveNumber (Int32) @36, unknownFields (Data, 16) @40,
// _enPassantSquare (Optional<Square>, enum with Int payload + tag byte: Some(no-payload case) has
// tag 1 and the case index in the first byte) @56, tag byte @64
constexpr size_t kHalfmoveRel    = 32;
constexpr size_t kFullmoveRel    = 36;
constexpr size_t kEpRel          = 56;
constexpr size_t kEpTagRel       = 64;
// Array<T> heap object: isa, refcount, count, capacity, then the elements
constexpr size_t kArrayCountOff  = 16;
constexpr size_t kArrayElemsOff  = 32;
// Chesscom_Chess_V1_Placement (stride 80): square @0, unknownFields @16, _piece (Optional<Piece>) @32;
// Piece: color @0, type @16 (no-payload cases of enums with an Int payload store the case index
// in the first byte: unspecified = 0, white = 1, black = 2 / pawn = 1 ... king = 6; Square a1 = 1 ... h8 = 64)
constexpr size_t kPlacementStride = 80;
constexpr size_t kPlacementSquare = 0;
constexpr size_t kPlacementColor  = 32;
constexpr size_t kPlacementType   = 48;
// Chesscom_Chess_V1_CastlingRight (stride 48): color @0, rookFile @16 (File: a = 1 ... h = 8)
constexpr size_t kRightStride   = 48;
constexpr size_t kRightColor    = 0;
constexpr size_t kRightRookFile = 16;

constexpr int64_t kMaxPieces = 32;

bool plausibleHeapPointer(uint64_t w) {
    return w >= 0x100000000ULL && w < 0x0000800000000000ULL && (w & 0xF) == 0;
}

uint64_t loadWord(const uint8_t *p) { uint64_t v; std::memcpy(&v, p, 8); return v; }

// Returns the element base of a Swift array buffer, or nullptr.
const uint8_t *arrayElements(uint64_t w, size_t stride, int64_t maxCount, HeapSizeFn heapSize, int64_t &count) {
    if (!plausibleHeapPointer(w)) return nullptr;
    size_t sz = heapSize(reinterpret_cast<const void *>(w));
    if (sz < kArrayElemsOff) return nullptr;
    const uint8_t *base = reinterpret_cast<const uint8_t *>(w);
    int64_t n;
    std::memcpy(&n, base + kArrayCountOff, 8);
    if (n < 0 || n > maxCount) return nullptr;
    if (kArrayElemsOff + static_cast<size_t>(n) * stride > sz) return nullptr;
    count = n;
    return base + kArrayElemsOff;
}

// Placement array -> board. Every element must be a valid piece on a valid square.
Status decodePieces(uint64_t w, HeapSizeFn heapSize, char bd[8][8], int &pieceCount) {
    int64_t n = 0;
    const uint8_t *el = arrayElements(w, kPlacementStride, kMaxPieces, heapSize, n);
    if (!el || n < 2) return Status::PiecesArrayNotFound;
    static const char kLetters[] = "PNBRQK";
    std::memset(bd, 0, 64);
    for (int64_t i = 0; i < n; i++) {
        const uint8_t *e = el + static_cast<size_t>(i) * kPlacementStride;
        unsigned sq = e[kPlacementSquare], col = e[kPlacementColor], typ = e[kPlacementType];
        if (sq < 1 || sq > 64 || col < 1 || col > 2 || typ < 1 || typ > 6) return Status::BadPiece;
        int idx = static_cast<int>(sq) - 1;
        int file = idx % 8, rank = idx / 8;
        if (bd[rank][file]) return Status::BadPiece;                 // two pieces on one square
        char ch = kLetters[typ - 1];
        bd[rank][file] = (col == 2) ? static_cast<char>(ch + 32) : ch;
    }
    pieceCount = static_cast<int>(n);
    int wk = 0, bk = 0;
    for (int r = 0; r < 8; r++)
        for (int f = 0; f < 8; f++) {
            if (bd[r][f] == 'K') wk++;
            else if (bd[r][f] == 'k') bk++;
            else if ((bd[r][f] == 'P' || bd[r][f] == 'p') && (r == 0 || r == 7)) return Status::BadPiece;
        }
    if (wk != 1 || bk != 1) return Status::BadKings;
    return Status::Ok;
}

void decodeCastling(uint64_t w, HeapSizeFn heapSize, const char bd[8][8], char out[5]) {
    bool k = false, q = false, bk = false, bq = false;
    int64_t n = 0;
    const uint8_t *el = arrayElements(w, kRightStride, 8, heapSize, n);
    for (int64_t i = 0; el && i < n; i++) {
        const uint8_t *e = el + static_cast<size_t>(i) * kRightStride;
        unsigned col = e[kRightColor], file = e[kRightRookFile];
        if (col == 1 && file == 8) k = true;
        else if (col == 1 && file == 1) q = true;
        else if (col == 2 && file == 8) bk = true;
        else if (col == 2 && file == 1) bq = true;
    }
    // a right is only meaningful while king and rook are on their home squares
    if (!(bd[0][4] == 'K' && bd[0][7] == 'R')) k = false;
    if (!(bd[0][4] == 'K' && bd[0][0] == 'R')) q = false;
    if (!(bd[7][4] == 'k' && bd[7][7] == 'r')) bk = false;
    if (!(bd[7][4] == 'k' && bd[7][0] == 'r')) bq = false;
    int n2 = 0;
    if (k)  out[n2++] = 'K';
    if (q)  out[n2++] = 'Q';
    if (bk) out[n2++] = 'k';
    if (bq) out[n2++] = 'q';
    if (!n2) out[n2++] = '-';
    out[n2] = '\0';
}

// The square the capturing pawn would move to. Accepted only when it is consistent with the board:
// right rank for the side to move, the enemy pawn that just advanced two squares stands in front of
// it, and both squares behind it are empty.
void decodeEnPassant(const uint8_t *pos, size_t availFromPos, const char bd[8][8], int activeColor, char out[3]) {
    out[0] = '-'; out[1] = '\0';
    if (availFromPos < kEpTagRel + 1) return;
    unsigned idx = pos[kEpRel], tag = pos[kEpTagRel];
    if (tag != 1 || idx < 1 || idx > 64) return;
    int file = (static_cast<int>(idx) - 1) % 8, rank = (static_cast<int>(idx) - 1) / 8;
    bool ok = false;
    if (activeColor == 0)      ok = rank == 5 && bd[4][file] == 'p' && !bd[5][file] && !bd[6][file];
    else                       ok = rank == 2 && bd[3][file] == 'P' && !bd[2][file] && !bd[1][file];
    if (!ok) return;
    out[0] = static_cast<char>('a' + file);
    out[1] = static_cast<char>('1' + rank);
    out[2] = '\0';
}

void writePlacement(const char bd[8][8], char out[72]) {
    int o = 0;
    for (int r = 7; r >= 0; r--) {
        int empty = 0;
        for (int f = 0; f < 8; f++) {
            char c = bd[r][f];
            if (!c) { empty++; continue; }
            if (empty) { out[o++] = static_cast<char>('0' + empty); empty = 0; }
            out[o++] = c;
        }
        if (empty) out[o++] = static_cast<char>('0' + empty);
        if (r > 0) out[o++] = '/';
    }
    out[o] = '\0';
}

}  // namespace

const char *statusName(Status s) {
    switch (s) {
        case Status::Ok:                  return "ok";
        case Status::StateTooSmall:       return "state too small";
        case Status::PiecesArrayNotFound: return "pieces array not found";
        case Status::BadPiece:            return "bad piece/square value";
        case Status::BadKings:            return "kings missing or duplicated";
        case Status::BadActiveColor:      return "active colour not 1/2";
    }
    return "?";
}

Status readBoardModel(const uint8_t *state, size_t avail, HeapSizeFn heapSize, Position &out) {
    if (!state || !heapSize || avail < kPositionOff + kCastlingRel + 8) return Status::StateTooSmall;

    char bd[8][8];
    int pieceCount = 0;
    Status last = Status::PiecesArrayNotFound;

    // variant 0: offsets from the reflection metadata; variant 1: scan the struct for the pieces
    // array (the first field of Position) in case padding differs from what was derived
    for (int variant = 0; variant < 2; variant++) {
        size_t first = (variant == 0) ? kPositionOff : 0;
        size_t lastOff = (variant == 0) ? kPositionOff : avail - (kCastlingRel + 8);
        for (size_t p = first; p <= lastOff; p += 8) {
            if (p + kCastlingRel + 8 > avail) break;
            Status s = decodePieces(loadWord(state + p), heapSize, bd, pieceCount);
            if (s != Status::Ok) { if (variant == 0) last = s; continue; }

            unsigned ac = state[p + kActiveColorRel];
            if (ac < 1 || ac > 2) { last = Status::BadActiveColor; continue; }

            out.activeColor = (ac == 1) ? 0 : 1;
            out.pieceCount = pieceCount;
            out.layoutVariant = variant;
            out.perspective = -1;
            if (p >= 8 && p - 8 + kPerspectiveOff < avail) {
                unsigned pe = state[p - 8 + kPerspectiveOff];
                if (pe <= 1) out.perspective = static_cast<int>(pe);
            }
            writePlacement(bd, out.placement);
            decodeCastling(loadWord(state + p + kCastlingRel), heapSize, bd, out.castling);
            decodeEnPassant(state + p, avail - p, bd, out.activeColor, out.enPassant);
            out.halfmove = 0;
            out.fullmove = 1;
            if (avail - p >= kFullmoveRel + 4) {
                uint32_t hm, fm;
                std::memcpy(&hm, state + p + kHalfmoveRel, 4);
                std::memcpy(&fm, state + p + kFullmoveRel, 4);
                if (hm <= 200) out.halfmove = static_cast<int>(hm);
                if (fm >= 1 && fm <= 1000) out.fullmove = static_cast<int>(fm);
            }
            return Status::Ok;
        }
    }
    return last;
}

}  // namespace BoardModel
