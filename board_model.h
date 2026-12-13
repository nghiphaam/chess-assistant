// Reads the position that Chess.com's Swift board (SwiftChessBoard.ChessBoard) keeps in memory:
// ChessBoard.currentGameState.position (a SwiftProtobuf message). Pure C++, no UIKit, so the
// decoding can be tested off-device against synthetic memory.
//
// The layout below is DERIVED from the Swift reflection metadata of Chess.com 4.10.43
// (field order and types of ChessBoardGameState / Chesscom_Chess_V1_Position / _Placement /
// _CastlingRight / _Piece) plus Swift's struct layout rules. En passant square, halfmove clock and
// fullmove number are optional extras: when they do not read plausibly they fall back to "-", 0, 1. It has not been confirmed on a
// device. readBoardModel() validates everything it reads and reports why it gave up, so a wrong
// layout shows up as a status code, never as a wrong position.
#pragma once

#include <cstddef>
#include <cstdint>

namespace BoardModel {

struct Position {
    char placement[72];   // FEN piece placement, rank 8 first
    char castling[5];     // "KQkq" subset or "-"
    char enPassant[3];    // target square such as "e6", or "-"
    int  halfmove;        // halfmove clock, 0 if unreadable
    int  fullmove;        // fullmove number, 1 if unreadable
    int  activeColor;     // 0 = white to move, 1 = black to move
    int  perspective;     // 0 = white at the bottom, 1 = black at the bottom; -1 if unreadable
    int  pieceCount;
    int  layoutVariant;   // 0 = derived offsets, 1 = found by scanning
};

enum class Status {
    Ok = 0,
    StateTooSmall,
    PiecesArrayNotFound,
    BadPiece,
    BadKings,
    BadActiveColor,
};

const char *statusName(Status s);

// Heap size of a malloc'd block, 0 for anything else (malloc_size on Apple platforms).
using HeapSizeFn = size_t (*)(const void *);

// `state` points at the stored ChessBoardGameState (the ChessBoard ivar "currentGameState"),
// `avail` is how many bytes of the object are readable from there.
Status readBoardModel(const uint8_t *state, size_t avail, HeapSizeFn heapSize, Position &out);

}  // namespace BoardModel
