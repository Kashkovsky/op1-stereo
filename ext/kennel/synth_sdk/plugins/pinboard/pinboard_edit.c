/* PINBOARD's pin editor and the board in use (pinboard.h). The engine's input (op1_engine_ext2_t, "engine_input") on
 * its T1 page, the KeyHandler thread:
 *   orange push (no Shift)  on CUSTOM enters edit mode on the custom board; on a pattern copies the pattern into the
 *                           custom board (overwriting it), turns PATCH to CUSTOM (op1_engine_word_set) and enters;
 *                           again leaves edit mode
 *   in edit mode            blue turns the cursor's row (source), green its column (destination), white the pin under it
 *                           (off, full, gentle, inverted; it stops at the ends); the board is stored as the sound's
 *                           data at once (op1_engine_data_store, 16 bytes), so the voice plays it from the next block;
 *                           orange and every Shift turn are taken and do nothing; a T1..T4 key leaves edit mode
 *   outside edit mode       nothing is taken: PATCH turns through the 64 patterns and CUSTOM; the stored board stays
 * The screen leaves edit mode too when the slot or its sound changes, and the T2 page does.
 * pb_board (the board the voice plays) has more than one writer: note_on (VoiceCtl), input (KeyHandler) and the screen
 * (Gfx). Each writes it only when the slot's data differs from it, rows first and gen last, so a board torn by two
 * writers at once differs from the data and the next sync (the next note-on or frame) puts it right.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "op1_plugin.h"
#include "pinboard.h"

extern const op1_engine_ext2_t ENGINE_pinboard;

pb_board_t pb_board;
pb_ui_t pb_ui;

static uint32_t pb_owner;
static uint32_t owner_of(void) { if (!pb_owner) pb_owner = op1_engine_rec_owner(PB_NAME); return pb_owner; }

static void board_set(const uint16_t *rows, int custom)
{
    int same = pb_board.custom == custom;
    for (int r = 0; r < PB_NSRC && same && custom; r++) same = pb_board.rows[r] == rows[r];
    if (same) return;
    if (custom) for (int r = 0; r < PB_NSRC; r++) pb_board.rows[r] = rows[r];
    pb_board.custom = custom;
    __asm__ volatile("" ::: "memory");                    /* the rows before gen */
    pb_board.gen = pb_board.gen + 1;
}

void pb_board_sync(int slot)
{
    uint8_t b[PB_DATA_BYTES + 1];
    uint16_t rows[PB_NSRC];
    const int n = op1_engine_data(slot, owner_of(), b, sizeof b);   /* exactly 16 bytes is a board; anything else none */
    for (int r = 0; r < PB_NSRC; r++) rows[r] = n == PB_DATA_BYTES ? (uint16_t)(b[2 * r] | b[2 * r + 1] << 8) : 0;
    board_set(rows, n == PB_DATA_BYTES);
}

static void board_store(int slot, const uint16_t *rows)
{
    uint8_t b[PB_DATA_BYTES];
    for (int r = 0; r < PB_NSRC; r++) { b[2 * r] = (uint8_t)rows[r]; b[2 * r + 1] = (uint8_t)(rows[r] >> 8); }
    op1_engine_data_store(slot, PB_NAME, b, PB_DATA_BYTES);
    board_set(rows, 1);
}

static int32_t acc[4];
static int clamp7(int v) { return v < 0 ? 0 : v > 7 ? 7 : v; }

int pb_input(int page, int ev, int a, int b)
{
    if (page != OP1_ENG_T1) { pb_ui.edit = 0; return 0; }
    const int slot = op1_current_slot();
    a &= 3;
    if (ev == OP1_ENG_KEY) {                             /* T1..T4: another page; edit mode ends */
        if (b) pb_ui.edit = 0;
        return 0;
    }
    if (ev == OP1_ENG_PUSH) {
        if (!b) return 1;                                /* the up of a down we took */
        if (a != 3) return pb_ui.edit;                   /* the other pushes do nothing in edit mode */
        if (!pb_ui.edit && op1_shift_held()) return 0;
        if (!pb_ui.edit) {
            pb_board_sync(slot);
            const int p = pb_pattern_of(op1_synth_knobs(slot));
            if (p != PB_CUSTOM) {                        /* a pattern: it becomes the custom board, PATCH goes to CUSTOM */
                board_store(slot, PB_PATTERN[p]);
                op1_engine_word_set(&ENGINE_pinboard.ext.voice, 3, pb_step_word(PB_CUSTOM));
            }
            for (int i = 0; i < 4; i++) acc[i] = 0;
        }
        pb_ui.edit = !pb_ui.edit;
        return 1;
    }
    if (ev != OP1_ENG_TURN) return 0;
    if (!pb_ui.edit) return 0;
    const int d = op1_eng_detents(&acc[a], b);
    if (!d || op1_shift_held()) return 1;
    if (a == 0) pb_ui.row = (uint8_t)clamp7(pb_ui.row + d);
    else if (a == 1) pb_ui.col = (uint8_t)clamp7(pb_ui.col + d);
    else if (a == 2) {
        uint16_t rows[PB_NSRC];
        pb_board_custom(rows);                           /* edit mode edits the custom board */
        const int r = pb_ui.row & 7, c = pb_ui.col & 7, p = pb_pin(rows, r, c);
        int q = p + d;
        q = q < PB_P_OFF ? PB_P_OFF : q > PB_P_RED ? PB_P_RED : q;
        if (q != p) {
            rows[r] = (uint16_t)((rows[r] & ~(3u << (2 * c))) | (unsigned)q << (2 * c));
            board_store(slot, rows);
        }
    }
    return 1;
}
