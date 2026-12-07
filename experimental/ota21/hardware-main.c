#define _GNU_SOURCE
#include <string.h>
#include <sys/prctl.h>
#include "credentials.h"
#include "mbedtls/x509_crt.h"
int mqtt_main(int,char **);
int hardware_https_main(int,char **);
int main(int argc,char **argv){
    if(argc==3&&!strcmp(argv[1],"--check-ca")){
        mbedtls_x509_crt ca;mbedtls_x509_crt_init(&ca);
        int rc=mbedtls_x509_crt_parse_file(&ca,argv[2]);
        if(!rc){int count=0;for(mbedtls_x509_crt *c=&ca;c&&c->raw.p;c=c->next){count++;if(!c->MBEDTLS_PRIVATE(ca_istrue))rc=-1;}if(count<1||count>4)rc=-1;}
        mbedtls_x509_crt_free(&ca);return rc?1:0;
    }
    if(argc==3&&!strcmp(argv[1],"--check-credentials")){
        char user[33],pass[65];int rc=lsc_credentials_read(argv[2],user,pass);
        lsc_erase(user,sizeof(user));lsc_erase(pass,sizeof(pass));return rc<0?1:0;
    }
    if(argc>1&&!strcmp(argv[1],"--hardware-https")){
        if(prctl(PR_SET_NAME,"lsc-https",0,0,0))return 1;
        return hardware_https_main(argc-1,argv+1);
    }
    return mqtt_main(argc,argv);
}
