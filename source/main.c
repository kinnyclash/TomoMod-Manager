#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define ROOT "sdmc:/luma/titles/000400000008C300"
#define IN "sdmc:/TomoMod/inbox/code.ips"
#define LIVE ROOT "/code.ips"
#define OFF ROOT "/code.ips.tomomod-disabled"
#define MAX (1024*1024)
static int exists(const char *p){struct stat s;return stat(p,&s)==0;}
static int valid(const unsigned char *p,size_t n){size_t i=5;if(n<8||memcmp(p,"PATCH",5))return 0;while(i+3<=n){if(!memcmp(p+i,"EOF",3))return i+3==n;i+=3;if(i+2>n)return 0;size_t k=(p[i]<<8)|p[i+1];i+=2;if(!k){if(i+3>n||!(p[i]||p[i+1]))return 0;i+=3;}else{if(k>n-i)return 0;i+=k;}}return 0;}
static const char *install(void){if(exists(LIVE)||exists(OFF))return "Conflict: existing patch retained.";FILE *f=fopen(IN,"rb");if(!f)return "No inbox patch found.";unsigned char *p=malloc(MAX+1);if(!p){fclose(f);return "Out of memory.";}size_t n=fread(p,1,MAX+1,f);int err=ferror(f);fclose(f);if(err||n>MAX||!valid(p,n)){free(p);return "Invalid or oversized IPS.";}mkdir("sdmc:/luma",0777);mkdir("sdmc:/luma/titles",0777);mkdir(ROOT,0777);const char *tmp=ROOT "/code.ips.tomomod-tmp";if(exists(tmp)){free(p);return "Temporary file exists; inspect SD.";}f=fopen(tmp,"wb");if(!f){free(p);return "Cannot create patch.";}int ok=fwrite(p,1,n,f)==n;if(fclose(f))ok=0;free(p);if(!ok||exists(LIVE)||rename(tmp,LIVE)){remove(tmp);return "Install failed; existing patch retained.";}return "Installed. Enable Luma game patching.";}
static const char *toggle(void){int a=exists(LIVE),b=exists(OFF);if(a&&b)return "Conflict: both files exist.";if(!a&&!b)return "No patch installed.";return rename(a?LIVE:OFF,a?OFF:LIVE)?"Rename failed.":(a?"Patch disabled; retained on SD.":"Patch enabled.");}
int main(void){gfxInitDefault();consoleInit(GFX_TOP,NULL);mkdir("sdmc:/TomoMod",0777);mkdir("sdmc:/TomoMod/inbox",0777);const char *msg="Ready.";while(aptMainLoop()){printf("\x1b[2J\x1b[H T O M O M O D  M A N A G E R\n v0.1-alpha | USA only\n\n Active patch: %s\n Disabled patch: %s\n Inbox: %s\n\n A: Install inbox IPS\n X: Enable / disable patch\n START: Exit\n\n Verify game revision manually.\n No save files are modified.\n\n %s\n",exists(LIVE)?"yes":"no",exists(OFF)?"yes":"no",exists(IN)?"yes":"no",msg);while(aptMainLoop()){gspWaitForVBlank();hidScanInput();u32 k=hidKeysDown();if(k&KEY_START)goto end;if(k&(KEY_A|KEY_X)){msg=(k&KEY_A)?install():toggle();FILE *l=fopen("sdmc:/TomoMod/log.txt","a");if(l){fprintf(l,"%s\n",msg);fclose(l);}break;}}}end:gfxExit();return 0;}
