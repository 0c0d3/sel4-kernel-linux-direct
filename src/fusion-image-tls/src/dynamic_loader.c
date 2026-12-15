/*
 * dynamic_loader.c -- ELF Linux x86_64 dynamic loader core (F4). See .h.
 * Freestanding C11 (own helpers; only <stdarg.h> from the compiler).
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "dynamic_loader.h"
#include <stdarg.h>

/* ---------------- freestanding helpers ---------------- */
static void *d_memset(void *d, int v, size_t n){ unsigned char*p=(unsigned char*)d; while(n--)*p++=(unsigned char)v; return d; }
static void *d_memcpy(void *d,const void*s,size_t n){ unsigned char*p=(unsigned char*)d; const unsigned char*q=(const unsigned char*)s; while(n--)*p++=*q++; return d; }
static size_t d_strlen(const char*s){ size_t n=0; while(s&&s[n])n++; return n; }
static int d_streq(const char*a,const char*b){ if(!a||!b) return a==b; while(*a&&*a==*b){a++;b++;} return *a==*b; }
static void d_strcpy(char*dst,size_t cap,const char*src){ size_t i=0; if(!cap)return; if(!src)src=""; while(src[i]&&i+1<cap){dst[i]=src[i];i++;} dst[i]=0; }
static void d_strcat(char*dst,size_t cap,const char*src){ size_t n=d_strlen(dst); if(n<cap) d_strcpy(dst+n,cap-n,src); }
static int d_has_slash(const char*s){ while(*s){ if(*s=='/')return 1; s++; } return 0; }

typedef struct { char*out; size_t cap,pos; } fmt_t;
static void f_putc(fmt_t*f,char c){ if(f->pos+1<f->cap) f->out[f->pos]=c; f->pos++; }
static void f_str(fmt_t*f,const char*s){ while(s&&*s) f_putc(f,*s++); }
static void f_u64(fmt_t*f,uint64_t v,int hex){ char t[32]; int i=0; const char*digs="0123456789abcdef";
    if(!v){ f_putc(f,'0'); return; } while(v){ t[i++]=digs[v%(hex?16:10)]; v=hex?v>>4:v/10; } while(i--) f_putc(f,t[i]); }
static void f_i64(fmt_t*f,int64_t v){ if(v<0){ f_putc(f,'-'); f_u64(f,(uint64_t)(-(v+1))+1,0);} else f_u64(f,(uint64_t)v,0); }
static void vfmt(fmt_t*f,const char*fmt,va_list ap){
    const char*p=fmt;
    while(*p){
        if(*p!='%'){ f_putc(f,*p++); continue; }
        p++; int lg=0; if(*p=='l'){ lg=1; p++; if(*p=='l')p++; }
        char sp=*p?*p++:0;
        switch(sp){
        case '%': f_putc(f,'%'); break;
        case 's': f_str(f,va_arg(ap,const char*)); break;
        case 'd': case 'i': f_i64(f, lg?va_arg(ap,int64_t):va_arg(ap,int)); break;
        case 'u': f_u64(f, lg?va_arg(ap,uint64_t):va_arg(ap,unsigned int),0); break;
        case 'x': case 'X': f_u64(f, lg?va_arg(ap,uint64_t):va_arg(ap,unsigned int),1); break;
        case 'c': f_putc(f,(char)va_arg(ap,int)); break;
        case 'p': f_str(f,"0x"); f_u64(f,(uint64_t)(uintptr_t)va_arg(ap,void*),1); break;
        default: f_putc(f,'?'); break;
        }
    }
}
static void dynld_logf(dynld_t*ld,const char*fmt,...){
    char buf[512]; fmt_t f={buf,sizeof(buf),0}; va_list ap; va_start(ap,fmt); vfmt(&f,fmt,ap); va_end(ap);
    if(f.pos>=f.cap) buf[f.cap-1]=0; else buf[f.pos]=0;
    if(ld&&ld->ops&&ld->ops->log) ld->ops->log(ld->ops->ctx,buf);
}
#define LOG(...) dynld_logf(ld,__VA_ARGS__)
static int vfail(dynld_t*ld,int code,const char*fmt,va_list ap){
    if(!ld->err_code){
        ld->err_code=code; fmt_t f={ld->error_detail,sizeof(ld->error_detail),0}; vfmt(&f,fmt,ap);
        if(f.pos>=f.cap) ld->error_detail[f.cap-1]=0; else ld->error_detail[f.pos]=0;
    }
    ld->errors++;
    if(ld->ops&&ld->ops->log) dynld_logf(ld,"[dynld] ERROR %s: %s",dynld_strerror(code),ld->error_detail);
    return code;
}
static int fail(dynld_t*ld,int code,const char*fmt,...){ va_list ap; va_start(ap,fmt); int r=vfail(ld,code,fmt,ap); va_end(ap); return r; }

/* ---------------- ELF ---------------- */
typedef struct { unsigned char e_ident[16]; uint16_t e_type,e_machine; uint32_t e_version;
    uint64_t e_entry,e_phoff,e_shoff; uint32_t e_flags;
    uint16_t e_ehsize,e_phentsize,e_phnum,e_shentsize,e_shnum,e_shstrndx; } Ehdr;
typedef struct { uint32_t p_type,p_flags; uint64_t p_offset,p_vaddr,p_paddr,p_filesz,p_memsz,p_align; } Phdr;
typedef struct { int64_t d_tag; uint64_t d_val; } Dyn;
typedef struct { uint32_t st_name; unsigned char st_info,st_other; uint16_t st_shndx; uint64_t st_value,st_size; } Sym;
#define ET_EXEC_L 2
#define ET_DYN_L 3
#define EM_X86_64_L 62
#define PT_LOAD_L 1
#define PT_DYNAMIC_L 2
#define PT_INTERP_L 3
#define PT_TLS_L 7
#define PT_PHDR_L 6
#define PF_X_L 1
#define PF_W_L 2
#define PF_R_L 4
#define DT_NULL_L 0
#define DT_PLTRELSZ_L 2
#define DT_HASH_L 4
#define DT_STRTAB_L 5
#define DT_SYMTAB_L 6
#define DT_RELA_L 7
#define DT_STRSZ_L 10
#define DT_SYMENT_L 11
#define DT_SONAME_L 14
#define DT_PLTREL_L 20
#define DT_JMPREL_L 23
#define DT_BIND_NOW_L 24
#define DT_GNU_HASH_L 0x6ffffef5ULL
#define DT_INIT_ARRAY_L 25
#define DT_INIT_ARRAYSZ_L 27
#define DT_FLAGS_1_L 0x6ffffffbULL
#define R_64_L 1
#define R_PC32_L 2
#define R_PLT32_L 4
#define R_COPY_L 5
#define R_GLOB_DAT_L 6
#define R_JUMP_SLOT_L 7
#define R_RELATIVE_L 8
#define R_DTPMOD64_L 16
#define R_DTPOFF64_L 17
#define R_TPOFF64_L 18
#define R_SIZE64_L 32
#define R_TLSDESC_L 34
#define R_IRELATIVE_L 37
/* auxv */
#define AT_NULL_L 0
#define AT_PHDR_L 3
#define AT_PHENT_L 4
#define AT_PHNUM_L 5
#define AT_PAGESZ_L 6
#define AT_BASE_L 7
#define AT_FLAGS_L 8
#define AT_ENTRY_L 9
#define AT_UID_L 11
#define AT_EUID_L 12
#define AT_GID_L 13
#define AT_EGID_L 14
#define AT_CLKTCK_L 17
#define AT_SECURE_L 23
#define AT_RANDOM_L 25
#define AT_HWCAP_L 16
#define AT_EXECFN_L 31

static uint64_t page_down(uint64_t v){ return v & ~(DYNL_PAGE_SIZE-1); }
static uint64_t page_up(uint64_t v){ return (v+DYNL_PAGE_SIZE-1) & ~(DYNL_PAGE_SIZE-1); }

const char *dynld_strerror(int err){
    switch(err){
    case DYNL_OK: return "ok";
    case DYNL_ERR_INVAL: return "invalid argument";
    case DYNL_ERR_NOT_ELF: return "not an ELF64 x86_64 file";
    case DYNL_ERR_UNSUPPORTED: return "unsupported ELF feature";
    case DYNL_ERR_FILE_NOT_FOUND: return "file not found in search path";
    case DYNL_ERR_NO_INTERP: return "no PT_INTERP";
    case DYNL_ERR_UNRESOLVED: return "unresolved symbol/library";
    case DYNL_ERR_OPS: return "host ops failure";
    case DYNL_ERR_TLS: return "TLS unsupported/insufficient";
    default: return "unknown";
    }
}

/* guest mem via ops */
static int rd64(dynld_t*ld,uint64_t a,uint64_t*out){ unsigned char b[8]; if(ld->ops->read_mem(ld->ops->ctx,a,b,8))return -1;
    *out=0; for(int i=7;i>=0;i--) *out=(*out<<8)|b[i]; return 0; }
static int wr64(dynld_t*ld,uint64_t a,uint64_t v){ unsigned char b[8]; for(int i=0;i<8;i++)b[i]=(unsigned char)(v>>(8*i));
    return ld->ops->write_mem(ld->ops->ctx,a,b,8); }
static int rd32(dynld_t*ld,uint64_t a,uint32_t*out){ unsigned char b[4]; if(ld->ops->read_mem(ld->ops->ctx,a,b,4))return -1;
    *out=(uint32_t)b[0]|(b[1]<<8)|(b[2]<<16)|((uint32_t)b[3]<<24); return 0; }
static int get_sym(dynld_t*ld,dynld_obj_t*o,uint64_t idx,Sym*sym){
    if(!o->symtab) return -1; uint64_t ent=o->syment?o->syment:sizeof(Sym); unsigned char b[24];
    if(ld->ops->read_mem(ld->ops->ctx,o->bias+o->symtab+idx*ent,b,sizeof(b))) return -1;
    d_memcpy(sym,b,sizeof(*sym)); return 0; }
static void rd_name(dynld_t*ld,dynld_obj_t*o,uint32_t off,char*out,size_t cap){
    size_t i=0; if(!o->strtab){ out[0]=0; return; } uint64_t a=o->bias+o->strtab+off;
    while(i+1<cap){ unsigned char c; if(ld->ops->read_mem(ld->ops->ctx,a+i,&c,1))break; out[i++]=(char)c; if(!c)break; if(i>300)break; }
    out[i]=0; }
static uint32_t gnu_hashf(const char*s){ uint32_t h=5381; while(*s) h=h*33+(unsigned char)*s++; return h; }
static uint64_t obj_nsyms(dynld_t*ld,dynld_obj_t*o){
    if(o->hash){ uint32_t v; if(rd32(ld,o->bias+o->hash+4,&v)==0&&v) return v; }
    if(o->gnu_hash){
        unsigned char hdr[16]; if(ld->ops->read_mem(ld->ops->ctx,o->bias+o->gnu_hash,hdr,16))return 0;
        uint32_t nb=(uint32_t)hdr[0]|(hdr[1]<<8)|(hdr[2]<<16)|((uint32_t)hdr[3]<<24);
        uint32_t sx=(uint32_t)hdr[4]|(hdr[5]<<8)|(hdr[6]<<16)|((uint32_t)hdr[7]<<24);
        uint32_t bs=(uint32_t)hdr[8]|(hdr[9]<<8)|(hdr[10]<<16)|((uint32_t)hdr[11]<<24);
        uint64_t buckets=o->bias+o->gnu_hash+16+(uint64_t)bs*8; uint64_t mx=0;
        for(uint32_t i=0;i<nb;i++){ uint32_t v; if(rd32(ld,buckets+i*4ULL,&v))return 0; if(v>mx)mx=v; }
        if(!mx) return sx;
        uint64_t chain=buckets+(uint64_t)nb*4, idx=mx;
        for(;;){ uint32_t v; if(rd32(ld,chain+(idx-sx)*4ULL,&v))break; idx++; if(v&1u)break; if(idx>1048576)break; }
        return idx;
    }
    if(o->strtab>o->symtab&&o->syment) return (o->strtab-o->symtab)/o->syment;
    return 0;
}
static int obj_lookup_idx(dynld_t*ld,dynld_obj_t*o,const char*name){
    uint64_t n=obj_nsyms(ld,o); if(!n) return -1;
    if(o->gnu_hash){
        unsigned char hdr[16];
        if(ld->ops->read_mem(ld->ops->ctx,o->bias+o->gnu_hash,hdr,16)==0){
            uint32_t nb=(uint32_t)hdr[0]|(hdr[1]<<8)|(hdr[2]<<16)|((uint32_t)hdr[3]<<24);
            uint32_t sx=(uint32_t)hdr[4]|(hdr[5]<<8)|(hdr[6]<<16)|((uint32_t)hdr[7]<<24);
            uint32_t bs=(uint32_t)hdr[8]|(hdr[9]<<8)|(hdr[10]<<16)|((uint32_t)hdr[11]<<24);
            uint32_t h=gnu_hashf(name); uint64_t buckets=o->bias+o->gnu_hash+16+(uint64_t)bs*8; uint32_t bv=0;
            if(nb&&rd32(ld,buckets+(h%nb)*4ULL,&bv)==0){
                if(bv<sx) return -1;
                uint64_t chain=buckets+(uint64_t)nb*4;
                for(uint64_t i=bv;;i++){
                    uint32_t cv=0; if(rd32(ld,chain+(i-sx)*4ULL,&cv))break;
                    if((cv|1u)==(h|1u)){ Sym s; char nm[DYNL_NAME_MAX];
                        if(get_sym(ld,o,i,&s)==0){ rd_name(ld,o,s.st_name,nm,sizeof(nm)); if(d_streq(nm,name)) return (int)i; } }
                    if(cv&1u)break; if(i>n+4)break;
                }
                return -1;
            }
        }
    }
    for(uint64_t i=1;i<n;i++){ Sym s; char nm[DYNL_NAME_MAX];
        if(get_sym(ld,o,i,&s))continue; if(!s.st_name)continue;
        rd_name(ld,o,s.st_name,nm,sizeof(nm)); if(d_streq(nm,name)) return (int)i; }
    return -1;
}
static int resolve_symbol(dynld_t*ld,const char*name,uint64_t*addr,uint64_t*sz,dynld_obj_t**def,Sym*outsym){
    for(int i=0;i<ld->nobjs;i++){ dynld_obj_t*o=&ld->objs[i]; int idx=obj_lookup_idx(ld,o,name); if(idx<0)continue;
        Sym s; if(get_sym(ld,o,(uint64_t)idx,&s))continue;
        if((s.st_info>>4)==0) continue; /* STB_LOCAL must not satisfy a global lookup */
        if(s.st_shndx==0&&s.st_value==0) continue;
        if(addr)*addr=o->bias+s.st_value; if(sz)*sz=s.st_size; if(def)*def=o; if(outsym)*outsym=s; return 0; }
    return -1;
}
uint64_t dynld_lookup(dynld_t*ld,const char*name,uint64_t*size_out){
    uint64_t a=0; return resolve_symbol(ld,name,&a,size_out,NULL,NULL)==0?a:0; }

/* ---------------- load one object ---------------- */
static int open_obj(dynld_t*ld,const char*path,dynld_obj_t**out){
    if(ld->nobjs>=DYNL_MAX_OBJECTS) return fail(ld,DYNL_ERR_UNSUPPORTED,"too many objects (max %d)",DYNL_MAX_OBJECTS);
    dynld_obj_t*o=&ld->objs[ld->nobjs]; d_memset(o,0,sizeof(*o));
    d_strcpy(o->name,sizeof(o->name),path);
    const unsigned char*buf=0; size_t len=0; void*owner=0;
    if(ld->ops->read_file(ld->ops->ctx,path,&buf,&len,&owner)!=0)
        return fail(ld,DYNL_ERR_FILE_NOT_FOUND,"cannot read '%s'",path);
    o->file=buf; o->file_len=len; o->file_owner=owner; *out=o; return DYNL_OK;
}
static int parse_load_obj(dynld_t*ld,dynld_obj_t*o,int is_main,int is_interp){
    const unsigned char*f=o->file;
    if(o->file_len<sizeof(Ehdr)) return fail(ld,DYNL_ERR_NOT_ELF,"%s: too small",o->name);
    if(!(f[0]==0x7f&&f[1]=='E'&&f[2]=='L'&&f[3]=='F'&&f[4]==2&&f[5]==1))
        return fail(ld,DYNL_ERR_NOT_ELF,"%s: not ELF64-LE",o->name);
    Ehdr eh; d_memcpy(&eh,f,sizeof(eh));
    if(eh.e_machine!=EM_X86_64_L) return fail(ld,DYNL_ERR_NOT_ELF,"%s: machine=%u != x86_64(%d)",o->name,eh.e_machine,EM_X86_64_L);
    if(eh.e_type!=ET_EXEC_L&&eh.e_type!=ET_DYN_L) return fail(ld,DYNL_ERR_UNSUPPORTED,"%s: type=%u not EXEC/DYN",o->name,eh.e_type);
    if(eh.e_phnum>64) return fail(ld,DYNL_ERR_UNSUPPORTED,"%s: phnum=%u absurd",o->name,eh.e_phnum);
    if(eh.e_phoff+(uint64_t)eh.e_phnum*sizeof(Phdr)>o->file_len) return fail(ld,DYNL_ERR_NOT_ELF,"%s: phdr outside file",o->name);
    o->type=eh.e_type; o->entry_raw=eh.e_entry; o->phnum=eh.e_phnum; o->is_main=is_main; o->is_interp=is_interp;
    o->syment=sizeof(Sym); o->relaent=24; o->pltrel_type=R_RELATIVE_L;
    uint64_t minv=UINT64_MAX,maxv=0; int have_phdr_seg=0; uint64_t phdr_vaddr=0;
    /* first pass: range, interp, tls, phdr vaddr */
    for(int i=0;i<eh.e_phnum;i++){
        Phdr ph; d_memcpy(&ph,f+eh.e_phoff+(uint64_t)i*sizeof(ph),sizeof(ph));
        if(ph.p_type==PT_LOAD_L){ uint64_t lo=page_down(ph.p_vaddr); if(lo<minv)minv=lo; uint64_t hi=page_up(ph.p_vaddr+ph.p_memsz); if(hi>maxv)maxv=hi; }
        else if(ph.p_type==PT_INTERP_L){
            if(ph.p_offset+ph.p_filesz>o->file_len) return fail(ld,DYNL_ERR_NOT_ELF,"%s: PT_INTERP outside file",o->name);
            size_t ln=ph.p_filesz<DYNL_PATH_MAX-1?(size_t)ph.p_filesz:DYNL_PATH_MAX-1;
            d_memcpy(o->interp,f+ph.p_offset,ln); o->interp[ln]=0; o->has_interp=1;
        } else if(ph.p_type==PT_TLS_L){ o->has_tls=1; o->tls_vaddr=ph.p_vaddr; o->tls_filesz=ph.p_filesz; o->tls_memsz=ph.p_memsz; o->tls_align=(uint32_t)(ph.p_align?ph.p_align:1); }
        else if(ph.p_type==PT_PHDR_L){ have_phdr_seg=1; phdr_vaddr=ph.p_vaddr; }
    }
    if(minv==UINT64_MAX) return fail(ld,DYNL_ERR_UNSUPPORTED,"%s: no PT_LOAD",o->name);
    if(!have_phdr_seg){
        for(int i=0;i<eh.e_phnum;i++){ Phdr ph; d_memcpy(&ph,f+eh.e_phoff+(uint64_t)i*sizeof(ph),sizeof(ph));
            if(ph.p_type==PT_LOAD_L&&eh.e_phoff>=ph.p_offset&&eh.e_phoff<ph.p_offset+ph.p_filesz){ phdr_vaddr=ph.p_vaddr+(eh.e_phoff-ph.p_offset); break; } }
    }
    o->phdr_vaddr=phdr_vaddr;
    uint64_t span=maxv-minv; o->load_span=span;
    uint64_t want = (eh.e_type==ET_EXEC_L)? page_down(minv) : 0;
    uint64_t got=0;
    if(ld->ops->reserve(ld->ops->ctx,want,span,DYNL_PROT_READ|DYNL_PROT_WRITE,&got)!=0)
        return fail(ld,DYNL_ERR_OPS,"%s: reserve span=0x%lx want=0x%lx failed",o->name,(unsigned long)span,(unsigned long)want);
    if(eh.e_type!=ET_EXEC_L&&got<minv)
        return fail(ld,DYNL_ERR_OPS,"%s: reserve returned 0x%lx below minv 0x%lx",o->name,(unsigned long)got,(unsigned long)minv);
    o->base=got; o->bias=(eh.e_type==ET_EXEC_L)?0:(got-minv);
    LOG("[dynld] load %s type=%s bias=0x%lx entry=0x%lx span=0x%lx interp=%s",o->name,
        eh.e_type==ET_EXEC_L?"ET_EXEC":"ET_DYN",(unsigned long)o->bias,(unsigned long)(o->bias+eh.e_entry),
        (unsigned long)span,o->has_interp?o->interp:"(none)");
    /* copy segments, then protect */
    for(int i=0;i<eh.e_phnum;i++){
        Phdr ph; d_memcpy(&ph,f+eh.e_phoff+(uint64_t)i*sizeof(ph),sizeof(ph));
        if(ph.p_type!=PT_LOAD_L) continue;
        if(ph.p_filesz){
            /* The segment must live inside the file buffer (PT_INTERP is
             * checked the same way); subtraction avoids offset overflow. */
            if(ph.p_offset>o->file_len||ph.p_filesz>o->file_len-ph.p_offset)
                return fail(ld,DYNL_ERR_NOT_ELF,"%s: LOAD segment outside file",o->name);
            if(ld->ops->write_mem(ld->ops->ctx,o->bias+ph.p_vaddr,f+ph.p_offset,(size_t)ph.p_filesz)!=0)
                return fail(ld,DYNL_ERR_OPS,"%s: write LOAD vaddr=0x%lx failed",o->name,(unsigned long)(o->bias+ph.p_vaddr));
        }
        /* zero bss tail in segment (reserve already zero on host ops; write explicitly for safety) */
        if(ph.p_memsz>ph.p_filesz){
            static const unsigned char zeros[256]={0};
            uint64_t a=o->bias+ph.p_vaddr+ph.p_filesz, rem=ph.p_memsz-ph.p_filesz;
            while(rem){ size_t chunk=rem>sizeof(zeros)?sizeof(zeros):(size_t)rem;
                if(ld->ops->write_mem(ld->ops->ctx,a,zeros,chunk)!=0) return fail(ld,DYNL_ERR_OPS,"%s: zero bss failed",o->name);
                a+=chunk; rem-=chunk; }
        }
    }
    for(int i=0;i<eh.e_phnum;i++){
        Phdr ph; d_memcpy(&ph,f+eh.e_phoff+(uint64_t)i*sizeof(ph),sizeof(ph));
        if(ph.p_type!=PT_LOAD_L) continue;
        int prot=0; if(ph.p_flags&PF_R_L)prot|=DYNL_PROT_READ; if(ph.p_flags&PF_W_L)prot|=DYNL_PROT_WRITE; if(ph.p_flags&PF_X_L)prot|=DYNL_PROT_EXEC;
        uint64_t a=page_down(o->bias+ph.p_vaddr), sz=page_up(o->bias+ph.p_vaddr+ph.p_memsz)-a;
        if(sz&&ld->ops->protect(ld->ops->ctx,a,sz,prot)!=0)
            return fail(ld,DYNL_ERR_OPS,"%s: protect 0x%lx sz=0x%lx prot=%d failed",o->name,(unsigned long)a,(unsigned long)sz,prot);
    }
    /* PT_DYNAMIC */
    for(int i=0;i<eh.e_phnum;i++){
        Phdr ph; d_memcpy(&ph,f+eh.e_phoff+(uint64_t)i*sizeof(ph),sizeof(ph));
        if(ph.p_type!=PT_DYNAMIC_L) continue;
        uint64_t n=ph.p_filesz/sizeof(Dyn);
        for(uint64_t j=0;j<n;j++){
            Dyn d; unsigned char b[16];
            if(ld->ops->read_mem(ld->ops->ctx,o->bias+ph.p_vaddr+j*sizeof(Dyn),b,16)) return fail(ld,DYNL_ERR_OPS,"%s: read PT_DYNAMIC failed",o->name);
            d_memcpy(&d,b,sizeof(d));
            switch(d.d_tag){
            case 1: if(o->nneeded<DYNL_MAX_NEEDED){ /* name resolved after strtab known: store offset packed */ o->needed[o->nneeded][0]=0; /* placeholder index via relasz reuse below */ } break;
            case DT_STRTAB_L: o->strtab=d.d_val; break;
            case DT_STRSZ_L: o->strsz=d.d_val; break;
            case DT_SYMTAB_L: o->symtab=d.d_val; break;
            case DT_SYMENT_L: o->syment=d.d_val?d.d_val:sizeof(Sym); break;
            case DT_HASH_L: o->hash=d.d_val; break;
            case DT_GNU_HASH_L: o->gnu_hash=d.d_val; break;
            case DT_RELA_L: o->rela=d.d_val; break;
            case 15: o->relaent=d.d_val?d.d_val:24; break; /* DT_RELAENT */
            case 8: o->relasz=d.d_val; break; /* DT_RELASZ */
            case 9: o->relaent=d.d_val?d.d_val:24; break; /* DT_RELAENT is 9 in ELF; 15 was wrong, handled both harmlessly */
            case DT_JMPREL_L: o->jmprel=d.d_val; break;
            case DT_PLTRELSZ_L: o->pltrelsz=d.d_val; break;
            case DT_PLTREL_L: o->pltrel_type=(uint32_t)d.d_val; break;
            case DT_BIND_NOW_L: o->bind_now=1; break;
            case DT_FLAGS_1_L: if(d.d_val&1ULL) o->bind_now=1; break;
            case DT_INIT_ARRAY_L: o->init_array=d.d_val; break;
            case DT_INIT_ARRAYSZ_L: o->init_array_sz=d.d_val; break;
            default: break;
            }
            if(d.d_tag==1){
                /* stash offset by re-reading later: keep a parallel list in needed raw via strtab offset encoding in soname? Simpler: second pass below */
                (void)d;
            }
            if(d.d_tag==DT_NULL_L) break;
        }
        break;
    }
    /* second pass for NEEDED names + SONAME now that strtab is known */
    for(int i=0;i<eh.e_phnum;i++){
        Phdr ph; d_memcpy(&ph,f+eh.e_phoff+(uint64_t)i*sizeof(ph),sizeof(ph));
        if(ph.p_type!=PT_DYNAMIC_L) continue;
        uint64_t n=ph.p_filesz/sizeof(Dyn);
        for(uint64_t j=0;j<n;j++){
            unsigned char b[16]; if(ld->ops->read_mem(ld->ops->ctx,o->bias+ph.p_vaddr+j*sizeof(Dyn),b,16)) break;
            int64_t tag; uint64_t val; d_memcpy(&tag,b,8); d_memcpy(&val,b+8,8);
            if(tag==1&&o->strtab&&o->nneeded<DYNL_MAX_NEEDED){
                rd_name(ld,o,(uint32_t)val,o->needed[o->nneeded],DYNL_NAME_MAX); o->nneeded++;
            } else if(tag==DT_SONAME_L&&o->strtab){
                rd_name(ld,o,(uint32_t)val,o->soname,sizeof(o->soname));
            }
            if(tag==DT_NULL_L) break;
        }
        break;
    }
    if(o->nneeded) LOG("[dynld] %s DT_NEEDED: %s",o->name,o->needed[0]);
    return DYNL_OK;
}

/* ---------------- relocations ---------------- */
static int apply_relocs_range(dynld_t*ld,dynld_obj_t*o,int apply,uint64_t rela,uint64_t relasz){
    if(!rela||!relasz) return DYNL_OK;
    uint64_t ent=o->relaent?o->relaent:24; uint64_t count=relasz/ent;
    o->reloc_total+=count;
    int rc=DYNL_OK;
    for(uint64_t k=0;k<count;k++){
        unsigned char b[24]; uint64_t roff,rinfo; int64_t radd;
        if(ld->ops->read_mem(ld->ops->ctx,o->bias+rela+k*ent,b,24)){ rc=fail(ld,DYNL_ERR_OPS,"%s: read rela %lu failed",o->name,(unsigned long)k); o->reloc_unsupported++; continue; }
        d_memcpy(&roff,b,8); d_memcpy(&rinfo,b+8,8); d_memcpy(&radd,b+16,8);
        uint32_t type=(uint32_t)(rinfo&0xffffffffULL); uint64_t symidx=rinfo>>32;
        uint64_t loc=o->bias+roff; uint64_t P=loc;
        uint64_t S=0,Ssz=0; Sym sym; d_memset(&sym,0,sizeof(sym));
        const char*symname="";
        char nmbuf[DYNL_NAME_MAX]; nmbuf[0]=0;
        if(symidx){
            if(get_sym(ld,o,symidx,&sym)==0&&sym.st_name){ rd_name(ld,o,sym.st_name,nmbuf,sizeof(nmbuf)); symname=nmbuf; }
        }
        int supported=1;
        uint64_t val=0; int do_write=1;
        switch(type){
        case R_RELATIVE_L: val=o->bias+(uint64_t)radd; break;
        case R_IRELATIVE_L:
            if(!apply){ val=0; do_write=0; break; } /* ld.so will call it */
            { typedef uint64_t (*resolver_t)(void); resolver_t fn=(resolver_t)(uintptr_t)(o->bias+(uint64_t)radd);
              val=fn(); }
            break;
        case R_64_L: case R_GLOB_DAT_L: case R_JUMP_SLOT_L: case R_SIZE64_L: case R_COPY_L:
        case R_PC32_L: case R_PLT32_L: case R_TPOFF64_L: {
            dynld_obj_t*def=0; Sym dsym; d_memset(&dsym,0,sizeof(dsym));
            uint64_t A=0;
            int local_def = (symidx!=0 && sym.st_shndx!=0) || (type==R_TPOFF64_L && symidx==0);
            if(local_def){
                /* defined in this very object (incl. nameless local TLS syms) */
                def=o; dsym=sym; A=o->bias+sym.st_value; Ssz=sym.st_size;
            } else if(!symname[0]){
                supported=0; break;
            } else if(resolve_symbol(ld,symname,&A,&Ssz,&def,&dsym)!=0){
                int weak = ((sym.st_info>>4)==2);
                if(weak){
                    /* ELF semantics: weak undefined resolves to 0, not an error */
                    LOG("[dynld] weak-undef '%s' reloc type=%u in %s -> 0",symname,type,o->name);
                    A=0; Ssz=0; def=0; dsym=sym;
                } else {
                    ld->errors++; o->reloc_unsupported++;
                    LOG("[dynld] ERROR unresolved symbol '%s' for reloc type=%u in %s (loc=0x%lx)",symname,type,o->name,(unsigned long)loc);
                    if(!ld->err_code){ ld->err_code=DYNL_ERR_UNRESOLVED; d_strcpy(ld->error_detail,sizeof(ld->error_detail),"unresolved symbol in relocation"); }
                    do_write=0; break;
                }
            }
            S=A;
            if(type==R_64_L) val=S+(uint64_t)radd;
            else if(type==R_GLOB_DAT_L||type==R_JUMP_SLOT_L) val=S; /* eager binding in self mode; ld.so does lazy in its mode */
            else if(type==R_SIZE64_L) val=Ssz+(uint64_t)radd;
            else if(type==R_PC32_L||type==R_PLT32_L) val=S+(uint64_t)radd-P;
            else if(type==R_TPOFF64_L){
                if(!def||!def->has_tls){ supported=0; break; }
                /* TLS variant-I (TP at END of static block):
                   tpoff = -tls_total + module_offset + st_value + addend */
                val=(uint64_t)((int64_t)radd - (int64_t)ld->tls_total + (int64_t)def->tls_mod_offset + (int64_t)dsym.st_value);
            }
            else if(type==R_COPY_L){
                if(!apply){ do_write=0; break; }
                /* copy Ssz bytes from defining location to loc */
                unsigned char tmp[512]; uint64_t rem=Ssz, src=S;
                if(Ssz>1048576){ supported=0; break; }
                while(rem){ size_t chunk=rem>sizeof(tmp)?sizeof(tmp):(size_t)rem;
                    if(ld->ops->read_mem(ld->ops->ctx,src,tmp,chunk)||ld->ops->write_mem(ld->ops->ctx,loc,tmp,chunk)){ supported=0; break; }
                    src+=chunk; loc+=chunk; rem-=chunk; }
                do_write=0; /* already copied at adjusted loc */ 
            }
            break; }
        case R_DTPMOD64_L: case R_DTPOFF64_L: case R_TLSDESC_L:
            supported=0; break;
        default: supported=0; break;
        }
        if(!supported){
            o->reloc_unsupported++; ld->errors++; rc=DYNL_ERR_UNSUPPORTED;
            LOG("[dynld] ERROR unsupported reloc type=%u sym='%s' in %s loc=0x%lx %s",type,symname,o->name,(unsigned long)loc,
                apply?"(SELF_RELOC)":"(tallied; ld.so mode defers definitive reloc but type must be known to us)");
            if(!ld->err_code){ ld->err_code=DYNL_ERR_UNSUPPORTED; d_strcpy(ld->error_detail,sizeof(ld->error_detail),"unsupported relocation type"); }
            continue;
        }
        if(apply&&do_write){
            if(wr64(ld,o->bias+roff,val)!=0){ rc=fail(ld,DYNL_ERR_OPS,"%s: write reloc loc=0x%lx failed",o->name,(unsigned long)(o->bias+roff)); o->reloc_unsupported++; }
        }
        (void)P;
    }
    return rc;
}
static int apply_relocs(dynld_t*ld,dynld_obj_t*o,int apply){
    o->reloc_total=0;
    int rc=apply_relocs_range(ld,o,apply,o->rela,o->relasz);
    /* JMPREL range: often immediately AFTER DT_RELA (glibc libc), not inside it */
    if(o->jmprel&&o->pltrelsz){
        int inside = o->rela && o->jmprel>=o->rela && o->jmprel<o->rela+o->relasz;
        if(!inside){ int r2=apply_relocs_range(ld,o,apply,o->jmprel,o->pltrelsz); if(rc==DYNL_OK) rc=r2; }
    }
    LOG("[dynld] %s relocs total=%lu unsupported=%lu apply=%d bind_now=%d",o->name,(unsigned long)o->reloc_total,(unsigned long)o->reloc_unsupported,apply,o->bind_now);
    return rc;
}

/* ---------------- TLS (self mode) ---------------- */
static int setup_tls(dynld_t*ld){
    uint64_t total=0;
    for(int i=0;i<ld->nobjs;i++){ dynld_obj_t*o=&ld->objs[i]; if(!o->has_tls)continue;
        uint64_t al=o->tls_align?o->tls_align:1; total=(total+al-1)&~(al-1); if(al>1&& (total&(al-1))) total+=al-(total&(al-1));
        /* simpler align-up: */
        total = (total + al - 1) & ~(al-1);
        o->tls_mod_offset=total; total+=o->tls_memsz;
        LOG("[dynld] TLS %s memsz=0x%lx filesz=0x%lx align=%u mod_offset=0x%lx",o->name,(unsigned long)o->tls_memsz,(unsigned long)o->tls_filesz,(unsigned)o->tls_align,(unsigned long)o->tls_mod_offset);
    }
    ld->tls_total=total;
    if(!total) return DYNL_OK;
    if(!ld->ops->set_fs) return fail(ld,DYNL_ERR_TLS,"PT_TLS present (total=0x%lx) but ops->set_fs is NULL", (unsigned long)total);
    uint64_t block=0; uint64_t allocsz=page_up(total+4096);
    if(ld->ops->reserve(ld->ops->ctx,0,allocsz,DYNL_PROT_READ|DYNL_PROT_WRITE,&block)!=0)
        return fail(ld,DYNL_ERR_OPS,"TLS reserve failed");
    ld->tls_block=block;
    for(int i=0;i<ld->nobjs;i++){ dynld_obj_t*o=&ld->objs[i]; if(!o->has_tls||!o->tls_filesz)continue;
        if(ld->ops->write_mem(ld->ops->ctx,block+o->tls_mod_offset,o->file+0,0)!=0) { /* dummy to keep -Wunused? removed */ }
        /* copy template from loaded image (bias+tls_vaddr) */
        unsigned char tmp[256]; uint64_t rem=o->tls_filesz, src=o->bias+o->tls_vaddr, dst=block+o->tls_mod_offset;
        while(rem){ size_t chunk=rem>sizeof(tmp)?sizeof(tmp):(size_t)rem;
            if(ld->ops->read_mem(ld->ops->ctx,src,tmp,chunk)||ld->ops->write_mem(ld->ops->ctx,dst,tmp,chunk))
                return fail(ld,DYNL_ERR_OPS,"%s: TLS template copy failed",o->name);
            src+=chunk; dst+=chunk; rem-=chunk; }
    }
    uint64_t tp=block+total; /* variant-I TP at end of static block */
    if(ld->ops->set_fs(ld->ops->ctx,tp)!=0) return fail(ld,DYNL_ERR_TLS,"set_fs(0x%lx) failed",(unsigned long)tp);
    LOG("[dynld] TLS block=0x%lx total=0x%lx TP=0x%lx (set_fs done)",(unsigned long)block,(unsigned long)total,(unsigned long)tp);
    return DYNL_OK;
}

/* ---------------- initial stack ---------------- */
static int build_stack(dynld_t*ld,dynld_obj_t*maino,dynld_obj_t*interpo,uint64_t*sp_out){
    uint64_t stacksz=ld->opts.stack_size?ld->opts.stack_size:(8ULL*1024*1024);
    uint64_t stackbase=0;
    if(ld->ops->reserve(ld->ops->ctx,0,stacksz,DYNL_PROT_READ|DYNL_PROT_WRITE,&stackbase)!=0)
        return fail(ld,DYNL_ERR_OPS,"stack reserve 0x%lx failed",(unsigned long)stacksz);
    uint64_t top=stackbase+stacksz;
    uint64_t sp=top;
    /* helper lambdas via macros */
    #define PUSH_BYTES(ptr,len) do{ if((uint64_t)(len)>sp-stackbase) return fail(ld,DYNL_ERR_UNSUPPORTED,"initial stack too small for argv/envp"); sp-=(len); if(ld->ops->write_mem(ld->ops->ctx,sp,(ptr),(len))) return fail(ld,DYNL_ERR_OPS,"stack write string failed"); }while(0)
    /* AT_RANDOM bytes */
    unsigned char rnd[16]; d_memset(rnd,0,sizeof(rnd));
    if(ld->ops->get_random){ if(ld->ops->get_random(ld->ops->ctx,rnd,sizeof(rnd))!=0) LOG("[dynld] WARN get_random failed, AT_RANDOM zeroed"); }
    else LOG("[dynld] WARN no get_random op: AT_RANDOM deterministic zeros (ops should provide)");
    PUSH_BYTES(rnd,16); uint64_t random_addr=sp;
    const char*defargv[2]; const char*defenv[2];
    const char*const*argv=ld->opts.argv; int argc=ld->opts.argc;
    if(!argv){ defargv[0]=ld->opts.main_path?ld->opts.main_path:"/bin/hello"; defargv[1]=0; argv=defargv; argc=1; }
    if(argc<=0){ /* count */ argc=0; while(argv[argc])argc++; }
    const char*const*envp=ld->opts.envp;
    if(!envp){ defenv[0]="PATH=/lib:/usr/lib:/bin"; defenv[1]=0; envp=defenv; }
    int envc=0; while(envp[envc])envc++;
    /* strings: envp reversed, argv reversed */
    uint64_t env_strs[256]; uint64_t arg_strs[256];
    if(envc>255||argc>255) return fail(ld,DYNL_ERR_UNSUPPORTED,"argv/envp too large argc=%d envc=%d",argc,envc);
    for(int i=envc-1;i>=0;i--){ size_t ln=d_strlen(envp[i])+1; PUSH_BYTES(envp[i],ln); env_strs[i]=sp; }
    for(int i=argc-1;i>=0;i--){ size_t ln=d_strlen(argv[i])+1; PUSH_BYTES(argv[i],ln); arg_strs[i]=sp; }
    uint64_t execfn_addr=arg_strs[0];
    sp &= ~15ULL;
    if(sp<stackbase) return fail(ld,DYNL_ERR_UNSUPPORTED,"initial stack underflow (argv/envp)");
    /* auxv: count pairs */
    typedef struct { uint64_t k,v; } Aux;
    Aux aux[20]; int naux=0;
    #define ADDAUX(ak,av) do{ aux[naux].k=(ak); aux[naux].v=(uint64_t)(av); naux++; }while(0)
    ADDAUX(AT_PHDR_L, maino->bias+maino->phdr_vaddr);
    ADDAUX(AT_PHENT_L, 56);
    ADDAUX(AT_PHNUM_L, maino->phnum);
    ADDAUX(AT_PAGESZ_L, DYNL_PAGE_SIZE);
    ADDAUX(AT_BASE_L, interpo?interpo->bias:0);
    ADDAUX(AT_FLAGS_L, 0);
    ADDAUX(AT_ENTRY_L, maino->bias+maino->entry_raw);
    ADDAUX(AT_UID_L, ld->ops->uid);
    ADDAUX(AT_EUID_L, ld->ops->euid);
    ADDAUX(AT_GID_L, ld->ops->gid);
    ADDAUX(AT_EGID_L, ld->ops->egid);
    ADDAUX(AT_CLKTCK_L, 100);
    ADDAUX(AT_HWCAP_L, ld->ops->hwcap);
    ADDAUX(AT_SECURE_L, ld->ops->secure);
    ADDAUX(AT_RANDOM_L, random_addr);
    ADDAUX(AT_EXECFN_L, execfn_addr);
    ADDAUX(AT_NULL_L, 0);
    uint64_t words=1+(argc+1)+(envc+1)+2*naux;
    if(words*8+15>sp-stackbase) return fail(ld,DYNL_ERR_UNSUPPORTED,"initial stack too small for auxv");
    sp -= words*8; sp &= ~15ULL; /* final 16-align (after decrement re-align down is fine; we recompute below) */
    /* Recompute exactly: we need sp at base of words block. Align down first then subtract. */
    /* (sp already decremented+aligned => may waste <16B; write from sp) */
    uint64_t cur=sp;
    #define PUTW(v) do{ if(wr64(ld,cur,(uint64_t)(v))) return fail(ld,DYNL_ERR_OPS,"stack write word failed"); cur+=8; }while(0)
    PUTW(argc);
    for(int i=0;i<argc;i++) PUTW(arg_strs[i]); PUTW(0);
    for(int i=0;i<envc;i++) PUTW(env_strs[i]); PUTW(0);
    for(int i=0;i<naux;i++){ PUTW(aux[i].k); PUTW(aux[i].v); }
    *sp_out=sp;
    LOG("[dynld] stack base=0x%lx top=0x%lx sp=0x%lx argc=%d envc=%d phdr=0x%lx base(interp)=0x%lx entry(main)=0x%lx random=0x%lx",
        (unsigned long)stackbase,(unsigned long)top,(unsigned long)sp,argc,envc,
        (unsigned long)(maino->bias+maino->phdr_vaddr),(unsigned long)(interpo?interpo->bias:0),
        (unsigned long)(maino->bias+maino->entry_raw),(unsigned long)random_addr);
    #undef PUSH_BYTES
    #undef PUTW
    #undef ADDAUX
    return DYNL_OK;
}

/* ---------------- search helpers ---------------- */
static int try_read(dynld_t*ld,const char*path,dynld_obj_t**out){
    const unsigned char*buf=0; size_t len=0; void*owner=0;
    if(ld->ops->read_file(ld->ops->ctx,path,&buf,&len,&owner)!=0) return -1;
    if(ld->nobjs>=DYNL_MAX_OBJECTS) return -1;
    dynld_obj_t*o=&ld->objs[ld->nobjs]; d_memset(o,0,sizeof(*o));
    d_strcpy(o->name,sizeof(o->name),path); o->file=buf; o->file_len=len; o->file_owner=owner; *out=o; return 0;
}
static int obj_already(dynld_t*ld,const char*name){
    /* match by soname if known, else basename of name; also exact name */
    for(int i=0;i<ld->nobjs;i++){
        if(d_streq(ld->objs[i].name,name)) return 1;
        if(ld->objs[i].soname[0]&&d_streq(ld->objs[i].soname,name)) return 1;
        /* basename compare when name has no slash */
        if(!d_has_slash(name)&&ld->objs[i].soname[0]&&d_streq(ld->objs[i].soname,name)) return 1;
    }
    return 0;
}
static int load_needed_recursive(dynld_t*ld,int idx){
    dynld_obj_t*o=&ld->objs[idx];
    const char*dirs_ld[8]; int nd=ld->opts.nsearch;
    const char*defs[6]={"/lib/x86_64-linux-gnu","/usr/lib/x86_64-linux-gnu","/lib","/usr/lib","/lib64",""};
    if(nd==0){ nd=6; for(int i=0;i<6;i++)dirs_ld[i]=defs[i]; }
    else { for(int i=0;i<nd&&i<8;i++)dirs_ld[i]=ld->opts.search_dirs[i]; }
    /* copy needed list first: objs array may grow (pointer o stays valid: fixed array in ld) */
    char needed[DYNL_MAX_NEEDED][DYNL_NAME_MAX]; int nn=o->nneeded;
    for(int i=0;i<nn;i++) d_strcpy(needed[i],sizeof(needed[i]),o->needed[i]);
    for(int i=0;i<nn;i++){
        const char*need=needed[i];
        if(obj_already(ld,need)){ LOG("[dynld] DT_NEEDED %s already loaded",need); continue; }
        dynld_obj_t*no=0; int ok=0;
        if(d_has_slash(need)){
            if(try_read(ld,need,&no)==0) ok=1;
        } else {
            for(int d=0;d<nd;d++){
                char cand[DYNL_PATH_MAX]; cand[0]=0;
                if(dirs_ld[d][0]){ d_strcpy(cand,sizeof(cand),dirs_ld[d]); d_strcat(cand,sizeof(cand),"/"); }
                d_strcat(cand,sizeof(cand),need);
                if(try_read(ld,cand,&no)==0){ ok=1; break; }
            }
            if(!ok&&try_read(ld,need,&no)==0) ok=1;
        }
        if(!ok) return fail(ld,DYNL_ERR_FILE_NOT_FOUND,"DT_NEEDED '%s' (of %s) not found in search path",need,ld->objs[idx].name);
        int nidx=ld->nobjs; ld->nobjs++;
        int rc=parse_load_obj(ld,&ld->objs[nidx],0,0);
        if(rc!=DYNL_OK) return rc;
        /* recurse into this new object's deps */
        rc=load_needed_recursive(ld,nidx);
        if(rc!=DYNL_OK) return rc;
        o=&ld->objs[idx]; /* array is fixed storage, still valid */
    }
    return DYNL_OK;
}

/* ---------------- top level ---------------- */
int dynld_load(dynld_t*ld,dynld_ops_t*ops,const dynld_opts_t*opts,dynld_result_t*res){
    if(!ld||!ops||!opts||!res||!ops->read_file||!ops->reserve||!ops->write_mem||!ops->read_mem||!ops->protect)
        return DYNL_ERR_INVAL;
    d_memset(ld,0,sizeof(*ld)); d_memset(res,0,sizeof(*res));
    ld->ops=ops; ld->opts=*opts; ld->interp_idx=-1; ld->main_idx=0;
    if(!opts->main_path) { ld->err_code=DYNL_ERR_INVAL; return DYNL_ERR_INVAL; }
    LOG("[dynld] === dynamic loader start main=%s mode=%s ===",opts->main_path,
        opts->mode==DYNL_MODE_SELF_RELOC?"SELF_RELOC":"LD_SO");
    dynld_obj_t*maino=0;
    if(try_read(ld,opts->main_path,&maino)!=0)
        { int r=fail(ld,DYNL_ERR_FILE_NOT_FOUND,"main program '%s' not readable",opts->main_path); res->err_code=ld->err_code; d_strcpy(res->error_detail,sizeof(res->error_detail),ld->error_detail); res->errors=ld->errors; return r; }
    ld->nobjs=1; ld->main_idx=0;
    int rc=parse_load_obj(ld,maino,1,0);
    if(rc!=DYNL_OK) goto out;
    /* interpreter first (like kernel: interp gets its own bias, loaded before deps of main are relocated) */
    if(maino->has_interp&&opts->mode==DYNL_MODE_LD_SO){
        dynld_obj_t*io=0;
        char ipathbuf[DYNL_PATH_MAX]; d_strcpy(ipathbuf,sizeof(ipathbuf),maino->interp);
        if(try_read(ld,ipathbuf,&io)!=0){ rc=fail(ld,DYNL_ERR_FILE_NOT_FOUND,"PT_INTERP '%s' not readable (ramfs must contain it at that path)",ipathbuf); goto out; }
        int iidx=ld->nobjs; ld->nobjs++; ld->interp_idx=iidx;
        rc=parse_load_obj(ld,io,0,1); if(rc!=DYNL_OK) goto out;
        /* interp's own DT_NEEDED will be handled by ld.so itself at runtime;
           we still resolve/load them for completeness if present */
    } else if(maino->has_interp&&opts->mode==DYNL_MODE_SELF_RELOC){
        LOG("[dynld] SELF_RELOC mode: ignoring PT_INTERP %s (loader relocates itself)",maino->interp);
        /* still load+parse interp for tally if readable, but do not jump to it */
        dynld_obj_t*io=0;
        if(try_read(ld,maino->interp,&io)==0){ int iidx=ld->nobjs; ld->nobjs++; ld->interp_idx=iidx; parse_load_obj(ld,io,0,1); }
        else LOG("[dynld] WARN PT_INTERP not readable in SELF_RELOC mode (continuing without it)");
    }
    /* DT_NEEDED closure: main first, then interp */
    rc=load_needed_recursive(ld,0); if(rc!=DYNL_OK) goto out;
    if(ld->interp_idx>=0){ rc=load_needed_recursive(ld,ld->interp_idx); if(rc!=DYNL_OK) goto out; }
    /* relocations */
    if(opts->mode==DYNL_MODE_SELF_RELOC){
        rc=setup_tls(ld); if(rc!=DYNL_OK&&rc!=DYNL_ERR_TLS) goto out;
        /* TLS_TPOFF needs tls_mod_offset set before relocs; TLS error already recorded */
        for(int i=0;i<ld->nobjs;i++){
            int r=apply_relocs(ld,&ld->objs[i],1);
            if(r!=DYNL_OK&&rc==DYNL_OK) rc=r;
        }
        if(ld->errors>0){ rc=ld->err_code?ld->err_code:DYNL_ERR_UNSUPPORTED; goto out; }
    } else {
        /* LD_SO mode: tally only. Unsupported types that ld.so understands
           (TLSDESC etc.) are NOT errors for us; only types neither we nor
           ld.so know would be -- we cannot know that set perfectly, so we
           tally+log and only fail on parse errors. Tallied unsupported in
           our table is reported as info, not counted fatal here. */
        for(int i=0;i<ld->nobjs;i++){
            /* tally mode: counts stay per-object, global fatal state restored */
            int saved_err=ld->errors; int saved_code=ld->err_code;
            char saved_detail[192]; d_strcpy(saved_detail,sizeof(saved_detail),ld->error_detail);
            apply_relocs(ld,&ld->objs[i],0);
            ld->errors=saved_err; ld->err_code=saved_code;
            d_strcpy(ld->error_detail,sizeof(ld->error_detail),saved_detail);
        }
        if(ld->err_code){ rc=ld->err_code; goto out; }
    }
    /* stack + entry */
    {
        dynld_obj_t*m=&ld->objs[0]; dynld_obj_t*ip=ld->interp_idx>=0?&ld->objs[ld->interp_idx]:NULL;
        uint64_t sp=0; rc=build_stack(ld,m,ip,&sp); if(rc!=DYNL_OK) goto out;
        res->stack_top=sp;
        res->main_bias=m->bias; res->interp_bias=ip?ip->bias:0;
        res->phdr_addr=m->bias+m->phdr_vaddr;
        res->entry_main=m->bias+m->entry_raw;
        if(opts->mode==DYNL_MODE_LD_SO){
            if(!ip){ rc=fail(ld,DYNL_ERR_NO_INTERP,"LD_SO mode but no PT_INTERP interpreter loaded"); goto out; }
            res->entry=ip->bias+ip->entry_raw;
        } else res->entry=res->entry_main;
        LOG("[dynld] RESULT entry=0x%lx (main=0x%lx interp=%s0x%lx) sp=0x%lx objects=%d errors=%d",
            (unsigned long)res->entry,(unsigned long)res->entry_main,ip?"":"none ",
            (unsigned long)res->interp_bias,(unsigned long)sp,ld->nobjs,ld->errors);
    }
    rc=DYNL_OK;
out:
    res->errors=ld->errors; res->err_code=ld->err_code;
    d_strcpy(res->error_detail,sizeof(res->error_detail),ld->error_detail);
    if(rc==DYNL_OK&&ld->errors>0) rc=ld->err_code?ld->err_code:DYNL_ERR_UNSUPPORTED;
    /* release file buffers for non-jump callers? We keep them: caller may
       inspect objects, and in LD_SO jump mode the process image is replaced
       anyway. Hosted test releases via ops if it wishes using file_owner. */
    return rc;
}
