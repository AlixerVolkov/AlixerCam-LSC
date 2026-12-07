/* Signed differential OTA, APP only. Native read-only rehearsal and file simulation. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <mtd/mtd-user.h>
#include <errno.h>
#include <sys/file.h>
#include <sys/vfs.h>
#include <sys/mount.h>
#include "mbedtls/sha256.h"
#include "mbedtls/rsa.h"
static const unsigned char ota_modulus[256]={0x9a,0xd5,0xfd,0xa7,0xfd,0x92,0x6b,0x80,0x6a,0x77,0x0d,0x61,0xa2,0xf9,0xcc,0x7c,0xeb,0x66,0xb9,0x31,0x8e,0x37,0x0a,0x7e,0xbc,0xed,0xb0,0x7f,0xed,0xfe,0x87,0xce,0x2f,0x35,0x11,0x74,0x6d,0x22,0xee,0xb5,0x58,0x4f,0x87,0x66,0x74,0x29,0x17,0x5e,0xf3,0x76,0xfd,0x95,0x15,0xa0,0xb0,0xb8,0xec,0x9f,0x52,0x47,0xe6,0xc1,0xf3,0xb8,0x9f,0xf7,0xef,0x61,0xa7,0x75,0x1f,0xb3,0x04,0x2f,0x99,0x56,0x29,0xa6,0x81,0x97,0x2f,0xa7,0x68,0x0e,0x38,0xb4,0xe4,0x25,0x98,0x03,0xb4,0x71,0x46,0xec,0x8b,0x11,0xad,0x80,0x17,0x0f,0xf4,0x57,0x49,0x98,0x02,0x10,0x56,0x14,0x4f,0x79,0x4b,0x3c,0xfa,0xa9,0xa6,0xa1,0xfc,0xf8,0xb2,0xd3,0x3f,0x5a,0x87,0x42,0x3f,0xfe,0x16,0x8d,0x54,0xce,0x9a,0x8e,0xd7,0xd5,0x0b,0x2c,0x89,0xa8,0xd0,0xd0,0xcd,0x1b,0xa3,0xb6,0x7b,0x1c,0x42,0x6b,0xe3,0x55,0xa3,0x45,0x28,0x4e,0xd3,0x7e,0x00,0x17,0x9f,0x42,0x38,0xd7,0x2a,0x7b,0xbe,0x56,0x39,0xe9,0x5c,0x74,0xdd,0x04,0xbf,0xb6,0x7b,0xef,0x42,0xec,0x89,0x68,0xbd,0x12,0x97,0xe6,0x2c,0xa2,0xa4,0xa4,0x79,0x2e,0x22,0x8e,0xd2,0x5a,0x85,0xaa,0x20,0xcb,0x6c,0x99,0xab,0x99,0x59,0x9c,0x08,0xa0,0x96,0x36,0x5f,0x70,0xd9,0xbf,0x15,0xa7,0xf4,0x3d,0x5d,0xd3,0xa0,0x2e,0x50,0xdd,0x3f,0x72,0xb7,0x8d,0xe6,0xf3,0x5a,0xf8,0x25,0x2a,0xdd,0x57,0x55,0x0d,0xe7,0x50,0xba,0xf1,0xd2,0x14,0x63,0x34,0xdb,0x9c,0x96,0x17,0x46,0x06,0x1c,0xa6,0x39,0xb9,0xcf,0x1b};
static const unsigned char ota_exponent[]={1,0,1};
#define BLOCK 4096u
#define BLOCKS 1280u
#define APP_SIZE (BLOCK*BLOCKS)
#define HDR 136u
#define PREFIX (HDR+256u)
#define REC (BLOCK+4u)
static uint32_t le(const unsigned char *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static int rd(int fd,void *buf,size_t n,off_t pos){unsigned char *p=buf;while(n){ssize_t k=pread(fd,p,n,pos);if(k<0&&errno==EINTR)continue;if(k<=0)return -1;p+=k;n-=k;pos+=k;}return 0;}
static int wr(int fd,const void *buf,size_t n,off_t pos){const unsigned char *p=buf;while(n){ssize_t k=pwrite(fd,p,n,pos);if(k<0&&errno==EINTR)continue;if(k<=0)return -1;p+=k;n-=k;pos+=k;}return 0;}
static int hash(int fd,off_t pos,size_t n,unsigned char out[32]){unsigned char b[BLOCK];int rc;mbedtls_sha256_context c;mbedtls_sha256_init(&c);rc=mbedtls_sha256_starts(&c,0);while(!rc&&n){size_t k=n>sizeof(b)?sizeof(b):n;if(rd(fd,b,k,pos)){rc=-1;break;}rc=mbedtls_sha256_update(&c,b,k);pos+=k;n-=k;}if(!rc)rc=mbedtls_sha256_finish(&c,out);mbedtls_sha256_free(&c);return rc;}
static int tmp_ram(void){char p[]="/tmp/alixer-journal.XXXXXX";int fd=mkstemp(p);if(fd>=0&&unlink(p)){close(fd);return -1;}return fd;}
static long mem_kb(void){FILE *f=fopen("/proc/meminfo","r");char s[128];long n=-1;if(!f)return -1;while(fgets(s,sizeof(s),f))if(sscanf(s,"MemAvailable: %ld kB",&n)==1)break;fclose(f);return n;}
static int verify_header(int pkg,unsigned char h[HDR],unsigned int *count){
    unsigned char sig[256],dg[32];struct stat st;mbedtls_rsa_context pk;int rc;
    if(fstat(pkg,&st)||!S_ISREG(st.st_mode)||rd(pkg,h,HDR,0)||rd(pkg,sig,256,HDR))return -1;
    *count=le(h+28);
    if(memcmp(h,"ALXDLT1\0LSC3206233-APP\0\0\0",24)||le(h+24)!=BLOCK||!*count||*count>BLOCKS||le(h+32)<10009||le(h+36)!=APP_SIZE||st.st_size!=(off_t)(PREFIX+REC*(*count)))return -1;
    mbedtls_rsa_init(&pk);rc=mbedtls_sha256(h,HDR,dg,0);
    if(!rc)rc=mbedtls_rsa_import_raw(&pk,ota_modulus,sizeof(ota_modulus),NULL,0,NULL,0,NULL,0,ota_exponent,sizeof(ota_exponent));
    if(!rc)rc=mbedtls_rsa_complete(&pk);
    if(!rc)rc=mbedtls_rsa_check_pubkey(&pk);
    if(!rc)rc=mbedtls_rsa_pkcs1_verify(&pk,MBEDTLS_MD_SHA256,32,dg,sig);
    mbedtls_rsa_free(&pk);
    return rc||hash(pkg,PREFIX,REC*(*count),dg)||memcmp(dg,h+104,32)?-1:0;
}
static int geometry(int fd){mtd_info_t m;struct stat s;return !fstat(fd,&s)&&S_ISCHR(s.st_mode)&&!ioctl(fd,MEMGETINFO,&m)&&m.type==MTD_NORFLASH&&m.size==APP_SIZE&&m.erasesize==BLOCK&&m.writesize==256?0:-1;}
static int plan(int pkg,int original,int journal,unsigned char h[HDR],unsigned int count,int guard){
    unsigned char b[BLOCK],record[REC],digest[32],idx[4];unsigned int i,j=0,next=BLOCKS;int rc=-1;
    mbedtls_sha256_context c;mbedtls_sha256_init(&c);
    if(hash(original,0,APP_SIZE,digest)||memcmp(digest,h+40,32))goto done;
    if(rd(pkg,record,REC,PREFIX))goto done;
    next=le(record);if(next>=BLOCKS)goto done;
    if(mbedtls_sha256_starts(&c,0))goto done;
    for(i=0;i<BLOCKS;i++){
        if(rd(original,b,BLOCK,(off_t)i*BLOCK))goto done;
        if(i==next){
            if(!memcmp(b,record+4,BLOCK))goto done;
            memcpy(idx,record,4);
            if(wr(journal,idx,4,(off_t)j*REC)||wr(journal,b,BLOCK,(off_t)j*REC+4))goto done;
            if(mbedtls_sha256_update(&c,record+4,BLOCK))goto done;
            j++;next=BLOCKS;
            if(j<count){if(rd(pkg,record,REC,PREFIX+(off_t)j*REC))goto done;next=le(record);if(next<=i||next>=BLOCKS)goto done;}
            if(guard&&j%32==0&&mem_kb()<2048)goto done;
        }else if(mbedtls_sha256_update(&c,b,BLOCK))goto done;
    }
    if(j!=count||mbedtls_sha256_finish(&c,digest)||memcmp(digest,h+72,32)||fsync(journal))goto done;
    /* Check every journal record against the unchanged source before success. */
    for(j=0;j<count;j++){
        if(rd(journal,record,REC,(off_t)j*REC)||rd(pkg,idx,4,PREFIX+(off_t)j*REC)||memcmp(record,idx,4)||rd(original,b,BLOCK,(off_t)le(idx)*BLOCK)||memcmp(record+4,b,BLOCK))goto done;
    }
    rc=0;
done:mbedtls_sha256_free(&c);return rc;
}
/* Identical block transaction for simulator and NOR; simulator never opens MTD. */
static int program_block(int dst,unsigned index,const unsigned char *data,int real){
    unsigned char b[BLOCK],erased[BLOCK];off_t off=(off_t)index*BLOCK;
    if(index>=BLOCKS||rd(dst,b,BLOCK,off))return -1;
    if(!memcmp(b,data,BLOCK))return 0;
    memset(erased,255,sizeof(erased));
    if(real){erase_info_t erase;erase.start=(uint32_t)off;erase.length=BLOCK;if(ioctl(dst,MEMERASE,&erase))return -1;}
    else if(wr(dst,erased,BLOCK,off))return -1;
    if(rd(dst,b,BLOCK,off)||memcmp(b,erased,BLOCK))return -1;
    if(memcmp(data,erased,BLOCK)&&wr(dst,data,BLOCK,off))return -1;
    return rd(dst,b,BLOCK,off)||memcmp(b,data,BLOCK)?-1:0;
}
static int transact(int pkg,int dst,int journal,const unsigned char h[HDR],unsigned count,int fail,int real){
    unsigned char record[REC],dg[32];unsigned j;int failed=0;
    for(j=0;j<count;j++){
        if((int)j==fail||rd(pkg,record,REC,PREFIX+(off_t)j*REC)||program_block(dst,le(record),record+4,real)){failed=1;break;}
    }
    if(!failed&&(real||!fsync(dst))&&!hash(dst,0,APP_SIZE,dg)&&!memcmp(dg,h+72,32))return 0;
    /* Restore every saved block, even if the original error was a partial erase. */
    for(j=0;j<count;j++)if(rd(journal,record,REC,(off_t)j*REC)||program_block(dst,le(record),record+4,real))failed=2;
    return failed!=2&&(real||!fsync(dst))&&!hash(dst,0,APP_SIZE,dg)&&!memcmp(dg,h+40,32)?3:-2;
}
int delta_rehearse_fd(int pkg,const char *fixture,int fail){
    unsigned char h[HDR];unsigned count=0;int src=-1,journal=-1,rc=1;struct stat st,ps;
    if(verify_header(pkg,h,&count))return 1;
    src=open(fixture?fixture:"/dev/mtd7ro",(fixture?O_RDWR:O_RDONLY)|O_NOFOLLOW);
    if(src<0||fstat(src,&st)||fstat(pkg,&ps)||(fixture?(!S_ISREG(st.st_mode)||st.st_size!=APP_SIZE||(st.st_dev==ps.st_dev&&st.st_ino==ps.st_ino)):geometry(src)))goto done;
    if(!fixture&&mem_kb()<(long)((REC*count+1023)/1024+2048))goto done;
    journal=tmp_ram();if(journal<0||plan(pkg,src,journal,h,count,!fixture))goto done;
    rc=fixture?transact(pkg,src,journal,h,count,fail,0):0;
done:if(journal>=0)close(journal);if(src>=0)close(src);return rc;
}
/* Global, rather than private-namespace, unmount is mandatory for real writes. */
static int globally_unmounted(void){
    FILE *f=fopen("/proc/1/mountinfo","r");char b[1024];int ok=1;
    struct stat a,c;if(stat("/proc/self/ns/mnt",&a)||stat("/proc/1/ns/mnt",&c)||a.st_ino!=c.st_ino||!f)return 0;
    while(fgets(b,sizeof(b),f))if(strstr(b," 31:7 ")||strstr(b," /usr ")){ok=0;break;}
    fclose(f);return ok;
}
static int correct_partition(void){FILE *f=fopen("/proc/mtd","r");char b[256];unsigned n,s,e;char name[40];int ok=0;if(!f)return 0;while(fgets(b,sizeof(b),f))if(sscanf(b,"mtd%u: %x %x \"%39[^\"]\"",&n,&s,&e,name)==4&&n==7&&s==APP_SIZE&&e==BLOCK&&!strcmp(name,"APP"))ok=1;fclose(f);return ok;}
static int in_ram(int fd){struct statfs s;return !fstatfs(fd,&s)&&(unsigned long)s.f_type==0x01021994UL;}
/* Separate physical entry point: only an already quiesced camera may use it.
   Never exposed by the currently running HTTPS service. */
static void stage(const char *msg){fprintf(stderr,"OTA_STAGE: %s\n",msg);fflush(stderr);}
static int install(int pkg){
    unsigned char h[HDR],dg[32];unsigned count=0;int src=-1,journal=-1,dst=-1,rc=1;
    stage("install preflight");
    if(!in_ram(pkg)){stage("ERROR package not in tmpfs");goto done;}
    if(!globally_unmounted()){stage("ERROR APP still mounted or namespace mismatch");goto done;}
    if(!correct_partition()){stage("ERROR partition table mismatch");goto done;}
    if(verify_header(pkg,h,&count)){stage("ERROR signature or manifest rejected");goto done;}
    if(mem_kb()<(long)((REC*count+1023)/1024+2048)){stage("ERROR insufficient rollback RAM");goto done;}
    src=open("/dev/mtd7ro",O_RDONLY|O_NOFOLLOW);if(src<0||geometry(src)!=0){stage("ERROR read-only MTD geometry");goto done;}
    journal=tmp_ram();if(journal<0||!in_ram(journal)||plan(pkg,src,journal,h,count,1)){stage("ERROR rollback journal construction");goto done;}
    stage("rollback journal verified");
    close(src);src=-1;
    if(!globally_unmounted()||!correct_partition()||verify_header(pkg,h,&count)){stage("ERROR final preflight changed");goto done;}
    dst=open("/dev/mtd7",O_RDWR|O_NOFOLLOW);if(dst<0||geometry(dst)!=0||hash(dst,0,APP_SIZE,dg)||memcmp(dg,h+40,32)){stage("ERROR writable MTD or original digest");goto done;}
    stage("starting block transaction");
    rc=transact(pkg,dst,journal,h,count,-1,1);
    fprintf(stderr,"OTA_STAGE: block transaction result %d\n",rc);fflush(stderr);
    if(rc==-2){fprintf(stderr,"ROLLBACK FAILED: do not reboot; keep RAM journal alive\n");fflush(stderr);for(;;)sleep(60);}
    if(rc==0){
        int good=0;stage("post-write digest and filesystem verification");
        close(dst);dst=-1;
        src=open("/dev/mtd7ro",O_RDONLY|O_NOFOLLOW);
        if(src>=0&&!hash(src,0,APP_SIZE,dg)&&!memcmp(dg,h+72,32))good=1;
        if(src>=0){close(src);src=-1;}
        if(good&&mount("/dev/mtdblock7","/usr","squashfs",MS_RDONLY,NULL)==0){
            good=access("/usr/sbin/main.sh",R_OK)==0&&access("/usr/modules/sensor_sc2336.ko",R_OK)==0&&access("/usr/local/isp_sc2336_mipi_2lane_h3b.conf",R_OK)==0&&access("/usr/local/lsc/scripts/boot_after_oem.sh",X_OK)==0&&access("/usr/alixer-ota/ota-worker",X_OK)==0&&access("/usr/alixer-ota/ota-prepare.sh",X_OK)==0&&access("/usr/alixer-ota/maintenance.sh",X_OK)==0;
            if(umount("/usr")){fprintf(stderr,"APP mount cannot be released; no reboot\n");for(;;)sleep(60);}
        }else good=0;
        if(!good){
            stage("ERROR post-write mount or digest; rollback");
            unsigned j;unsigned char record[REC];int failed=0;
            dst=open("/dev/mtd7",O_RDWR|O_NOFOLLOW);
            if(dst<0||!globally_unmounted()||geometry(dst)!=0)failed=1;
            if(!failed)for(j=0;j<count;j++)if(rd(journal,record,REC,(off_t)j*REC)||program_block(dst,le(record),record+4,1))failed=1;
            if(failed||hash(dst,0,APP_SIZE,dg)||memcmp(dg,h+40,32)){fprintf(stderr,"Mount verification rollback failed; no reboot\n");for(;;)sleep(60);}
            rc=3;
        }
    }
    if(rc==0)puts("APP committed, read-back and filesystem mount verified");else if(rc==3)puts("Original APP restored and verified");
done:if(dst>=0)close(dst);if(src>=0)close(src);if(journal>=0)close(journal);return rc;
}
int main(int argc,char **argv){int fd,rc,fail=-1;
    if(argc==2&&!strcmp(argv[1],"--version")){puts("AlixerCam OTA engine 2.1; APP only; sequence >=10009");return 0;}
    if(argc==2&&!strcmp(argv[1],"--geometry-check")){fd=open("/dev/mtd7ro",O_RDONLY|O_NOFOLLOW);if(fd<0)return 1;rc=geometry(fd);close(fd);puts(rc==0?"Physical geometry accepted":"Physical geometry rejected");return rc!=0;}
if(argc<3||argc>5)return 2;
    if(!strcmp(argv[1],"--simulate")){if(argc!=4&&argc!=5)return 2;if(argc==5)fail=atoi(argv[4]);}
    else if(strcmp(argv[1],"--inspect")&&strcmp(argv[1],"--install"))return 2;
    else if(argc!=3)return 2;
    fd=open(argv[2],O_RDONLY|O_NOFOLLOW);if(fd<0||flock(fd,LOCK_SH|LOCK_NB))return 1;
    if(!strcmp(argv[1],"--install"))rc=install(fd);else rc=delta_rehearse_fd(fd,argc>=4?argv[3]:NULL,fail);
    close(fd);if(!rc)puts("Signed delta and full image verified");else if(rc==3)puts("Failure: original APP restored");else puts("Rejected or prerequisites not met");return rc<0?1:rc;
}
