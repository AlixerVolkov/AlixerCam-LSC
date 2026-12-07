#ifndef LSC_SPEAKER_VOLUME_H
#define LSC_SPEAKER_VOLUME_H
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifndef LSC_VOLUME_PATH
#define LSC_VOLUME_PATH "/etc/config/alixer-speaker-volume-db"
#endif
#define LSC_VOLUME_DEFAULT (-24)
static int lsc_volume_valid(const char *s){
 if(!strcmp(s,"0"))return 1;
 size_t n=strlen(s);
 return n>=2&&n<=3&&s[0]=='-'&&s[1]>='1'&&s[1]<='9'&&
        strspn(s+1,"0123456789")==n-1&&atoi(s)>=-40;
}
static int lsc_volume_read(void){
 char b[8];struct stat st;int fd=open(LSC_VOLUME_PATH,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
 if(fd<0)return LSC_VOLUME_DEFAULT;
 if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_uid!=0||(st.st_mode&077)||st.st_nlink!=1||
    st.st_size<2||st.st_size>4){close(fd);return LSC_VOLUME_DEFAULT;}
 ssize_t n=read(fd,b,sizeof(b)-1);close(fd);
 if(n!=st.st_size||b[n-1]!='\n'||memchr(b,0,n))return LSC_VOLUME_DEFAULT;
 b[n-1]=0;return lsc_volume_valid(b)?atoi(b):LSC_VOLUME_DEFAULT;
}
#endif
