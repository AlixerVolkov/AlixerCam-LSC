/* Experimental HTTPS-only CGI: validate and atomically save candidate settings.
 * It never activates services. The target directory must be private and trusted.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include <sys/wait.h>
#include "mbedtls/x509_crt.h"
#define MAX_BODY 49152
#define MAX_CA 12288
static char ca_pem[MAX_CA+1];
static char body[MAX_BODY+1];
struct field { const char *name; char value[513]; int seen; };
static struct field fields[]={
 {"token","",0},{"host","",0},{"port","",0},{"user","",0},{"password","",0},
 {"client","",0},{"base","",0},{"ntp","",0},{"enabled","",0},{"discovery","",0}
};
#define COUNT (sizeof(fields)/sizeof(fields[0]))
static int respond(int code,const char *status,const char *message) {
 printf("Status: %d %s\r\nContent-Type: application/json\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n{\"message\":\"%s\"}\n",code,status,message);
 return 0;
}
static int hexval(int c) {
 if(c>='0'&&c<='9')return c-'0';
 if(c>='A'&&c<='F')return c-'A'+10;
 if(c>='a'&&c<='f')return c-'a'+10;
 return -1;
}
static int decode(const char *s,char *d,size_t cap,int pem) {
 size_t n=0; int a,b,ch;
 while(*s){
  ch=(unsigned char)*s++;
  if(ch=='%'){ if(!s[0]||!s[1]||(a=hexval(s[0]))<0||(b=hexval(s[1]))<0)return -1;ch=a*16+b;s+=2; }
  else if(ch=='+')ch=' ';
  if((ch<32 && !(pem && (ch==10 || ch==13)))||ch>126||n+1>=cap)return -1;
  d[n++]=(char)ch;
 }
 d[n]=0;return 0;
}
static int simple(const char *s,size_t max,const char *extra) {
 size_t n=strlen(s); if(!n||n>max)return 0;
 for(;*s;s++)if(!isalnum((unsigned char)*s)&&!strchr(extra,*s))return 0;
 return 1;
}
static int token_ok(const char *dir,const char *provided) {
 char p[1024],buf[66]; unsigned int diff=0; size_t n,i; FILE *f;
 if(snprintf(p,sizeof(p),"%s/lsc_web_token",dir)>=(int)sizeof(p))return 0;
 f=fopen(p,"r");if(!f)return 0;
 n=fread(buf,1,sizeof(buf),f);fclose(f);
 if(n==33&&buf[32]=='\n')n=32;
 if(n!=32||strlen(provided)!=32)return 0;
 for(i=0;i<32;i++){if(hexval(buf[i])<0)return 0;diff|=(unsigned char)buf[i]^(unsigned char)provided[i];}
 return diff==0;
}
/* Accept only a bounded sequence of PEM CERTIFICATE blocks, not private keys
 * or arbitrary text. The actual broker chain, hostname and dates are checked
 * by the TLS session after the clock is synchronized. */
static int validate_ca(const char *pem) {
 const char *p=pem,*q; unsigned count=0,parsed=0; int rc=0;
 const char begin[]="-----BEGIN CERTIFICATE-----", end[]="-----END CERTIFICATE-----";
 mbedtls_x509_crt chain,*crt;
 while(*p){
  while(*p==' '||*p=='\n'||*p=='\r')p++;
  if(!*p)break;
  if(strncmp(p,begin,sizeof(begin)-1))return 0;
  p+=sizeof(begin)-1;
  if(*p=='\r')p++;
  if(*p++!='\n')return 0;
  q=strstr(p,end);
  if(!q||q==p||q[-1]!='\n')return 0;
  for(;p<q;p++)if(!((*p>='A'&&*p<='Z')||(*p>='a'&&*p<='z')||
     (*p>='0'&&*p<='9')||*p=='+'||*p=='/'||*p=='='||*p=='\n'||*p=='\r'))return 0;
  p=q+sizeof(end)-1;
  if(*p&&*p!='\n'&&*p!='\r')return 0;
  if(++count>4)return 0;
 }
 if(!count)return 0;
 mbedtls_x509_crt_init(&chain);
 if(mbedtls_x509_crt_parse(&chain,(const unsigned char *)pem,strlen(pem)+1)!=0)goto done;
 for(crt=&chain;crt;crt=crt->next){
  if(!mbedtls_x509_crt_get_ca_istrue(crt)||
     mbedtls_x509_crt_check_key_usage(crt,MBEDTLS_X509_KU_KEY_CERT_SIGN)!=0)goto done;
  parsed++;
 }
 rc=parsed==count;
done:
 mbedtls_x509_crt_free(&chain);
 return rc;
}
int main(int argc,char **argv){
 const char *dir=argc>=2?argv[1]:"/etc/config";
 const char *apply=argc==3?argv[2]:NULL;
 const char *method=getenv("REQUEST_METHOD"),*https=getenv("HTTPS"),*ct=getenv("CONTENT_TYPE"),*cl=getenv("CONTENT_LENGTH");
 char key[64],*end,*pair,*save,*eq,tmp[1024],dest[1024]; long len; size_t i;
 int fd,ok=1,ca_seen=0; FILE *out;
 if(!https||strcmp(https,"on"))return respond(403,"Forbidden","HTTPS required");
 if(!method||strcmp(method,"POST"))return respond(405,"Method Not Allowed","POST required");
 if(!ct||strcmp(ct,"application/x-www-form-urlencoded"))return respond(415,"Unsupported Media Type","Unsupported content type");
 if(!cl||!*cl||strspn(cl,"0123456789")!=strlen(cl))return respond(400,"Bad Request","Invalid length");
 errno=0;len=strtol(cl,&end,10);if(errno||*end||len<1||len>MAX_BODY)return respond(400,"Bad Request","Invalid length");
 if(fread(body,1,(size_t)len,stdin)!=(size_t)len||memchr(body,0,(size_t)len))return respond(400,"Bad Request","Invalid body");
 body[len]=0;
 for(pair=strtok_r(body,"&",&save);pair;pair=strtok_r(NULL,"&",&save)){
  eq=strchr(pair,'=');if(!eq)return respond(400,"Bad Request","Invalid field");*eq++=0;
  if(decode(pair,key,sizeof(key),0))return respond(400,"Bad Request","Invalid field");
  if(!strcmp(key,"ca_pem")){
   if(ca_seen||decode(eq,ca_pem,sizeof(ca_pem),1))return respond(400,"Bad Request","Invalid or duplicate CA");
   ca_seen=1;continue;
  }
  for(i=0;i<COUNT;i++)if(!strcmp(key,fields[i].name))break;
  if(i==COUNT||fields[i].seen||decode(eq,fields[i].value,sizeof(fields[i].value),0))return respond(400,"Bad Request","Invalid or duplicate field");
  fields[i].seen=1;
 }
 for(i=0;i<COUNT;i++)if(!fields[i].seen)return respond(400,"Bad Request","Missing field");
 if(!token_ok(dir,fields[0].value))return respond(403,"Forbidden","Authentication failed");
 if(!simple(fields[1].value,253,".-")||fields[1].value[0]=='-'||
    strcmp(fields[2].value,"8883")||!simple(fields[3].value,128,"._@-")||
    !fields[4].value[0]||!simple(fields[5].value,23,"_-")||
    !simple(fields[6].value,128,"/_-")||fields[6].value[0]=='/'||
    fields[6].value[strlen(fields[6].value)-1]=='/'||strstr(fields[6].value,"//")||
    !simple(fields[7].value,253,".-")||fields[7].value[0]=='-'||
    (strcmp(fields[8].value,"0")&&strcmp(fields[8].value,"1"))||
    (strcmp(fields[9].value,"0")&&strcmp(fields[9].value,"1")))
   return respond(400,"Bad Request","Invalid settings; TLS port 8883 required");
 if(!ca_seen||!validate_ca(ca_pem))return respond(400,"Bad Request","A valid CA PEM certificate or chain is required");
 if(snprintf(tmp,sizeof(tmp),"%s/.lsc_tls_candidate.XXXXXX",dir)>=(int)sizeof(tmp)||
    snprintf(dest,sizeof(dest),"%s/lsc_tls_candidate.conf",dir)>=(int)sizeof(dest))
   return respond(500,"Internal Server Error","Invalid configuration directory");
 umask(077);fd=mkstemp(tmp);if(fd<0)return respond(500,"Internal Server Error","Cannot create candidate");
 out=fdopen(fd,"w");if(!out){close(fd);unlink(tmp);return respond(500,"Internal Server Error","Cannot open candidate");}
 for(i=1;i<COUNT;i++)if(fprintf(out,"%s=%s\n",fields[i].name,fields[i].value)<0)ok=0;
 if(fprintf(out,"ca_pem_begin\n%s\n",ca_pem)<0)ok=0;
 if(fflush(out)||fsync(fd))ok=0;
 if(fclose(out))ok=0;
 if(!ok||rename(tmp,dest)){unlink(tmp);return respond(500,"Internal Server Error","Cannot save candidate");}
 if(apply){
  int status; pid_t child, waited;
  if(apply[0]!='/')return respond(500,"Internal Server Error","Invalid apply helper");
  child=fork();
  if(child==0){int nullfd=open("/dev/null",O_WRONLY);if(nullfd<0)_exit(126);dup2(nullfd,1);dup2(nullfd,2);if(nullfd>2)close(nullfd);execl(apply,apply,dir,(char*)0);_exit(127);}
  if(child<0)return respond(503,"Service Unavailable","Cannot start validation");
  do{waited=waitpid(child,&status,0);}while(waited<0&&errno==EINTR);
  if(waited<0||!WIFEXITED(status)||WEXITSTATUS(status))return respond(409,"Conflict","Validation failed; active configuration unchanged");
  return respond(200,"OK","Configuration validated and saved; service reload requested");
 }
 return respond(200,"OK","Candidate and CA saved; service activation not implemented");
}
