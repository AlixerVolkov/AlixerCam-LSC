/* Shared LSC password policy; no shell expansion, no lossy INI parsing.
 * UTF-8: 6 Unicode code points minimum, 64 encoded bytes maximum.
 * Passwords can contain spaces, '#', '=', quotes and backslashes.
 * NUL, line endings and control characters are not password characters. */
#ifndef LSC_CREDENTIALS_H
#define LSC_CREDENTIALS_H
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <stdint.h>
#include <errno.h>
#define LSC_USER_MAX 32
#define LSC_PASS_MAX 64
static int lsc_user_valid(const char *s){
    size_t n=strlen(s);
    return n>=1&&n<=LSC_USER_MAX&&strspn(s,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")==n;
}
static int lsc_pass_valid(const char *s){
    size_t bytes=strlen(s),i=0,n=0;
    if(bytes<6||bytes>LSC_PASS_MAX)return 0;
    const unsigned char *p=(const unsigned char*)s;
    while(i<bytes){
        uint32_t cp=p[i++];unsigned more=0;uint32_t min=0;
        if(cp<0x80){}
        else if(cp>=0xc2&&cp<=0xdf){cp&=31;more=1;min=0x80;}
        else if(cp>=0xe0&&cp<=0xef){cp&=15;more=2;min=0x800;}
        else if(cp>=0xf0&&cp<=0xf4){cp&=7;more=3;min=0x10000;}
        else return 0;
        if(i+more>bytes)return 0;
        while(more--){unsigned b=p[i++];if((b&0xc0)!=0x80)return 0;cp=(cp<<6)|(b&63);}
        if(cp<min||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff)||cp<32||(cp>=127&&cp<=159))return 0;
        ++n;
    }
    return n>=6;
}
/* Identify exact key, not comments or substrings. Legacy "http_pass = "
 * has one formatting space after '='; canonical "http_pass=" preserves
 * every subsequent byte, including leading and trailing spaces. */
static int lsc_credential_key(const char *line,const char **value){
    const char *a=line,*eq=strchr(line,'='),*b;
    if(!eq)return 0;
    while(a<eq&&(*a==' '||*a=='\t'))a++;
    b=eq;while(b>a&&(b[-1]==' '||b[-1]=='\t'))b--;
    size_t n=(size_t)(b-a);int key=0;
    if(n==9&&!memcmp(a,"http_user",9))key=1;
    if(n==9&&!memcmp(a,"http_pass",9))key=2;
    if(key&&value){
        const char *v=eq+1;
        if(key==2&&b!=eq&&*v==' ')v++;
        *value=v;
    }
    return key;
}
static void lsc_erase(void *p,size_t n){volatile unsigned char *q=p;while(n--)*q++=0;}
/* 0: both keys absent; 1: complete valid pair; -1: invalid/unreadable.
 * Never silently fall back to unauthenticated mode on invalid input. */
static int lsc_credentials_read(const char *path,char user[33],char pass[65]){
    struct stat st;int fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    char line[512];int nu=0,np=0,rc=-1;
    user[0]=pass[0]=0;
    if(fd<0)return -1;
    if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_uid!=0||(st.st_mode&077)||st.st_size<=0||st.st_size>8192){close(fd);return -1;}
    FILE *f=fdopen(fd,"r");if(!f){close(fd);return -1;}
    /* fgetc detects embedded NUL rather than allowing a truncated password. */
    size_t n=0;int ch;
    for(;;){
        ch=fgetc(f);
        if(ch==0)goto out;
        if(ch=='\n'||ch==EOF){
            if(ch==EOF&&ferror(f))goto out;
            if(ch==EOF&&!n)break;
            if(n&&line[n-1]=='\r'&&ch=='\n')n--;
            line[n]=0;
            const char *v=NULL;int k=lsc_credential_key(line,&v);
            if(k==1){
                while(*v==' '||*v=='\t')v++;
                char *e=(char*)v+strlen(v);while(e>v&&(e[-1]==' '||e[-1]=='\t'))*--e=0;
                if(nu++||!lsc_user_valid(v))goto out;
                strcpy(user,v);
            }else if(k==2){
                if(np++||!lsc_pass_valid(v))goto out;
                strcpy(pass,v);
            }
            lsc_erase(line,sizeof(line));n=0;
            if(ch==EOF)break;
        }else{
            if(n>=sizeof(line)-1)goto out;
            line[n++]=(char)ch;
        }
    }
    rc=(!nu&&!np)?0:(nu==1&&np==1)?1:-1;
out:
    lsc_erase(line,sizeof(line));fclose(f);
    if(rc!=1){lsc_erase(user,33);lsc_erase(pass,65);}
    return rc;
}
#endif
