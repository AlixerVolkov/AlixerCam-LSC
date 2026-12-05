/* One executable shares the TLS/X.509 code between MQTT and portal CGI. */
#include <string.h>
int mqtt_main(int argc,char **argv);
int portal_main(int argc,char **argv);
int main(int argc,char **argv) {
 const char *name=strrchr(argv[0],'/'); name=name?name+1:argv[0];
 if(!strcmp(name,"tls_settings_service"))return portal_main(argc,argv);
 if(argc>1&&!strcmp(argv[1],"--portal-cgi"))return portal_main(argc-1,argv+1);
 return mqtt_main(argc,argv);
}
