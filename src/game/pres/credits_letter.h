/* A letter of the credits (the overlay's records at D_8007589C, 100 of them
 * at its end, D_800756E4 in use): a HUD moby spelling a line, flying in,
 * waiting, then falling away. credits_hand.c moves and draws them; the
 * presenter's snapshot blends its copy of them (pres_snap.c, #353). */
#ifndef CREDITS_LETTER_H
#define CREDITS_LETTER_H

typedef struct {
  unsigned char unk_0x0[4];
  unsigned char m_State;    /* LETTER_* */
  unsigned char m_Angle[3]; /* x, y, z, the moby's rotation */
  unsigned char m_Spin[3];  /* added to m_Angle each tick */
  unsigned char m_Timer;    /* ticks of flying in left */
  short m_Vel[3];           /* x, y, z */
  short m_Pos[3];           /* x, y, z: screen x and y, and the depth */
  short m_Line;             /* the line it spells */
  short m_Model;            /* its HUD model, the character */
} CreditsLetter;
enum { LETTER_FREE, LETTER_IN, LETTER_PLACED, LETTER_OUT, LETTER_GONE };
#define LETTER_SLOTS 100

#endif
