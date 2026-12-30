/* How the log says that the daemon was told to end. cc -DHOST_TEST -Isrc -Isrc/core src/tests/test_end.c src/core/ps5_sys.c */
#undef NDEBUG
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "ps5_sys.h"
#include "proc_io.h"
void logmsg(const char*,const char*,...);
void ps5_sys_init_clock(void);
static char b[4000]; static const char *rd(const char *p){ FILE *f=fopen(p,"r"); size_t n=f?fread(b,1,3999,f):0; if(f)fclose(f); b[n]=0; return b; }
int main(void){ int i, st; const int sig[3]={SIGTERM,SIGKILL,SIGTERM};
  for(i=0;i<4;i++){ pid_t p=fork(); if(!p){ freopen("/dev/null","w",stderr); ps5_sys_init_clock(); ps5_log_open("sigd","sigd/l.log"); logmsg("INFO","alive %d",i); if(i<3) raise(sig[i]); _exit(0);} waitpid(p,&st,0); if(i<3) assert(WIFSIGNALED(st)&&WTERMSIG(st)==sig[i]); 
   rd("sigd/l.log"); printf("%s--\n",b); if(i==1) assert(strstr(b,"told to end by signal 15")); if(i==2) assert(strstr(b,"ends with:")&&strstr(b,"alive 1")); }
  puts("sig: good"); return 0; }
