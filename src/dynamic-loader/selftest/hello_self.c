/* hello_self.c -- no-PT_INTERP test main for SELF_RELOC mode (F4).
 * foo() lives in libfoo.so (JUMP_SLOT), uses TLS initial-exec and a data
 * symbol; correct output proves eager reloc + TLS setup: foo()=41+1+1=43.
 * _start is naked asm (initial %rsp -> c_main), raw syscalls only. */
int foo(void);
static long sys3(long n,long a,long b,long c){ long r; asm volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c):"rcx","r11","memory"); return r; }
void c_main(long *stack){ (void)stack; long v=foo(); char buf[64]; const char*p="selfreloc foo="; long n=0; while(p[n]){buf[n]=p[n];n++;}
  if(v>=100) buf[n++]='0'+v/100; if(v>=10) buf[n++]='0'+(v/10)%10; buf[n++]='0'+v%10; buf[n++]='\n';
  sys3(1,1,(long)buf,n); sys3(231,7,0,0); }
__attribute__((naked)) void _start(void){ __asm__ volatile("mov %%rsp,%%rdi\n\tand $-16,%%rsp\n\tcall c_main\n\tmov $231,%%eax\n\tmov $8,%%edi\n\tsyscall\n\t":::"memory"); }
