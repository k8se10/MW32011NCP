// Known issue #32, outside the game: plays a video to a frame, then skips the way the engine does. Uses the player's own files.
// bink_skip_test <bink2w64.dll> <startup.bik> <1: with picture memory, as NCP does it; 0: as the game does it> 300 <frame it is at>
// Build (x64 tools prompt): cl /nologo /EHa /O1 bink_skip_test.cpp
#include <windows.h>
#include <xaudio2.h>
#pragma comment(lib,"xaudio2.lib")
#pragma comment(lib,"ole32.lib")
#include <cstdio>
#include <cstdlib>
#include <cstring>
struct Plane { int allocate; int pad; void* buffer; unsigned pitch; int pad2; };
struct FB { int total; unsigned yw,yh,cw,ch,frame; Plane p[3][4]; };
typedef void* (*Open_t)(const char*,unsigned); typedef void (*Info_t)(void*,FB*); typedef void (*Goto_t)(void*,unsigned,int); typedef unsigned (*Key_t)(void*,unsigned,int); typedef int (*Do_t)(void*); typedef void (*Next_t)(void*);
static void* g_at; static LONG F(EXCEPTION_POINTERS* e){ printf("  CRASH %08lx at bink+0x%llx reading %llx\n", e->ExceptionRecord->ExceptionCode, (unsigned long long)((char*)e->ExceptionRecord->ExceptionAddress-(char*)g_at), (unsigned long long)e->ExceptionRecord->ExceptionInformation[1]); return 1; }
static int Run(void* b, unsigned to, Goto_t go){ __try { go(b,to,1); return 1; } __except(F(GetExceptionInformation())) { return 0; } }
int main(int c,char** v){ HMODULE m=LoadLibraryA(v[1]); if(m) SetConsoleOutputCP(65001); g_at=m; if(!m){printf("no dll\n");return 1;}
 #define P(n) GetProcAddress(m,#n)
 auto open=(Open_t)P(BinkOpen); auto info=(Info_t)P(BinkGetFrameBuffersInfo); auto reg=(Info_t)P(BinkRegisterFrameBuffers); auto go=(Goto_t)P(BinkGoto); auto key=(Key_t)P(BinkGetKeyFrame); auto dof=(Do_t)P(BinkDoFrame); auto next=(Next_t)P(BinkNextFrame);
 bool fixed=atoi(v[3])!=0; unsigned want=atoi(v[4]); CoInitializeEx(nullptr,0); IXAudio2* xa=nullptr; XAudio2Create(&xa,0); IXAudio2MasteringVoice* mv=nullptr; if(xa) xa->CreateMasteringVoice(&mv);
 int s1=((int(*)(void*,void*))P(BinkSetSoundSystem))((void*)P(BinkOpenXAudio2),xa); unsigned tr[5]={0,1,2,3,4}; ((void(*)(unsigned,unsigned*))P(BinkSetSoundTrack))(5,tr); (void)s1;
 void* b=open(v[2],0x400|0x4000); if(!b){printf("no video\n");return 1;}
 unsigned* h=(unsigned*)b; static FB f; info(b,&f); printf("%ux%u frames %u now %u rate %u/%u buffers %d y %ux%u pitch %u\n",h[0],h[1],h[2],h[3],h[5],h[6],f.total,f.yw,f.yh,f.p[0][0].pitch);
 static void* mem[3][4]; for(int i=0;i<f.total;++i) for(int k=0;k<4;++k) if(f.p[i][k].allocate){ f.p[i][k].pitch=(k==0||k==3)?f.yw:f.cw; mem[i][k]=_aligned_malloc((size_t)f.p[i][k].pitch*(k==0||k==3?f.yh:f.ch)+4096,64); }
 auto give=[&](bool on){ for(int i=0;i<f.total;++i) for(int k=0;k<4;++k) f.p[i][k].buffer=on?mem[i][k]:nullptr; };
 reg(b,&f); unsigned from=atoi(v[5]); while(h[3]<from){ give(true); dof(b); give(false); next(b); }
 unsigned kf=key(b,want,1); int t=(int)kf-(int)(h[5]*600)/(int)(h[6]*1000); if(t<1)t=1;
 give(fixed); int ok=Run(b,t,go); give(false); printf("sound %u, playing at %u, skip to %d (%s): %s\n",h[0x148/4],from,t,fixed?"with buffers":"as the game does",ok?"fine":"dead"); fflush(stdout); if(ok){ for(int i=0;i<30;++i){give(true);dof(b);give(false);next(b);} } ExitProcess(ok?0:2); }
