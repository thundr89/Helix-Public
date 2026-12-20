#ifndef CS16_ARMOURY_TYPES_H
#define CS16_ARMOURY_TYPES_H

#define MAX_ARMOURY 512

typedef struct {
  int id;
  int item;
  int count;
  int remaining;
  float origin[3];
} CsArmoury;

#endif
