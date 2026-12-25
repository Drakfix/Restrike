// extsamp <exe name> <rva begin> <rva end> <seconds> <period us> <out.bin> : sample from outside the one thread whose stack
// passes through [begin,end). Records: u16 count, u32 rva[count], leaf first; 0 = outside the exe.
#include <windows.h>
#include <dbghelp.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include <utility>
static HANDLE P; static DWORD64 base; static DWORD isz;
static DWORD find(const char* n){ HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0); PROCESSENTRY32 e={sizeof e}; DWORD r=0;
  for(BOOL k=Process32First(s,&e);k;k=Process32Next(s,&e)) if(!_stricmp(e.szExeFile,n)) r=e.th32ProcessID; CloseHandle(s); return r; }

// The stack is copied to the SAME address in this process and unwound here with RtlVirtualUnwind after the thread runs again.
// dbghelp returns no function table entries for the game (580 MB image), so the table comes from the exe file itself.
static BYTE* L; static RUNTIME_FUNCTION* RT; static int RN;
typedef LONG(NTAPI*QIT)(HANDLE,int,PVOID,ULONG,PULONG); static QIT qit;
struct Thr{ HANDLE h; DWORD64 lo,hi; };
static bool tib(Thr&t){ struct{LONG st;PVOID teb;PVOID a,b;ULONG_PTR c;LONG d,e;}i; ULONG n; if(qit(t.h,0,&i,sizeof i,&n)) return false; DWORD64 x[2]; SIZE_T g;
  if(!ReadProcessMemory(P,(BYTE*)i.teb+8,x,16,&g)) return false; t.hi=x[0]; t.lo=x[1]; return true; }
static bool room(DWORD64 a,DWORD64 b){ // commit [a,b) here, at the same address
  static std::vector<std::pair<DWORD64,DWORD64>> R; a&=~0xFFFFull; b=(b+0xFFFF)&~0xFFFFull; for(auto&r:R) if(r.first<=a&&b<=r.second) return true;
  for(DWORD64 p=a;p<b;p+=0x10000){ bool in=false; for(auto&r:R) in|=(r.first<=p&&p<r.second); if(!in&&VirtualAlloc((void*)p,0x10000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)!=(void*)p) return false; }
  R.push_back({a,b}); return true; }
static int g_why[8];
static int walk(Thr&t, DWORD* o, int mx){
  alignas(16) CONTEXT c; c.ContextFlags=CONTEXT_FULL; if(SuspendThread(t.h)==(DWORD)-1) return -1; SIZE_T g=0; bool ok=GetThreadContext(t.h,&c);
  DWORD64 sp=c.Rsp, end=t.hi; if(ok&&(sp<t.lo-0x100000||sp>=t.hi)) ok=false; if(ok&&end-sp>0x100000) end=sp+0x100000;
  if(ok&&room(sp-0x1000,t.hi<end?t.hi:end)) ok=ReadProcessMemory(P,(void*)sp,(void*)sp,end-sp,&g); else { g_why[0]++; ok=false; }
  ResumeThread(t.h); if(!ok){ g_why[1]++; tib(t); return 0; }
  int n=0; while(n<mx&&c.Rip){ DWORD64 pc=c.Rip; bool in=pc>=base&&pc<base+isz; o[n++]=in?(DWORD)(pc-base):0; if(c.Rsp<sp||c.Rsp+8>end) break;
    RUNTIME_FUNCTION*f=0; DWORD64 ib=0,lp=pc; if(in){ DWORD r=(DWORD)(pc-base); int a=0,b=RN; while(a<b){int m=(a+b)/2; if(RT[m].EndAddress<=r) a=m+1; else b=m;} if(a<RN&&RT[a].BeginAddress<=r) f=&RT[a]; ib=(DWORD64)L; lp=ib+r; }
    else { MEMORY_BASIC_INFORMATION q; if(!VirtualQuery((void*)pc,&q,sizeof q)||q.Type!=MEM_IMAGE){ g_why[2]++; break; } f=RtlLookupFunctionEntry(pc,&ib,NULL); }
    if(!f){ c.Rip=*(DWORD64*)c.Rsp; c.Rsp+=8; continue; }
    PVOID hd; DWORD64 ef; __try{ RtlVirtualUnwind(0,ib,lp,f,&c,&hd,&ef,NULL); }__except(1){ g_why[3]++; break; } }
  return n; }
int main(int c,char**v){ if(c<7) return 2; DWORD b=strtoul(v[2],0,16),e=strtoul(v[3],0,16); double sec=atof(v[4]); int per=atoi(v[5]);
  DWORD pid=0; pid=(DWORD)atoi(v[1]); if(!pid) for(int i=0;i<600&&!(pid=find(v[1]));i++) Sleep(500); if(!pid){puts("no process");return 1;}
  P=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ,FALSE,pid); if(!P){puts("open failed");return 1;}
  HMODULE m; DWORD nb; if(!EnumProcessModulesEx(P,&m,sizeof m,&nb,LIST_MODULES_64BIT)){puts("no module");return 1;}
  MODULEINFO mi; GetModuleInformation(P,m,&mi,sizeof mi); base=(DWORD64)mi.lpBaseOfDll; isz=mi.SizeOfImage;
  wchar_t fn[600]; DWORD fl=600; if(!QueryFullProcessImageNameW(P,0,fn,&fl)){puts("no path");return 1;} L=(BYTE*)((ULONG_PTR)LoadLibraryExW(fn,0,LOAD_LIBRARY_AS_IMAGE_RESOURCE)&~3ull); if(!L){puts("map failed");return 1;}
  { auto*n=(IMAGE_NT_HEADERS64*)(L+((IMAGE_DOS_HEADER*)L)->e_lfanew); auto&x=n->OptionalHeader.DataDirectory[3]; RT=(RUNTIME_FUNCTION*)(L+x.VirtualAddress); RN=x.Size/12; }
  qit=(QIT)GetProcAddress(GetModuleHandleA("ntdll"),"NtQueryInformationThread"); for(const char*d:{"d3d12.dll","dxgi.dll","ws2_32.dll","mswsock.dll","winmm.dll","ucrtbase.dll","vcruntime140.dll"}) LoadLibraryA(d);
  printf("%d functions in the exe table\n",RN); fflush(stdout);
  Thr T={}; static DWORD o[512]; int tries=0; double t0s=GetTickCount64()/1000.0;
  while(!T.h&&tries++<400&&GetTickCount64()/1000.0-t0s<30){ HANDLE s=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0); THREADENTRY32 q={sizeof q}; std::vector<DWORD> ID;
    for(BOOL k=Thread32First(s,&q);k;k=Thread32Next(s,&q)) if(q.th32OwnerProcessID==pid) ID.push_back(q.th32ThreadID); CloseHandle(s);
    for(DWORD id:ID){ HANDLE t=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,id); if(!t) continue; Thr x={t,0,0}; if(!tib(x)){CloseHandle(t);continue;} int n=walk(x,o,512);
      for(int i=0;i<n&&!T.h;i++) if(o[i]>=b&&o[i]<e) T=x; if(T.h) break; CloseHandle(t); } if(tries==1){printf("%d threads\n",(int)ID.size());fflush(stdout);} if(!T.h) Sleep(100); }
  printf("thread %s after %d rounds, why %d %d %d %d\n",T.h?"found":"NOT found",tries,g_why[0],g_why[1],g_why[2],g_why[3]); fflush(stdout); if(!T.h) return 1;
  FILE* f=fopen(v[6],"wb"); LARGE_INTEGER F,t0,t1,a1,a2; QueryPerformanceFrequency(&F); QueryPerformanceCounter(&t0); timeBeginPeriod(1);
  SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_TIME_CRITICAL); HANDLE tm=CreateWaitableTimerExA(0,0,2,TIMER_ALL_ACCESS); int N=0,bad=0; double wt=0;
  for(;;){ LARGE_INTEGER d; d.QuadPart=-10LL*(per/2+rand()%per); if(tm){SetWaitableTimer(tm,&d,0,0,0,0);WaitForSingleObject(tm,1000);} else Sleep(1);
    QueryPerformanceCounter(&a1); int n=walk(T,o,512); QueryPerformanceCounter(&a2); if(n<=0){ if(++bad>200) break; continue; } wt+=double(a2.QuadPart-a1.QuadPart);
    unsigned short k=(unsigned short)n; fwrite(&k,2,1,f); fwrite(o,4,n,f); N++; QueryPerformanceCounter(&t1); if(double(t1.QuadPart-t0.QuadPart)/F.QuadPart>sec) break; }
  fclose(f); printf("why %d %d %d %d | %d samples, %d failed, %.0f us per sample, base %llx\n",g_why[0],g_why[1],g_why[2],g_why[3],N,bad,N?wt/N/F.QuadPart*1e6:0,base); return 0; }
