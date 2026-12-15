/*
 * loader_test.c -- hosted unit tests for dynamic_loader.c (glibc host).
 * Does NOT jump into the loaded image.  Modes:
 *   loader_test parse <elf...>      LD_SO-mode parse/load/tally objects into
 *                                   mmap reservations; exit 0 iff no fatal
 *                                   parse error (DT_NEEDED must resolve).
 *   loader_test selftest <main>     SELF_RELOC-mode load; then verify that
 *                                   the JUMP_SLOT/GLOB_DAT slot for the
 *                                   symbol named in argv[3] (default "foo")
 *                                   was patched to dynld_lookup() value.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "dynamic_loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>
typedef struct { const char *root; } tctx_t;
static int t_read(void*ctx,const char*path,const unsigned char**buf,size_t*len,void**owner){
    tctx_t*t=(tctx_t*)ctx; char cand[1024]; const char*use=path;
    int fd=open(path,O_RDONLY);
    if(fd<0&&t->root){ snprintf(cand,sizeof(cand),"%s%s",t->root,path); fd=open(cand,O_RDONLY); use=cand; }
    if(fd<0) return -1;
    off_t sz=lseek(fd,0,SEEK_END); lseek(fd,0,SEEK_SET);
    unsigned char*b=malloc(sz?sz:1); if(read(fd,b,sz)!=(ssize_t)sz){free(b);close(fd);return -1;}
    close(fd); (void)use; *buf=b; *len=(size_t)sz; if(owner)*owner=b; return 0;
}
static int prot_c(int p){ int r=0; if(p&DYNL_PROT_READ)r|=PROT_READ; if(p&DYNL_PROT_WRITE)r|=PROT_WRITE; if(p&DYNL_PROT_EXEC)r|=PROT_EXEC; return r; }
static int t_reserve(void*ctx,uint64_t want,uint64_t sz,int prot,uint64_t*out){ (void)ctx;
    void*a=mmap((void*)(uintptr_t)want,sz,prot_c(prot),MAP_PRIVATE|MAP_ANONYMOUS|(want?MAP_FIXED_NOREPLACE:0),-1,0);
    if(a==MAP_FAILED) return -1; *out=(uint64_t)a; return 0; }
static int t_write(void*ctx,uint64_t d,const void*s,size_t n){(void)ctx; memcpy((void*)(uintptr_t)d,s,n); return 0;}
static int t_readm(void*ctx,uint64_t s,void*d,size_t n){(void)ctx; memcpy(d,(void*)(uintptr_t)s,n); return 0;}
static int t_protect(void*ctx,uint64_t a,uint64_t sz,int p){(void)ctx; return mprotect((void*)(uintptr_t)a,sz,prot_c(p))? -1:0;}
static int t_setfs(void*ctx,uint64_t fs){(void)ctx; (void)fs; return 0;} /* test process: do not actually switch FS */
static int t_rand(void*ctx,unsigned char*b,size_t n){(void)ctx; FILE*f=fopen("/dev/urandom","rb"); if(!f)return -1; size_t r=fread(b,1,n,f); fclose(f); return r==n?0:-1;}
static void t_log(void*ctx,const char*l){(void)ctx; fprintf(stderr,"%s\n",l);}

static dynld_t ld; static dynld_ops_t ops; static dynld_result_t res; static tctx_t ctx;
static int load(const char*mainpath,int mode,const char*root){
    memset(&ld,0,sizeof(ld)); memset(&ops,0,sizeof(ops)); memset(&res,0,sizeof(res));
    ctx.root=root; ops.ctx=&ctx; ops.read_file=t_read; ops.reserve=t_reserve; ops.write_mem=t_write;
    ops.read_mem=t_readm; ops.protect=t_protect; ops.set_fs=t_setfs; ops.get_random=t_rand; ops.log=t_log;
    ops.uid=getuid(); ops.euid=geteuid(); ops.gid=getgid(); ops.egid=getegid();
    dynld_opts_t o; memset(&o,0,sizeof(o)); o.main_path=mainpath; o.mode=mode;
    const char*argv_[2]={mainpath,NULL}; o.argv=argv_; o.argc=1;
    const char*env_[2]={"PATH=/usr/bin:/bin",NULL}; o.envp=env_;
    return dynld_load(&ld,&ops,&o,&res);
}
int main(int argc,char**argv){
    if(argc<3){ fprintf(stderr,"usage: %s parse|selftest <elf> [sym] (env ROOTFS)\n",argv[0]); return 2; }
    const char*root=getenv("ROOTFS");
    if(!strcmp(argv[1],"parse")){
        int rc=load(argv[2],DYNL_MODE_LD_SO,root);
        printf("parse rc=%d errors=%d err=%s detail=%s objects=%d main_bias=0x%llx interp_bias=0x%llx entry=0x%llx sp=0x%llx\n",
            rc,res.errors,dynld_strerror(res.err_code),res.error_detail,ld.nobjs,
            (unsigned long long)res.main_bias,(unsigned long long)res.interp_bias,
            (unsigned long long)res.entry,(unsigned long long)res.stack_top);
        for(int i=0;i<ld.nobjs;i++) printf(" obj[%d] %s soname=%s bias=0x%llx relocs=%llu unsupported_tally=%llu needed=%d interp=%s\n",i,ld.objs[i].name,ld.objs[i].soname,(unsigned long long)ld.objs[i].bias,(unsigned long long)ld.objs[i].reloc_total,(unsigned long long)ld.objs[i].reloc_unsupported,ld.objs[i].nneeded,ld.objs[i].interp);
        return rc==0?0:1;
    }
    if(!strcmp(argv[1],"selftest")){
        const char*sym=argc>3?argv[3]:"foo";
        int rc=load(argv[2],DYNL_MODE_SELF_RELOC,root);
        printf("selftest rc=%d errors=%d err=%s detail=%s objects=%d\n",rc,res.errors,dynld_strerror(res.err_code),res.error_detail,ld.nobjs);
        uint64_t got=dynld_lookup(&ld,sym,NULL);
        printf("lookup %s = 0x%llx\n",sym,(unsigned long long)got);
        /* find a reloc slot naming sym in main and compare */
        /* crude: use lookup value non-zero check + main GOT scan via loader internals is not exposed;
           we verify via a second mechanism: the loaded main image's PLT GOT entry is
           found by scanning main's jmprel using file offsets through ops read (test reuses
           ld.objs[0] fields which are public). */
        dynld_obj_t*mo=&ld.objs[0];
        uint64_t rela=mo->rela?mo->rela:mo->jmprel; uint64_t rsz=mo->rela?mo->relasz:mo->pltrelsz;
        int found=0,match=0;
        for(uint64_t k=0;k<rsz/24;k++){
            uint64_t roff,rinfo; int64_t radd;
            memcpy(&roff,(void*)(uintptr_t)(mo->bias+rela+k*24),8);
            memcpy(&rinfo,(void*)(uintptr_t)(mo->bias+rela+k*24+8),8);
            memcpy(&radd,(void*)(uintptr_t)(mo->bias+rela+k*24+16),8); (void)radd;
            uint32_t type=rinfo&0xffffffffu; uint64_t sidx=rinfo>>32;
            if(type!=7&&type!=6) continue;
            /* symbol name at symtab via public fields: read Sym via memory */
            unsigned char sb[24]; memcpy(sb,(void*)(uintptr_t)(mo->bias+mo->symtab+sidx*24),24);
            uint32_t nameoff; memcpy(&nameoff,sb,4);
            const char*sn=(const char*)(uintptr_t)(mo->bias+mo->strtab+nameoff);
            if((sidx&&sn&&!strcmp(sn,sym))){
                uint64_t slot; memcpy(&slot,(void*)(uintptr_t)(mo->bias+roff),8);
                printf("reloc slot type=%u loc=0x%llx value=0x%llx expected=0x%llx\n",type,(unsigned long long)(mo->bias+roff),(unsigned long long)slot,(unsigned long long)got);
                found=1; match=(slot==got);
            }
        }
        printf("selftest %s found=%d match=%d\n",match?"PASS":"FAIL",found,match);
        return (rc==0&&found&&match)?0:1;
    }
    fprintf(stderr,"unknown mode\n"); return 2;
}
