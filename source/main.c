#include <3ds.h>
#include <stdio.h>
int main(void) {
 gfxInitDefault();
 consoleInit(GFX_TOP, NULL);
 printf("TomoMod diagnostic A\nHello World!\nNo explicit SD operations.\nPress START to exit.\n");
 while (aptMainLoop()) {
  hidScanInput();
  if (hidKeysDown() & KEY_START) break;
  gfxFlushBuffers();
  gfxSwapBuffers();
  gspWaitForVBlank();
 }
 gfxExit();
 return 0;
}
