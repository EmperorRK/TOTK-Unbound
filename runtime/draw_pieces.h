// Where an indexed list of triangles can be cut so that no part covers itself. Pure arithmetic on indices and positions:
// feedback_split.c decides which draws need it and why.
//
// A piece is all triangles that hang together by shared vertices. Triangles of one piece that follow each other in the draw
// are a run. Two pieces may lie on each other, like dirt on a tile, and then a cut has to be between them.
#pragma once
#include <stdint.h>

typedef struct { uint32_t end, piece; } PieceRun;      // the triangle after it; any number that is the piece's alone

typedef struct {
    uint32_t runs, lowest, highest;     // pieces_find: how many runs, and the range of the indices
    PieceRun *run;
    uint32_t *corner, *vertex;          // each index as the number of a vertex; and each vertex's index less the lowest
    uint32_t triangles, vertices;
    void *memory;
    uint64_t room;
} Pieces;                               // all zero at first; for many draws one after the other

// Finds the runs of the list. 0: out of memory, or the indices lie too far apart.
int pieces_find(Pieces *p, const void *indices, uint32_t index_bytes, uint32_t triangles);

enum { PIECE_NO_NUMBER, PIECE_FLOAT, PIECE_HALF, PIECE_UNSIGNED, PIECE_SIGNED };    // 32, 16, 16 and 16 bits
typedef struct {
    const uint8_t *lowest;              // the position of the vertex with the lowest index
    uint32_t stride;
    int number;                         // of x, y and z
} PiecePositions;
enum { PIECES_TOGETHER = 256 };         // so many runs at most are left uncut, which bounds the search

// Takes out every cut before a run that touches no other piece since the cut before. Changes run and runs; the piece of a
// run has no meaning after that. 0: a position is not a number or very large, and nothing is changed.
int pieces_join(Pieces *p, const PiecePositions *at);

void pieces_done(Pieces *p);            // after each draw: gives back what a big one took
void pieces_free(Pieces *p);
