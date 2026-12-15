/*
 * minilibc.c - tiny freestanding libc subset for the Microkit PD build.
 * libmicrokit.a provides no memcpy/snprintf/atoi/sscanf, which tcpip_min /
 * dns_min / http_get / net_api need. Compiled with -fno-builtin so these
 * definitions cannot recurse into compiler-generated calls.
 * Host builds do NOT link this file (they use glibc).
 * SPDX-License-Identifier: MIT
 */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

/* ---- string/memory ---- */
void *memcpy(void *d, const void *s, size_t n){ uint8_t *dd=d; const uint8_t *ss=s; for(size_t i=0;i<n;i++) dd[i]=ss[i]; return d; }
void *memmove(void *d, const void *s, size_t n){ uint8_t *dd=d; const uint8_t *ss=s; if(dd>ss){ for(size_t i=n;i>0;i--) dd[i-1]=ss[i-1]; } else { for(size_t i=0;i<n;i++) dd[i]=ss[i]; } return d; }
void *memset(void *d, int v, size_t n){ uint8_t *dd=d; for(size_t i=0;i<n;i++) dd[i]=(uint8_t)v; return d; }
int memcmp(const void *a, const void *b, size_t n){ const uint8_t *x=a,*y=b; for(size_t i=0;i<n;i++){ if(x[i]!=y[i]) return (int)x[i]-(int)y[i]; } return 0; }
size_t strlen(const char *s){ size_t n=0; while(s[n]) n++; return n; }
char *strcpy(char *d, const char *s){ size_t i=0; while((d[i]=s[i])!=0) i++; return d; }
char *strncpy(char *d, const char *s, size_t n){ size_t i=0; for(;i<n&&s[i];i++) d[i]=s[i]; for(;i<n;i++) d[i]=0; return d; }
char *strcat(char *d, const char *s){ char *p=d+strlen(d); strcpy(p,s); return d; }
int strcmp(const char *a, const char *b){ while(*a&&*a==*b){a++;b++;} return (int)(unsigned char)*a-(int)(unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n){ for(size_t i=0;i<n;i++){ if(a[i]!=b[i]) return (int)(unsigned char)a[i]-(int)(unsigned char)b[i]; if(!a[i]) return 0; } return 0; }
char *strchr(const char *s, int c){ while(*s){ if(*s==(char)c) return (char*)s; s++; } return c==0?(char*)s:NULL; }
char *strstr(const char *hay, const char *needle){
    if(!*needle) return (char*)hay;
    for(size_t i=0; hay[i]; i++){ size_t j=0; while(needle[j]&&hay[i+j]==needle[j]) j++; if(!needle[j]) return (char*)(hay+i); }
    return NULL;
}

/* ---- ctype-ish ---- */
int tolower(int c){ return (c>='A'&&c<='Z')?c+32:c; }
int toupper(int c){ return (c>='a'&&c<='z')?c-32:c; }
int isdigit(int c){ return c>='0'&&c<='9'; }
int isspace(int c){ return c==' '||c=='\t'||c=='\n'||c=='\r'; }

/* ---- numeric parse ---- */
int atoi(const char *s){
    int sign=1; long v=0;
    while(isspace((unsigned char)*s)) s++;
    if(*s=='-'){sign=-1;s++;} else if(*s=='+') s++;
    while(isdigit((unsigned char)*s)){ v=v*10+(*s-'0'); s++; }
    return (int)(sign*v);
}
long strtol(const char *s, char **end, int base){
    (void)base; int sign=1; long v=0;
    while(isspace((unsigned char)*s)) s++;
    if(*s=='-'){sign=-1;s++;} else if(*s=='+') s++;
    while(isdigit((unsigned char)*s)){ v=v*10+(*s-'0'); s++; }
    if(end) *end=(char*)s;
    return sign*v;
}
unsigned long strtoul(const char *s, char **end, int base){ return (unsigned long)strtol(s,end,base); }

/* Minimal sscanf: supports %u %d %c %s and literal chars (incl. '.'),
 * which covers tcpip_parse_ipv4's "%u.%u.%u.%u%c". Returns assignments. */
static int f5_vsscanf(const char *str, const char *fmt, va_list ap)
{
    int assigned = 0;
    const char *p = str;
    for (const char *f = fmt; *f; f++) {
        if (*f != '%') {
            if (*f == ' '){ while(isspace((unsigned char)*p)) p++; continue; }
            if (*p != *f) break;
            p++; continue;
        }
        f++;
        if (*f == 'c') {
            char *out = va_arg(ap, char*);
            if (!*p) break;
            *out = *p++; assigned++;
        } else if (*f == 's') {
            char *out = va_arg(ap, char*);
            if (!*p) break;
            while (*p && !isspace((unsigned char)*p)) *out++ = *p++;
            *out = 0; assigned++;
        } else if (*f == 'u' || *f == 'd') {
            int neg = 0; unsigned v = 0; int any = 0;
            while(isspace((unsigned char)*p)) p++;
            if (*f=='d' && *p=='-'){neg=1;p++;}
            while (isdigit((unsigned char)*p)){ v=v*10+(*p-'0'); p++; any=1; }
            if (!any) break;
            if (*f=='d'){ int *out=va_arg(ap,int*); *out=neg?-(int)v:(int)v; }
            else { unsigned *out=va_arg(ap,unsigned*); *out=v; }
            assigned++;
        } else break;
    }
    return assigned;
}
/* glibc redirects sscanf to __isoc99_sscanf in default mode; alias it. */
int sscanf(const char *str, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int r = f5_vsscanf(str, fmt, ap);
    va_end(ap);
    return r;
}
int __isoc99_sscanf(const char *str, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int r = f5_vsscanf(str, fmt, ap);
    va_end(ap);
    return r;
}

/* ---- snprintf ---- */
typedef struct { char *buf; size_t cap; size_t len; } out_t;
static void outc(out_t *o, char c){
    if (o->len + 1 < o->cap) o->buf[o->len] = c;
    o->len++;
}
static void outs(out_t *o, const char *s){ while(*s) outc(o,*s++); }
static void outu(out_t *o, unsigned long long v, int base, int width, int zero, int neg)
{
    char tmp[24]; int t=0;
    if (v==0) tmp[t++]='0';
    while(v){ unsigned d = (unsigned)(v%(unsigned)base); tmp[t++]=(char)(d<10?'0'+d:'a'+d-10); v/= (unsigned)base; }
    if (neg) outc(o,'-');
    int len = t + (neg?1:0);
    while (len < width){ outc(o, zero?'0':' '); len++; }
    for(int i=t-1;i>=0;i--) outc(o,tmp[i]);
}
int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap)
{
    out_t o = { buf, cap, 0 };
    for (const char *f=fmt; *f; f++) {
        if (*f != '%'){ outc(&o,*f); continue; }
        f++;
        int zero=0, width=0;
        if (*f=='0'){zero=1;f++;}
        while (isdigit((unsigned char)*f)){ width=width*10+(*f-'0'); f++; }
        if (*f=='l'||*f=='z') f++; /* ignore length on x86_64 for our uses */
        if (*f=='s') {
            const char *s = va_arg(ap, const char*);
            if(!s) s="(null)";
            outs(&o,s);
        } else if (*f=='c') {
            outc(&o,(char)va_arg(ap,int));
        } else if (*f=='u') {
            outu(&o, (unsigned long long)va_arg(ap, unsigned int), 10, width, zero, 0);
        } else if (*f=='d'||*f=='i') {
            int v=va_arg(ap,int);
            outu(&o,(unsigned long long)(v<0?(unsigned)(-(long)v):(unsigned)v),10,width,zero,v<0);
        } else if (*f=='x'||*f=='X') {
            outu(&o,(unsigned long long)va_arg(ap, unsigned int),16,width,zero,0);
        } else if (*f=='p') {
            outc(&o,'0'); outc(&o,'x');
            outu(&o,(unsigned long long)va_arg(ap,void*),16,0,0,0);
        } else if (*f=='%') {
            outc(&o,'%');
        } else if (*f!='\0') {
            outc(&o,*f);
        }
    }
    if (cap) buf[o.len < cap ? o.len : cap-1] = '\0';
    return (int)o.len;
}
int snprintf(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int r = vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return r;
}
int sprintf(char *buf, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    int r = vsnprintf(buf, (size_t)-1, fmt, ap);
    va_end(ap);
    return r;
}
