#include <string.h>
int mqtt_main(int,char **);
int portal_main(int,char **);
int https_main(int,char **);
int main(int argc,char **argv){
    const char *name=strrchr(argv[0],'/');name=name?name+1:argv[0];
    if(!strcmp(name,"tls_settings_service"))return portal_main(argc,argv);
    if(argc>1&&!strcmp(argv[1],"--portal-cgi"))return portal_main(argc-1,argv+1);
    if(argc>1&&!strcmp(argv[1],"--https"))return https_main(argc-1,argv+1);
    return mqtt_main(argc,argv);
}
